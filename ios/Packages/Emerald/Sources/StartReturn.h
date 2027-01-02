#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// The selected Start action persists while the field is being rebuilt.
// Its row is different in the Safari Zone, Pike, Pyramid and early story.
static inline bool selectedStartAction(const GameReadPort *c, unsigned id) {
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) || id > 12 ||
      c->word(0x030022c0) != 0x08085e05 || !c->byte(0x03000f2c) ||
      c->word(0x03005df4) != c->word(0x08510544 + id * 8))
    return false;
  unsigned row = c->byte(0x0203760e), count = c->byte(0x0203760f);
  return count >= 5 && count <= 8 && row < count &&
         c->byte(0x02037610 + row) == id && c->byte(0x0203760f + count) == 7;
}

// Only the outgoing owner can retain an existing noninteractive page.
// Other loaders (field moves, fights, scripts) also use 080860f5.
static inline bool rebuildingStart(const GameReadPort *c, unsigned id,
                                   unsigned closingTask) {
  unsigned cb = c->word(0x030022c4);
  if ((cb != 0x08086195 && cb != 0x080860f5) || !selectedStartAction(c, id))
    return false;
  unsigned stage = c->byte(0x030026f8), after = c->word(0x03005db0);
  if (cb == 0x08086195)
    return !stage && !after && c->word(0x03005e00) == closingTask;
  if (stage > 3)
    return false;
  if (after == 0x080af6a5 || after == 0x0809fa01)
    return true;
  if (after || stage != 3)
    return false;
  for (unsigned t = 0x03005e00; t < 0x03005e00 + 16 * 40; t += 40)
    if (c->byte(t + 4) && c->word(t) == 0x080af661)
      return true;
  return false;
}
