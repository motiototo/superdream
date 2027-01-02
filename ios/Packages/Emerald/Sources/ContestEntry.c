#include "BagText.h"
#include "EmeraldVersion.h"
#include "Game.h"
#include "GameRead.h"
#include "PartyName.h"
#include "PartyRoster.h"

enum {
  script = 0x03000e40,
  windows = 0x02020004,
  printer = 0x020201b0,
  message = 0x02021fc4,
  selection = 0x0203cd90,
  party = 0x0203cec4,
  contestants = 0x02039e00,
  category = 0x02039f2c,
  rank = 0x02039f2e
};

static unsigned task(const GameReadPort *g, unsigned fn) {
  for (unsigned p = 0x03005e00; p < 0x03006080; p += 40)
    if (g->byte(p + 4) == 1 && g->word(p) == fn)
      return p;
  return 0;
}

static bool label(const GameReadPort *g, unsigned list, unsigned index,
                  char *dst, size_t n) {
  unsigned entry = 0x0858b760 + 8 * list, actions = g->word(entry);
  if (index >= g->word(entry + 4) || actions < 0x08000000 ||
      actions > 0x08ffffc0)
    return false;
  unsigned text = g->word(actions + 8 * index);
  return text >= 0x08000000 && text <= 0x08ffffe0 &&
         menuText(g, text, 32, dst, n);
}

// Only the receptionist's four multichoice instructions, including the Info
// submenu. The link desk uses the same menu engine and can leave the same
// strings behind.
static bool desk(const GameReadPort *g, unsigned pc, ContestEntryState *s,
                 ContestEntryRow *rows) {
  unsigned list, width;
  switch (pc) {
  case 0x08279d65:
    s->phase = ContestDesk;
    list = 2;
    width = 5;
    break;
  case 0x08279da2:
    s->phase = ContestInfo;
    list = 3;
    width = 14;
    break;
  case 0x08279e6d:
    s->phase = ContestRank;
    list = 82;
    width = 10;
    break;
  case 0x08279eec:
    s->phase = ContestCategory;
    list = 4;
    width = 14;
    break;
  default:
    return false;
  }
  unsigned count = g->word(0x0858b764 + 8 * list), win = windows + 12;
  if (count < 3 || count > 6 || g->byte(pc - 5) != 0x6f ||
      g->byte(pc - 2) != list || !task(g, 0x080e2059) ||
      g->word(win) != (0x10100 | width << 24) ||
      g->byte(win + 4) != 2 * count || g->half(0x0600f800) != 0xe214 ||
      g->half(0x0600f800 + 64 * (2 * count + 1) + 2 * (width + 1)) != 0xe21c ||
      g->byte(selection + 4) != count - 1 || g->byte(selection + 5) != 1 ||
      g->byte(selection + 2) >= count || g->byte(printer + 27))
    return false;
  s->count = count;
  s->cursor = g->byte(selection + 2);
  for (unsigned i = 0; i < count; ++i)
    if (!label(g, list, i, rows[i].name, sizeof rows[i].name))
      return false;
  return menuText(g, message, 128, s->prompt, sizeof s->prompt);
}

// Both the portrait caption and the party question are simple single-page
// printers. Never expose unprinted glyphs from the expanded string buffer.
static bool prefix(const GameReadPort *g, unsigned win, char *out) {
  unsigned p = printer + 36 * win, end = g->word(p);
  if (g->byte(p + 4) != win || g->byte(p + 5) != 1 || end < message ||
      end > message + 100)
    return false;
  for (unsigned a = message; a < end; ++a) {
    unsigned ch = g->byte(a);
    if (ch == 255)
      return a + 1 == end;
    if (ch == 0xfe)
      *out++ = '\n';
    else if (ch == 0xf0)
      *out++ = ':';
    else {
      if (!readPartyName(g, a, 1, out))
        return false;
      out += strlen(out);
    }
  }
  return true;
}

