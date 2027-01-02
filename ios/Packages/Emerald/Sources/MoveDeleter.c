#include "MoveDeleter.h"
#include "EmeraldVersion.h"
#include "GameRead.h"
#include "PartyName.h"

// BPEE 1.0. Script continuations after the roster wait and the zero-offer
// Summary special. The field printer owns all questions and outcomes.
enum {
  roster = 0x0821ea47,
  fadeToMoves = 0x0821ea78,
  moves = 0x0821ea7d,
  field = 0x08085e5d,
  resume = 0x080860c9,
  reload = 0x080860f5,
  loadParty = 0x081b01e1,
  returnParty = 0x081b9391,
  loadSummary = 0x081bfae5,
  summary = 0x081bfab5,
  selectMove = 0x081c174d,
  party = 0x020244ec
};

static bool scriptParty(const GameReadPort *g) {
  return g->word(0x0203cec8) == returnParty && g->byte(0x0203ced0) == 3 &&
         g->byte(0x0203ced3) == 11;
}

static unsigned service(const GameReadPort *g, unsigned cb) {
  if (!g->advanced || !emeraldCrcIsEN0(g) || !g->byte(0x03000f2c))
    return 0;
  unsigned save = g->word(0x03005d8c);
  // During reload the save blocks relocate. The paused PC and the
  // still-loaded House2 layout survive that copy.
  if (cb == reload) {
    if (g->word(0x02037318) != 0x08426e2c || g->word(0x0203731c) != 0x08531ee0)
      return 0;
  } else if (save < 0x02000000 || save > 0x0203e000 || (save & 3) ||
             g->half(save + 4) != 0x0b0d)
    return 0;
  return g->word(0x03000e48);
}

bool moveDeleterField(void) {
  const GameReadPort *g = gameReadFrame();
  if (!g || g->word(0x030022c4) != field)
    return false;
  unsigned pc = service(g, field);
  return pc == roster || pc == fadeToMoves || pc == moves;
}

// The existing party HUD owns the interactive roster. Suppress the video
// only alongside its decoded page, including the closing fade.
bool moveDeleterParty(void) {
  const GameReadPort *g = gameReadFrame();
  return g && g->word(0x030022c4) == 0x081b01b1 &&
         service(g, 0x081b01b1) == roster && scriptParty(g);
}

static bool selectionTask(const GameReadPort *g, bool *ready) {
  for (unsigned i = 0; i < 16; ++i) {
    unsigned t = 0x03005e00 + 40 * i;
    if (g->byte(t + 4) != 1)
      continue;
    switch (g->word(t)) {
    case selectMove:
      *ready = !(g->byte(0x02037fdb) & 128);
      return true;
    case 0x081c171d:
    case 0x081c0485: // Enter / leave.
      return true;
    case 0x081c0b8d:
    case 0x081c0c69:
    case 0x081c0cc5:
    case 0x081c0d45:
      return g->word(t + 36) == selectMove;
    }
  }
  return false;
}

bool moveDeleterRead(MoveDeleterState *out) {
  const GameReadPort *g = gameReadFrame();
  if (!g || !out)
    return false;
  unsigned cb = g->word(0x030022c4);
  if (cb != loadParty && cb != returnParty && cb != resume && cb != reload &&
      cb != loadSummary && cb != summary)
    return false;
  unsigned pc = service(g, cb);
  if (pc != roster && pc != moves)
    return false;
  if (cb == loadParty || cb == returnParty) {
    if (pc != roster || !scriptParty(g))
      return false;
  } else if (cb == summary || cb == loadSummary) {
    if (pc != moves)
      return false;
  }
  // Only the cartridge's non-interactive loaders between faded pages.
  if (cb != summary) {
    *out = (MoveDeleterState){.loading = true};
    return true;
  }

  unsigned p = g->word(0x0203cf1c);
  if (p < 0x02000000 || p > 0x0203be00 || (p & 3) || g->word(p) != party ||
      g->word(p + 4) != resume || g->byte(p + 0x40bc) != 3 ||
      g->half(p + 0x40c4))
    return false;
  unsigned slot = g->byte(p + 0x40be), count = g->byte(party - 3);
  unsigned tab = g->byte(p + 0x40c0), species = g->half(p + 0x70);
  MoveDeleterState s = {.slot = slot,
                        .species = species,
                        .level = g->byte(p + 0x75),
                        .contest = tab == 3,
                        .cursor = g->byte(p + 0x40c6),
                        .held = g->half(0x030022ec) != 0,
                        .dim = (g->half(0x02037fd8) >> 6) & 31};
  if (slot >= count || count > 6 || slot != g->half(0x020375e0) ||
      g->word(p + 12) != g->word(party + 100 * slot) ||
      g->byte(p + 0x1e) != 2 || !species || (species > 251 && species < 277) ||
      species > 411 || species != g->half(p + 0x72) || !s.level ||
      s.level > 100 || (tab != 2 && tab != 3) || s.dim > 16 ||
      !selectionTask(g, &s.ready) || !readPartyName(g, p + 0x14, 10, s.name))
    return false;

  for (int i = 0; i < 4; ++i) {
    unsigned id = g->half(p + 0x84 + 2 * i);
    if (!id)
      continue;
    if (i != s.count || id > 354)
      return false;
    s.moves[s.count++] = (LearnSlot){id, g->byte(p + 0x8c + i),
                                     (g->byte(p + 0x78) >> (2 * i)) & 3};
  }
  // Summary skips empty slots and always puts Cancel at index four.
  if (s.count < 2 || (s.cursor >= s.count && s.cursor != 4))
    return false;
  *out = s;
  return true;
}
