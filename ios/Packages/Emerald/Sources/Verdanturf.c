#include "Game.h"
#include "EmeraldVersion.h"
#include "BagText.h"

// This special creates a scrollable list, not a script multichoice. Its
// controller identifies the list task, whose rows point back into the ROM.
int verdanturfRules(char *labels) {
  const GameReadPort *c = gameReadFrame();
  if (!labels || !c || !c->advanced || !emeraldCrcIsEN0(c) ||
      regionMap() != VerdanturfLobby || !gameLocked() ||
      c->word(0x03000e48) != 0x08201b20 || c->word(0x02020010) != 0x0d011000 ||
      c->word(0x02020014) != 0x00640f0c || c->half(0x0600f81e) != 0xe214 ||
      c->half(0x0600fb7a) != 0xe21c)
    return -1;
  for (unsigned i = 0; i < 16; ++i) {
    unsigned task = 0x03005e00 + i * 40;
    if (!c->byte(task + 4) || c->word(task) != 0x0813a4ed ||
        c->word(task + 8) != 0x00070006)
      continue;
    unsigned id = c->half(task + 36);
    if (id >= 16)
      return -1;
    unsigned list = 0x03005e00 + id * 40;
    if (!c->byte(list + 4) || c->word(list) != 0x081ae459 ||
        c->word(list + 12) != 0x0813a46d || c->word(list + 20) != 0x00060007)
      return -1;
    unsigned rows = c->word(list + 8);
    unsigned top = c->half(list + 32), cursor = c->half(list + 34);
    if ((rows & 3) || rows < 0x02000000 || rows > 0x02040000 - 56 || top > 1 ||
        cursor >= 6)
      return -1;
    for (unsigned j = 0; j < 7; ++j) {
      unsigned p = c->word(rows + 8 * j);
      if (p < 0x08000000 || p > 0x09000000 - 32 ||
          c->word(rows + 8 * j + 4) != j ||
          !menuText(c, p, 32, labels + 32 * j, 32))
        return -1;
    }
    return top + cursor;
  }
  return -1;
}
