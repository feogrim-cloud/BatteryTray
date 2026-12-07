#pragma once

#include "devices.h"
#include "platform_compat.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <system_error>
#include <thread>
#include <utility>

namespace polling {

class Notification {
public:
    Notification() : event_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
        if (!event_) throw std::system_error(GetLastError(), std::system_category());
    }
    ~Notification() { CloseHandle(event_); }
    Notification(const Notification&) = delete;
    Notification& operator=(const Notification&) = delete;

    HANDLE Handle() const { return event_; }
    void Notify() const { SetEvent(event_); }

private:
    HANDLE event_;
};

// Each lane has at most one outstanding job. Its worker keeps protocol state
// across polls and shared ownership of the notification if a driver stalls.
template <typename Result>
class Worker {
public:
    using Task = std::function<Result(const std::atomic<bool>&)>;

    explicit Worker(std::shared_ptr<Notification> notification)
        : state_(std::make_shared<State>(std::move(notification))), thread_(&Run, state_) {}
    ~Worker() {
        Stop();
        if (Wait(0)) thread_.join();
        else thread_.detach();
    }
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    bool Submit(Task task) {
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (state_->stop || state_->busy) return false;
        state_->busy = true;
        state_->task = std::move(task);
        state_->ready.notify_one();
        return true;
    }

    bool Busy() const {
        std::lock_guard<std::mutex> lock(state_->mutex);
        return state_->busy;
    }

    std::optional<Result> Take() {
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (!state_->result) return {};
        state_->busy = false;
        return std::exchange(state_->result, {});
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->stop = true;
            state_->task = {};
            state_->result.reset();
        }
        state_->ready.notify_one();
        CancelSynchronousIo(thread_.native_handle());
    }

    bool Wait(DWORD timeout) {
        return WaitForSingleObject(thread_.native_handle(), timeout) == WAIT_OBJECT_0;
    }

private:
    struct State {
        explicit State(std::shared_ptr<Notification> notification) : notification(std::move(notification)) {}
        std::shared_ptr<Notification> notification;
        std::mutex mutex;
        std::condition_variable ready;
        std::atomic<bool> stop{false};
        bool busy = false;
        Task task;
        std::optional<Result> result;
    };

    static void Run(std::shared_ptr<State> state) {
        for (;;) {
            Task task;
            {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->ready.wait(lock, [&] { return state->stop || state->task; });
                if (state->stop) return;
                task = std::exchange(state->task, {});
            }
            std::optional<Result> result;
            try {
                result.emplace(task(state->stop));
            } catch (...) {
                // Release the lane for a retry without publishing a removal.
            }
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (state->stop) return;
                state->result = std::move(result);
                if (!state->result) state->busy = false;
            }
            state->notification->Notify();
        }
    }

    std::shared_ptr<State> state_;
    std::thread thread_;
};

inline DeviceStatus Pending(const DeviceStatus& row) {
    DeviceStatus pending;
    pending.key = row.key;
    pending.receiverIdentity = row.receiverIdentity;
    pending.pollPending = true;
    return pending;
}

inline std::vector<DeviceStatus> CompleteReceiver(std::vector<DeviceStatus> rows,
                                                  const std::vector<DeviceStatus>& previous,
                                                  const std::set<std::wstring>& present) {
    for (const auto& last : previous) {
        if (!last.connected || (last.percent < 0 && !last.temporaryMiss) ||
            last.receiverIdentity.empty() || !present.count(last.receiverIdentity)) continue;
        if (std::any_of(rows.begin(), rows.end(), [&](const DeviceStatus& row) { return row.key == last.key; })) continue;
        DeviceStatus miss;
        miss.key = last.key;
        miss.name = last.name;
        miss.via = last.via;
        miss.kind = last.kind;
        miss.vid = last.vid;
        miss.pid = last.pid;
        miss.receiverIdentity = last.receiverIdentity;
        miss.temporaryMiss = true;
        miss.graceSec = last.graceSec > 0 ? last.graceSec : 180;
        rows.push_back(std::move(miss));
    }
    return rows;
}

using Publish = std::function<void(std::vector<DeviceStatus>)>;

template <typename Coordinator>
void RunLoop(Coordinator& poll, HANDLE stop, HANDLE refresh, const std::atomic<DWORD>& interval,
             const Publish& publish) {
    const HANDLE events[] = {stop, refresh, poll.Notification()};
    ULONGLONG next = 0;
    bool manual = false;
    for (;;) {
        if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) return;
        const auto now = GetTickCount64();
        bool changed = poll.Harvest();
        if (manual || now >= next) {
            changed |= poll.Refresh();
            next = now + interval.load();
        }
        if (changed) publish(poll.Snapshot(false));
        const auto time = GetTickCount64();
        const DWORD wait = time < next ? static_cast<DWORD>(next - time) : 0;
        const DWORD wake = WaitForMultipleObjects(ARRAYSIZE(events), events, FALSE, wait);
        if (wake == WAIT_OBJECT_0 || wake == WAIT_FAILED) return;
        manual = wake == WAIT_OBJECT_0 + 1;
    }
}
}  // namespace polling

void RunDevicePolling(HANDLE stop, HANDLE refresh, const std::atomic<DWORD>& interval,
                      const polling::Publish& publish);
bool HasStalledPollWorkers();
