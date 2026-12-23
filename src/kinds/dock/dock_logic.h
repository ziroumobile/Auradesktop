// Pure helpers of the Dock (no Win32): grouping, names, LRU, pin ordering. Unit-tested by selftest_step2.
#pragma once
#include "dock_os.h"
#include <list>
#include <unordered_map>
namespace dgn::dock {
std::string LowerAscii(std::string s);
std::string BaseName(const std::string& path);
// listApps' grouping: shell hosts are skipped, a Store frame (ApplicationFrameHost) groups by exe+title, everything else by exe.
std::vector<AppGroup> GroupWindows(const std::vector<RawWin>& wins);
// friendlyName(): the exe description unless it is a helper/host process; then the window title (when short), else the description or file base name.
std::string FriendlyName(const std::string& desc, const std::string& base, const std::string& title);
// AUMIDs found in the Taskband blob (read at both 2-byte alignments).
std::vector<std::string> ExtractAumids(const std::vector<uint8_t>& blob);
// byte offset of the UTF-16LE form of `ascii` in the blob, or -1
int64_t BlobFind(const std::vector<uint8_t>& blob, const std::string& utf8);
template <class V> class Lru {   // least recently used goes first
 public:
  explicit Lru(size_t max) : max_(max) {}
  bool has(const std::string& k) const { return map_.count(k) > 0; }
  const V* touch(const std::string& k) { auto it = map_.find(k); if (it == map_.end()) return nullptr; order_.splice(order_.end(), order_, it->second.second); return &it->second.first; }
  const V& put(const std::string& k, V v) {
    auto it = map_.find(k); if (it != map_.end()) { order_.erase(it->second.second); map_.erase(it); }
    order_.push_back(k); map_[k] = {std::move(v), std::prev(order_.end())};
    while (map_.size() > max_) { map_.erase(order_.front()); order_.pop_front(); }
    return map_[k].first;
  }
  size_t size() const { return map_.size(); }
  void clear() { map_.clear(); order_.clear(); }
 private:
  size_t max_; std::list<std::string> order_; std::unordered_map<std::string, std::pair<V, std::list<std::string>::iterator>> map_;
};
}
