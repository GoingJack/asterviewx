#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Scanner_win.h"

#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>

namespace FileSearch {
namespace {
#ifdef __MINGW32__
// MinGW's SDK still uses the original names for the V0 request and V2 record.
using MftRequest = MFT_ENUM_DATA;
using MftRecord = USN_RECORD;
#else
using MftRequest = MFT_ENUM_DATA_V0;
using MftRecord = USN_RECORD_V2;
#endif
constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

}  // namespace

namespace Win {
std::string utf8(const wchar_t* data, int chars) {
  const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data, chars,
                                        nullptr, 0, nullptr, nullptr);
  std::string s(bytes, '\0');
  if (bytes) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data, chars,
                                 s.data(), bytes, nullptr, nullptr);
  return s;
}

std::wstring extendedPath(const std::string& path) {
  const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(),
                                        int(path.size()), nullptr, 0);
  if (!chars) return {};
  std::wstring s(chars, L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), int(path.size()),
                      s.data(), chars);
  std::replace(s.begin(), s.end(), L'/', L'\\');
  if (s.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + s.substr(2);
  return L"\\\\?\\" + s;
}

bool decodePage(const unsigned char* bytes, size_t size, uint64_t rootId,
                uint64_t& cursor, Batch& records) {
  records.clear();
  uint64_t next = 0;
  if (size < sizeof(next)) return false;
  std::memcpy(&next, bytes, sizeof(next));
  if (next <= cursor) return false;
  for (size_t offset = sizeof(next); offset < size;) {
    constexpr size_t header = offsetof(MftRecord, FileName);
    MftRecord r{};
    if (size - offset < header) return false;
    const auto* data = bytes + offset;
    std::memcpy(&r, data, header);
    if (r.MajorVersion != 2 || r.RecordLength < header || r.RecordLength > size - offset ||
        !r.FileNameLength || r.FileNameOffset < header ||
        r.FileNameOffset + r.FileNameLength > r.RecordLength ||
        (r.FileNameOffset | r.FileNameLength | r.RecordLength) % 2)
      return false;
    offset += r.RecordLength;
    if (r.FileReferenceNumber == rootId || (r.FileReferenceNumber & 0xffffffffffffULL) < 16)
      continue;
    Record item;
    item.parent = r.ParentFileReferenceNumber == rootId ? 0 : r.ParentFileReferenceNumber;
    if (r.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      item.directory = r.FileReferenceNumber;
      item.descend = !(r.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    }
    item.name = utf8(reinterpret_cast<const wchar_t*>(data + r.FileNameOffset),
                     r.FileNameLength / sizeof(wchar_t));
    if (item.name.empty() || item.name.find_first_of("/\\") != std::string::npos ||
        item.name.find('\0') != std::string::npos) return false;
    records.emplace_back(std::move(item));
  }
  cursor = next;
  return true;
}
}  // namespace Win

