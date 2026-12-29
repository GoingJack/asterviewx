#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Changes.h"
#include "Scanner_win.h"

#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <system_error>
#include <thread>

namespace FileSearch {
namespace {
class Events final : public Monitor {
 public:
  Events(const Root& root, Changed changed) : root_(root.path), changed_(std::move(changed)) {
    if (root.volume) filter_ |= FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
  }
  ~Events() override {
    if (worker_.joinable()) {
      SetEvent(stop_);
      worker_.join();
    }
    if (stop_) CloseHandle(stop_);
    if (event_) CloseHandle(event_);
    if (directory_ != INVALID_HANDLE_VALUE) CloseHandle(directory_);
  }

  bool start() {
    const auto path = Win::extendedPath(root_);
    if (path.empty()) return false;
    directory_ = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE |
                           FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (directory_ == INVALID_HANDLE_VALUE || !stop_ || !event_ || !arm()) return false;
    try {
      worker_ = std::thread(&Events::run, this);
    } catch (const std::system_error&) {
      DWORD bytes = 0;
      CancelIoEx(directory_, &overlap_);
      GetOverlappedResult(directory_, &overlap_, &bytes, TRUE);
      return false;
    }
    return true;
  }

 private:
  bool arm() {
    overlap_ = {};
    overlap_.hEvent = event_;
    ResetEvent(event_);
    return ReadDirectoryChangesW(directory_, buffer_, sizeof(buffer_), TRUE,
                                 filter_, nullptr, &overlap_, nullptr);
  }

  void run() {
    HANDLE handles[] = {stop_, event_};
    for (;;) {
      DWORD bytes = 0;
      if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
        CancelIoEx(directory_, &overlap_);
        GetOverlappedResult(directory_, &overlap_, &bytes, TRUE);
        return;
      }
      if (!GetOverlappedResult(directory_, &overlap_, &bytes, FALSE) || !bytes) {
        changed_({}, Change::Subtree);
      } else {
        size_t offset = 0;
        while (offset < bytes) {
          auto* event = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer_ + offset);
          const auto header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
          if (header > bytes - offset || event->FileNameLength > bytes - offset - header ||
              event->FileNameLength % sizeof(wchar_t) ||
              (event->NextEntryOffset && (event->NextEntryOffset % sizeof(DWORD) ||
               event->NextEntryOffset < header + event->FileNameLength ||
               event->NextEntryOffset > bytes - offset))) {
            changed_({}, Change::Subtree);
            break;
          }
          const int chars = int(event->FileNameLength / sizeof(wchar_t));
          auto path = Win::utf8(event->FileName, chars);
          if (path.empty()) {
            changed_({}, Change::Subtree);
            break;
          }
          std::replace(path.begin(), path.end(), '\\', '/');
          auto prefix = root_ + (root_.back() == '/' ? "" : "/");
          changed_(prefix + path, Change::Entry);
          if (event->Action == FILE_ACTION_ADDED || event->Action == FILE_ACTION_RENAMED_NEW_NAME)
            changed_(prefix + path, Change::Subtree);
          if (!event->NextEntryOffset) break;
          offset += event->NextEntryOffset;
        }
      }
      if (!arm()) {
        changed_({}, Change::Subtree);
        break;
      }
    }
  }

  std::string root_;
  Changed changed_;
  DWORD filter_ = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME;
  HANDLE directory_ = INVALID_HANDLE_VALUE;
  HANDLE stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  OVERLAPPED overlap_{};
  alignas(DWORD) unsigned char buffer_[64 * 1024]{};
  std::thread worker_;
};
}  // namespace

std::unique_ptr<Monitor> monitor(const Root& root, Changed changed) {
  auto events = std::make_unique<Events>(root, std::move(changed));
  if (!events->start()) return {};
  return events;
}

