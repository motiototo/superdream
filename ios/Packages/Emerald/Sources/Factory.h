#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "SlateportTent.h"

typedef struct {
  unsigned identity;
  int species, order, level, hp, maxHP, attack, defense, speed, specialAttack,
      specialDefense;
  char name[32], primary[16], secondary[16];
} FactoryMember;

typedef struct {
  bool rental, opponent, actions, confirm, quit, ready, changing, tent;
  int slot, cursor, outgoing;
} FactoryState;

bool factoryBoardExit(bool rental);
bool factoryRead(FactoryState *state, FactoryMember members[6]);

static inline bool factoryLocalChallenge(const GameReadPort *c, bool rental) {
  unsigned save = c->word(0x03005d8c);
  return save >= 0x02000000 && save <= 0x02040000 - 0x1540 && !(save & 3) &&
         c->half(save + 0x153a) == 4 &&
         ((c->half(save + 4) == 0x201a && c->half(save + 0x1538) <= 1) ||
          (c->half(save + 4) == SlateportTentCorridor &&
           !c->half(save + 0x1538) && slateportSelection(c, rental)));
}

// The two scripts park here while the cartridge builds the rental or
// trade board. A Summary return can use the same callbacks, but only
// the corridor has an active field to hold.
static inline bool factoryCorridor(const GameReadPort *c, bool rental) {
  if (!emeraldCrcIsEN0(c) || !c->byte(0x03000f2c) ||
      c->word(0x030022c8) != 0x08085ffd || !factoryLocalChallenge(c, rental))
    return false;
  if (c->half(c->word(0x03005d8c) + 4) == SlateportTentCorridor)
    return true; // factoryLocalChallenge validated the Tent's script and pool.
  return c->word(0x03000e48) == (rental ? 0x08259b74 : 0x08259dfd);
}

static inline bool factoryBoardSetup(const GameReadPort *c, unsigned callback) {
  bool rental = callback == 0x0819a515;
  return (rental || callback == 0x0819dc1d) && factoryCorridor(c, rental) &&
         c->byte(0x030026f8) <= (rental ? 10 : 15);
}

static inline bool factorySummary(const GameReadPort *c, unsigned p) {
  unsigned back = c->word(p + 4), list = c->word(p);
  if (back == 0x0819a515)
    return factoryLocalChallenge(c, true) && c->byte(p + 0x40bc) == 1 &&
           c->byte(p + 0x40bf) == 5 && list >= 0x02000000 &&
           list <= 0x02040000 - 600 && list == c->word(0x0203ce3c);
  return back == 0x0819dc1d && factoryLocalChallenge(c, false) &&
         c->byte(p + 0x40bc) == 0 && c->byte(p + 0x40bf) == 2 &&
         list == 0x020244ec;
}
