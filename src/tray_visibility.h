#pragma once

#include "devices.h"

constexpr bool ShowInTray(DeviceKind kind, bool toggled) {
    const bool shownByDefault = kind == DeviceKind::Mouse || kind == DeviceKind::Headset || kind == DeviceKind::Keyboard;
    return shownByDefault != toggled;
}

