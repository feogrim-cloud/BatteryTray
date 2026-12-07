// Each physical receiver has its own persistent polling worker. Vendor drivers
// run in priority order within that worker and claim before the HID fallback.
#include "devices.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

#include "drivers/drivers.h"
#include "report.h"
#include "hid.h"
#include "poll_device_keys.h"
#include "poll_retired_workers.h"
#include "poll_sources.h"
#include "poll_scheduler.h"

namespace {

// HKCU\Software\WirelessBattery\IgnoreDevices (REG_SZ): "VID:PID" pairs in hex, separated by spaces,
// commas or semicolons (e.g. "28BD:0947, 046D:C547"). No driver ever opens those devices (issue #232).
std::vector<std::pair<USHORT, USHORT>> IgnoredDevices() {
    std::vector<std::pair<USHORT, USHORT>> out;
    wchar_t buf[1024];
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"IgnoreDevices", RRF_RT_REG_SZ, nullptr, buf, &size) !=
        ERROR_SUCCESS)
        return out;
    for (const wchar_t* p = buf; *p;) {
        unsigned vid = 0, pid = 0;
        int used = 0;
        if (swscanf(p, L" %x:%x%n", &vid, &pid, &used) == 2 && used > 0) {
            out.push_back({ (USHORT)vid, (USHORT)pid });
            p += used;
        } else {
            p++;
        }
        while (*p == L',' || *p == L';' || *p == L' ') p++;
    }
    return out;
}

struct Driver {
    const wchar_t* name;
    void (*run)(PollContext&);
};

#define DRIVER(function) { L"" #function, function }
constexpr Driver kHidDrivers[] = {
    DRIVER(PollGlorious),
    DRIVER(PollAula),       // before Kysona (shares the 3554 vendor id) and SONiX (shares 05AC:024F)
    DRIVER(PollAulaMouse),
    DRIVER(PollEweadn),     // EWEADN S7 / S9 mice on 372E:103D / 1027 (AULA keeps 372E:106C)
    DRIVER(PollDareu),
    DRIVER(PollZenith),
    DRIVER(PollDarmoshark),
    DRIVER(PollDarmosharkNrf),
    DRIVER(PollAtkKeyboard),
    DRIVER(PollRedragonEvision),
    DRIVER(PollPulsar),     // before Kysona, which also scans the 3710 vendor id
    DRIVER(PollAtkBitmouse),  // before Kysona, which would probe the NK dongle with the wrong protocol
    DRIVER(PollChimera),      // Chimera V2 mouse (3554:F512), before Kysona which shares the 3554 vendor id
    DRIVER(PollKysona),
    DRIVER(PollKeychron),
    DRIVER(PollCherry),
    DRIVER(PollNuphy),
    DRIVER(PollArbiter),    // before Lamzu, which shares the 373E vendor id
    DRIVER(PollLamzu),
    DRIVER(PollEndgame),
    DRIVER(PollEndgameWe),
    DRIVER(PollVaxee),
    DRIVER(PollWlmouse),
    DRIVER(PollFinalmouse),
    DRIVER(PollScyrox),
    DRIVER(PollNinjutso),
    DRIVER(PollSprime),
    DRIVER(PollRawm),
    DRIVER(PollAkko),
    DRIVER(PollRongyuan),
    DRIVER(PollSonix),
    DRIVER(PollViaDongle),
    DRIVER(PollSemico),
    DRIVER(PollAjazzAk992),
    DRIVER(PollSonyInzone),
    DRIVER(PollFractal),
    DRIVER(PollJabra),
    DRIVER(PollJbl),
    DRIVER(PollRog),
    DRIVER(PollZowie),
    DRIVER(PollRoyalKludge),
    DRIVER(PollMchose),
    DRIVER(PollMchoseA5),
    DRIVER(PollRapoo),
    DRIVER(PollAreson),
    DRIVER(PollMchoseG3),
    DRIVER(PollMsi),
    DRIVER(PollMachenike),  // before Ajazz in PollMiscMice, which shares the L7's 248A vendor id
    DRIVER(PollNiceboy),    // exact 248A:FA02 match, also before the Ajazz / Delux pollers
    DRIVER(PollMchoseModern),
    DRIVER(PollMchoseHeadset),
    DRIVER(PollVgn),
    DRIVER(PollMchoseKeyboard),  // 3837:3033 receiver, before the generic fallbacks
    DRIVER(PollMiscMice),
    DRIVER(PollFantech),
    DRIVER(PollRazerHeadsets),  // before the generic Razer driver, which shares the vendor id
    DRIVER(PollBarracudaPro),   // before the generic Razer driver as well
    DRIVER(PollHyperX),
    DRIVER(PollLogitechG435),  // before the HID++ driver, which shares the vendor id
    DRIVER(PollAstro),
    DRIVER(PollLogitech),
    DRIVER(PollRazer),
    DRIVER(PollSteelSeriesElite),
    DRIVER(PollSteelSeries),
    DRIVER(PollAudeze),
    DRIVER(PollEndorfy),
    DRIVER(PollTurtleBeach),
    DRIVER(PollAkg),
    DRIVER(PollNzxt),
    DRIVER(PollPlantronics),
    DRIVER(PollCorsair),
    DRIVER(PollCoolerMaster),
    DRIVER(PollPlayStation),
    DRIVER(PollSwitchPro),
    DRIVER(PollSteamController),
    DRIVER(PollGameSir),
    DRIVER(PollFlydigi),
    DRIVER(PollGameSirCyclone),
    DRIVER(Poll8BitDo),
    DRIVER(PollBeitong),  // before the XInput fallback, which only sees the receiver as wired
    DRIVER(PollMoondrop),
    DRIVER(PollDarkrim),
    DRIVER(PollAlienware),
    DRIVER(PollMaono),  // MAONO PD200W receiver (352F:040E), experimental battery query
};

