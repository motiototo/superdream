#pragma once
#include "Decorations.h"
#include "EmeraldVersion.h"
#include "BagText.h"

// BPEE, Littleroot 2F. The opposite house uses the same layout on a
// different playthrough. SaveBlock2.playerGender selects the player's home.
enum {
  bedroomSlots = 12,
  bedroomPieces = 0x271c,
  bedroomQuestion = 0x0827681a
};

static bool personalBedroom(const GameReadPort *c, unsigned map) {
  if ((map != 0x0101 && map != 0x0301) || !emeraldCrcIsEN0(c))
    return false;
  unsigned trainer = c->word(0x03005d90);
  return !(trainer & 3) && trainer >= 0x02000000 && trainer <= 0x02040000 - 9 &&
         c->byte(trainer + 8) == (map == 0x0301);
}

// The PC power-on script enters the common field message helper before
// its text window is readable. Keep the field, leaving text to Dialogue.
static bool bedroomBoot(const GameReadPort *c, int map) {
  unsigned caller = map == 0x0101 ? 0x081f8639 : 0x081f9589;
  return c->byte(0x03000f2c) && c->word(0x03000e48) == 0x08271330 &&
         c->word(0x03000e4c) == caller;
}

// The PC replaces its task with the chosen function. Only claim the
// decoration handoff and shutdown. Item and mail tasks have their own UI.
static DecorMode bedroomPC(const GameReadPort *c, unsigned fn) {
  switch (fn) {
  case 0x0816af99:
    // Four rows instead of the public PC's three.
    if (c->word(0x02020014) == 0x00010f08 && c->byte(0x0203cd94) == 3)
      return DecorPC;
    break;
  case 0x08121f3d: {
    unsigned head = c->word(0x020201b0);
    if (c->word(0x0300117c) != 0x0816aed9 || head < 0x02021fc4 ||
        head > 0x02021fc4 + 27)
      break;
    for (unsigned i = 0; i < 27; i++)
      if (c->byte(0x02021fc4 + i) != c->byte(bedroomQuestion + i))
        return DecorIdle;
    return DecorNotice;
  }
  case 0x0816b139:
  case 0x0816b149:
    return DecorWait;
  }
  return DecorIdle;
}

static bool bedroomOptions(const GameReadPort *c, DecorMenu *s,
                           DecorRow *rows) {
  if (!menuText(c, bedroomQuestion, 27, s->detail, sizeof s->detail))
    return false;
  for (int i = 0; i < 4; i++) {
    unsigned id = c->byte(0x085dfed4 + i);
    if (id >= 4 || !menuText(c, c->word(0x085dfeb4 + 8 * id), 40, rows[i].name,
                             sizeof rows[i].name))
      return false;
    rows[i].index = i;
  }
  return true;
}
