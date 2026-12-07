#pragma once

struct Rgb { unsigned char r, g, b; };

constexpr Rgb PercentageColor(int percent, bool lightTheme) {
    if (percent < 0 || percent > 20)
        return lightTheme ? Rgb{0, 0, 0} : Rgb{255, 255, 255};
    if (percent <= 10)
        return lightTheme ? Rgb{196, 30, 40} : Rgb{255, 119, 119};
    return lightTheme ? Rgb{160, 70, 0} : Rgb{255, 179, 71};
}
