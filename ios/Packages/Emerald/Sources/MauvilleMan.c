// English Emerald rev 0. Ordinary speech, including the stories themselves,
// stays with the field printer. These specials have their own input tasks.
#include "Game.h"
#include "EmeraldVersion.h"
#include "BagText.h"

enum {
  tasks = 0x03005e00,
  menu = 0x0203cd90,
  printer = 0x020201b0,
  message = 0x02021fc4,
  inventory = 0x0203bc40,
  catalog = 0x085a5c08
};

static unsigned task(const GameReadPort *c, unsigned fn) {
  for (unsigned t = tasks; t < tasks + 16 * 40; t += 40)
    if (c->word(t) == fn && c->byte(t + 4) == 1)
      return t;
  return 0;
}

// Printer zero's end pointer advances *after* a glyph. The Bard clears
// between the two halves with FC 0F. Never expose the unprinted suffix.
static bool printed(const GameReadPort *c, MauvilleState *s) {
  unsigned end = c->word(printer);
  if (end < message || end > message + 128 || c->byte(printer + 4) ||
      c->byte(printer + 5) != 1)
    return false;
  size_t n = 0;
  for (unsigned p = message; p < end;) {
    unsigned code = c->byte(p++);
    if (code == 255)
      break;
    if (code == 0xfc) {
      if (p == end)
        return false;
      unsigned command = c->byte(p++);
      if (command == 15 && s->mode == MauvilleSong)
        n = 0;
      else if (command != 9 || s->mode != MauvilleNotice)
        return false;
      continue;
    }
    char ascii[2] = {0};
    const char *glyph = fieldGlyph(code, ascii);
    // The five-part Bag ligature is also a selectable Easy Chat word.
    // Reveal it atomically, just as the field dialogue reader does.
    if (code == 0x55) {
      for (unsigned part = 1; part < 5; part++) {
        if (p == end) {
          s->text[n] = 0;
          return true;
        }
        if (c->byte(p++) != 0x55 + part)
          return false;
      }
      glyph = "POKéBLOCK";
    }
    size_t length = glyph ? strlen(glyph) : 0;
    if (!length || n + length >= sizeof s->text)
      return false;
    memcpy(s->text + n, glyph, length);
    n += length;
  }
  s->text[n] = 0;
  return true;
}

static bool choice(const GameReadPort *c, MauvilleState *s, MauvilleRow *rows,
                   unsigned last, unsigned cancel) {
  s->cursor = c->byte(menu + 2);
  s->count = s->total = last + 1;
  s->ready = true;
  return c->byte(menu + 4) == last && (unsigned)s->cursor <= last &&
         menuText(c, cancel, 32, rows[last].label, sizeof rows[last].label);
}

// 08121272 obtains each label via 08120eb4. Saved bytes are stat IDs,
// not indices into the 36 descriptors. A zero ends the occupied prefix.
static bool legends(const GameReadPort *c, unsigned man, MauvilleState *s,
                    MauvilleRow *rows) {
  unsigned t = task(c, 0x081212fd);
  if (!t || c->word(0x0203a12c) != man)
    return false;
  if (!c->half(t + 8))
    return true; // 08121320 builds the window before phase one accepts keys.
  if (c->half(t + 8) != 1 || c->byte(0x0203a130) != c->byte(menu + 1))
    return false;
  s->mode = MauvilleTales;
  unsigned i = 0;
  while (i < 4 && c->byte(man + 4 + i)) {
    unsigned id = c->byte(man + 4 + i), entry = 0x0859f048;
    while (entry < 0x0859f288 && c->byte(entry) != id)
      entry += 16;
    if (entry == 0x0859f288 || !menuText(c, c->word(entry + 4), 48,
                                         rows[i].label, sizeof rows[i].label))
      return false;
    i++;
  }
  return i && choice(c, s, rows, i, 0x085eb7ea) && printed(c, s);
}

static bool offers(const GameReadPort *c, unsigned man, MauvilleState *s,
                   MauvilleRow *rows) {
  if (!task(c, 0x08133c49))
    return false;
  s->mode = MauvilleOffers;
  // 08133b3c also displays a placeholder for an unavailable slot.
  for (int i = 0; i < 4; i++) {
    unsigned id = c->byte(man + 1 + i);
    unsigned label = id > 120 ? 0x085e8d38 : catalog + 32 * id + 1;
    if (!menuText(c, label, 32, rows[i].label, sizeof rows[i].label))
      return false;
  }
  return choice(c, s, rows, 4, 0x085eb7ea) && printed(c, s);
}

static bool groups(const GameReadPort *c, MauvilleState *s, MauvilleRow *rows) {
  s->mode = MauvilleGroups;
  for (int i = 0; i < 8; i++) {
    unsigned p = c->word(inventory + 8 * i);
    int size = c->byte(inventory + 8 * i + 4);
    if (size > 40 || p < 0x02000000 || p > 0x02040000 - 40 ||
        !menuText(c, c->word(0x085a6b28 + 4 * i), 32, rows[i].label,
                  sizeof rows[i].label))
      return false;
    rows[i].capacity = size;
    for (int j = 0; j < size; j++)
      rows[i].quantity += c->byte(p + j) != 0;
  }
  if (!choice(c, s, rows, 8, 0x085e8cf0))
    return false;
  s->ready = !(c->byte(0x02037fdb) & 128);
  return true;
}

