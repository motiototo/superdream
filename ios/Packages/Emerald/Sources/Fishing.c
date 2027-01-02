#include "Fishing.h"
#include "EmeraldVersion.h"
#include "BagText.h"

// English BPEE. The registered shortcut and Bag Use both create the same
// field task. Its data[15] chooses the rod even with another item registered.
static unsigned fieldTask(const GameReadPort *g, unsigned function) {
  if (!g || !emeraldCrcIsEN0(g) || g->word(0x030022c4) != 0x08085e5d)
    return 0;
  for (unsigned t = 0x03005e00; t < 0x03006080; t += 40)
    if (g->byte(t + 4) == 1 && g->word(t) == function)
      return t + 8;
  return 0;
}

// Only consulted after the fishing task releases a landed catch. The battle
// starter precedes the usual battle-pan callback by one or more field frames.
bool fishingBattleStart(void) {
  return fieldTask(gameReadFrame(), 0x080b05f1) != 0;
}

static bool result(const GameReadPort *g, FishingFrame *f) {
  // The result printer runs directly from ROM. Unlike the instant bite
  // message it pauses at FC 09. Follow the cursor through that wait.
  unsigned cursor = g->word(0x020201b0);
  unsigned start = f->step == 10 ? g->word(0x0808cca4) : g->word(0x0808ce00);
  if (f->step != 10 && cursor >= g->word(0x0808ce70))
    start = g->word(0x0808ce70);
  if (cursor < start || cursor - start > 32 ||
      !menuTextUntil(g, start, 32, f->message, sizeof(f->message), 0xfc))
    return false;
  size_t n = 0;
  for (unsigned i = start; i < cursor && g->byte(i) != 0xfc; ++i) {
    if (!f->message[n])
      return false;
    do {
      ++n;
    } while ((f->message[n] & 0xc0) == 0x80);
  }
  f->message[n] = 0;
  f->printed = cursor - start;
  f->waiting = g->byte(0x020201cc) == 1;
  return true;
}

bool fishingRead(FishingFrame *out) {
  if (!out)
    return false;
  *out = (FishingFrame){0};
  const GameReadPort *g = gameReadFrame();
  unsigned d = fieldTask(g, 0x0808c8c1);
  if (!d)
    return false;
  unsigned index = g->byte(0x02037594), slot = g->byte(0x02037595);
  unsigned o = 0x02037350 + 36 * index;
  if (index >= 16 || slot >= 64 || !(g->byte(o) & 1) ||
      g->byte(o + 4) != slot || g->byte(o + 8) != 255 || !(g->byte(o + 2) & 1))
    return false;

  unsigned rod = g->half(d + 30), saved = g->half(d + 28);
  unsigned step = g->half(d), costume = g->byte(o + 5);
  if (rod > 2 || step < 2 || step > 15 || step == 11 || step == 13)
    return false;
  bool mounted = (g->byte(0x02037590) & 8) != 0;
  if (saved != (mounted ? 2 : 0) && saved != (mounted ? 92 : 89))
    return false;
  bool restored = step == 15 || (step == 10 && g->half(d + 2) != 0);
  if (costume != (restored ? saved : (saved >= 89 ? 138 : 137)))
    return false;

  FishingFrame f = {.step = step,
                    .timer = g->half(d + 2),
                    .dots = g->half(d + 4),
                    .pulls = g->half(d + 24),
                    .limit = g->half(g->word(0x0808cbd8) + 2 * rod),
                    .mounted = mounted,
                    .costume = costume};
  if (mounted) {
    unsigned mon =
        g->half(0x0203ccee); // same last field partner as fieldSurfRead
    if (mon <= 411 && (mon <= 251 || mon >= 277))
      f.partner = mon;
  }
  if (!menuText(g, 0x085839a0 + 44 * (262 + rod), 14, f.rod, sizeof(f.rod)))
    return false;
  if (step == 7 &&
      !menuText(g, g->word(0x0808cba0), 24, f.message, sizeof(f.message)))
    return false;
  if (step == 14) {
    unsigned sprite = 0x02020630 + 68 * slot;
    f.retract = 4 * g->byte(sprite + 43) + 3 - (g->byte(sprite + 44) & 63);
  }
  if ((step == 15 || (step == 10 && !restored)) && !result(g, &f))
    return false;
  *out = f;
  return true;
}

// Bag's fade task is shared by field items. Its continuation must be the
// rod function installed by the item handler (literal at 080fd448).
bool fishingBagReturn(void) {
  const GameReadPort *g = gameReadFrame();
  if (!g || g->word(0x0203a0f4) != 0x080fd469 || !fieldTask(g, 0x080fd13d))
    return false;
  unsigned item = g->half(0x0203ce7c);
  return item >= 262 && item <= 264;
}
