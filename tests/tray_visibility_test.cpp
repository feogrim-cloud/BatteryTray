#include "../src/tray_visibility.h"

static_assert(ShowInTray(DeviceKind::Mouse, false));
static_assert(ShowInTray(DeviceKind::Headset, false));
static_assert(ShowInTray(DeviceKind::Keyboard, false));
static_assert(!ShowInTray(DeviceKind::Gamepad, false));
static_assert(!ShowInTray(DeviceKind::Other, false));
static_assert(!ShowInTray(DeviceKind::Mouse, true));
static_assert(!ShowInTray(DeviceKind::Keyboard, true));

int main() {}

