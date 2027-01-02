#include "Game.h"
#include "EmeraldVersion.h"
#include "BagText.h"

static unsigned hillSave(const GameReadPort *c) {
  if (!c || !c->advanced || !emeraldCrcIsEN0(c))
    return 0;
  unsigned p = c->word(0x03005d8c);
  return !(p & 3) && p >= 0x02000000 && p <= 0x0203c000 ? p : 0;
}

// The entrance installs the VBlank counter even before registration. Match
// VarGet(0x40d6) and the finished bit checked at 081d5c18, then require the
// counter to point into this instance of SaveBlock1 (it moves on a warp).
int hillClock(void) {
  const GameReadPort *c = gameReadFrame();
  unsigned p = hillSave(c);
  if (!p || c->half(p + 0x1548) != 1 || (c->byte(p + 0x3d6e) & 4) ||
      c->word(0x0203cf5c) != p + 0x3d64)
    return -1;
  int id = regionMap();
  if ((id & 255) != 26 || id < 0x3c1a || id > 0x411a)
    return -1;
  unsigned ticks = c->word(p + 0x3d64);
  return ticks <= 215999 ? (int)ticks : -1;
}

// The four floor headers have empty object tables. 081d5df8 installs
// two trainers in the save's event templates, including off-camera actors.
bool hillFloorRead(int map, uint16_t *cells, uint8_t *traits, uint8_t *styles) {
  const GameReadPort *c = gameReadFrame();
  unsigned p = hillSave(c);
  if (!p || !cells || !traits || !styles || !battleHillFloor(map) ||
      regionMap() != map)
    return false;
  unsigned index = (map - 0x3d1a) >> 8, layout = c->word(0x02037318);
  if (layout != 0x0847c8f4 + 0x2c0 * index || !hillTemplates(c, p) ||
      c->half(p + 0x32) != 415 + index || c->half(0x0203732a) != 415 + index ||
      c->word(0x03005dc0) != 31 || c->word(0x03005dc4) != 35 ||
      c->word(0x03005dc8) != 0x02032318)
    return false;
  for (unsigned i = 0; i < 2; ++i) {
    unsigned t = p + 0xc70 + 24 * i;
    styles[i] = c->byte(t + 1);
  }
  regionCells(cells, 16 * 21);
  unsigned attributes = c->word(c->word(layout + 20) + 16);
  for (int i = 0; i < 16 * 21; ++i) {
    unsigned code = cells[i] & 1023;
    if (code < 512 || code == 1023)
      return false;
    traits[i] = c->byte(attributes + 2 * (code - 512));
  }
  return true;
}

// The records callback is shared. Require the entrance sign's script
// continuation and its board task. Only 0813c5ec reads new A/B presses.
bool hillBoardRead(HillBoard *out) {
  const GameReadPort *c = gameReadFrame();
  unsigned p = hillSave(c);
  if (!p || !out || c->half(p + 4) != 0x3c1a ||
      c->word(0x03000e48) != 0x0826838f || c->word(0x030022c4) != 0x0813c8ed ||
      c->word(0x02020004) != 0x1a010200 || c->word(0x02020008) != 0x00140f12)
    return false;
  unsigned fn = c->word(0x03005e00);
  if (c->byte(0x03005e04) != 1 || (fn != 0x0813c5bd && fn != 0x0813c5ed &&
                                   fn != 0x0813c62d && fn != 0x0813c665))
    return false;
  HillBoard board = {.ready = fn == 0x0813c5ed};
  // 081d5cxx prints four saved bests in cartridge order.
  if (!menuText(c, 0x085ef88a, 24, board.title, sizeof board.title))
    return false;
  for (unsigned i = 0; i < 4; ++i) {
    board.times[i] = c->word(p + 0x3718 + 4 * i);
    if (board.times[i] > 215999 ||
        !menuText(c, c->word(0x0862a660 + 4 * i), 32, board.courses[i], 32))
      return false;
  }
  *out = board;
  return true;
}
