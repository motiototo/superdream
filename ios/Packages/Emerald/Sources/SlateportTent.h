#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// BPEE. The corridor calls the same selection screens as the Factory.
// The two specials wait at different script PCs, including during Summary.
enum {
  SlateportTentLobby = 0x0209,
  SlateportTentCorridor = 0x0309,
  SlateportTentRoom = 0x0409,
  SlateportTentSingle = 0x8000c,
  SlateportTentTrainers = 0x085dda14,
  SlateportTentSets = 0x085de02c
};

static inline bool slateportPool(const GameReadPort *c) {
  return emeraldCrcIsEN0(c) &&
         c->word(0x0203bc88) == SlateportTentTrainers &&
         c->word(0x0203bc8c) == SlateportTentSets;
}

static inline bool slateportSelection(const GameReadPort *c, bool rental) {
  return c->word(0x03000e48) == (rental ? 0x08208eb4 : 0x08208ffc) &&
         slateportPool(c);
}

static inline bool slateportBattle(const GameReadPort *c, unsigned flags,
                                   int map, unsigned id, unsigned size) {
  // 52-byte trainer records end at the start of the rental sets.
  return flags == SlateportTentSingle && map == SlateportTentRoom &&
         id < (SlateportTentSets - SlateportTentTrainers) / 52 && size == 3 &&
         slateportPool(c);
}

// A cursor refresh can span VBlank inside GetMonData on a rental row.
bool slateportMemberSpecies(const GameReadPort *c, unsigned mon, unsigned *id);

// The escort hides both walkers at the north exit. In the court object 3
// walks for the player while the invisible avatar stays at the camera tile.
// Return only that anchor, never add the hidden sprite to the field cast.
static inline unsigned slateportCamera(const GameReadPort *c, int map) {
  if (!c || !emeraldCrcIsEN0(c) || c->word(0x030022c4) != 0x08085e5d)
    return 0;
  unsigned pc = c->word(0x03000e48);
  unsigned index = c->byte(0x02037594);
  unsigned object = 0x02037350 + 36 * index;
  if (index >= 16 || c->byte(object + 8) != 255 ||
      (c->word(object) & 0x12001) != 0x12001)
    return 0;
  unsigned x = c->half(object + 16) - 7, y = c->half(object + 18) - 7;
  if (map == SlateportTentRoom)
    return x == 4 && y == 4 && slateportPool(c) ? object : 0;
  if (y != 1 || !c->byte(0x03000f2c))
    return 0;
  if (map == SlateportTentLobby && x == 6)
    return pc == 0x082089f1 || pc == 0x082089f7 ? object : 0;
  if (map == SlateportTentCorridor && x == 2)
    return pc == 0x08208ede || pc == 0x08208ee4 ? object : 0;
  return 0;
}
