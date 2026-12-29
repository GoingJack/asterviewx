#include "Index.h"

#include <unordered_map>

namespace FileSearch {

bool Index::refresh(const std::string& directory, const std::atomic_bool& cancel,
                    bool recursive, std::vector<std::string>* retry, const Names* only) {
  if (directory.compare(0, root_.size(), root_) || directory.size() < root_.size()) return false;
  Id parent = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (building_) return false;
    // Resolve against the indexed tree first. Events for sibling volumes,
    // excluded subtrees and mount boundaries must not expand the scope.
    size_t start = root_.size();
    if (start < directory.size() && root_.back() != '/' && directory[start++] != '/') return false;
    while (start < directory.size()) {
      auto end = directory.find('/', start);
      if (end == directory.npos) end = directory.size();
      std::string_view component(directory.data() + start, end - start);
      Id child = at(parent).first;
      while (child && name(child) != component) child = at(child).next;
      if (!child || at(child).kind != Kind::Folder || (at(child).flags & Boundary)) return false;
      parent = child;
      start = end + 1;
    }
  }
  bool changed = false;
  const unsigned workers = recursive && !parent ? workerCount() : 1;
  std::vector<Batch> scratch(workers);
  visitDirectories({directory, parent}, workers, cancel, [&](unsigned worker, Directory& current,
                                                            std::vector<Directory>& children) {
    const auto folder = Id(current.id);
    auto& entries = scratch[worker];
    entries.clear();
    const bool partial = only && !recursive && folder == parent &&
                         lookupNames(current.path, *only, entries, cancel);
    if (!partial) entries.clear();
    if ((!partial && listDirectory(current.path, entries, cancel)) || cancel.load()) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (retry && retry->size() <= 4096) retry->push_back(current.path);
      return;
    }
    std::unordered_map<std::string_view, Record*> fresh;
    fresh.reserve(entries.size());
    for (auto& item : entries) fresh.emplace(item.name, &item);
    // I/O and name lookup tables are independent for each subtree.
    // Only the link updates below need to serialize across workers.
    std::lock_guard<std::mutex> lock(mutex_);
    const auto descend = [&](Id id, const Record& item) {
      if (item.directory && item.descend) {
        const auto separator = current.path.back() == '/' ? "" : "/";
        children.push_back({current.path + separator + item.name, id});
      }
    };
    Id previous = 0;
    for (Id id = at(folder).first; id;) {
      const auto& row = at(id);
      const Id next = row.next;
      if (partial && only->find(name(id)) == only->end()) {
        previous = id;
        id = next;
        continue;
      }
      const auto it = fresh.find(name(id));
      if (it != fresh.end() && bool(it->second->directory) == (row.kind == Kind::Folder) &&
          it->second->descend == !(row.flags & Boundary)) {
#ifdef _WIN32
        // In-place writes preserve the row ID and must not dirty the
        // mapped name/sibling pages or force a new on-disk name index.
        setStats(id, it->second->stats);
#endif
        if (recursive) descend(id, *it->second);
        fresh.erase(it);
        previous = id;
      } else {
        // Only dirty the page containing the changed link. Walking a long
        // sibling list should leave all of its other mapped pages clean.
        if (previous) edit(previous).next = next;
        else edit(folder).first = next;
        removeTree(id);
        changed = true;
      }
      id = next;
    }
    for (const auto& pair : fresh) {
      const Record& item = *pair.second;
      Id id = allocate();
      insert(id, folder, item);
      changed = true;
      descend(id, item);
    }
  });
  return changed;
}
}  // namespace FileSearch
