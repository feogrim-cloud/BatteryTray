// Kysona, Pulsar and ATK / VXE wireless mice (VID 3554, ATK dongles 373B), G-Wolves models on this protocol
// (VID 33E4, e.g. Fenrir Asym) and the original Hitscan
// Hyperlight (VID 3770, verified on the 1K receiver 3770:0200), Pulsar's newer XS-1 generation
// (VID 3710, verified on the 8K Dongle 3710:5406) and Redragon's Compx-based mice (M916 Pro 1K,
// M913 tri-mode, G49: receiver 3554:F55D / F5D5, cable F55E; verified on an M916 Pro 1K through
// the F55D receiver). They share one protocol:
// 17-byte output/input report id 08: [08][cmd][0 x14][checksum], checksum = 0x55 - sum(bytes 0..15).
//   cmd 03 = online status -> reply [6] = 1 when the mouse is connected to the dongle
//   cmd 04 = battery       -> reply [6] = percent, [7] = charging, [8..9] = millivolts
// ATK VXE Dragonfly R1 family (receivers 3554:F58A / F58E / F505, cables F58C / F58F / F506) uses the same
// protocol on vendor collection FF02:0002; its receivers expose several other 17-byte vendor collections
// (FF03..FF06), so FF02:0002 is tried first. IDs and protocol from github.com/S1berla/vxe-r1-pro-max-battery,
// github.com/orcunturkol/BatteryTray (PR #1) and HeyOkay/HaloBattery issue #273 (verified on F505).
// Reference: Linux drivers/hid/hid-kysona.c (Lode Willems) and the hid-pulsar patch discussion;
// Redragon ids from github.com/EliottV17/redragon-battery-omarchy and github.com/pingpingjinping/g49-web-control.
// The older dual-mode M913 on the Areson 25A7:FA07 / FA08 receiver is handled by areson.cpp.
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {

// Redragon uses Compx's own ids, and its receiver only calls itself "2.4G Wireless Receiver".
bool IsRedragon(USHORT vid, USHORT pid) { return vid == 0x3554 && (pid == 0xF55D || pid == 0xF5D5 || pid == 0xF55E); }

bool IsAuroraId(USHORT vid, USHORT pid) { return vid == 0x3554 && (pid == 0xFB3F || pid == 0xFB40); }

std::wstring LowerName(std::wstring name) {
    std::transform(name.begin(), name.end(), name.begin(), [](wchar_t ch) { return (wchar_t)std::towlower(ch); });
    return name;
}

bool NamesAurora(const std::wstring& name) {
    const std::wstring model = L"aurora pro";
    size_t at = name.find(model);
    if (at == std::wstring::npos) return false;
    size_t end = at + model.size();
    return (at == 0 || !std::iswalnum(name[at - 1])) &&
           (end == name.size() || !std::iswalnum(name[end]));
}

bool SamePhysicalProduct(const HidColl& a, const HidColl& b) {
    if (a.vid != b.vid || a.pid != b.pid) return false;
    // Unknown containers are ambiguous: retain the keyboard veto in that case.
    return a.container.empty() || b.container.empty() || a.container == b.container;
}

// Owner reports #626/#673 (FB3F), #719 (FB40), and upstream compx.rs document
// this exact mouse channel. A same-receiver BY 20-byte channel always vetoes
// it. FB40 is also sold as Ergo Pro with the identical layout (#895), so that
// PID additionally needs an explicit Aurora product/PnP identity. FB3F can
// use its complete documented mouse layout when its product name is generic.
bool IsAuroraCollection(const HidColl& c, const std::vector<HidColl>& all) {
    if (c.iface != 1 || c.page() != 0xFF02 || c.usage() != 2 || c.inLen() != 17 || c.outLen() != 17) return false;
    bool feature = false, mouse = false;
    for (const auto& sibling : all) {
        if (!SamePhysicalProduct(c, sibling)) continue;
        if ((sibling.page() == 0xFF02 || sibling.page() == 0xFF04) && sibling.usage() == 2 &&
            sibling.inLen() >= 20 && sibling.outLen() >= 20) return false;
        // Ambiguous interfaces can veto a probe, but cannot positively prove
        // that the required mouse/feature companions belong to this receiver.
        if (c.container.empty() || sibling.container != c.container) continue;
        feature |= sibling.iface == 1 && sibling.page() == 0xFF04 && sibling.usage() == 2 &&
                   sibling.featLen() == 8 && sibling.inLen() == 0 && sibling.outLen() == 0;
        mouse |= sibling.page() == 1 && sibling.usage() == 2 && sibling.inLen() == 8 && sibling.outLen() == 0;
    }
    const std::wstring product = LowerName(HidProduct(c));
    const std::wstring pnp = LowerName(c.pnpName);
    if (product.find(L"ergo") != product.npos || pnp.find(L"ergo") != pnp.npos) return false;
    if (NamesAurora(product) || NamesAurora(pnp)) return true;
    return c.pid == 0xFB3F && feature && mouse;
}

bool IsVxeR1(USHORT vid, USHORT pid) {
    return vid == 0x3554 &&
           (pid == 0xF58A || pid == 0xF58C || pid == 0xF58E || pid == 0xF58F || pid == 0xF505 || pid == 0xF506);
}

// A VXE R1 cable reports under its receiver's id, so the mouse is one entry on either connection.
// F58A / F58C verified; the other pairs follow the order PR #69 lists them in.
USHORT KeyPid(USHORT vid, USHORT pid) {
    if (vid == 0x3554 && pid == 0xF58C) return 0xF58A;
    if (vid == 0x3554 && pid == 0xF58F) return 0xF58E;
    if (vid == 0x3554 && pid == 0xF506) return 0xF505;
    return pid;
}

// HECATE (Edifier) also sells headsets under 35BB (G2 Wireless 7.1: dongles A009 / A209) with a 64-byte
// FF02:0002 vendor collection that speaks something else; only the mouse ids from HECATE Connect's
// Config.ini (dongle D3FB, mouse over cable D3FA / D3FC / D3FD) get Kysona frames.
bool IsHecateMouse(USHORT pid) { return pid == 0xD3FA || pid == 0xD3FB || pid == 0xD3FC || pid == 0xD3FD; }

bool IsCable(USHORT vid, USHORT pid) {
    bool hecate_cable = vid == 0x35BB && (pid == 0xD3FA || pid == 0xD3FC || pid == 0xD3FD);
    return (vid == 0x33E4 && GWolvesIsCable(pid)) || hecate_cable ||
           (vid == 0x3554 && (pid == 0xF55E || pid == 0xF58C || pid == 0xF58F || pid == 0xF506));
}

BYTE Checksum(const BYTE* b) {
    unsigned sum = 0;
    for (int i = 0; i < 16; i++) sum += b[i];
    return (BYTE)(0x55 - sum);
}

// Sends `cmd` and waits for its checksummed reply.
bool Query(HidDev& d, BYTE cmd, std::vector<BYTE>& r) {
    std::vector<BYTE> req(17, 0);
    req[0] = 0x08;
    req[1] = cmd;
    req[16] = Checksum(req.data());
    d.Flush();
    if (!d.Write(req)) return false;
    ULONGLONG end = GetTickCount64() + 500;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0 || d.Read(r, left) < 17) return false;
        if (r[0] == 0x08 && r[1] == cmd && r[16] == Checksum(r.data())) return true;
    }
}

