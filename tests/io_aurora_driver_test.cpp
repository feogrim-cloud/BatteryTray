#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {
int opens = 0, writes = 0;
bool online = true, corrupt = false;
BYTE level = 81;
std::vector<std::vector<BYTE>> queued;
BYTE Checksum(const std::vector<BYTE> &r) {
    unsigned sum = 0;
    for (int i = 0; i < 16; ++i)
        sum += r[i];
    return (BYTE)(0x55 - sum);
}
HidColl Collection(int len = 17, const wchar_t *name = L"IO Aurora Pro") {
    HidColl c;
    c.vid = 0x3554;
    c.pid = 0xFB40;
    c.iface = 1;
    c.product = name;
    c.container = L"mouse-1";
    c.caps.UsagePage = 0xFF02;
    c.caps.Usage = 2;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = (USHORT)len;
    return c;
}
std::vector<HidColl> DocumentedMouseLayout(USHORT pid, const wchar_t *name) {
    auto channel = Collection(17, name);
    channel.pid = pid;
    auto feature = channel;
    feature.caps.UsagePage = 0xFF04;
    feature.caps.InputReportByteLength = feature.caps.OutputReportByteLength = 0;
    feature.caps.FeatureReportByteLength = 8;
    auto mouse = channel;
    mouse.iface = 0;
    mouse.caps.UsagePage = 1;
    mouse.caps.InputReportByteLength = 8;
    mouse.caps.OutputReportByteLength = 0;
    return {channel, feature, mouse};
}
PollContext Poll(std::vector<HidColl> colls = {Collection()}) {
    opens = writes = 0;
    queued.clear();
    PollContext ctx;
    ctx.colls = colls;
    PollKysona(ctx);
    return ctx;
}
} // namespace
bool HidDev::Open(const HidColl &c) {
    c_ = c;
    ++opens;
    assert(c.inLen() == 17 && c.outLen() == 17);
    return true;
}
void HidDev::Close() {
}
void HidDev::Flush() {
    queued.clear();
}
bool HidDev::Write(const std::vector<BYTE> &r, int) {
    ++writes;
    // The full generic FB40 layout now permits read-only identity queries.
    // This Aurora fixture has no Ergo identity, so neither query answers.
    if (r[1] == 1 || r[1] == 0xF1) return false;
    assert(r.size() == 17 && r[0] == 8 && (r[1] == 3 || r[1] == 4) && r[16] == Checksum(r));
    auto answer = r;
    answer[6] = r[1] == 3 ? (online ? 1 : 0) : level;
    answer[7] = 0;
    answer[16] = Checksum(answer);
    if (corrupt)
        ++answer[16];
    queued.push_back(answer);
    return true;
}
int HidDev::Read(std::vector<BYTE> &r, int) {
    if (queued.empty())
        return -1;
    r = queued.front();
    queued.erase(queued.begin());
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
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"IO Aurora Pro" && ctx.out[0].percent == 81 &&
           writes == 2);
    auto keyboard = Collection(20, L"AULA F75");
    keyboard.container = L"keyboard-1";
    ctx = Poll({keyboard, Collection()});
    assert(ctx.out.size() == 1 && opens == 1 && writes == 2);

    ctx = Poll(DocumentedMouseLayout(0xFB3F, L"2.4G Wireless Receiver"));
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"IO Aurora Pro" && ctx.out[0].percent == 81);
    // Unknown physical identities may veto probing, but cannot supply the
    // positive companion-layout evidence for a generically named receiver.
    for (int missing = 1; missing <= 3; ++missing) {
        auto ambiguous = DocumentedMouseLayout(0xFB3F, L"2.4G Wireless Receiver");
        if (missing & 1) ambiguous[1].container.clear();
        if (missing & 2) ambiguous[2].container.clear();
        ctx = Poll(ambiguous);
        assert(ctx.out.empty() && opens == 0 && writes == 0);
    }
    auto incompleteFb3f = Collection(17, L"2.4G Wireless Receiver");
    incompleteFb3f.pid = 0xFB3F;
    ctx = Poll({incompleteFb3f});
    assert(ctx.out.empty() && opens == 0 && writes == 0);

    auto pnpNamed = Collection(17, L"2.4G Wireless Receiver");
    pnpNamed.pnpName = L"IO Aurora Pro 8K Receiver";
    ctx = Poll({pnpNamed});
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"IO Aurora Pro");

    // FB40 is shared with the identically shaped Ergo Pro. Its generic name
    // and descriptor cannot establish which model's battery semantics apply.
    ctx = Poll(DocumentedMouseLayout(0xFB40, L"2.4G Wireless Receiver"));
    assert(ctx.out.empty() && opens == 1 && writes == 2);
    pnpNamed.product = L"IO Ergo Pro";
    ctx = Poll({pnpNamed});
    assert(ctx.out.empty() && opens == 0 && writes == 0);

    // A BY 20-byte channel on the same physical receiver vetoes mouse probing,
    // even if the receiver exposes a plausible mouse channel or product name.
    for (USHORT pid : {(USHORT)0xFB3F, (USHORT)0xFB40}) {
        for (auto name : {L"2.4G Wireless Receiver", L"IO Aurora Pro"}) {
            auto hybrid = DocumentedMouseLayout(pid, name);
            auto by = Collection(20, name);
            by.pid = pid;
            hybrid.push_back(by);
            ctx = Poll(hybrid);
            assert(ctx.out.empty() && opens == 0 && writes == 0);
        }
    }
    for (auto name :
         {L"2.4G Wireless Receiver", L"", L"AULA F75", L"Aurora", L"IO Aurora", L"IO Aurora Prototype"}) {
        ctx = Poll({Collection(17, name)});
        assert(ctx.out.empty() && opens == 0 && writes == 0);
    }
    ctx = Poll({Collection(17, L"io AURORA PRO")});
    assert(ctx.out.size() == 1);
    for (int i = 0; i < 6; ++i) {
        auto c = Collection();
        if (i == 0)
            c.pid = 0xFA09;
        if (i == 1)
            ++c.caps.UsagePage;
        if (i == 2)
            ++c.caps.Usage;
        if (i == 3)
            c.caps.InputReportByteLength = 20;
        if (i == 4)
            c.caps.OutputReportByteLength = 20;
        if (i == 5) {
            c.caps.InputReportByteLength = 20;
            c.caps.OutputReportByteLength = 20;
        }
        ctx = Poll({c});
        assert(opens == 0 && writes == 0);
    }
    online = false;
    ctx = Poll();
    assert(ctx.out.size() == 1 && !ctx.out[0].connected && writes == 1);
    online = true;
    level = 101;
    ctx = Poll();
    assert(ctx.out.size() == 1 && ctx.out[0].percent == -1 && ctx.out[0].asleep);
    level = 81;
    corrupt = true;
    ctx = Poll();
    assert(ctx.out.empty());
    puts("IO Aurora Pro: narrow identity, BY exclusion, checksum, invalid level, disconnect OK");
}
