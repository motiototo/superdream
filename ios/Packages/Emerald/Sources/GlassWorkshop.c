#include "Game.h"
#include "EmeraldVersion.h"
#include "BagText.h"

enum { exchange = 0x0826edb5, tasks = 0x03005e00, window = 0x02020010 };

// Script operands are packed. Unaligned CPU loads rotate on the GBA.
static unsigned script16(const GameReadPort *g, unsigned p) {
  return g->byte(p) | g->byte(p + 1) << 8;
}

static unsigned script32(const GameReadPort *g, unsigned p) {
  return script16(g, p) | script16(g, p + 2) << 16;
}

// The switch after waitstate compares VAR_8000 with each list ID. Each
// arm buffers an item (or decoration) then sets VAR_800A to its ash cost.
static int price(const GameReadPort *g, unsigned index) {
  unsigned branch = exchange + 5 + 11 * index;
  if (g->byte(branch) != 0x21 || script16(g, branch + 1) != 0x8000 ||
      script16(g, branch + 3) != index || script16(g, branch + 5) != 0x0106)
    return 0;
  unsigned arm = script32(g, branch + 7);
  if (arm < 0x0826ee1e || arm > 0x0826ef8b)
    return 0;
  if (script32(g, arm) == 0x01800916)
    arm += 5;
  if (g->byte(arm + 9) != 0x16 || script16(g, arm + 10) != 0x800a ||
      g->byte(arm + 14) != 0x21 || script16(g, arm + 15) != 0x4048)
    return 0;
  unsigned cost = script16(g, arm + 12);
  return cost == script16(g, arm + 17) ? (int)cost : 0;
}

static bool list(const GameReadPort *g, unsigned owner, GlassState *s,
                 GlassRow *rows) {
  // Special 1be, list 1. The controller publishes the child task ID
  // after setup. Until then the window exists but input isn't live.
  if (g->word(owner + 8) != 0x00080005 || g->half(owner + 30) != 1 ||
      g->half(owner + 34) != 1 || g->word(window) != 0x0a010100 ||
      g->word(window + 4) != 0x00640f0a)
    return false;
  unsigned child = 0;
  if (g->word(owner) == 0x0813a4ed) {
    unsigned id = g->half(owner + 36);
    if (id >= 16)
      return false;
    child = tasks + 40 * id;
    s->ready = true;
  } else {
    for (unsigned p = tasks; p < tasks + 640; p += 40)
      if (g->byte(p + 4) && g->word(p) == 0x081ae459)
        child = p;
  }
  if (!child || !g->byte(child + 4) || g->word(child) != 0x081ae459 ||
      g->word(child + 12) != 0x0813a46d || g->word(child + 20) != 0x00050008 ||
      g->byte(child + 24) != 1)
    return false;
  unsigned items = g->word(child + 8), first = g->half(child + 32),
           cursor = g->half(child + 34);
  if (items < 0x02000000 || items > 0x0203ffc0 || (items & 3) || first > 3 ||
      cursor >= 5)
    return false;
  for (unsigned i = 0; i < 8; ++i) {
    unsigned p = items + 8 * i, label = g->word(p);
    if (g->word(p + 4) != i || label < 0x08000000 || label > 0x08ffffe0 ||
        !menuText(g, label, 32, rows[i].name, sizeof rows[i].name))
      return false;
    rows[i].cost = i == 7 ? 0 : price(g, i);
    if (i != 7 && !rows[i].cost)
      return false;
  }
  s->cursor = first + cursor;
  return emeraldPrinterText(s->message, sizeof s->message);
}

bool glassRead(GlassState *s, GlassRow rows[8]) {
  const GameReadPort *g = gameReadFrame();
  if (!s || !rows || !g || !g->advanced || !emeraldCrcIsEN0(g) ||
      g->half(0x020375f2) != 1 || !gameLocked() || regionMap() != 30)
    return false;
  unsigned save = g->word(0x03005d8c), pc = g->word(0x03000e48);
  if ((save & 3) || save < 0x02000000 || save > 0x0203e000)
    return false;
  *s = (GlassState){.ash = g->half(save + 0x142c), .cursor = -1};
  if (s->ash > 9999)
    return false;
  // The worker closes the message, fades out, waits and fades back in.
  // VAR_40BE holds the pending order until the handoff script resumes.
  if (pc == 0x0826f01a || pc == 0x0826f020 || pc == 0x0826f022) {
    unsigned order = g->half(save + 0x1518);
    s->heat = (g->half(0x02037fd8) >> 6) & 31;
    return order >= 10 && order <= 16 && s->heat <= 16 &&
           menuText(g, 0x02021cc4, 32, s->message, sizeof s->message);
  }
  if (pc != exchange || script32(g, pc - 4) != 0x2701be25)
    return false;
  // One VBlank between removing the list and resuming the script.
  // Only its frame and the printer remain. Never accept another tap.
  if (!g->byte(0x03000e38)) {
    s->heat = -1;
    return g->byte(window) == 0xff && g->word(0x0600f800) == 0xe215e214 &&
           g->half(0x0600fad6) == 0xe21c &&
           emeraldPrinterText(s->message, sizeof s->message);
  }
  for (unsigned p = tasks; p < tasks + 640; p += 40)
    if (g->byte(p + 4) &&
        (g->word(p) == 0x0813a4ed || g->word(p) == 0x0813a2dd))
      return list(g, p, s, rows);
  return false;
}