// Official IO Hub, assets/buttons-BLSef9gu.js and src-By80s9cf.js
// (2026-12-09): read-only CompX handshake/legacy identity, online and battery.
// WebHID's 16-byte payload excludes report ID 08; HidDev includes it.
bool ErgoQuery(HidDev& d, BYTE cmd, std::vector<BYTE>& r) {
    std::vector<BYTE> request(17, 0);
    request[0] = 8; request[1] = cmd;
    if (cmd == 0xF1) request[5] = 0x83;
    request[16] = Checksum(request.data());
    d.Flush();
    if (!d.Write(request)) return false;
    const auto end = GetTickCount64() + 500;
    for (int reports = 0; reports < 64; ++reports) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0 || d.Read(r, left) < 0) return false;
        if (r.size() != 17 || r[0] != 8 || r[1] != cmd || r[2] != 0 ||
            r[16] != Checksum(r.data())) continue;
        if (cmd != 0xF1 && (r[3] != 0 || r[4] != 0)) continue;
        return true;
    }
    return false;
}

bool ErgoCandidate(const HidColl& c, const std::vector<HidColl>& all) {
    if (c.vid != 0x3554 || c.pid != 0xFB40 || c.iface != 1 || c.page() != 0xFF02 ||
        c.usage() != 2 || c.inLen() != 17 || c.outLen() != 17 || c.container.empty()) return false;
    const auto product = LowerName(HidProduct(c));
    const auto pnp = LowerName(c.pnpName);
    // Keep existing Aurora handling. Generic receiver names require an on-wire
    // identity; the shared PID and percentage alone never identify an Ergo.
    if (NamesAurora(product) || NamesAurora(pnp)) return false;
    bool feature = false, mouse = false;
    for (const auto& sibling : all) {
        if (!SamePhysicalProduct(c, sibling)) continue;
        if ((sibling.page() == 0xFF02 || sibling.page() == 0xFF04) && sibling.usage() == 2 &&
            sibling.inLen() >= 20 && sibling.outLen() >= 20) return false;
        if (sibling.container != c.container) continue;
        feature |= sibling.iface == 1 && sibling.page() == 0xFF04 && sibling.usage() == 2 &&
                   sibling.featLen() == 8 && sibling.inLen() == 0 && sibling.outLen() == 0;
        mouse |= sibling.page() == 1 && sibling.usage() == 2 && sibling.inLen() == 8 && sibling.outLen() == 0;
    }
    return feature && mouse;
}

