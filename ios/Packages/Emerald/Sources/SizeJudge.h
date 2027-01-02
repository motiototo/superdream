#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// BPEE Sootopolis. Both brothers suspend immediately after special A2,
// waitstate. The party callback and menu bytes survive the return, so on
// the field require the active resume task as well (never the opening fade).
static inline bool sizeJudgeTransition(const GameReadPort *c, unsigned cb) {
  if (cb != 0x081b01e1 && cb != 0x081b9391 && cb != 0x080860c9 &&
      cb != 0x080860f5 && cb != 0x08085e5d)
    return false;
  unsigned pc = c->word(0x03000e48);
  if ((pc != 0x0822723c && pc != 0x082272cd) || !emeraldCrcIsEN0(c) ||
      !c->advanced || !c->byte(0x03000f2c) || c->byte(0x03000e41) != 1 ||
      c->word(0x0203cec8) != 0x081b9391 || c->byte(0x0203ced0) != 3 ||
      c->byte(0x0203ced3) != 11)
    return false;
  // SaveBlock1 moves during reload. Check the loaded house layout
  // (map group 15, entry 12) rather than a transient save pointer.
  if (c->word(0x02037318) != 0x08456e84)
    return false;
  if (cb != 0x08085e5d)
    return true;
  for (unsigned t = 0x03005e00; t < 0x03005e00 + 16 * 40; t += 40)
    if (c->byte(t + 4) == 1 && c->word(t) == 0x081b93e1)
      return true;
  return false;
}