namespace {
#ifdef __MINGW32__
using Journal = USN_JOURNAL_DATA;
using ReadRequest = READ_USN_JOURNAL_DATA;
using RecordV2 = USN_RECORD;
#else
using Journal = USN_JOURNAL_DATA_V0;
using ReadRequest = READ_USN_JOURNAL_DATA_V0;
using RecordV2 = USN_RECORD_V2;
#endif
constexpr DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr DWORD names = USN_REASON_FILE_CREATE | USN_REASON_FILE_DELETE |
                        USN_REASON_RENAME_OLD_NAME | USN_REASON_RENAME_NEW_NAME |
                        USN_REASON_REPARSE_POINT_CHANGE | USN_REASON_HARD_LINK_CHANGE;

struct Handle {
  HANDLE value = INVALID_HANDLE_VALUE;
  ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

bool openJournal(const Root& root, Handle& volume, DWORD& code) {
  if (root.path.size() < 3 || root.path[1] != ':' || root.path[2] != '/') return false;
  const wchar_t device[] = {'\\', '\\', '.', '\\', wchar_t(root.path[0]), ':', 0};
  volume.value = CreateFileW(device, GENERIC_READ, sharing, nullptr, OPEN_EXISTING, 0, nullptr);
  code = FSCTL_READ_USN_JOURNAL;
#ifdef FSCTL_READ_UNPRIVILEGED_USN_JOURNAL
  if (volume.value == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED) {
    volume.value = CreateFileW(device, 0, sharing, nullptr, OPEN_EXISTING, 0, nullptr);
    code = FSCTL_READ_UNPRIVILEGED_USN_JOURNAL;
  }
#endif
  return volume.value != INVALID_HANDLE_VALUE;
}

bool resolveDirectory(HANDLE volume, uint64_t id, std::string& path) {
  FILE_ID_DESCRIPTOR desc{};
  desc.dwSize = sizeof(desc);
  desc.Type = FileIdType;
  desc.FileId.QuadPart = LONGLONG(id);
  Handle folder{OpenFileById(volume, &desc, FILE_READ_ATTRIBUTES, sharing, nullptr,
                            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT)};
  if (folder.value == INVALID_HANDLE_VALUE) {
    const auto error = GetLastError();
    // A removed directory's own parent is covered by its deletion record.
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
  }
  std::wstring wide(512, L'\0');
  DWORD n = GetFinalPathNameByHandleW(folder.value, wide.data(), DWORD(wide.size()), VOLUME_NAME_DOS);
  if (n >= wide.size() && n < 65536) {
    wide.resize(n + 1);
    n = GetFinalPathNameByHandleW(folder.value, wide.data(), DWORD(wide.size()), VOLUME_NAME_DOS);
  }
  if (n < 7 || n >= wide.size() || wide.compare(0, 4, L"\\\\?\\") || wide[5] != ':') return false;
  path = Win::utf8(wide.data() + 4, int(n - 4));
  std::replace(path.begin(), path.end(), '\\', '/');
  return !path.empty();
}
}  // namespace

ChangePoint changePoint(const Root& root) {
  const auto path = Win::extendedPath(root.path);
  Handle folder{CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, sharing, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS, nullptr)};
  BY_HANDLE_FILE_INFORMATION info{};
  if (folder.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(folder.value, &info))
    return {};
  ChangePoint point;
  // Do not reuse an elevated catalog in an unelevated process.
  Handle token;
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.value) ||
      !GetTokenInformation(token.value, TokenElevation, &elevation, sizeof(elevation), &size))
    return {};
  point.identity = std::to_string(info.dwVolumeSerialNumber) + ":" +
      std::to_string(info.nFileIndexHigh) + ":" + std::to_string(info.nFileIndexLow) + ":" +
      std::to_string(info.ftCreationTime.dwHighDateTime) + ":" +
      std::to_string(info.ftCreationTime.dwLowDateTime) + ":" + std::to_string(elevation.TokenIsElevated);
  if (root.path.size() < 3 || root.path[1] != ':') return point;
  const wchar_t drive[] = {wchar_t(root.path[0]), ':', '\\', 0};
  wchar_t fs[32]{};
  DWORD serial = 0;
  if (!GetVolumeInformationW(drive, nullptr, 0, &serial, nullptr, nullptr, fs, 32) ||
      serial != info.dwVolumeSerialNumber || _wcsicmp(fs, L"NTFS")) return point;
  Handle volume;
  DWORD code = 0;
  Journal journal{};
  if (!openJournal(root, volume, code) ||
      !DeviceIoControl(volume.value, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &journal,
                       sizeof(journal), &size, nullptr) || size < sizeof(journal) ||
      journal.FirstUsn < 0 || journal.NextUsn < journal.FirstUsn) return point;
  std::memcpy(point.journal.data(), &journal.UsnJournalID, sizeof(journal.UsnJournalID));
  point.first = uint64_t(std::max(journal.FirstUsn, journal.LowestValidUsn));
  point.position = uint64_t(journal.NextUsn);
  return point;
}