int ErgoVoltagePercent(int mv) {
    // Official aurora-ergo.Config.ini, CID26/MID07..09; full web driver's
    // batteryPercent/#I uses this curve only for zero/missing percentage on
    // battery power. Values are 0..100 in 5% steps, with rounded interpolation.
    static constexpr int curve[] = {3050,3170,3230,3300,3600,3660,3720,3760,3800,3840,3880,
                                    3920,3940,3960,3980,4000,4020,4040,4060,4080,4110};
    if (mv <= curve[0]) return 0;
    for (int i = 1; i < 21; ++i) {
        if (mv > curve[i]) continue;
        const int width = curve[i] - curve[i - 1];
        return (i - 1) * 5 + ((mv - curve[i - 1]) * 5 + width / 2) / width;
    }
    return 100;
}

void PollErgo(PollContext& ctx) {
    if (ctx.IsClaimed(0x3554, 0xFB40)) return;
    for (const auto& c : ctx.colls) {
        if (!ErgoCandidate(c, ctx.colls)) continue;
        HidDev d;
        if (!d.Open(c)) continue;
        std::vector<BYTE> r;
        auto identity = [](const std::vector<BYTE>& frame, size_t at) {
            return frame[at] == 26 && (frame[at + 1] == 7 || frame[at + 1] == 8 || frame[at + 1] == 9);
        };
        const bool modern = ErgoQuery(d, 1, r);
        const bool modernIdentity = modern && (r[10] != 0 || r[11] != 0);
        // A valid nonempty modern identity is authoritative, including when
        // it names another model. Never override it with stale legacy data.
        if (modernIdentity && !identity(r, 10)) continue;
        bool identified = modernIdentity;
        if (!modernIdentity) identified = ErgoQuery(d, 0xF1, r) && identity(r, 6);
        if (!identified || !ErgoQuery(d, 3, r) || r[6] > 1) continue;
        DeviceStatus s;
        s.key = L"kysona:3554:FB40:ergo";
        s.name = L"IO Ergo Pro";
        s.kind = DeviceKind::Mouse;
        s.via = L"2.4 GHz receiver";
        s.receiverIdentity = c.container;
        s.connected = r[6] == 1;
        s.graceSec = 1800;
        if (s.connected) {
            if (!ErgoQuery(d, 4, r)) continue;
            const bool extended = r[10] == 1;
            int level = r[extended ? 11 : 6];
            if (level > 100 || r[7] > 1) continue;
            s.percent = level;
            s.charging = r[7] == 1;
            s.millivolts = extended ? 0 : (r[8] << 8) | r[9];
            if (s.percent == 0 && !s.charging && s.millivolts > 0)
                s.percent = ErgoVoltagePercent(s.millivolts);
        }
        ctx.Add(s, c.vid, c.pid);
        break;
    }
}

std::wstring CleanName(std::wstring n, USHORT vid, USHORT pid) {
    if (IsAuroraId(vid, pid)) return L"IO Aurora Pro";
    if (vid == 0x33E4) return GWolvesModelName(pid);
    if (IsRedragon(vid, pid)) return L"Redragon wireless mouse";  // shared by several models
    if (IsVxeR1(vid, pid)) return L"VXE Dragonfly R1";  // the receivers call themselves "VXE NordicMouse 1K Dongle" etc.
    for (const wchar_t* suffix : { L" Dongle", L" Receiver", L" 2.4G", L" Wireless Receiver" }) {
        size_t l = wcslen(suffix);
        if (n.size() > l && n.compare(n.size() - l, l, suffix) == 0) n = n.substr(0, n.size() - l);
    }
    if (vid == 0x3770) return L"Hitscan Hyperlight";  // the receiver only calls itself "Hitscan USB Receiver"
    if (vid == 0x35BB) return L"HECATE mouse";
    if (n.empty()) n = vid == 0x373B ? L"ATK wireless mouse" : L"Wireless mouse";
    return n;
}

}  // namespace