// Read the actual Party window's eligibility stamp. In the English font
// the two stamps end 21 pixels apart. Reject empty or unfinished boxes.
// This also handles eggs and higher ranks without guessing ribbon rules.
static bool member(const GameReadPort *g, unsigned i, ContestEntryRow *row) {
  unsigned win = windows + 12 * i, tiles = g->word(win + 8),
           width = i ? 18 : 10;
  if (g->byte(win + 3) != width || g->byte(win + 4) != (i ? 3 : 7) ||
      tiles < 0x02000000 || tiles > 0x02040000 - 2240)
    return false;
  unsigned y = i ? 8 : 40, right = 0;
  for (unsigned x = i ? 76 : 12; x < width * 8; ++x) {
    unsigned a = tiles + 32 * (width * (y / 8) + x / 8) + (x % 8) / 2;
    unsigned ink = (g->byte(a) >> (4 * (x % 2))) & 15;
    if (ink == 2 || ink == 3)
      right = x;
  }
  unsigned able = i ? 100 : 31;
  if (right != able && right != able + 21)
    return false;
  unsigned mark = g->word(0x08615b64 + 4 * (right == able ? 5 : 6));
  if (mark < 0x08000000 || mark > 0x08fffff0 ||
      !menuText(g, mark, 16, row->detail, sizeof row->detail))
    return false;
  unsigned mon = 0x020244ec + 100 * i, species;
  if ((g->byte(mon + 19) & 7) == 6) {
    row->species = 412;
    return menuText(g, 0x085e8264, 4, row->name, sizeof row->name);
  }
  if (growthData(g, mon, &species) < 0 || !species || species > 411)
    return false;
  row->species = species;
  row->level = g->byte(mon + 84);
  return row->level && row->level <= 100 &&
         readPartyName(g, mon + 8, 10, row->name);
}

static bool picker(const GameReadPort *g, ContestEntryState *s,
                   ContestEntryRow *rows) {
  if (g->word(party + 4) != 0x081b9471 || g->byte(party + 12) != 2 ||
      g->byte(party + 15) != 11)
    return false;
  // The exit task survives the palette's active bit by one fully dark
  // frame. Keep the ink shaded until the task releases the picker.
  bool leaving = task(g, 0x081b12f9) != 0;
  s->fading = leaving || (g->byte(0x02037fdb) & 128) != 0;
  if (s->fading)
    s->shade = (g->half(0x02037fd8) >> 6) & 31;
  // Declining cancellation replaces window 8 (Yes/No) with the roster
  // prompt before the next dispatch changes the task. Window 6's printer
  // still points past the end of the newly expanded message that frame.
  bool choice = task(g, 0x081b1709) != 0;
  bool resumed = choice && g->word(windows + 8 * 12) == 0x15110102;
  if (task(g, 0x081b16d5) || (choice && !resumed)) {
    if (!prefix(g, 6, s->prompt))
      return false;
    s->phase = ContestCancelPrint;
    if (!choice)
      return true;
    s->phase = ContestCancel;
    s->count = 2;
    s->cursor = g->byte(selection + 2);
    return s->cursor < 2 && g->byte(selection + 4) == 1 &&
           g->byte(selection + 5) == 8 &&
           menuText(g, 0x085eae62, 4, rows[0].name, sizeof rows[0].name) &&
           menuText(g, 0x085eae66, 4, rows[1].name, sizeof rows[1].name);
  }
  unsigned count = g->byte(0x020244e9), slot = g->byte(party + 13);
  if ((!task(g, 0x081b1371) && !resumed && !leaving) || !count || count > 6 ||
      (slot >= count && slot != 7))
    return false;
  s->phase = ContestParty;
  s->count = count + 1;
  s->cursor = slot == 7 ? count : slot;
  for (unsigned i = 0; i < count; ++i)
    if (!member(g, i, &rows[i]))
      return false;
  return label(g, 3, 3, rows[count].name, sizeof rows[count].name) &&
         menuText(g, message, 128, s->prompt, sizeof s->prompt);
}

static bool entrant(const GameReadPort *g, unsigned index,
                    ContestEntryRow *row) {
  unsigned p = contestants + 64 * index;
  row->species = g->half(p);
  return row->species && row->species <= 411 &&
         readPartyName(g, p + 2, 10, row->name) &&
         readPartyName(g, p + 13, 7, row->detail);
}

