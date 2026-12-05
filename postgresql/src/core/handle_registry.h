// Maps positive 32-bit 4D Longint IDs to native objects.
//
// Native pointers are never exposed to 4D (they do not fit a Longint on
// 64-bit hosts). IDs are allocated monotonically from 1 and are not reused
// until the counter wraps past INT32_MAX, so a stale ID from a closed object
// does not silently address a new one. Zero is never allocated (the legacy
// API uses 0 to mean "failed"). All methods are thread-safe; the registry
// mutex is never held while a caller performs blocking work.
#pragma once

#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pgsql {

template <class T>
class HandleRegistry {
public:
    explicit HandleRegistry(int32_t firstId = 1) : next_(firstId > 0 ? firstId : 1) {}

    // Returns 0 if every positive ID is in use.
    int32_t add(std::shared_ptr<T> object) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (map_.size() >= static_cast<size_t>(std::numeric_limits<int32_t>::max())) return 0;
        for (;;) {
            const int32_t candidate = next_;
            next_ = (next_ == std::numeric_limits<int32_t>::max()) ? 1 : next_ + 1;
            if (map_.find(candidate) == map_.end()) {
                map_.emplace(candidate, std::move(object));
                return candidate;
            }
        }
    }

    std::shared_ptr<T> get(int32_t id) const {
        if (id <= 0) return nullptr;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = map_.find(id);
        return it == map_.end() ? nullptr : it->second;
    }

    std::shared_ptr<T> remove(int32_t id) {
        if (id <= 0) return nullptr;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = map_.find(id);
        if (it == map_.end()) return nullptr;
        std::shared_ptr<T> out = std::move(it->second);
        map_.erase(it);
        return out;
    }

    template <class Pred>
    std::vector<std::shared_ptr<T>> removeIf(Pred pred) {
        std::vector<std::shared_ptr<T>> out;
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = map_.begin(); it != map_.end();) {
            if (pred(*it->second)) {
                out.push_back(std::move(it->second));
                it = map_.erase(it);
            } else {
                ++it;
            }
        }
        return out;
    }

    std::vector<std::shared_ptr<T>> clear() {
        std::vector<std::shared_ptr<T>> out;
        std::lock_guard<std::mutex> lock(mutex_);
        out.reserve(map_.size());
        for (auto& kv : map_) out.push_back(std::move(kv.second));
        map_.clear();
        return out;
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return map_.size();
    }

private:
    mutable std::mutex mutex_;
    std::unordered_map<int32_t, std::shared_ptr<T>> map_;
    int32_t next_;
};

}  // namespace pgsql
