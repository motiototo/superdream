#pragma once

#include "BattleReader.h"
#include "EmeraldVersion.h"
#include "GameRead.h"

// Offline Tower Multi. The trainer bit is only set after the automatic
// partner introduction. Link partners use a different controller path.
enum {
  TowerPartyPreview = 0x408149,
  TowerPartyBattle = BattleTowerMulti,
  TowerPartyPool = 0x085d5acc,
  TowerPartyPartner = 0x02038bce,
  TowerSlide = 0x081b91b5,
  TowerHold = 0x081b9241,
  TowerPartnerRows = (1 << 1) | (1 << 3)
};

static inline bool towerPartyRoom(const GameReadPort *c) {
  unsigned save = c->word(0x03005d8c);
  return emeraldCrcIsEN0(c) && !(save & 3) && save >= 0x02000000 &&
         save <= 0x02040000 - 6 && c->half(save + 4) == 0x111a &&
         c->word(0x0203bc88) == TowerPartyPool && c->half(0x02038bca) < 300 &&
         c->half(0x02038bcc) < 300 && c->half(TowerPartyPartner) < 300;
}

static inline bool towerPreview(const GameReadPort *c, unsigned cb) {
  if ((cb != 0x081b01e1 && cb != 0x081b01b1) ||
      c->word(0x02022fec) != TowerPartyPreview || !towerPartyRoom(c) ||
      c->byte(0x020244e9) != 2 || c->word(0x0203cec8) != 0x08037d2d ||
      c->byte(0x0203ced0) != 0x35)
    return false;
  unsigned state = c->word(0x0203cec4);
  if ((state & 3) || state < 0x02000000 || state > 0x02040000 - 24 ||
      c->word(state) != 0x081b917d)
    return false;
  if (cb == 0x081b01e1)
    return true;
  unsigned fn = c->word(0x03005e00);
  return c->byte(0x03005e04) == 1 && (fn == 0x081b917d || fn == TowerSlide ||
                                      fn == TowerHold || fn == 0x081b12f9);
}

// Each trainer occupies two of three slots. The controller interleaves
// leads and leaves the two holes at 3 and 5, even after switching.
static inline bool towerSwitchRequest(const GameReadPort *c) {
  // Returning from Summary recounts the contiguous prefix after the
  // leads have been interleaved. It stays at three even after Cancel.
  if (c->word(0x02022fec) != TowerPartyBattle || !towerPartyRoom(c))
    return false;
  unsigned count = c->byte(0x020244e9);
  if ((count != 2 && count != 3) || c->byte(0x0202406c) != 4 ||
      c->word(0x02024068) != 1 || c->byte(0x02023064) != BattleChooseParty)
    return false;
  unsigned leads = c->byte(0x02023068);
  unsigned player = leads >> 4, partner = leads & 15;
  return player <= 1 && (partner == 3 || partner == 4) &&
         c->byte(0x02023069) == ((1 - player) << 4 | 2) &&
         c->byte(0x0202306a) == ((7 - partner) << 4 | 5);
}

// Display order is player/partner, then player/partner reserves.
// Before the switch loader runs, the packet still maps to field records.
static inline unsigned towerPartySlot(const GameReadPort *c, unsigned row) {
  if (row >= 4)
    return 6;
  if (c->word(0x02022fec) == TowerPartyPreview)
    return (row & 1) * 3 + row / 2;
  return row == 3 ? 4 : row;
}

static inline unsigned towerPartyRow(unsigned slot) {
  return slot == 4 ? 3 : slot == 3 ? 6 : slot;
}