void RunDriver(Driver driver, PollContext& ctx) {
    diagnostics::DriverScope scope(driver.name);
    driver.run(ctx);
}

using polling::Claims;
using polling::Product;
using polling::Source;
constexpr std::pair<Source, Driver> kAuxiliaryDrivers[] = {
    {Source::Serial, DRIVER(PollAtkSerial)},
    {Source::GameSirBle, DRIVER(PollGameSirBle)},
    {Source::AirPods, DRIVER(PollAirPods)},
    {Source::Phone, DRIVER(PollPhoneLink)},
    {Source::Galaxy, DRIVER(PollGalaxyBuds)},
    {Source::Nothing, DRIVER(PollNothingEar)},
    {Source::HeadsetControl, DRIVER(PollHeadsetControl)},
    {Source::Bluetooth, DRIVER(PollBluetooth)},
    {Source::XInput, DRIVER(PollXInput)},
};
constexpr Driver kGenericHid = DRIVER(PollGenericHid);
#undef DRIVER

using LaneId = std::pair<Source, std::wstring>;
constexpr size_t kMaxHidWorkers = 64;
constexpr DWORD kStopWaitMs = 1500;
constexpr DWORD kListWaitMs = 32000;
std::atomic<bool> g_stalledPollWorkers{false};

std::wstring HidLane(const HidColl& c) {
    // These drivers explicitly share queries, state, or claims between the
    // cable and the wireless receiver, so their two transports run together.
    USHORT family = 0;
    switch (c.vid) {
        case 0x248A:
            if (c.pid == 0x5B2E || c.pid == 0x5B2F) family = 0x5B2F; // Delux M800
            break;
        case 0x320F:
            if (c.pid == 0x5055 || c.pid == 0x5088) family = 0x5088; // Evision keyboards
            break;
        case 0x373E:
            if (c.pid == 0x0009 || c.pid == 0x000A) family = 0x000A; // Arbiter Akitsu
            if (c.pid == 0x0038 || c.pid == 0x0039) family = 0x0039;
            if (c.pid == 0x0066 || c.pid == 0x0067) family = 0x0067;
            break;
        case 0x1038:
            if (c.pid == 0x1726 || c.pid == 0x172B) family = 0x1726; // SteelSeries Rival 650
            break;
        case 0x1915:
            if (c.pid >= 0x2328 && c.pid <= 0x2352) family = 0x2328; // RAWM cable/receiver
            break;
        case 0x0B05: // ROG Omni receiver
        case 0x10F5: // Stealth 700 Gen 3
        case 0x24AE: // Rapoo
        case 0x2516: // Cooler Master
        case 0x2DC8: // 8BitDo
        case 0x3329: // Audeze
        case 0x36A7: // WLMouse
        case 0x36B0: // multi-product VIA/PMO dongle
            family = 1;
            break;
    }
    if (family) return L"family:" + Hex4(c.vid) + L":" + Hex4(family);
    if (!c.container.empty()) return c.container;
    if (c.vid || c.pid) return L"product:" + Hex4(c.vid) + L":" + Hex4(c.pid);
    return c.path;
}

