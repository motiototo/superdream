#include "LocationPlacard.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyName.h"

// BPEE 080e97ec, the dynamic section in GetMapName. The owner's seven
// bytes need not have a terminator. The suffix is a separate ROM string.
static bool baseName(const GameReadPort *c, char *name, size_t capacity) {
  unsigned save = c->word(0x03005d8c);
  if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0x27ca)
    return false;
  unsigned index = c->half(save + 0x139c + 2 * 0x54);
  if (index >= 20)
    return false;
  unsigned owner = save + 0x1a9e + 160 * index;
  if (!readPartyName(c, owner, 7, name))
    return false;
  size_t used = strlen(name);
  return menuText(c, 0x085ea72f, 16, name + used, capacity - used);
}

// Follow the popup printer (080d49b0) and its region lookup (0812456c).
static bool printedName(const GameReadPort *c, char *name, size_t capacity) {
  unsigned layout = c->half(0x02037318 + 0x12);
  unsigned section = c->byte(0x02037318 + 0x14);
  unsigned text;
  if (layout == 0x169 || layout == 0x17a) {
    unsigned floor = 7;
    if (layout == 0x169) {
      unsigned save = c->word(0x03005d90);
      if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0xcb4)
        return false;
      floor = c->half(save + 0xcb2);
      if (floor >= 7)
        return false;
    }
    text = c->word(0x0857f544 + 4 * floor);
  } else {
    if (section == 0x56)
      return baseName(c, name, capacity);
    if (section > 0xd4)
      return false;
    text = c->word(0x085a147c + 8 * section + 4);
  }
  return text >= 0x08000000 && text <= 0x08ffffe0 &&
         menuText(c, text, 32, name, capacity);
}

static bool sample(const GameReadPort *c, LocationPlacard *p) {
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) ||
      c->word(0x030022c4) != 0x08085e5d)
    return false;
  unsigned slot = c->byte(0x02039dd4);
  unsigned task = 0x03005e00 + 40 * slot;
  if (slot >= 16 || !c->byte(task + 4) || c->word(task) != 0x080d487d)
    return false;

  // 080d487c writes data[2] to BG0VOFS. Exclude startup, the hidden
  // redraw between names and teardown, even if the former tiles survive.
  unsigned phase = c->half(task + 8), offset = c->half(task + 12);
  // A transfer can land one VBlank late. Follow the applied position
  // while the task owns a visible window.
  unsigned scroll = gameReadRawHalf(0x04000012) & 511;
  if (phase > 2 || offset >= 40 ||
      (gameReadRawHalf(0x04000000) & 0x180) != 0x100 || scroll >= 40 ||
      c->word(0x0600f800) != 0xe21ee21d || c->word(0x0600f914) != 0xe23ae239)
    return false;

  // The header changes a tick BEFORE data[3] queues a replacement.
  // Keep the original ink through the slide out. Never guess the old
  // name on restore in the middle of a queued exit.
  // A replacement waits 31 frames in phase 6 before it can print.
  if (!p->revealed || p->slot != slot || c->frame - p->frame >= 31 ||
      (phase == 0 && 40 - scroll < p->revealed)) {
    if (c->half(task + 14) || !printedName(c, p->name, sizeof p->name))
      return false;
  }
  p->slot = slot;
  p->frame = c->frame;
  p->revealed = 40 - scroll;
  return true;
}

bool locationOnResume(LocationPlacard *p) {
  const GameReadPort *c = gameReadFrame();
  if (!p || !c || !c->advanced || !emeraldCrcIsEN0(c) ||
      c->word(0x030022c4) != 0x08085e5d)
    return false;
  *p = (LocationPlacard){.frame = c->frame};
  return printedName(c, p->name, sizeof p->name);
}

bool locationPlacardRead(LocationPlacard *p) {
  if (!p)
    return false;
  if (sample(gameReadFrame(), p))
    return true;
  *p = (LocationPlacard){0};
  return false;
}
