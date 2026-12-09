#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {
std::vector<BYTE> pending;
std::vector<int> commands;
BYTE mid = 8, cid = 26, level = 45, tag = 1, charging = 0;
int millivolts = 3872;
bool online = true, corrupt = false, legacy = false;
BYTE responseStatus = 0;
bool wrongCommand = false;
BYTE Sum(const std::vector<BYTE> &r) {
    unsigned sum = 0;
    for (int i = 0; i < 16; ++i)
        sum += r[i];
    return (BYTE)(0x55 - sum);
}
std::vector<HidColl> Layout() {
    HidColl c;
    c.vid = 0x3554;
    c.pid = 0xFB40;
    c.iface = 1;
    c.product = L"2.4G Wireless Receiver";
    c.container = L"ergo";
    c.caps.UsagePage = 0xFF02;
    c.caps.Usage = 2;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 17;
    auto feature = c;
    feature.caps.UsagePage = 0xFF04;
    feature.caps.InputReportByteLength = feature.caps.OutputReportByteLength = 0;
    feature.caps.FeatureReportByteLength = 8;
    auto mouse = c;
    mouse.caps.UsagePage = 1;
    mouse.caps.InputReportByteLength = 8;
    mouse.caps.OutputReportByteLength = 0;
    return {c, feature, mouse};
}
PollContext Poll(std::vector<HidColl> colls = Layout()) {
    commands.clear();
    pending.clear();
    PollContext ctx;
    ctx.colls = colls;
    PollKysona(ctx);
    return ctx;
}
} // namespace
bool HidDev::Open(const HidColl &c) {
    c_ = c;
    return true;
}
void HidDev::Close() {
}
void HidDev::Flush() {
    pending.clear();
}
bool HidDev::Write(const std::vector<BYTE> &r, int) {
    assert(r.size() == 17 && r[0] == 8 && r[16] == Sum(r));
    commands.push_back(r[1]);
    assert(r[1] == 1 || r[1] == 0xF1 || r[1] == 3 || r[1] == 4);
    pending = r;
    if (r[1] == 1) {
        pending[10] = legacy ? 0 : cid;
        pending[11] = legacy ? 0 : mid;
    }
    if (r[1] == 0xF1) {
        assert(r[5] == 0x83);
        pending[6] = cid;
        pending[7] = 8; // Legacy data can contradict a valid modern identity.
    }
    if (r[1] == 3)
        pending[6] = online ? 1 : 0;
    if (r[1] == 4) {
        pending[6] = tag ? 99 : level; // Deliberately conflicting legacy byte.
        pending[7] = charging;
        pending[8] = (BYTE)(millivolts >> 8);
        pending[9] = (BYTE)millivolts;
        pending[10] = tag;
        pending[11] = level;
    }
    pending[16] = Sum(pending);
    pending[2] = responseStatus;
    if (wrongCommand)
        pending[1] ^= 0x40;
    pending[16] = Sum(pending);
    if (corrupt)
        ++pending[16];
    return true;
}
int HidDev::Read(std::vector<BYTE> &r, int) {
    if (pending.empty())
        return -1;
    r = pending;
    pending.clear();
    return (int)r.size();
}
std::wstring HidProduct(const HidColl &c) {
    return c.product;
}
std::wstring Hex4(USHORT v) {
    return std::to_wstring(v);
}
const wchar_t *GWolvesModelName(USHORT) {
    return L"G-Wolves";
}
bool GWolvesIsCable(USHORT) {
    return false;
}
DeviceKind KindFromCollections(const std::vector<HidColl> &, USHORT, USHORT) {
    return DeviceKind::Mouse;
}
int main() {
    auto ctx = Poll();
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"IO Ergo Pro" && ctx.out[0].percent == 45);
    assert(ctx.out[0].millivolts == 0 && !ctx.out[0].charging);
    assert((commands == std::vector<int>{1, 3, 4}));
    for (BYTE model : {7, 8, 9}) {
        mid = model;
        ctx = Poll();
        assert(ctx.out.size() == 1);
    }
    legacy = true;
    ctx = Poll();
    assert(ctx.out[0].percent == 45 && commands[1] == 0xF1);
    legacy = false;
    tag = 0;
    charging = 1;
    ctx = Poll();
    assert(ctx.out[0].percent == 45 && ctx.out[0].charging && ctx.out[0].millivolts == 3872);
    level = 0;
    charging = 0;
    millivolts = 3840;
    ctx = Poll();
    assert(ctx.out[0].percent == 45); // Official model's 21-point curve fallback.
    millivolts = 3860;
    ctx = Poll();
    assert(ctx.out[0].percent == 48); // Math.round at the half-step.
    charging = 1;
    ctx = Poll();
    assert(ctx.out[0].percent == 0); // Never apply discharge curve while charging.
    level = 45;
    tag = 1;
    charging = 0;
    for (BYTE invalid : {101, 255}) {
        level = invalid;
        ctx = Poll();
        assert(ctx.out.empty());
    }
    level = 45;
    mid = 4;
    ctx = Poll();
    assert(ctx.out.empty() && commands == std::vector<int>{1});
    mid = 8;
    cid = 25;
    ctx = Poll();
    assert(ctx.out.empty());
    cid = 26;
    online = false;
    ctx = Poll();
    assert(ctx.out.size() == 1 && !ctx.out[0].connected && commands.back() == 3);
    online = true;
    corrupt = true;
    ctx = Poll();
    assert(ctx.out.empty());
    corrupt = false;
    responseStatus = 2;
    ctx = Poll();
    assert(ctx.out.empty());
    responseStatus = 0;
    wrongCommand = true;
    ctx = Poll();
    assert(ctx.out.empty());
    wrongCommand = false;
    auto explicitErgo = Layout();
    explicitErgo[0].product = L"io Ergo Pro 8k Receiver";
    ctx = Poll(explicitErgo);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 45);
    auto by = Layout();
    by[1].caps.InputReportByteLength = by[1].caps.OutputReportByteLength = 20;
    ctx = Poll(by);
    assert(ctx.out.empty() && commands.empty());
    auto unknown = Layout();
    unknown[1].container.clear();
    ctx = Poll(unknown);
    assert(commands.empty());
    puts("IO Ergo: vendor identity, extended/legacy charge, checksum, range, offline, BY veto OK");
}
