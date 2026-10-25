// Functional probe for the ClickEvent payload.
//
// Three things are checked:
//   1. the Modifier constants match the Win32 MK_* bits, so a handler can
//      compare against either;
//   2. CurrentModifiers() reports nothing for a key that is not held down;
//   3. a mouse message's key-state word decodes correctly.
//
// The menu-dispatch fix (reading lParam — which is 0 for a menu command —
// for the screen position, and shifting the command id for the modifiers)
// is a code-reading fix: those two values cannot be produced without
// driving a real menu, so the sample reports them instead.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-46s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    // 1. The constants must be the Win32 MK_* bits.
    check(ModifierShift   == MK_SHIFT,   "ModifierShift == MK_SHIFT");
    check(ModifierControl == MK_CONTROL, "ModifierControl == MK_CONTROL");
    check(ModifierLeft    == MK_LBUTTON, "ModifierLeft == MK_LBUTTON");
    check(ModifierRight   == MK_RBUTTON, "ModifierRight == MK_RBUTTON");
    check(ModifierMiddle  == MK_MBUTTON, "ModifierMiddle == MK_MBUTTON");
    check(ModifierAlt     == 0x4000,     "ModifierAlt == MK_MENU (0x4000)");

    // 2. Nothing is reported for a key that is not held down.
    //
    // GetKeyState reads the PHYSICAL key state, so a synthetic press is
    // not enough to test the "held" direction. The "not held" direction is
    // what this checks; the sample reports the modifiers of a real click.
    const uint16_t mods = detail::CurrentModifiers();
    check((mods & ModifierShift) == 0,
          "no Shift reported when Shift is not held");
    check((mods & ModifierControl) == 0,
          "no Control reported when Control is not held");

    // 3. A key state word must decode correctly.
    //
    // A mouse message puts the key state in the HIGH word of wParam.
    check(detail::ModifiersFromKeyState(MAKEWPARAM(0, MK_CONTROL)) ==
              ModifierControl,
          "ModifiersFromKeyState decodes MK_CONTROL");
    check(detail::ModifiersFromKeyState(MAKEWPARAM(0, MK_SHIFT)) ==
              ModifierShift,
          "ModifiersFromKeyState decodes MK_SHIFT");
    check(detail::ModifiersFromKeyState(MAKEWPARAM(0, 0x4000)) ==
              ModifierAlt,
          "ModifiersFromKeyState decodes MK_MENU");
    check(detail::ModifiersFromKeyState(MAKEWPARAM(0, 0)) == 0,
          "ModifiersFromKeyState decodes an empty key state");

    // The field must be wide enough for MK_MENU.
    check(sizeof(((ClickEvent*)nullptr)->modifiers) >= 2,
          "ClickEvent::modifiers is at least 16 bits wide");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
