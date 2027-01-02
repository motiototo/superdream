#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// English Emerald. Both item specials suspend the field script in the
// healing hall. The Bag position survives exit, so never infer ownership
// from location alone. Object 4 is the Lady in all three variants.
static inline bool talkingToLilycoveLady(const GameReadPort *c) {
  unsigned save = c->word(0x03005d8c);
  return emeraldCrcIsEN0(c) && save >= 0x02000000 && save <= 0x0203fff8 &&
         !(save & 3) && c->half(save + 4) == 0x060d && c->half(0x020375f2) == 4;
}

// Return the exact short-menu vector for the pending script special.
// Non-transferable items get only Cancel, including the Case itself.
static inline unsigned lilycoveBagActions(const GameReadPort *c) {
  unsigned location = c->byte(0x0203ce5c);
  if ((location != 7 && location != 8) || !talkingToLilycoveLady(c))
    return 0;
  unsigned resume = c->word(0x0203ce58), pc = c->word(0x03000e48);
  if (location == 7 && resume == 0x081adebd && pc == 0x082a8477)
    return 0x0861404d; // Favor: Give, Cancel
  if (location == 8 && resume == 0x081adf01 && pc == 0x082a8798)
    return 0x0861404f; // Quiz prize: Confirm, Cancel
  return 0;
}
