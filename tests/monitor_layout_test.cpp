#include "../src/monitor_layout.h"
#include "../src/widget.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace monitor_layout;
    std::vector<Display> displays{{L"main", 1, true}, {L"second", 2, false}};
    std::vector<Host> hosts{{11, 1, {0, 1040, 1920, 1080}}, {22, 2, {-1600, 860, 0, 900}}};
    assert(PickHost(displays, hosts, L"") == 11);
    assert(PickHost(displays, hosts, L"second") == 22);
    assert(PickHost(displays, hosts, L"missing") == 11);
    assert(PickHost(displays, {hosts[0]}, L"second") == 11);
    assert(PickHost(displays, {}, L"second") == 0);
    assert(PickHost(displays, {hosts[1]}, L"second") == 22);
    assert(PickHost(displays, {hosts[1]}, L"") == 0);
    assert(PickHost(displays, hosts, L"second") == 22); // reconnect restores selection
    auto p = Place(1920, 40, 140, 96, 1700, 64);
    assert(p.fits && p.x == 1558 && p.width == 140 && p.height == 40);
    p = Place(2560, 60, 210, 144, 2300, 96);
    assert(p.fits && p.x == 2087 && p.height == 60);
    assert(!Place(120, 40, 140, 96, 100, 64).fits);
    assert(!Place(40, 1080, 100, 96, 40, 0).fits); // vertical taskbar -> tray fallback
    assert(!Place(1920, 0, 140, 96, 1700, 64).fits);
    auto q = Place(1920, 40, 140, 96, 2000, 64);
    assert(q.fits && q.x + q.width <= 1918); // clamp stale clock bounds
    widget::MonitorChoice choice{L"stable", L"Монитор 2", false};
    assert(choice.id == L"stable");
    puts("monitor selection, fallback, reconnect, DPI and geometry passed");
}
