#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// English Emerald. The loaded event table and save location must agree.
// The legendary battle bit alone also covers unrelated stationary encounters.
enum {
  SouthernGrove = 0x0a1a,
  FarawayGrass = 0x391a,
  BirthShore = 0x3a1a,
  NavelSummit = 0x4b1a,
  NavelBasin = 0x571a,
  IslandWild = 0x2004
};

static inline int islandSite(const GameReadPort *c) {
  if (!c || !c->advanced || !emeraldCrcIsEN0(c))
    return 0;
  unsigned save = c->word(0x03005d8c);
  if (save < 0x02000000 || save > 0x0203fffa || (save & 3))
    return 0;
  unsigned map = c->half(save + 4), events = c->word(0x0203731c);
  if (map == FarawayGrass && events == 0x0853d7c8)
    return FarawayGrass;
  if (map == BirthShore && events == 0x0853d814)
    return BirthShore;
  if (map == SouthernGrove && events == 0x0853b8e8)
    return SouthernGrove;
  if (map == NavelSummit && events == 0x0853dbb0)
    return NavelSummit;
  if (map == NavelBasin && events == 0x0853dd70)
    return NavelBasin;
  return 0;
}

// PCs immediately after the battle specials' waitstate instructions.
// During the pan the opponent slot still belongs to the previous battle.
static inline unsigned islandOpponent(const GameReadPort *c) {
  unsigned pc = c->word(0x03000e48);
  if (pc == 0x08267e5d && islandSite(c) == FarawayGrass)
    return 151;
  if (pc == 0x0826800d && islandSite(c) == BirthShore)
    return 410;
  if (pc == 0x082691e4 && islandSite(c) == NavelSummit)
    return 250;
  if (pc == 0x08269308 && islandSite(c) == NavelBasin)
    return 249;
  if (pc == 0x08242b53 && islandSite(c) == SouthernGrove) {
    // Southern Island offers the other color from the TV conversation.
    unsigned save = c->word(0x03005d8c);
    if (save > 0x02040000 - 0x1548 || !(c->byte(save + 0x1386) & 8))
      return 0;
    unsigned color = c->half(save + 0x1546);
    return color == 0 ? 408 : color == 1 ? 407 : 0;
  }
  return 0;
}

static inline bool islandBattle(void) {
  GameReadPort c;
  if (!gameReadPort(&c))
    return false;
  unsigned species = islandOpponent(&c);
  return species && c.half(0x020240dc) == species;
}

// Only the pauses in the entrance, reveal, cry and triangle scripts.
// Keep unrelated locks (including Start and the save prompt) with their owners.
static inline bool islandScript(const GameReadPort *c, unsigned pc) {
  switch (pc) {
  case 0x08267da3:
  case 0x08267db0:
  case 0x08267dba:
  case 0x08267dc4:
  case 0x08267df3:
  case 0x08267dfe:
  case 0x08267e0c:
  case 0x08267eb9:
  case 0x08267ec4:
  case 0x08267ecf:
  case 0x08267eda:
  case 0x08267e43:
  case 0x08267e44:
  case 0x08267e56:
  case 0x08267e5d:
    return islandSite(c) == FarawayGrass;
  case 0x08267f84:
  case 0x08267f89:
  case 0x08267fc2:
  case 0x08267fd8:
  case 0x08267fe5:
  case 0x08267fe6:
  case 0x08267fee:
  case 0x08267fef:
  case 0x08268006:
  case 0x0826800d:
    return islandSite(c) == BirthShore;
  case 0x08269170:
  case 0x08269196:
  case 0x08269199:
  case 0x0826919e:
  case 0x082691a6:
  case 0x082691a7:
  case 0x082691aa:
  case 0x082691c8:
  case 0x082691dd:
  case 0x082691e3:
  case 0x082691e4:
    return islandSite(c) == NavelSummit;
  case 0x082692a3:
  case 0x082692a5:
  case 0x082692a8:
  case 0x082692c5:
  case 0x082692e2:
  case 0x082692e5:
  case 0x082692e6:
  case 0x082692ec:
  case 0x082692ef:
  case 0x08269301:
  case 0x08269308:
    return islandSite(c) == NavelBasin;
  case 0x08242ac5:
  case 0x08242b07:
  case 0x08242b0a:
  case 0x08242b0b:
  case 0x08242b13:
  case 0x08242b14:
  case 0x08242b1a:
  case 0x08242b2b:
  case 0x08242b2e:
  case 0x08242bb6:
  case 0x08242bc9:
  case 0x08242b52:
  case 0x08242b53:
    return islandSite(c) == SouthernGrove;
  default:
    return false;
  }
}
