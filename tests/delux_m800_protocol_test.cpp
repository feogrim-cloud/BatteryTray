#include <array>
#include <cassert>
#include "../src/drivers/delux_m800_protocol.h"

int main() {
    // A different vendor/PID, collection or report size must never get this query.
    assert(delux_m800::Matches(0x248A, 0x5B2F, 0xFF00, 1, 33));
    assert(delux_m800::Matches(0x248A, 0x5B2E, 0xFF00, 1, 33));
    assert(!delux_m800::Matches(0x248A, 0x1234, 0xFF00, 1, 33));
    assert(!delux_m800::Matches(0x1234, 0x5B2F, 0xFF00, 1, 33));
    assert(!delux_m800::Matches(0x248A, 0x5B2F, 0xFF01, 1, 33));
    assert(!delux_m800::Matches(0x248A, 0x5B2F, 0xFF00, 2, 33));
    assert(!delux_m800::Matches(0x248A, 0x5B2F, 0xFF00, 1, 65));
    auto q = delux_m800::StatusQuery(7);
    assert(q.size() == 33 && q[0] == 0x0C && q[1] == 1 && q[2] == 0x20 && q[4] == 7);
    for (unsigned i = 0; i < q.size(); ++i)
        if (i != 0 && i != 1 && i != 2 && i != 4) assert(q[i] == 0);

    std::array<unsigned char, 33> r{};
    r[0] = 0x0C; r[2] = 0x20; r[6] = 1;
    r[8] = 'M'; r[9] = '8'; r[10] = '0'; r[11] = '2';
    r[18] = 73;
    delux_m800::Status s;
    assert(delux_m800::Parse(r.data(), r.size(), s));
    assert(s.percent == 73 && s.connected && !s.charging);
    r[19] = 1;
    assert(delux_m800::Parse(r.data(), r.size(), s) && s.charging && s.percent == 73);
    r[19] = 2;
    assert(delux_m800::Parse(r.data(), r.size(), s) && s.percent == 100 && s.charging);
    r[19] = 0; r[6] = 0; r[18] = 0;
    assert(delux_m800::Parse(r.data(), r.size(), s) && !s.connected && s.percent == -1);
    assert(!delux_m800::Parse(r.data(), 19, s));
    r[18] = 101; assert(!delux_m800::Parse(r.data(), r.size(), s));
    r[18] = 73; r[19] = 3; assert(!delux_m800::Parse(r.data(), r.size(), s));
    r[19] = 0; r[8] = 'X'; assert(!delux_m800::Parse(r.data(), r.size(), s));
    r[8] = 'M'; r[2] = 0x21; assert(!delux_m800::Parse(r.data(), r.size(), s));
    r[2] = 0x20; r[0] = 0x0D; assert(!delux_m800::Parse(r.data(), r.size(), s));

    // The receiver can echo the first command and give its actual status on a second query.
    r[0] = 0x0C; r[6] = 1; r[18] = 66;
    int attempts = 0;
    auto echoThenStatus = [&]() { return ++attempts == 1 ? q : r; };
    assert(delux_m800::ReadStatus(true, echoThenStatus, s));
    assert(attempts == 2 && s.connected && s.percent == 66);
    attempts = 0;
    assert(!delux_m800::ReadStatus(false, echoThenStatus, s));
    assert(attempts == 1);
}