bool Ignored(const HidColl& c, const std::vector<Product>& ignored) {
    return std::find(ignored.begin(), ignored.end(), Product{c.vid, c.pid}) != ignored.end();
}

std::set<std::wstring> PresentContainers(const std::vector<HidColl>& colls) {
    std::set<std::wstring> present;
    for (const auto& c : colls)
        if (!c.container.empty()) present.insert(c.container);
    return present;
}

struct LaneResult {
    unsigned revision = 0;
    std::vector<DeviceStatus> rows;
    Claims claimed;
    std::vector<HidColl> colls;
};

LaneResult PollHidLane(std::vector<HidColl> paths, const std::vector<Product>& ignored, unsigned revision,
                       bool bluetoothReady, const std::set<std::wstring>& bluetoothContainers,
                       const std::atomic<bool>& stop) {
    PollContext ctx;
    ctx.stop = &stop;
    for (auto& c : paths) {
        if (stop) return {};
        if (ProbeHid(c) && !Ignored(c, ignored)) ctx.colls.push_back(std::move(c));
    }
    for (const Driver& driver : kHidDrivers) {
        if (stop) return {};
        RunDriver(driver, ctx);
    }
    if (stop) return {};
    Claims native = ctx.claimed;
    // Bluetooth's Windows battery value wins over an HID field that may be
    // unpopulated (often zero). Native protocol drivers do not wait for it.
    auto all = ctx.colls;
    if (!bluetoothReady) {
        ctx.colls.erase(std::remove_if(ctx.colls.begin(), ctx.colls.end(), [](const HidColl& c) {
            return c.bluetooth;
        }), ctx.colls.end());
    }
    ctx.btContainers = bluetoothContainers;
    RunDriver(kGenericHid, ctx);
    ctx.colls = std::move(all);
    const auto containers = PresentContainers(ctx.colls);
    const Product only = ctx.colls.empty() ? Product{} : Product{ctx.colls[0].vid, ctx.colls[0].pid};
    const bool oneProduct = only.first && std::all_of(ctx.colls.begin(), ctx.colls.end(), [&](const HidColl& c) {
        return c.vid == only.first && c.pid == only.second;
    });
    for (auto& s : ctx.out) {
        if (s.receiverIdentity.empty() && containers.size() == 1) s.receiverIdentity = *containers.begin();
        if (oneProduct && !s.vid) s.vid = only.first;
        if (oneProduct && s.vid == only.first && !s.pid) s.pid = only.second;
    }
    return {revision, std::move(ctx.out), std::move(native), std::move(ctx.colls)};
}

struct Lane {
    explicit Lane(const std::shared_ptr<polling::Notification>& notification) : worker(notification) {}
    void Stop() { worker.Stop(); }
    bool Wait(DWORD timeout) { return worker.Wait(timeout); }
    polling::Worker<LaneResult> worker;
    std::vector<HidColl> paths;
    LaneResult completed;
    unsigned revision = 1;
    bool active = true;
    bool fresh = false;
    bool refreshTopology = false;
};