static bool showcase(const GameReadPort *g, ContestEntryState *s,
                     ContestEntryRow *rows) {
  unsigned t = task(g, 0x080f8ee9), index = g->half(0x020375e4);
  if (!t || index >= 4 || g->word(windows + 12) != 0x08040b00 ||
      g->byte(windows + 16) != 8 || g->half(t + 18) != 1 ||
      !entrant(g, index, rows) || g->half(t + 10) != rows->species ||
      !prefix(g, 0, s->prompt))
    return false;
  s->phase = ContestShow;
  s->cursor = index;
  s->count = 1;
  // The audience emotes overlap and retire independently. Keep even the
  // final entrant's completely quiet reception when no hearts appeared.
  for (unsigned i = 0; i < 64; ++i) {
    unsigned obj = 0x02020630 + 68 * i;
    if ((g->byte(obj + 62) & 5) == 1 && g->word(obj + 28) == 0x080b4725 &&
        g->word(obj + 16) == 0x082ec6a8)
      ++s->hearts;
  }
  return true;
}

// The hall script calls introductions, voting and the second-stage announcement
// in order. Use active return addresses, never unused stack entries. Release
// before the special at 0827a837. Appeals owns all non-field contest callbacks,
// including 080f83d1 / 080d7b25 / 080d823d and subsequent final standings.
static bool hall(const GameReadPort *g, unsigned save, ContestEntryState *s,
                 ContestEntryRow *rows) {
  unsigned depth = g->byte(script), caller = g->word(script + 16);
  if (depth < 3 || depth > 20 || g->word(script + 12) != 0x0823b82e ||
      g->byte(0x02039f25) != 3 || g->half(save + 0x139c + 2 * 0x88) == 5)
    return false;
  unsigned scene = g->word(script + 20);
  if (caller == 0x08279fce && (scene == 0x0827a0ff || scene == 0x0827a104 ||
                               scene == 0x0827a109 || scene == 0x0827a10e))
    return showcase(g, s, rows);

  if (caller == 0x08279fce && scene == 0x0827a12d) {
    s->phase = ContestVote;
    // VAR_0x4001 belongs to the crowd animation only inside this call.
    if (depth >= 4 && g->word(script + 24) == 0x0827a243)
      s->ballot = g->half(save + 0x139e);
  } else if (caller == 0x08279fd3 && scene == 0x0827a816) {
    s->phase = ContestResult;
  } else
    return false;

  FieldDialogue dialog;
  if (!fieldDialogueRead(&dialog, s->prompt, sizeof s->prompt) ||
      dialog.choice != -1)
    return false;
  // The timed voting message ends with no key wait. The generic message
  // printer also reports idle after EOS while the audience is moving.
  s->waiting = dialog.waiting && (g->word(script + 8) == 0x08271330 ||
                                  g->word(script + 8) == 0x08271331);
  s->count = 4;
  for (unsigned i = 0; i < 4; ++i)
    if (!entrant(g, i, &rows[i]))
      return false;
  return true;
}

bool contestEntryRead(ContestEntryState *s, ContestEntryRow rows[7]) {
  const GameReadPort *g = gameReadFrame();
  if (!g || !s || !rows)
    return false;
  unsigned cb = g->word(0x030022c4);
  if ((cb != 0x08085e5d && cb != 0x081b01b1) || !g->byte(0x03000f2c) ||
      g->byte(0x03003124) || !emeraldHeaderIsBPEE0(g))
    return false;
  unsigned save = g->word(0x03005d8c), pc = g->word(script + 8);
  if ((save & 3) || save < 0x02000000 || save > 0x0203e000)
    return false;
  unsigned map = g->half(save + 4);
  if (map != 0x040d && ((map & 255) != 25 || map >> 8 < 35 || map >> 8 > 39))
    return false;
  *s = (ContestEntryState){.frame = g->frame};
  memset(rows, 0, 7 * sizeof(*rows));
  if (map == 0x040d) {
    if (!g->byte(script) || g->word(script + 12) != 0x0821a56c)
      return false;
    if (cb == 0x08085e5d)
      return desk(g, pc, s, rows);
    if (pc != 0x08279e1c || !picker(g, s, rows))
      return false;
  } else if (cb != 0x08085e5d || !hall(g, save, s, rows))
    return false;

  unsigned c = g->half(category), r = g->half(rank);
  return c < 5 && r < 4 && label(g, 4, c, s->category, sizeof s->category) &&
         label(g, 82, r, s->rank, sizeof s->rank);
}
