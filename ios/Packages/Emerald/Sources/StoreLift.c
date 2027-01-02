#include "Game.h"
#include "EmeraldVersion.h"
#include "BagText.h"

static unsigned task(const GameReadPort *g, unsigned callback) {
  for (unsigned p = 0x03005e00; p < 0x03006080; p += 40)
    if (g->byte(p + 4) == 1 && g->word(p) == callback)
      return p;
  return 0;
}

// BPEE Lilycove attendant. VAR_0x8005 holds the floor display index,
// 4 through 8. The script's multichoicedefault branches run in reverse
// floor order, as do the first five actions in list 57.
bool storeLiftRead(StoreLiftState *s, StoreLiftRow rows[6]) {
  const GameReadPort *g = gameReadFrame();
  if (!s || !rows || !g || !g->advanced || !emeraldCrcIsEN0(g) ||
      g->word(0x030022c4) != 0x08085e5d || !gameLocked() ||
      regionMap() != 0x160d || (g->half(0x04000000) & 0x187) != 0x100 ||
      g->half(0x04000008) != 0x1f08 || (g->byte(0x02037fdb) & 128))
    return false;

  unsigned pc = g->word(0x03000e48), from = g->half(0x020375e2);
  if (from < 4 || from > 8)
    return false;
  *s = (StoreLiftState){.origin = 8 - from, .destination = -1, .cursor = -1};
  if (pc == 0x082207f8) {
    // Motor is shared with Battle Tower. Special 0x114 waits here while
    // VAR_0x8006 and the outgoing dynamic warp describe the new stop.
    unsigned motor = task(g, 0x08139af5), to = g->half(0x020375e4);
    if (!motor || to < 4 || to > 8 || from == to ||
        g->half(g->word(0x03005d8c) + 20) != ((to + 12) << 8 | 13))
      return false;
    unsigned tick = g->half(motor + 12), total = g->half(motor + 18);
    if (!total || tick >= total || g->half(motor + 20) != (to < from))
      return false;
    s->destination = 8 - to;
    s->progress = (float)tick / total;
  } else {
    const unsigned bg = 0x0600f800, printer = 0x020201b0;
    if (g->word(0x02020010) != 0x08011500 ||
        g->word(0x02020014) != 0x00080f04 || g->word(bg + 40) != 0xe215e214 ||
        g->half(bg + 5 * 64 + 58) != 0xe21c ||
        !emeraldPrinterText(s->message, sizeof s->message))
      return false;
    bool message = g->word(bg + 14 * 64) == 0xf203f201 &&
                   g->word(bg + 15 * 64 + 4) == 0xf195f194 &&
                   g->word(bg + 19 * 64) == 0xfa03fa01;
    if (pc == 0x08220642) {
      bool printing = g->byte(printer + 27);
      if (g->byte(0x0202001c) != 255 || (printing && !task(g, 0x08098155)) ||
          (!message && (!printing || s->message[0])))
        return false;
      s->advance = printing && g->byte(printer + 28) == 2;
    } else {
      unsigned multi = task(g, 0x080e2059);
      if (!message || g->byte(printer + 27) ||
          pc != 0x0822068f + 12 * s->origin || g->byte(pc - 6) != 0x70 ||
          g->byte(pc - 3) != 57 || g->byte(pc - 2) != s->origin ||
          g->half(0x020375f0) != 255 || g->word(0x0202001c) != 0x05010100 ||
          g->word(0x02020020) != 0x00640f0c || g->half(0x0203cd94) != 0x0205 ||
          g->byte(0x0203cd92) > 5)
        return false;
      // Task_HandleMultichoiceInput decrements its delay while BG0 uploads.
      // Keep the question visible, but don't route touches into that wait.
      if (!multi) {
        // A core frame can end between allocation and task creation.
        if (g->half(bg) == 0xe214 || g->byte(0x0203cd92) != s->origin)
          return false;
      } else if (g->word(multi + 20) != 0x00390002) {
        return false;
      } else if (!g->byte(0x02039f90)) {
        if (g->word(bg) != 0xe215e214 || g->half(bg + 13 * 64 + 12) != 0xe21c)
          return false;
        s->cursor = g->byte(0x0203cd92);
      }
    }
  }

  unsigned entry = 0x0858b760 + 57 * 8, actions = g->word(entry);
  if (g->word(entry + 4) != 6 || actions < 0x08000000 || actions > 0x08ffffd0)
    return false;
  for (unsigned i = 0; i < 6; i++) {
    unsigned p = g->word(actions + 8 * i);
    if (p < 0x08000000 || p > 0x08ffffe0 ||
        !menuText(g, p, 32, rows[i].name, sizeof rows[i].name))
      return false;
  }
  return true;
}