bool SamePaths(const std::vector<HidColl>& left, const std::vector<HidColl>& right) {
    return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin(), [](const HidColl& a, const HidColl& b) {
        return a.path == b.path;
    });
}

class PollCoordinator {
public:
    ~PollCoordinator() {
        for (auto& [id, lane] : lanes_) lane->Stop();
        const auto deadline = GetTickCount64() + kStopWaitMs;
        for (auto& [id, lane] : lanes_) {
            const auto now = GetTickCount64();
            if (!lane->Wait(now < deadline ? static_cast<DWORD>(deadline - now) : 0))
                g_stalledPollWorkers = true;
        }
        if (!retired_.Finish(deadline)) g_stalledPollWorkers = true;
    }

    HANDLE Notification() const { return notification_->Handle(); }

    bool Refresh() {
        const auto ignored = IgnoredDevices();
        std::vector<HidColl> inventory;
        bool changed = false;
        if (EnumHidPaths(inventory)) {
            inventory.erase(std::remove_if(inventory.begin(), inventory.end(), [&](const HidColl& c) {
                return Ignored(c, ignored);
            }), inventory.end());
            inventory_ = std::move(inventory);
            changed = RefreshHid(ignored);
        }
        for (const auto& [source, driver] : kAuxiliaryDrivers) {
            Lane* lane = FindOrCreate({source, {}});
            if (!lane || lane->worker.Busy()) continue;
            PollContext ctx;
            if (source == Source::Bluetooth) ctx.colls = KnownCollections();
            if (source == Source::GameSirBle || source == Source::HeadsetControl)
                ctx.colls = inventory_;
            if (source == Source::XInput) {
                for (const auto& [id, entry] : lanes_) {
                    if (!entry->active) continue;
                    if (id.first == Source::Bluetooth)
                        ctx.out = entry->completed.rows;
                    else if (id.first != Source::XInput)
                        ctx.claimed.insert(entry->completed.claimed.begin(), entry->completed.claimed.end());
                }
            }
            const size_t seedRows = ctx.out.size();
            const Claims seedClaims = ctx.claimed;
            lane->worker.Submit([driver, ctx = std::move(ctx), seedRows, seedClaims](const std::atomic<bool>& stop) mutable {
                if (stop) return LaneResult{};
                ctx.stop = &stop;
                RunDriver(driver, ctx);
                ctx.out.erase(ctx.out.begin(), ctx.out.begin() + seedRows);
                for (const auto& seed : seedClaims) ctx.claimed.erase(seed);
                return LaneResult{1, std::move(ctx.out), std::move(ctx.claimed), {}};
            });
        }
        return changed;
    }

    bool Harvest() {
        bool changed = false;
        std::optional<std::vector<Product>> ignored;
        for (auto& [id, lane] : lanes_) {
            if (!lane->active) continue;
            auto result = lane->worker.Take();
            if (result && result->revision == lane->revision) {
                if (id.first == Source::Hid) {
                    // A driver can claim an offline receiver without appending
                    // a row. A claim alone cannot prove a temporary miss.
                    std::vector<DeviceStatus> uncertain;
                    for (const auto& s : lane->completed.rows)
                        if (!result->claimed.count({s.vid, s.pid})) uncertain.push_back(s);
                    result->rows = polling::CompleteReceiver(std::move(result->rows), uncertain, PresentContainers(lane->paths));
                }
                if (id.first == Source::Bluetooth) ApplyBluetoothContainers(result->rows);
                lane->completed = std::move(*result);
                lane->fresh = changed = true;
            }
            if (lane->refreshTopology && !lane->worker.Busy()) {
                if (!ignored) ignored = IgnoredDevices();
                SubmitHid(*lane, *ignored);
            }
        }
        return changed;
    }

