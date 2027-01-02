#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Walda.h"

// English BPEE. The father in Rustboro Flat 1, upstairs, calls naming
// template 4. Its return address and destination are shared by both visits.
static inline bool waldaFather(const GameReadPort *c) {
  unsigned save = c->word(0x03005d8c);
  return emeraldCrcIsEN0(c) && save >= 0x02000000 &&
         save <= 0x02040000 - 0x3d87 && !(save & 3) &&
         c->half(save + 4) == 0x090b && c->half(0x020375f2) == 6;
}

static inline bool waldaKeyboard(const GameReadPort *c, unsigned p) {
  return waldaFather(c) && c->word(0x03000e48) == 0x0821515b &&
         c->word(p + 0x1e28) == 0x0858bfcc &&
         c->word(p + 0x1e30) == 0x02021dc4 && c->word(p + 0x1e3c) == 0x081d9a1d;
}

// The FRIENDS loader at 080cc8ca uses the getters at 080d24a8,
// 080d24dc and 080d2510. Read only the two inks and design selectors.
// 080cadd8 gates the fifth theme on the separate 080d2494 getter.
static inline bool waldaDesign(const GameReadPort *c, WaldaDesign *out) {
  unsigned save = c->word(0x03005d8c);
  if (!emeraldCrcIsEN0(c) || save < 0x02000000 ||
      save > 0x02040000 - 0x3d87 || (save & 3) || c->byte(save + 0x3d86) != 1)
    return false;
  unsigned icon = c->byte(save + 0x3d84), pattern = c->byte(save + 0x3d85);
  if (icon >= 30 || pattern >= 16)
    return false;
  *out = (WaldaDesign){c->half(save + 0x3d70), c->half(save + 0x3d72), icon,
                       pattern, true};
  return true;
}
