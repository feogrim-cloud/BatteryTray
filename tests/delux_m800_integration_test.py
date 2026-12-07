"""Exercise the actual polling function with a simulated HID transport, never hardware.

Run from an MSVC developer command prompt: python tests/delux_m800_integration_test.py
"""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "src/drivers/misc_mice.cpp").read_text(encoding="utf-8")
start = source.index("void PollDeluxM800(PollContext& ctx)")
brace = source.index("{", start)
depth = 1
end = brace + 1
while depth:
    depth += (source[end] == "{") - (source[end] == "}")
    end += 1
poll = source[start:end]
header = (root / "src/drivers/delux_m800_protocol.h").as_posix()
devices = (root / "src/devices.h").as_posix()
harness = r'''
#include <cassert>
#include <deque>
#include <utility>
#include <vector>
#include "HEADER"
#include "DEVICES"
using BYTE = unsigned char;
using USHORT = unsigned short;
void Sleep(unsigned) {}
int Clamp100(int x) { return x < 0 ? 0 : x > 100 ? 100 : x; }
std::deque<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> queries;
struct HidColl {
    USHORT vid = 0x248A, pid = 0x5B2F, len = 33;
    USHORT page() const { return 0xFF00; }
    USHORT usage() const { return 1; }
    USHORT featLen() const { return len; }
};
struct HidDev {
    bool OpenFeatureOnly(const HidColl&) { return true; }
    bool SetFeature(const std::vector<BYTE>& q) { queries.push_back(q); return true; }
    bool GetFeature(BYTE id, std::vector<BYTE>& r) {
        assert(id == 0x0C);
        if (replies.empty()) return false;
        r = replies.front(); replies.pop_front(); return true;
    }
};
struct PollContext {
    HidColl c;
    std::vector<DeviceStatus> out;
    bool IsClaimed(USHORT, USHORT) { return false; }
    template<class Predicate> std::vector<const HidColl*> Find(USHORT v, USHORT p, Predicate accept) {
        if (v == c.vid && p == c.pid && accept(c)) return { &c };
        return {};
    }
    void Claim(USHORT, USHORT) {}
    void Add(const DeviceStatus& s, USHORT, USHORT) { out.push_back(s); }
};
POLL
std::vector<BYTE> Frame(int pct, int state, int connected) {
    std::vector<BYTE> r(33);
    r[0] = 0x0C; r[2] = 0x20; r[6] = BYTE(connected);
    r[8] = 'M'; r[9] = '8'; r[10] = '0'; r[11] = '2';
    r[18] = BYTE(pct); r[19] = BYTE(state); return r;
}
int main() {
    // An unrelated product with the same receiver ID must never be claimed.
    auto bad = Frame(73, 0, 1); bad[8] = 'X';
    replies = { bad, bad }; queries.clear();
    PollContext invalid; PollDeluxM800(invalid); assert(invalid.out.empty());

    PollContext large; large.c.len = 65; queries.clear(); replies.clear();
    PollDeluxM800(large); assert(large.out.empty() && queries.empty());

    auto echo = delux_m800::StatusQuery(1);
    replies = { std::vector<BYTE>(echo.begin(), echo.end()), Frame(66, 0, 1) };
    queries.clear(); PollContext retry; PollDeluxM800(retry);
    assert(retry.out.size() == 1 && retry.out[0].percent == 66 && retry.out[0].connected);
    assert(queries.size() == 2 && queries[0].size() == 33 && queries[1][4] == BYTE(queries[0][4] + 1));
    assert(queries[0][0] == 0x0C && queries[0][1] == 1 && queries[0][2] == 0x20);

    replies = { Frame(73, 1, 1) }; queries.clear();
    PollContext valid; PollDeluxM800(valid);
    assert(valid.out.size() == 1 && valid.out[0].percent == 73 && valid.out[0].charging);
    assert(queries.size() == 1);

    replies = { Frame(0, 0, 0), Frame(0, 0, 0) }; queries.clear();
    PollContext disconnected; PollDeluxM800(disconnected);
    assert(disconnected.out.size() == 1 && !disconnected.out[0].connected && disconnected.out[0].percent == -1);
}
'''.replace('"HEADER"', '"' + header + '"').replace('"DEVICES"', '"' + devices + '"').replace("POLL", poll)
with tempfile.TemporaryDirectory(prefix="delux_m800_test_") as temp:
    temp = Path(temp)
    cpp = temp / "integration.cpp"
    cpp.write_text(harness, encoding="utf-8")
    subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "/W4", str(cpp),
                    "/Fe:" + str(temp / "integration.exe"), "/Fo:" + str(temp / "integration.obj")], check=True)
    subprocess.run([str(temp / "integration.exe")], check=True)
print("Delux polling integration: passed")
