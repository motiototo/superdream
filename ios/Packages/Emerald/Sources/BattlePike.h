#pragma once
#include <stdbool.h>
#include "GameRead.h"
#include "EmeraldVersion.h"

// BPEE. The Pike reuses the Tower's singles flag and the Brain sentinel.
// Only the normal room's paused battle specials distinguish the two trainer
// scripts, the two independent one-mon teams, and the Queen.
enum {
  PikeLobby = 0x221a,
  PikePaths = 0x241a,
  PikeRoom = 0x251a,
  PikeWildRoom = 0x271a,
  PikeSingle = 0x10c,
  PikePair = 0x810d,
  PikeWild = 0x100004,
  PikeStrike = 0x0825d653,
  PikeQueen = 0x3fe,
  PikeQueenTrainer = 810
};

static inline bool pikeDesk(unsigned map, unsigned pc, unsigned back,
                            unsigned facility, unsigned level, unsigned limit) {
  return map == PikeLobby && pc == 0x0825b923 && back == 0x080f94b9 &&
         facility == 5 && level <= 1 && limit == 3;
}

static inline bool pikeField(const GameReadPort *c, int map) {
  unsigned save = c->word(0x03005d8c);
  return (map == PikePaths || map == PikeRoom || map == PikeWildRoom ||
          map == 0x231a) &&
         emeraldCrcIsEN0(c) && c->byte(0x020244e9) == 3 && !(save & 3) &&
         save >= 0x02000000 && save <= 0x02040000 - 0x153c &&
         c->half(save + 4) == (unsigned)map && c->half(save + 0x153a) == 5;
}

static inline bool pikeRoster(const GameReadPort *c, unsigned flags, int map,
                              unsigned pc) {
  if (!pikeField(c, map))
    return false;
  if (flags == PikeWild)
    return map == PikeWildRoom && !pc;
  if (map != PikeRoom)
    return false;
  unsigned id = c->half(0x02038bca), second = c->half(0x02038bcc);
  if (flags == PikePair)
    return pc == 0x0825d5c6 && id < 300 && second < 300 && id != second;
  if (flags != PikeSingle)
    return false;
  if (id == PikeQueen)
    return pc == 0x0825d794;
  return id < 300 && (pc == 0x0825d1fa || pc == 0x0825d26f);
}

static inline bool pikePairRequest(const GameReadPort *c) {
  return pikeRoster(c, PikePair, PikeRoom, c->word(0x03000e48));
}
