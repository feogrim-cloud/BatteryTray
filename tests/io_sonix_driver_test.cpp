#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> queued, writes;
std::vector<BYTE> info;
int basic = -1, opens = 0;
bool stale = false, failWrite = false, missingTail = false, shortTail = false;
HidColl Collection(USHORT pid = 0xFEFE) {
    HidColl c;
    c.vid = 0x0C45;
    c.pid = pid;
    c.iface = 3;
    c.caps.UsagePage = 0xFF60;
    c.caps.Usage = 0x61;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 33;
    return c;
}
PollContext Poll(HidColl c = Collection()) {
    queued.clear();
    writes.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = {c};
    PollSonix(ctx);
    return ctx;
}
} // namespace
bool HidDev::Open(const HidColl &c) {
    c_ = c;
    ++opens;
    return true;
}
void HidDev::Close() {
}
void HidDev::Flush() {
    queued.clear();
}
std::wstring HidProduct(const HidColl &) {
    return L"IO Type 84 Pro 2.4G";
}
std::wstring Hex4(USHORT v) {
    return std::to_wstring(v);
}
bool HidDev::Write(const std::vector<BYTE> &r, int) {
    writes.push_back(r);
    assert(r.size() == 33 && r[0] == 0);
    if (failWrite)
        return false;
    if (r[1] == 0x20) {
        if (basic >= 0)
            queued.push_back({0x20, 1, 0, (BYTE)basic});
    } else {
        assert(r[1] == 0xAA && r[2] == 0x10);
        if (r[4] == 0 && !info.empty()) {
            if (stale) {
                auto old = info;
                old[3] = 24;
                queued.push_back(old);
                queued.push_back({0x55, 0x10});
            }
            queued.push_back(info);
        } else if (r[4] != 0) {
            if (missingTail)
                return true;
            if (shortTail) {
                queued.push_back({0x55, 0x10});
                return true;
            }
            std::vector<BYTE> tail(32);
            tail[0] = 0x55;
            tail[1] = 0x10;
            tail[2] = r[3];
            tail[3] = r[4];
            queued.push_back(tail);
        }
    }
    return true;
}
int HidDev::Read(std::vector<BYTE> &r, int) {
    if (queued.empty())
        return -1;
    r = queued.front();
    queued.erase(queued.begin());
    return (int)r.size();
}
int main() {
    info.assign(32, 0);
    info[0] = 0x55;
    info[1] = 0x10;
    info[2] = 24;
    info[25] = 73;
    info[26] = 2;
    auto ctx = Poll();
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 73 && ctx.out[0].charging);
    assert(writes.size() == 5); // retry basic, then complete device-info transfer
    assert(writes[2][3] == 24 && writes[2][4] == 0 && writes[2][7] == 0);
    assert(writes[3][3] == 24 && writes[3][4] == 24 && writes[3][7] == 0);
    assert(writes[4][3] == 8 && writes[4][4] == 48 && writes[4][7] == 1);
    missingTail = true;
    ctx = Poll();
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 73 && writes.size() == 5);
    missingTail = false;
    shortTail = true;
    ctx = Poll();
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 73 && writes.size() == 5);
    shortTail = false;
    auto completeInfo = info;
    info.resize(26);
    ctx = Poll();
    assert(ctx.out.empty());
    info = completeInfo;
    basic = 0;
    stale = true;
    ctx = Poll();
    assert(ctx.out[0].percent == 73);
    stale = false;
    basic = 64;
    ctx = Poll();
    assert(ctx.out[0].percent == 64 && writes.size() == 1 && !ctx.out[0].charging);
    basic = -1;
    for (BYTE level : {0, 101, 255}) {
        info[25] = level;
        ctx = Poll();
        assert(ctx.out.empty());
    }
    info[25] = 73;
    for (int field : {0, 1, 2, 3, 4}) {
        BYTE saved = info[field];
        info[field] = field == 2 ? 18 : (BYTE)(saved + 1);
        ctx = Poll();
        assert(ctx.out.empty());
        info[field] = saved;
    }
    for (BYTE state : {0, 1, 2, 3}) {
        info[26] = state;
        ctx = Poll();
        assert(ctx.out.size() == 1 && ctx.out[0].charging == (state == 1 || state == 2));
    }
    for (USHORT pid : {(USHORT)0xFDFD, (USHORT)0xFEFD}) {
        ctx = Poll(Collection(pid));
        assert(writes.size() <= 2);
        for (auto &r : writes)
            assert(r[1] == 0x20);
    }
    for (int field = 0; field < 5; ++field) {
        auto c = Collection();
        if (field == 0)
            c.iface = 2;
        if (field == 1)
            ++c.caps.UsagePage;
        if (field == 2)
            ++c.caps.Usage;
        if (field == 3)
            c.caps.InputReportByteLength = 65;
        if (field == 4)
            c.caps.OutputReportByteLength = 65;
        ctx = Poll(c);
        assert(opens == 0 && writes.empty());
    }
    failWrite = true;
    ctx = Poll();
    assert(ctx.out.empty());
    puts("IO SONiX: fallback framing, validation, status, safe collection matching OK");
}
