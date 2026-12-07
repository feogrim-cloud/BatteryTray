#include "../src/poll_scheduler.h"
#include "../src/poll_device_keys.h"
#include "../src/poll_retired_workers.h"
#include "../src/poll_sources.h"

#include <cassert>
#include <future>

int main() {
    using namespace std::chrono_literals;
    auto signal = std::make_shared<polling::Notification>();
    polling::Worker<int> slow(signal);
    polling::Worker<int> fast(signal);
    std::promise<void> release;
    auto blocked = release.get_future().share();

    assert(slow.Submit([blocked](const std::atomic<bool>&) {
        blocked.wait();
        return 12;
    }));
    assert(fast.Submit([](const std::atomic<bool>&) { return 73; }));

    // The slow receiver has not delivered its first reply. The fast receiver
    // still sends a new reading while the first one is in flight.
    const auto waitEnd = std::chrono::steady_clock::now() + 2s;
    std::optional<int> fastReading;
    while (!fastReading && std::chrono::steady_clock::now() < waitEnd) {
        WaitForSingleObject(signal->Handle(), 50);
        fastReading = fast.Take();
    }
    assert(fastReading == 73);
    assert(!slow.Take());
    assert(!slow.Submit([](const std::atomic<bool>&) { return 0; }));

    slow.Stop();
    release.set_value();
    fast.Stop();
    assert(slow.Wait(2000));
    assert(fast.Wait(2000));
    assert(!slow.Take());

    // A replug may start a fresh driver lane while its previous kernel request
    // still ignores cancellation. At most one retired lane is kept per device.
    using TaskWorker = polling::Worker<int>;
    polling::RetiredWorkers<int, TaskWorker> retired;
    std::promise<void> doStart, doFinish;
    auto started = doStart.get_future();
    auto blockedAgain = doFinish.get_future().share();
    auto unplugged = std::make_unique<TaskWorker>(signal);
    assert(unplugged->Submit([&doStart, blockedAgain](const std::atomic<bool>&) {
        doStart.set_value();
        blockedAgain.wait();
        return 12;
    }));
    assert(started.wait_for(2s) == std::future_status::ready);
    unplugged->Stop();
    assert(retired.Add(42, unplugged) && !unplugged);
    retired.Reap();
    auto replugged = std::make_unique<TaskWorker>(signal);
    assert(!retired.Add(42, replugged) && replugged);
    auto different = std::make_unique<TaskWorker>(signal);
    assert(retired.Add(43, different));
    doFinish.set_value();
    assert(retired.Finish(GetTickCount64() + 2000));
    retired.Reap();
    assert(retired.Size() == 0);

    // A prior reading becomes a temporary miss only when its exact receiver
    // is still inventoried, and the synthetic status contains no fresh data.
    DeviceStatus prior;
    prior.key = L"mouse";
    prior.percent = 40;
    prior.charging = true;
    prior.receiverIdentity = L"receiver-1";
    auto rows = polling::CompleteReceiver({}, {prior}, {L"receiver-1"});
    assert(rows.size() == 1 && rows[0].temporaryMiss && rows[0].percent == -1);
    assert(rows[0].receiverIdentity == prior.receiverIdentity && !rows[0].charging);
    assert(polling::CompleteReceiver({}, {prior}, {L"other-receiver"}).empty());
    DeviceStatus off = prior;
    off.connected = false;
    rows = polling::CompleteReceiver({off}, {prior}, {L"receiver-1"});
    assert(rows.size() == 1 && !rows[0].connected && !rows[0].temporaryMiss);
    auto pending = polling::Pending(prior);
    assert(pending.pollPending && pending.percent == -1 && !pending.temporaryMiss);

    polling::DeviceKeys keys;
    prior.key = L"flydigi:0001"; // two real driver contexts can choose the same key
    prior.via = L"2.4 GHz receiver";
    DeviceStatus other = prior;
    other.receiverIdentity = L"receiver-2";
    rows = keys.Select({prior, other});
    assert(rows.size() == 2 && rows[0].key != rows[1].key);
    auto otherKey = rows[1].key;
    rows = keys.Select({other, prior});
    assert(rows.size() == 2 && rows[0].key == otherKey);
    rows = keys.Select({other});
    assert(rows.size() == 1 && rows[0].key == otherKey);

    DeviceStatus cable = other;
    cable.via = L"USB cable";
    cable.receiverIdentity = L"cable-2";
    cable.percent = 42;
    rows = keys.Select({other, cable});
    assert(rows.size() == 1 && rows[0].key == otherKey && rows[0].percent == 42);
    rows = keys.Select({cable});
    assert(rows.size() == 1 && rows[0].key == otherKey);

    DeviceStatus missed = polling::CompleteReceiver({}, {prior}, {L"receiver-1"})[0];
    missed.name = L"Wireless controller";
    DeviceStatus bluetooth;
    bluetooth.key = L"bt:controller";
    bluetooth.name = missed.name;
    bluetooth.receiverIdentity = L"bluetooth-container";
    bluetooth.percent = 30;
    bluetooth.vid = 0x1234;
    bluetooth.pid = 0x5678;
    using Source = polling::Source;
    auto choices = polling::SelectSources({
        {&missed, Source::Hid, true}, {&bluetooth, Source::Bluetooth, true},
    }, {}, {});
    assert(choices.size() == 1 && choices[0].status == &bluetooth);

    DeviceStatus headset = bluetooth;
    headset.key = L"hsc:1234:5678";
    headset.name = L"HeadsetControl name";
    headset.percent = 70;
    choices = polling::SelectSources({
        {&headset, Source::HeadsetControl, true}, {&bluetooth, Source::Bluetooth, true},
    }, {}, {});
    assert(choices.size() == 1 && choices[0].status == &headset);
}