    bool Busy() const {
        return std::any_of(lanes_.begin(), lanes_.end(), [](const auto& entry) {
            return entry.second->active && (entry.second->refreshTopology || entry.second->worker.Busy());
        });
    }

    std::vector<DeviceStatus> Snapshot(bool complete);

private:
    Lane* FindOrCreate(const LaneId& id) {
        auto it = lanes_.find(id);
        if (it != lanes_.end()) return it->second->active ? it->second.get() : nullptr;
        try {
            auto lane = std::make_unique<Lane>(notification_);
            return lanes_.emplace(id, std::move(lane)).first->second.get();
        } catch (const std::system_error&) {
            return nullptr; // retry thread creation on the next refresh
        }
    }

    std::vector<HidColl> KnownCollections() const {
        std::map<std::wstring, const HidColl*> probed;
        for (const auto& [id, lane] : lanes_) {
            if (id.first != Source::Hid || !lane->active || lane->completed.revision != lane->revision) continue;
            for (const auto& c : lane->completed.colls) probed.emplace(c.path, &c);
        }
        auto out = inventory_;
        for (auto& c : out) {
            auto found = probed.find(c.path);
            if (found != probed.end()) c = *found->second;
        }
        return out;
    }

    void ApplyBluetoothContainers(const std::vector<DeviceStatus>& rows) {
        std::set<std::wstring> found;
        for (const auto& s : rows)
            if (s.connected && !s.receiverIdentity.empty()) found.insert(s.receiverIdentity);
        if (bluetoothReady_ && found == bluetoothContainers_) return;
        bluetoothReady_ = true;
        bluetoothContainers_ = std::move(found);
        for (auto& [id, lane] : lanes_) {
            if (id.first != Source::Hid || !lane->active) continue;
            lane->refreshTopology |= std::any_of(lane->paths.begin(), lane->paths.end(), [](const HidColl& c) {
                return c.bluetooth;
            });
        }
        // The Bluetooth lane normally follows HID in map order, so wake
        // once more to enqueue generic fallbacks promptly.
        notification_->Notify();
    }

    void SubmitHid(Lane& lane, const std::vector<Product>& ignored) {
        const unsigned revision = lane.revision;
        if (lane.worker.Submit([paths = lane.paths, ignored, revision, bluetoothReady = bluetoothReady_,
                                bluetoothContainers = bluetoothContainers_](const std::atomic<bool>& stop) mutable {
                return PollHidLane(std::move(paths), ignored, revision, bluetoothReady, bluetoothContainers, stop);
            })) lane.refreshTopology = false;
    }

    bool RefreshHid(const std::vector<Product>& ignored) {
        std::map<LaneId, std::vector<HidColl>> groups;
        for (const auto& c : inventory_) groups[{Source::Hid, HidLane(c)}].push_back(c);
        bool changed = false;
        retired_.Reap();
        size_t workers = retired_.Size();
        for (auto it = lanes_.begin(); it != lanes_.end();) {
            if (it->first.first != Source::Hid) { ++it; continue; }
            auto& lane = *it->second;
            if (lane.active && !groups.count(it->first)) {
                lane.active = false;
                lane.Stop();
                changed = true;
            }
            if (!lane.active && lane.Wait(0)) it = lanes_.erase(it);
            else if (!lane.active && retired_.Add(it->first, it->second)) { ++workers; it = lanes_.erase(it); }
            else { ++workers; ++it; }
        }
        for (auto& [id, paths] : groups) {
            if (!lanes_.count(id) && workers >= kMaxHidWorkers) continue;
            if (!lanes_.count(id)) ++workers;
            Lane* lane = FindOrCreate(id);
            if (!lane) continue;
            std::sort(paths.begin(), paths.end(), [](const HidColl& a, const HidColl& b) { return a.path < b.path; });
            if (!SamePaths(paths, lane->paths)) {
                lane->paths = std::move(paths);
                lane->refreshTopology = true;
                ++lane->revision;
                const auto containers = PresentContainers(lane->paths);
                auto& rows = lane->completed.rows;
                auto removed = std::remove_if(rows.begin(), rows.end(), [&](const DeviceStatus& s) {
                    return !s.receiverIdentity.empty() && !containers.count(s.receiverIdentity);
                });
                if (removed != rows.end()) {
                    rows.erase(removed, rows.end());
                    lane->completed.claimed.clear();
                    changed = true;
                }
            }
            if (!lane->worker.Busy()) SubmitHid(*lane, ignored);
        }
        return changed;
    }

