#include "../src/percentage_color.h"

constexpr bool isColor(Rgb color, int r, int g, int b) {
    return color.r == r && color.g == g && color.b == b;
}

constexpr bool matchesThresholds(bool light) {
    for (int percent = -1; percent <= 100; ++percent) {
        const Rgb color = PercentageColor(percent, light);
        if (percent < 0 || percent > 20) {
            const int foreground = light ? 0 : 255;
            if (!isColor(color, foreground, foreground, foreground)) return false;
        } else if (percent <= 10) {
            if (!(light ? isColor(color, 196, 30, 40) : isColor(color, 255, 119, 119))) return false;
        } else {
            if (!(light ? isColor(color, 160, 70, 0) : isColor(color, 255, 179, 71))) return false;
        }
    }
    return true;
}

static_assert(matchesThresholds(true));
static_assert(matchesThresholds(false));
int main() {}
