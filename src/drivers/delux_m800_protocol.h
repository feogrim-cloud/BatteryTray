#pragma once
#include <array>
#include <cstddef>
namespace delux_m800 {
struct Status { int percent = -1; bool connected = false; bool charging = false; };
// Narrow backport of upstream v1.1.0 (7cc44f2), misc_mice.cpp.
// The shared receiver PID alone does not identify a mouse model.
inline bool Matches(unsigned vid, unsigned pid, unsigned page, unsigned usage, unsigned len) {
    return vid == 0x248A && (pid == 0x5B2E || pid == 0x5B2F) &&
           page == 0xFF00 && usage == 1 && len == 33;
}
inline std::array<unsigned char, 33> StatusQuery(unsigned char seq) {
    std::array<unsigned char, 33> q{};
    q[0] = 0x0C; q[1] = 0x01; q[2] = 0x20; q[4] = seq;
    return q;
}
inline bool Parse(const unsigned char* r, std::size_t len, Status& out) {
    if (!r || len != 33 || r[0] != 0x0C || r[2] != 0x20 ||
        r[8] != 'M' || r[9] != '8' || r[10] != '0' || r[11] != '2' ||
        r[18] > 100 || r[19] > 2) return false;
    Status s;
    s.connected = r[6] != 0 || r[18] > 0;
    s.charging = r[19] == 1 || r[19] == 2;
    if (r[19] == 2) s.percent = 100;
    else if (s.connected && r[18] > 0) s.percent = r[18];
    out = s;
    return true;
}

template <class ReadReply>
bool ReadStatus(bool receiver, ReadReply readReply, Status& out) {
    const auto reply = readReply();
    const bool valid = Parse(reply.data(), reply.size(), out);
    if (!receiver || (valid && reply[6] != 0)) return valid;

    // A receiver may echo the first status request before the mouse answers.
    const auto retry = readReply();
    return Parse(retry.data(), retry.size(), out) || valid;
}
}
