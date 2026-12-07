#pragma once

#include "platform_compat.h"

#include <map>
#include <memory>

namespace polling {

// Keep at most one retired request per identity. An unplugged receiver can
// get a new worker on replug, even if its previous request fails to cancel.
template <typename Key, typename Worker>
class RetiredWorkers {
public:
    bool Add(const Key& key, std::unique_ptr<Worker>& worker) {
        return workers_.try_emplace(key, std::move(worker)).second;
    }

    void Reap() {
        for (auto it = workers_.begin(); it != workers_.end();) {
            if (it->second->Wait(0)) it = workers_.erase(it);
            else ++it;
        }
    }

    size_t Size() const { return workers_.size(); }

    bool Finish(ULONGLONG deadline) {
        for (auto& [key, worker] : workers_) worker->Stop();
        bool allStopped = true;
        for (auto& [key, worker] : workers_) {
            const auto now = GetTickCount64();
            if (!worker->Wait(now < deadline ? static_cast<DWORD>(deadline - now) : 0)) allStopped = false;
        }
        return allStopped;
    }

private:
    std::map<Key, std::unique_ptr<Worker>> workers_;
};

}  // namespace polling
