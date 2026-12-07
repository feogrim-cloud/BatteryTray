#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace monitor_layout {
struct Display { std::wstring id; uintptr_t handle; bool primary; };
struct Host { uintptr_t window, monitor; RECT bounds; };
inline uintptr_t PickHost(const std::vector<Display>& displays, const std::vector<Host>& hosts,
                          const std::wstring& requested) {
    uintptr_t preferred = 0, primary = 0;
    for (const auto& d : displays) {
        if (d.primary) primary = d.handle;
        if (!requested.empty() && !_wcsicmp(d.id.c_str(), requested.c_str())) preferred = d.handle;
    }
    auto find = [&](uintptr_t monitor) -> uintptr_t {
        if (!monitor) return 0;
        for (const auto& h : hosts)
            if (h.monitor == monitor && h.bounds.right - h.bounds.left > h.bounds.bottom - h.bounds.top)
                return h.window;
        return 0;
    };
    if (auto h = find(preferred)) return h;
    return find(primary); // never pick an arbitrary secondary screen during a topology change
}
struct Placement { bool fits; int x, width, height; };
inline Placement Place(int barWidth, int barHeight, int width, int dpi, int rightBoundary, int minimumLeft) {
    const int gap = std::max(1, (2 * dpi + 48) / 96);
    int right = std::min(barWidth, rightBoundary) - gap;
    bool fits = barWidth > barHeight && barHeight > 0 && width > 0 && right - width >= minimumLeft;
    return {fits, std::max(minimumLeft, right - width), width, barHeight};
}
}