bool Win::decodeChanges(const unsigned char* bytes, size_t size, uint64_t& cursor,
                        std::map<uint64_t, bool>& directories) {
  uint64_t next = 0;
  if (size < sizeof(next)) return false;
  std::memcpy(&next, bytes, sizeof(next));
  if (next <= cursor || next > INT64_MAX) return false;
  constexpr size_t header = offsetof(RecordV2, FileName);
  for (size_t offset = sizeof(next); offset < size;) {
    if (size - offset < header) return false;
    RecordV2 record{};
    std::memcpy(&record, bytes + offset, header);
    if (record.MajorVersion != 2 || record.RecordLength < header ||
        record.RecordLength > size - offset || record.RecordLength % 8 ||
        (record.FileNameLength && (record.FileNameOffset < header ||
          record.FileNameLength % 2 ||
          record.FileNameOffset + record.FileNameLength > record.RecordLength))) return false;
    offset += record.RecordLength;
    if (!(record.Reason & names)) continue;
    if (!record.ParentFileReferenceNumber) return false;
    directories.try_emplace(record.ParentFileReferenceNumber, false);
    if ((record.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        (record.Reason & (USN_REASON_FILE_CREATE | USN_REASON_RENAME_NEW_NAME |
                          USN_REASON_REPARSE_POINT_CHANGE)))
      directories[record.FileReferenceNumber] = true;
    if (directories.size() > 65536) return false;
  }
  cursor = next;
  return true;
}

bool replayChanges(const Root& root, const ChangePoint& old, const ChangePoint& now,
                   const std::atomic_bool& cancel, const Changed& changed) {
  if (!now.covers(old)) return false;
  if (old.position == now.position) return true;
  Handle volume;
  DWORD code = 0;
  if (!openJournal(root, volume, code)) return false;
  ReadRequest request{};
  std::memcpy(&request.UsnJournalID, old.journal.data(), sizeof(request.UsnJournalID));
  request.ReasonMask = names;
  std::map<uint64_t, bool> directories;
  auto cursor = old.position;
  constexpr DWORD capacity = 256 * 1024;
  auto bytes = std::make_unique<unsigned char[]>(capacity);
  while (cursor < now.position) {
    if (cancel) return false;
    request.StartUsn = USN(cursor);
    DWORD count = 0;
    if (!DeviceIoControl(volume.value, code, &request, sizeof(request), bytes.get(), capacity,
                         &count, nullptr) || !Win::decodeChanges(bytes.get(), count, cursor, directories))
      return false;
  }
  for (const auto& [id, recursive] : directories) {
    std::string path;
    if (cancel || !resolveDirectory(volume.value, id, path)) return false;
    if (path.empty()) continue;
    if (path.size() < root.path.size()) continue;
    // The drive might have been opened through an alias.
    if (path[0] != root.path[0] && (path[0] | 32) != (root.path[0] | 32)) return false;
    path[0] = root.path[0];
    changed(std::move(path), recursive ? Change::Subtree : Change::Children);
  }
  return true;
}
}  // namespace FileSearch
