#pragma once

#include <cstdint>

namespace fd {

// Input as hosts hand it to the shell, independent of SDL, libinput or anything else.

// Modifier bits. Super is ⌘ on the Mac and the logo key on Linux.
enum Mod : uint32_t { kModShift = 1, kModCtrl = 2, kModAlt = 4, kModSuper = 8 };

// Pointer buttons use Linux evdev codes (what wl_pointer.button carries).
constexpr uint32_t kButtonLeft = 0x110, kButtonRight = 0x111, kButtonMiddle = 0x112;

// Keys the shell itself understands: printable keys as their unshifted lowercase ASCII
// ('a', '1', '=', '-'), the rest as these values. Anything else is kKeyOther and only goes
// to the focused client.
enum Key : uint32_t {
    kKeyOther = 0,
    kKeyLeft = 0x10000, kKeyRight, kKeyUp, kKeyDown, kKeyEscape, kKeyReturn, kKeyTab, kKeyBackspace,
    kKeyKpPlus, kKeyKpMinus, kKeyKp0,
};

struct KeyEvent {
    uint32_t key = kKeyOther;   // see Key
    uint32_t mods = 0;          // Mod bits held
    uint32_t code = 0;          // raw key code passed on to clients (evdev on Linux)
    bool pressed = true;
};

enum class CursorShape { Default, Pointer, ResizeEW, ResizeNS, ResizeNWSE, ResizeNESW, Move };

} // namespace fd