// The Trader borrows the decoration list outside a base. Check its two
// callbacks and the parent task's list ID before reading the visible slice.
static bool items(const GameReadPort *c, unsigned t, MauvilleState *s,
                  MauvilleRow *rows) {
  unsigned slot = c->half(t + 34), group = c->byte(0x0203a173);
  if (slot >= 16 || group >= 8)
    return false;
  unsigned list = tasks + 40 * slot, p = c->word(inventory + 8 * group);
  if (!c->byte(list + 4))
    return true; // list destroyed, parent is rebuilding categories or exiting
  if (c->word(list) != 0x081ae459 || c->word(list + 12) != 0x08127481 ||
      c->word(list + 16) != 0x081274a1 || p != c->word(0x0203a14c) ||
      p < 0x02000000 || p > 0x02040000 - 40)
    return false;
  s->mode = MauvilleItems;
  s->total = c->half(list + 20);
  s->count = c->half(list + 22);
  s->first = c->half(list + 32);
  s->cursor = s->first + c->half(list + 34);
  if (s->total != c->byte(0x0203a151) + 1 || s->total > 41 ||
      s->total > 1 + (int)c->byte(inventory + 8 * group + 4) || s->count > 8 ||
      s->first + s->count > s->total || s->cursor >= s->first + s->count)
    return false;
  for (int i = 0; i < s->count; i++) {
    int index = s->first + i;
    unsigned name = 0x085e8cf0;
    if (index < s->total - 1) {
      unsigned id = c->byte(p + index);
      if (!id || id > 120 || c->byte(catalog + 32 * id + 19) != group)
        return false;
      name = catalog + 32 * id + 1;
      for (int j = 0; j < 28; j++)
        rows[i].used |= c->byte(0x0203a152 + j) == index + 1;
      if (index == s->cursor &&
          !menuText(c, c->word(name + 23), 128, s->text, sizeof s->text))
        return false;
    }
    if (!menuText(c, name, 32, rows[i].label, sizeof rows[i].label))
      return false;
  }
  s->ready = !(c->byte(0x02037fdb) & 128);
  return true;
}

bool mauvilleRead(MauvilleState *s, MauvilleRow rows[9]) {
  const GameReadPort *c = gameReadFrame();
  if (!s || !rows || !c || !c->advanced || !emeraldCrcIsEN0(c) ||
      c->half(0x020375f2) != 2 || !gameLocked())
    return false;
  unsigned save = c->word(0x03005d8c), pc = c->word(0x03000e48);
  if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0x2e60 ||
      c->half(save + 4) != 0x050a || c->word(0x02037318) != 0x08426f48)
    return false;
  unsigned man = save + 0x2e28, kind = c->byte(man);
  *s = (MauvilleState){.mode = MauvilleTurn, .held = c->half(0x030022ec) != 0};
  memset(rows, 0, 9 * sizeof *rows);
  // The same Easy Chat entry point is shared by many scripts. Only bridge
  // this caller's setup and map reload. EasyChat owns its entire input task.
  if (kind == 0 && pc == 0x08271e83 && c->word(0x03000e4c) == 0x0828e11d &&
      c->half(0x020375e0) == 6) {
    unsigned cb = c->word(0x030022c4);
    if (cb == 0x08085e5d) {
      s->mode = MauvilleReturn;
      s->fade = (c->half(0x02037fd8) >> 6) & 31;
      return s->fade <= 16;
    }
    return (cb == 0x0811a279 && task(c, 0x0811a2c1)) || cb == 0x080861b1 ||
           cb == 0x080860f5;
  }
  if (regionMap() != 0x050a)
    return false;
  if (!kind && (pc == 0x0828e0d2 || pc == 0x0828e13d)) {
    // 08120944 ends before the script's pause. Its printer and final
    // words remain on screen until the next dialogue replaces them.
    if (c->word(printer + 16) != 0x081206fd || c->byte(printer + 27) != 1 ||
        c->word(0x03000e44) != 0x08099d95 || c->word(0x0600fb80) != 0xf203f201)
      return false;
    s->mode = MauvilleSong;
    s->performing = task(c, 0x08120945) != 0;
    // 08099d94 counts down the delay operand following each special.
    unsigned delay = c->half(0x020375c8);
    unsigned pause = c->byte(pc - 2) | (c->byte(pc - 1) << 8);
    if (delay > pause || (s->performing && delay != pause))
      return false;
    unsigned end = c->word(printer);
    if (!s->performing &&
        (end <= message || end > message + 128 || c->byte(end) != 255))
      return false;
    return printed(c, s);
  }
  if (kind == 3 && pc == 0x0829018d)
    return legends(c, man, s, rows);
  if (kind != 2)
    return false;
  if (pc == 0x0828e51a)
    return task(c, 0x08133c49) != 0;
  if (pc == 0x0828e51b)
    return offers(c, man, s, rows);
  if (pc != 0x0828e590)
    return false;
  if (task(c, 0x08127089))
    return groups(c, s, rows);
  unsigned t = task(c, 0x0812764d);
  if (t)
    return items(c, t, s, rows);
  if (task(c, 0x08121f3d) && c->word(0x0300117c) == 0x08127181) {
    if (!c->byte(printer + 27))
      return true;
    s->mode = MauvilleNotice;
    s->ready = c->byte(printer + 28) == 1;
    return printed(c, s);
  }
  return task(c, 0x08127209) || task(c, 0x08127621);
}
