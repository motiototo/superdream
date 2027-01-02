#pragma once
#include "PyramidGrid.h"
#include "EmeraldVersion.h"

// BPEE. The summit shares the maze trainer flag, but the King is a
// three-mon challenge. Floor trainers have just one opponent each.
enum {
  PyramidLobby = 0x191a,
  PyramidSummit = 0x1b1a,
  PyramidWild = 0x200004,
  PyramidSingle = 0x20000c,
  PyramidKing = 1022,
  PyramidKingTrainer = 811
};

// Start and its nested Rest/Retire callbacks use the same field rows,
// even after the separate floor window has been removed.
static inline unsigned pyramidStartFloor(const GameReadPort *c) {
  static const unsigned char actions[] = {1, 12, 4, 10, 11, 6, 7};
  unsigned save = c->word(0x03005d8c), progress = c->word(0x03005d90);
  if ((save & 3) || save < 0x02000000 || save > 0x0203c000 || (progress & 3) ||
      progress < 0x02000000 || progress > 0x0203f000 ||
      c->half(save + 0x153a) != 6 || c->byte(0x0203760f) != sizeof actions)
    return 0;
  for (unsigned i = 0; i < sizeof actions; ++i)
    if (c->byte(0x02037610 + i) != actions[i])
      return 0;
  unsigned map = c->half(save + 4), floor = c->half(progress + 0xcb2);
  unsigned layout = c->half(save + 0x32);
  if (c->half(0x0203732a) != layout)
    return 0;
  if (map == PyramidFloorMap && layout == 361 && floor < 7)
    return floor + 1;
  return map == PyramidSummit && layout == 378 && floor == 7 ? 8 : 0;
}

static inline bool pyramidBattle(unsigned flags) {
  return flags == PyramidWild || flags == PyramidSingle;
}

// The field grid isn't resident during a fight. Check the persisted
// layout ID and the cartridge's challenge state on either side of the pan.
static inline bool pyramidRoster(const GameReadPort *c, unsigned flags, int map,
                                 unsigned pc) {
  if (!pyramidBattle(flags) || !emeraldCrcIsEN0(c) ||
      c->byte(0x020244e9) != 3)
    return false;
  unsigned save = c->word(0x03005d8c), progress = c->word(0x03005d90);
  if ((save & 3) || save < 0x02000000 || save > 0x0203c000 || (progress & 3) ||
      progress < 0x02000000 || progress > 0x0203f000 ||
      c->half(save + 4) != (unsigned)map || c->half(save + 0x153a) != 6)
    return false;
  unsigned id = c->half(0x02038bca), floor = c->half(progress + 0xcb2);
  if (map == PyramidSummit)
    return flags == PyramidSingle && id == PyramidKing && pc == 0x082553fc &&
           floor == 7 && c->half(save + 0x32) == 378;
  if (map != PyramidFloorMap || floor >= 7 || c->half(save + 0x32) != 361)
    return false;
  if (flags == PyramidWild)
    return !pc;
  if (pc != 0x08271455 || id >= 300 || c->word(0x0203bc88) != 0x085d5acc)
    return false;
  for (unsigned i = 0; i < 8; ++i)
    if (c->half(progress + 0xcb4 + 2 * i) == id)
      return true;
  return false;
}
