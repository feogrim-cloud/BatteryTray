// SONiX keyboards on their 2.4 GHz dongle: AJAZZ AK820 MAX ("AJAZZ AK820 MAX 2.4G", 05AC:024F, tested),
// AULA F108 Pro (same 05AC:024F dongle), AJAZZ AK980 V2 (0C45:FEFE) and AJAZZ AK820 Pro (0C45:FDFD,
// some units ship a 0C45:FEFE "2.4G Dongle"). The 05AC dongle reuses Apple's vendor id, so the dongles
// are also matched by their vendor collection: interface 3, usage page FF60 / usage 61, 33-byte input
// and output reports (report id 0 + 32 bytes).
//   request [20 01 00 ... sum]          sum = byte sum of the 31 bytes before it
//   reply   [20 01 00 level ...]        level in percent
// A reply is recognised by its first three bytes (the echoed command), as the AK820 Pro tools do; its
// checksum is not checked. The keyboard only reports its level while it is switched to 2.4G mode.
// The protocol is read-only.
// MCHOSE K87 receivers on the same 05AC:024F id expose a different layout (the BY collection on
// interface 1, no FF60 on interface 3); aula.cpp runs first and reads those.
// From github.com/donglover69/sonix-keyboard-studio (README, "2.4G dongles"); the AK820 Pro receiver
// 0C45:FDFD and the echo match from github.com/deddroid/ak820-rs (src/device.rs, src/protocol.rs) and
// github.com/usharik/ak820-studio (Sources/AK820Kit/Keyboard.swift).
#include "drivers.h"

namespace {

const std::pair<USHORT, USHORT> kDongles[] = { { 0x05AC, 0x024F }, { 0x0C45, 0xFEFE }, { 0x0C45, 0xFDFD } };

const size_t kLen = 32;  // payload bytes after the report id; the last one is the checksum

BYTE Sum(const std::vector<BYTE>& b, size_t from, size_t n) {
    unsigned s = 0;
    for (size_t i = from; i < from + n; i++) s += b[i];
    return (BYTE)(s & 0xFF);
}

// Returns the level byte, or -1 when the dongle did not answer.
int QueryLevel(HidDev& d) {
    std::vector<BYTE> req(1 + kLen, 0);  // [0] = report id 0
    req[1] = 0x20;
    req[2] = 0x01;
    req[kLen] = Sum(req, 1, kLen - 1);
    d.Flush();
    if (!d.Write(req)) return -1;
    ULONGLONG end = GetTickCount64() + 500;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0) return -1;
        std::vector<BYTE> r;
        int n = d.Read(r, left);  // report id 0 is stripped: r[0] is the first payload byte
        if (n < 0) return -1;
        if (n < 4 || r[0] != 0x20 || r[1] != 0x01 || r[2] != 0x00) continue;
        return r[3];
    }
}

// Device-info read used by the IO Type 84 Pro / AULA F87 Pro V2 on 0C45:FEFE.
// Protocol: ferloom/Wireless-Device-Battery-Monitor src/drivers/sonix.rs,
// HaloBattery and JKWTCN/BatteryMonitor (AulaHidProvider.cpp). Complete the
// 56-byte read in three packets; none changes keyboard settings. Report id 0
// is present on writes and stripped on reads. There is no checksum on this reply.
bool QueryInfo(HidDev& d, int& level, bool& charging) {
    std::vector<BYTE> head;
    for (int part = 0; part < 3; ++part) {
        std::vector<BYTE> req(33, 0);
        req[1] = 0xAA; req[2] = 0x10;
        req[3] = part == 2 ? 8 : 24;
        req[4] = (BYTE)(part * 24);
        req[7] = part == 2 ? 1 : 0;
        d.Flush();
        if (!d.Write(req)) return false;
        const ULONGLONG end = GetTickCount64() + 500;
        for (;;) {
            int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
            if (left <= 0) break;
            std::vector<BYTE> r;
            if (d.Read(r, left) < 0) break;
            if (r.size() < 5 || r[0] != 0x55 || r[1] != 0x10 || r[3] != req[4] || r[4] != 0) continue;
            if (part == 0) {
                if (r.size() < 27 || r[2] < 19 || r[25] < 1 || r[25] > 100) continue;
                head = r;
            }
            break;
        }
        if (part == 0 && head.empty()) return false;
        // The entire battery/status is in the first reply. Later replies only
        // finish the transfer; their absence does not invalidate that reading,
        // as in the upstream read_info implementation.
    }
    level = head[25];
    charging = head[26] == 1 || head[26] == 2;
    return true;
}

std::wstring KeyboardName(const HidColl& c) {
    std::wstring name = HidProduct(c);
    const std::wstring suffix = L" 2.4G";
    if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        name.resize(name.size() - suffix.size());
    return name.empty() ? L"Wireless keyboard" : name;
}

}  // namespace

void PollSonix(PollContext& ctx) {
    for (auto [vid, pid] : kDongles) {
        if (ctx.IsClaimed(vid, pid)) continue;
        for (const HidColl* c : ctx.Find(vid, pid, [](const HidColl& c) {
                 return c.iface == 3 && c.page() == 0xFF60 && c.usage() == 0x0061 && c.outLen() == 1 + kLen &&
                        c.inLen() == 1 + kLen;
             })) {
            HidDev d;
            if (!d.Open(*c)) continue;
            // The first request can go unanswered while the 2.4 GHz link wakes up; retry once.
            int level = QueryLevel(d);
            if (level < 0) level = QueryLevel(d);
            bool charging = false;
            // This fallback is evidenced only on this id and the exact SONiX
            // collection above. Do not send it to the shared Apple id or FDFD.
            if (vid == 0x0C45 && pid == 0xFEFE && level <= 0) QueryInfo(d, level, charging);
            if (level < 0) continue;
            DeviceStatus s;
            s.key = L"sonix:" + Hex4(vid) + L":" + Hex4(pid);
            s.name = KeyboardName(*c);
            s.kind = DeviceKind::Keyboard;
            s.via = L"2.4 GHz receiver";
            s.connected = level >= 1 && level <= 100;  // 0: keyboard off, out of range or in another mode
            if (s.connected) s.percent = level;
            s.charging = charging;
            s.graceSec = 1800;  // keep the last value if a sleeping keyboard stops answering
            ctx.Add(s, vid, pid);
            break;
        }
    }
}
