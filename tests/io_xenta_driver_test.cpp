#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {
int reads = 0, writes = 0, newFrames = 2;
BYTE state = 1, model = 0x47, level = 64;
bool continuous = false, malformed = false;
HidColl Collection(USHORT pid) {
    HidColl c;
    c.vid = 0x1D57;
    c.pid = pid;
    c.path = std::to_wstring(pid);
    c.iface = 2;
    c.caps.UsagePage = 0xA;
    c.caps.InputReportByteLength = 5;
    return c;
}
PollContext Poll(USHORT pid) {
    reads = writes = 0;
    PollContext ctx;
    ctx.colls = {Collection(pid)};
    PollMiscMice(ctx);
    return ctx;
}
} // namespace
bool HidDev::OpenReadOnly(const HidColl &c) {
    c_ = c;
    return true;
}
bool HidDev::Open(const HidColl &c) {
    c_ = c;
    assert(false);
    return false;
}
bool HidDev::OpenFeatureOnly(const HidColl &) {
    assert(false);
    return false;
}
void HidDev::Close() {
}
void HidDev::Flush() {
    assert(false);
}
bool HidDev::Write(const std::vector<BYTE> &, int) {
    ++writes;
    assert(false);
    return false;
}
bool HidDev::SetFeature(const std::vector<BYTE> &) {
    assert(false);
    return false;
}
bool HidDev::GetFeature(BYTE, std::vector<BYTE> &) {
    assert(false);
    return false;
}
int HidDev::Read(std::vector<BYTE> &r, int) {
    ++reads;
    if (reads > (continuous ? 1024 : newFrames))
        return -1;
    r = {(BYTE)(malformed ? 4 : 3), model, 0x40, state, level};
    return 5;
}
std::vector<HidColl> EnumHid() {
    return {};
}
std::wstring HidProduct(const HidColl &) {
    return L"IO Nova SE";
}
std::wstring Hex4(USHORT v) {
    return std::to_wstring(v);
}
int Clamp100(int v) {
    return v < 0 ? 0 : v > 100 ? 100 : v;
}
int main() {
    // The cable uses the same level byte as the radio, including on power.
    state = 3;
    auto ctx = Poll(0x2015);
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"IO Nova SE" && ctx.out[0].percent == 64 &&
           ctx.out[0].charging && ctx.out[0].via == L"USB cable" && writes == 0);

    newFrames = 0;
    ctx = Poll(0x2015);
    assert(ctx.out.empty()); // Cached cable frames are not a new battery/charge observation.
    newFrames = 2;

    for (BYTE cableState : {1, 2, 3}) {
        state = cableState;
        ctx = Poll(0x2015);
        assert(ctx.out.size() == 1 && ctx.out[0].percent == 64);
        assert(ctx.out[0].charging == (state == 3));
    }

    // State 02 is external power, so it must not force a full reading.
    state = 1;
    ctx = Poll(0xFA60);
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"IO Nova SE" && ctx.out[0].percent == 64 &&
           !ctx.out[0].charging);
    newFrames = 0;
    ctx = Poll(0xFA60);
    assert(ctx.out.empty()); // Let the coordinator preserve the old reading as a temporary miss.
    newFrames = 2;
    state = 3;
    ctx = Poll(0xFA60);
    assert(ctx.out[0].charging && ctx.out[0].percent == 64);
    state = 2;
    ctx = Poll(0xFA60);
    assert(ctx.out[0].percent == 64 && !ctx.out[0].charging);

    for (BYTE invalidState : {0, 4, 255}) {
        state = invalidState;
        ctx = Poll(0x2015);
        assert(ctx.out.size() == 1 && ctx.out[0].percent == -1 && ctx.out[0].asleep);
    }
    state = 3;
    for (BYTE invalidLevel : {101, 255}) {
        level = invalidLevel;
        ctx = Poll(0x2015);
        assert(ctx.out.size() == 1 && ctx.out[0].percent == -1 && !ctx.out[0].charging);
    }
    level = 0;
    ctx = Poll(0x2015);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 0 && ctx.out[0].charging);
    level = 64;

    // A continuous valid or malformed input stream must yield the poll worker.
    state = 1;
    continuous = true;
    ctx = Poll(0xFA60);
    assert(reads <= 64);
    malformed = true;
    ctx = Poll(0xFA60);
    assert(reads <= 64);
    malformed = false;
    continuous = false;
    model = 0x55;

    // Preserve an existing Xenta model while adding the Nova paths.
    ctx = Poll(0xFA65);
    assert(ctx.out[0].name == L"Attack Shark X11");

    // Model 47 is identified as Nova only on its evidenced radio/cable PIDs.
    model = 0x47;
    for (USHORT foreignPid : {(USHORT)0xFA65, (USHORT)0xFA55, (USHORT)0x2155}) {
        ctx = Poll(foreignPid);
        assert(ctx.out.size() == 1 && ctx.out[0].name != L"IO Nova SE");
    }

    // Adding the 2015 cable must not opt other models into generic charging.
    state = 3;
    for (BYTE foreignModel : {0x55, 0x30, 0x00, 0xFF}) {
        model = foreignModel;
        ctx = Poll(0x2015);
        assert(ctx.out.empty() && !ctx.IsClaimed(0x1D57, 0x2015));
    }
    puts("IO Nova SE: cable, radio, passive reports, state and bounded drain OK");
}