namespace {
struct Handle {
  HANDLE h;
  ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
}  // namespace

std::vector<Root> localRoots() {
  std::vector<Root> result;
  const DWORD drives = GetLogicalDrives();
  for (unsigned i = 0; i < 26; ++i) {
    if (!(drives & (1u << i))) continue;
    const wchar_t path[] = {wchar_t('A' + i), ':', '\\', 0};
    if (GetDriveTypeW(path) == DRIVE_FIXED)
      result.push_back({std::string(1, char('A' + i)) + ":/", true});
  }
  return result;
}

ScanReport scanVolume(const std::string& root, const std::atomic_bool& cancel,
                      const Receiver& receive) {
  const auto failed = [](DWORD e) { return ScanReport{Method::Volume, 0, int(e)}; };
  if (root.size() != 3 || root.substr(1) != ":/") return failed(ERROR_INVALID_NAME);
  const wchar_t path[] = {wchar_t(root[0]), ':', '\\', 0};
  wchar_t fs[32]{};
  if (!GetVolumeInformationW(path, nullptr, 0, nullptr, nullptr, nullptr, fs, 32))
    return failed(GetLastError());
  if (_wcsicmp(fs, L"NTFS")) return failed(ERROR_NOT_SUPPORTED);

  // Read only, never elevate or enable/alter the USN journal. The standard
  // unelevated desktop case usually falls back to FindFirstFileExW.
  const wchar_t volume[] = {'\\', '\\', '.', '\\', path[0], ':', 0};
  Handle device{CreateFileW(volume, GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr)};
  if (device.h == INVALID_HANDLE_VALUE) return failed(GetLastError());
  Handle folder{CreateFileW(path, FILE_READ_ATTRIBUTES, share, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS, nullptr)};
  if (folder.h == INVALID_HANDLE_VALUE) return failed(GetLastError());
  BY_HANDLE_FILE_INFORMATION info{};
  if (!GetFileInformationByHandle(folder.h, &info)) return failed(GetLastError());
  const uint64_t rootId = (uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow;

  constexpr DWORD capacity = 256 * 1024;
  auto bytes = std::make_unique<unsigned char[]>(capacity);
  MftRequest request{};
  request.HighUsn = std::numeric_limits<USN>::max();
  Batch records;
  while (!cancel.load()) {
    DWORD n = 0;
    if (!DeviceIoControl(device.h, FSCTL_ENUM_USN_DATA, &request, sizeof(request),
                         bytes.get(), capacity, &n, nullptr)) {
      const DWORD error = GetLastError();
      if (error == ERROR_HANDLE_EOF) break;
      return failed(error);
    }
    uint64_t cursor = request.StartFileReferenceNumber;
    if (!Win::decodePage(bytes.get(), n, rootId, cursor, records))
      return failed(ERROR_INVALID_DATA);
    request.StartFileReferenceNumber = cursor;
    if (!records.empty()) receive(records);
  }
  return {Method::Volume};
}

namespace {
Record directoryEntry(const WIN32_FIND_DATAW& data) {
  Record item;
  item.name = Win::utf8(data.cFileName, int(wcslen(data.cFileName)));
  item.stats.modified = Win::millis(data.ftLastWriteTime.dwHighDateTime,
                                    data.ftLastWriteTime.dwLowDateTime);
  if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
    item.directory = 1;
    item.descend = !(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    item.stats.bytes = FileStats::unknown;
  } else {
    item.stats.bytes = int64_t(uint64_t(data.nFileSizeHigh) << 32 | data.nFileSizeLow);
  }
  return item;
}
}  // namespace

bool lookupNames(const std::string& path, const Names& names, Batch& entries,
                 const std::atomic_bool& cancel) {
  const std::string prefix = path + (path.back() == '/' ? "" : "/");
  for (const auto& name : names) {
    if (cancel || name.empty() || name == "." || name == ".." ||
        name.find_first_of("/\\*?:") != name.npos) return false;
    const auto file = Win::extendedPath(prefix + name);
    WIN32_FIND_DATAW data{};
    HANDLE found = FindFirstFileExW(file.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch,
                                    nullptr, 0);
    if (found == INVALID_HANDLE_VALUE) {
      if (GetLastError() == ERROR_FILE_NOT_FOUND) continue;
      return false;
    }
    FindClose(found);
    auto item = directoryEntry(data);
    // Short names and case-only renames require comparing all actual names.
    if (item.name != name) return false;
    entries.emplace_back(std::move(item));
  }
  return true;
}

int listDirectory(const std::string& path, Batch& entries, const std::atomic_bool& cancel) {
  auto pattern = Win::extendedPath(path);
  if (pattern.empty()) return ERROR_INVALID_NAME;
  if (pattern.back() != '\\') pattern += L'\\';
  pattern += L'*';
  WIN32_FIND_DATAW data{};
  const auto first = [&](DWORD flags) {
    return FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch,
                            nullptr, flags);
  };
  HANDLE h = first(FIND_FIRST_EX_LARGE_FETCH);
  if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER) h = first(0);
  if (h == INVALID_HANDLE_VALUE) {
    const auto error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND ? 0 : int(error);
  }
  do {
    if (cancel.load()) break;
    if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
    auto item = directoryEntry(data);
    if (item.name.empty()) continue;
    entries.emplace_back(std::move(item));
  } while (FindNextFileW(h, &data));
  const auto error = GetLastError();
  FindClose(h);
  return cancel.load() || error == ERROR_NO_MORE_FILES ? 0 : int(error);
}
}  // namespace FileSearch
