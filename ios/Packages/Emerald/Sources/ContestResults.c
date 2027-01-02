#include "ContestResults.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyName.h"
#include <stdio.h>

// BPEE 1.0. Results initialization resets tasks, creates the director first
// (080f5b82) and installs a second task at 080f5ba0. The score arrays survive
// both sides of this screen and do not by themselves identify it.
enum {
  director = 0x03005e00,
  opening = 0x080f5ce5,
  announce = 0x080f5f75,
  preliminary = 0x080f6059,
  interlude = 0x080f60f1,
  appeal = 0x080f616d,
  standings = 0x080f6205,
  victory = 0x080f6405,
  waitA = 0x080f66b5,
  leave = 0x080f671d,
  finish = 0x080f67c5,
  fade = 0x080f6821
};

static bool work(unsigned p, unsigned size) {
  return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

static bool label(const GameReadPort *g, unsigned list, unsigned index,
                  char *out) {
  unsigned actions = g->word(0x0858b760 + 8 * list);
  return menuText(g, g->word(actions + index * 8), 32, out, 32);
}

bool contestResultsRead(ContestResultsFrame *out, ContestResultsRow rows[4]) {
  const GameReadPort *g = gameReadFrame();
  if (!g || !g->advanced || !out || !rows || !emeraldCrcIsEN0(g))
    return false;
  unsigned cb = g->word(0x030022c4);
  if ((cb != 0x080f5b01 && cb != 0x080f5c01) || g->byte(0x02039f2a) ||
      g->byte(0x02039f25) != 3)
    return false;

  unsigned task = opening, step = 0, state = 0, scores = 0, revealed = 0;
  if (cb == 0x080f5c01) {
    if (!g->byte(director + 4) || !g->byte(director + 44) ||
        g->word(director + 40) != 0x080f68b5)
      return false;
    task = g->word(director);
    step = g->half(director + 8);
    // Allocated at 080f7df4, released in the return-to-field callback switch.
    unsigned resources = g->word(0x0203a034);
    if (!work(resources, 32))
      return false;
    state = g->word(resources);
    scores = g->word(resources + 4);
    if (!work(state, 24) || !work(scores, 80))
      return false;
    revealed = g->byte(state + 5); // 080f748c, one increment per rank tile
    if (revealed > 4)
      return false;
  }

  unsigned category = g->half(0x02039f2c), rank = g->half(0x02039f2e);
  *out =
      (ContestResultsFrame){.frame = g->frame, .held = g->half(0x030022ec) & 1};
  if (category >= 5 || rank >= 4 || !label(g, 4, category, out->category) ||
      !label(g, 82, rank, out->rank))
    return false;

  unsigned message = 0;
  switch (task) {
  case opening:
    break;
  case announce:
    message = step >= 4 ? 0x085ed1d0 : 0x085ed1b8;
    break;
  case preliminary:
    message = 0x085ed1d0;
    break;
  case interlude:
  case appeal:
    out->preliminaryDone = true;
    if (task == appeal || step >= 1)
      message = 0x085ed1e9;
    break;
  case standings:
  case victory:
  case waitA:
  case leave:
  case finish:
  case fade:
    out->preliminaryDone = out->scored = true;
    out->victory = task != standings || step >= 5;
    out->waiting = task == waitA;
    // Winner window opens and closes around scanline 80 (080f65ba,
    // 080f6644). Its half-height drives the light, independent of FPS.
    if (task == victory) {
      unsigned bounds = g->half(0x02022e26);
      int top = bounds >> 8, bottom = bounds & 255;
      if (top + bottom == 160 && top >= 48 && top <= 80)
        out->spotlight = 80 - top;
    }
    break;
  default:
    return false;
  }
  if (message && !menuText(g, message, 32, out->message, sizeof out->message))
    return false;

  unsigned seen = 0;
  for (unsigned i = 0; i < 4; ++i) {
    unsigned mon = 0x02039e00 + 64 * i, place = g->byte(0x02039f20 + i);
    ContestResultsRow *r = &rows[i];
    *r = (ContestResultsRow){.species = g->half(mon)};
    if (place >= 4 || (seen & (1u << place)) || !r->species ||
        r->species > 411 || !readPartyName(g, mon + 2, 10, r->name) ||
        !readPartyName(g, mon + 13, 7, r->trainer))
      return false;
    seen |= 1u << place;
    // 080f7ca8 animates this signed counter in both directions. The
    // cartridge already weights appeal at 080dbcee and resolves ties.
    if (state)
      r->gauge = (int16_t)g->half(state + 12 + 2 * i);
    // 080f79e6/080f7a02 store the two symbol counts per entrant.
    // 080f6092/080f61a6 advance data[2] once per highlighted column.
    if (scores && !out->scored) {
      unsigned detail = scores + 20 * i;
      r->marks = g->byte(detail + (out->preliminaryDone ? 18 : 17));
      if (r->marks > 10)
        return false;
      r->penalty = out->preliminaryDone && g->byte(detail + 16);
      if (task == preliminary || task == appeal) {
        int column = g->half(director + 12);
        r->lit = column < r->marks ? column : r->marks;
      }
    }
    if (out->preliminaryDone)
      r->preliminary = (int16_t)g->half(0x02039f00 + 2 * i);
    if (out->scored) {
      r->appeal = (int16_t)g->half(0x02039f18 + 2 * i);
      r->total = (int16_t)g->half(0x02039f08 + 2 * i);
      if (place >= 4 - revealed)
        r->place = place + 1;
    }
    if (out->victory && place == 0) {
      // 080f638e expands two placeholders onto the task's stack.
      char join[12], end[16];
      if (revealed != 4 ||
          !menuTextUntil(g, 0x085ed1fc, 4, join, sizeof join, 0xfd) ||
          !menuText(g, 0x085ed201, 12, end, sizeof end))
        return false;
      snprintf(out->message, sizeof out->message, "%s%s%s%s", r->trainer, join,
               r->name, end);
    }
  }
  return true;
}