void PollKysona(PollContext& ctx) {
    PollErgo(ctx);
    std::vector<std::wstring> seenNames;
    for (USHORT vendor : { (USHORT)0x3554, (USHORT)0x373B, (USHORT)0x3770, (USHORT)0x33E4, (USHORT)0x3710, (USHORT)0x35BB }) {
        for (auto [vid, pid] : ctx.Products(vendor)) {
            // ATK N9 Pro / N9 Ultra headsets speak a serial protocol (atk_serial.cpp) and the ATK 8K Nano
            // dongle 1178 a Holtek feature-report protocol (atk_bitmouse.cpp); never send them mouse frames,
            // even when they stay unclaimed (ATK app holding the port, mouse asleep).
            if (vid == 0x373B && (pid == 0x11CA || pid == 0x11CB || pid == 0x1203 || pid == 0x1204 || pid == 0x1178)) continue;
            // 3554:FA09 / FB40 are the "BY" keyboard receivers (AULA, MCHOSE, also used by the Redragon
            // K673) that aula.cpp handles. Their FF02:0002 collection passes the generic size check, so a
            // keyboard aula.cpp could not read got two mouse frames every poll, which kept a K673 from
            // going to sleep (issue #191). FB40 is opened only through IsAuroraCollection's narrow gate.
            if (vid == 0x3554 && pid == 0xFA09) continue;
            // Same for HECATE headsets (G2 Wireless 7.1, issue #1358): mouse frames only go to HECATE mouse ids.
            if (vid == 0x35BB && !IsHecateMouse(pid)) continue;
            // Kysona exposes a dedicated 17-byte collection; ATK / VXE receivers put report 08 in a
            // vendor collection that also carries larger reports. The checksummed reply filters out
            // anything that does not speak this protocol.
            auto colls = ctx.Find(vid, pid, [&](const HidColl& c) {
                if (IsAuroraId(vid, pid)) return IsAuroraCollection(c, ctx.colls);
                return (c.outLen() == 17 && c.inLen() == 17) || (c.page() >= 0xFF00 && c.outLen() >= 17 && c.inLen() >= 17);
            });
            // The battery channel is FF02:0002 where it exists; try it before the other vendor collections.
            std::stable_sort(colls.begin(), colls.end(), [](const HidColl* a, const HidColl* b) {
                return (a->page() == 0xFF02 && a->usage() == 0x0002) > (b->page() == 0xFF02 && b->usage() == 0x0002);
            });
            for (const HidColl* c : colls) {
                HidDev d;
                if (!d.Open(*c)) continue;
                std::vector<BYTE> r;
                DeviceStatus s;
                bool answered = false;
                if (Query(d, 0x03, r)) {
                    answered = true;
                    s.connected = r[6] != 0;
                }
                if ((!answered || s.connected) && Query(d, 0x04, r)) {
                    answered = true;
                    s.connected = true;
                    if (IsAuroraId(vid, pid) && r[6] > 100) {
                        s.asleep = true;
                    } else {
                        if (r[6] <= 100) s.percent = r[6];
                        s.charging = r[7] != 0;
                        s.millivolts = (r[8] << 8) | r[9];
                    }
                } else if (answered && s.connected) {
                    s.asleep = true;  // the receiver says online but the mouse did not answer: keep the last value
                }
                if (!answered) continue;
                if (!s.connected && !IsAuroraId(vid, pid)) {
                    ctx.Claim(vid, pid);
                    break;
                }
                s.key = L"kysona:" + Hex4(vid) + L":" + Hex4(KeyPid(vid, pid));
                s.name = CleanName(HidProduct(*c), vid, pid);
                s.kind = KindFromCollections(ctx.colls, vid, pid);
                if (s.kind == DeviceKind::Other) s.kind = DeviceKind::Mouse;
                s.via = IsCable(vid, pid) ? L"USB cable" : L"2.4 GHz receiver";
                s.graceSec = 1800;
                // A mouse plugged in for charging can show up twice (cable + dongle); keep one.
                bool dup = false;
                for (auto& n : seenNames) dup |= n == s.name;
                if (dup) {
                    ctx.Claim(vid, pid);
                    for (auto& o : ctx.out)
                        if (o.name == s.name && s.charging) o.charging = true;
                } else {
                    seenNames.push_back(s.name);
                    ctx.Add(s, vid, pid);
                }
                break;
            }
        }
    }
}