    std::shared_ptr<polling::Notification> notification_ = std::make_shared<polling::Notification>();
    std::vector<HidColl> inventory_;
    bool bluetoothReady_ = false;
    std::set<std::wstring> bluetoothContainers_;
    std::map<LaneId, std::unique_ptr<Lane>> lanes_;
    polling::RetiredWorkers<LaneId, Lane> retired_;
    polling::DeviceKeys keys_;
};

std::vector<DeviceStatus> PollCoordinator::Snapshot(bool complete) {
    Claims claims;
    std::set<std::wstring> nativeContainers;
    std::vector<polling::Candidate> candidates;
    for (auto& [id, lane] : lanes_) {
        if (!lane->active) continue;
        const auto source = id.first;
        if (source < Source::HeadsetControl) {
            claims.insert(lane->completed.claimed.begin(), lane->completed.claimed.end());
            for (const auto& c : lane->completed.colls)
                if (!c.container.empty() && lane->completed.claimed.count({c.vid, c.pid}))
                    nativeContainers.insert(c.container);
        }
        for (const auto& s : lane->completed.rows) candidates.push_back({&s, source, lane->fresh});
        lane->fresh = false;
    }
    std::vector<DeviceStatus> result;
    for (const auto& item : polling::SelectSources(candidates, claims, std::move(nativeContainers))) {
        auto row = *item.status;
        row.pollPending |= !complete && !item.fresh;
        result.push_back(std::move(row));
    }
    result = keys_.Select(std::move(result));
    for (auto& row : result)
        if (row.pollPending) row = polling::Pending(row);
    return result;
}

}  // namespace

std::vector<DeviceStatus> PollAllDevices() {
    try {
        PollCoordinator poll;
        const auto deadline = GetTickCount64() + kListWaitMs;
        poll.Refresh();
        for (;;) {
            poll.Harvest();
            const ULONGLONG now = GetTickCount64();
            if (!poll.Busy() || now >= deadline) break;
            if (WaitForSingleObject(poll.Notification(), static_cast<DWORD>(deadline - now)) == WAIT_FAILED) break;
        }
        auto result = poll.Snapshot(true);
        result.erase(std::remove_if(result.begin(), result.end(), [](const DeviceStatus& s) {
            return s.pollPending || s.temporaryMiss;
        }), result.end());
        return result;
    } catch (const std::system_error&) {
        return {};
    }
}

bool HasStalledPollWorkers() { return g_stalledPollWorkers.load(); }

void RunDevicePolling(HANDLE stop, HANDLE refresh, const std::atomic<DWORD>& interval,
                      const polling::Publish& publish) {
    try {
        PollCoordinator poll;
        polling::RunLoop(poll, stop, refresh, interval, publish);
    } catch (const std::system_error&) {
        publish({});
    }
}

std::wstring DumpHidCollections() {
    std::wstring out = L"VID:PID    IF  UsagePg:Usage  In  Out Feat  Product\n";
    for (const auto& c : EnumHid()) {
        wchar_t line[160];
        swprintf(line, 160, L"%04X:%04X  %2d  %04X:%04X    %3u %3u %3u   ", c.vid, c.pid, c.iface, c.page(), c.usage(), c.inLen(), c.outLen(),
                 c.featLen());
        out += line + HidProduct(c) + L"\n";
    }
    out += report::DumpExtras();  // unopenable HID collections, non-HID USB devices, Bluetooth devices
    out += DumpXentaFrames();
    out += DumpAstroFrames();
    return out;
}
