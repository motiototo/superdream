// English Emerald, Ranking Hall. The two specials at 081a4aa0/081a4ae8
// share one window, but run the ranking calculation anew on each page.
#include "FrontierRecords.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyName.h"

static bool inWork(unsigned p, unsigned bytes) {
  return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - bytes;
}

static unsigned stringAt(const GameReadPort *c, unsigned slot) {
  unsigned p = c->word(slot);
  return p >= 0x08000000 && p <= 0x09000000 - 40 ? p : 0;
}

static bool headings(const GameReadPort *c, FrontierRecordsState *s) {
  unsigned row = 0x08611cb0 + 8 * s->category;
  unsigned facility = stringAt(c, row), format = stringAt(c, row + 4);
  unsigned level = stringAt(c, 0x08611d00 + 4 * s->openLevel);
  unsigned metric = stringAt(c, 0x08611d08 + 4 * s->category);
  // The title format starts with the facility substitution. The score
  // format ends with a space and a substitution for the right-aligned number.
  if (!facility || !format || !level || !metric || c->half(format) != 0x02fd ||
      !menuText(c, facility, 32, s->facility, sizeof s->facility) ||
      !menuText(c, level, 24, s->level, sizeof s->level) ||
      !menuTextUntil(c, metric, 32, s->metric, sizeof s->metric, 0xfd))
    return false;
  if (c->byte(format + 2) != 0xff &&
      !menuText(c, format + 2, 24, s->format, sizeof s->format))
    return false;
  size_t n = strlen(s->metric);
  if (n && s->metric[n - 1] == ' ')
    s->metric[n - 1] = 0;
  return true;
}

static bool rankings(const GameReadPort *c, unsigned save,
                     FrontierRecordsState *s) {
  // 080e8260 builds the local entry from SaveBlock2 bests (two levels
  // per discipline). 081a47e0 merges it with the three stored rows.
  static const unsigned best[] = {0xcf0, 0xcf4, 0xcf8, 0xd14, 0xdd0,
                                  0xdde, 0xdea, 0xe08, 0xe1e};
  unsigned level = s->openLevel;
  unsigned table = save + 0x21c + (2 * s->category + level) * 48;
  unsigned scores[4], names[4];
  for (unsigned i = 0; i < 3; ++i) {
    scores[i] = c->half(table + 16 * i + 4);
    names[i] = table + 16 * i + 6;
  }
  scores[3] = c->half(save + best[s->category] + 2 * level);
  names[3] = save;
  for (unsigned i = 0; i < 3; ++i) {
    unsigned winner =
        3; // Local wins ties, then stored order. Rank before clamping.
    for (unsigned j = 0; j < 3; ++j)
      if (scores[j] > scores[winner])
        winner = j;
    if (!scores[winner])
      break;
    if (!readPartyName(c, names[winner], 7, s->ranks[i].name))
      return false;
    s->ranks[i].score = scores[winner] > 9999 ? 9999 : scores[winner];
    scores[winner] = 0;
  }
  return true;
}

// Personal records in the seven facility lobbies use a separate
// ShowResults special. Results are read directly from the same SaveBlock2
// entries as that special, including the extra Factory and Dome/Pike rows.
typedef struct {
  unsigned room, formats, wait, current, best, metric;
  unsigned titles[4];
} ResultDesk;

static const ResultDesk desks[] = {
    {5,
     4,
     0x0823efdb,
     0xce0,
     0xcf0,
     0x085ee302,
     {0x085ee158, 0x085ee178, 0x085ee198, 0x085ee1b7}},
    {18, 2, 0x08249d66, 0xd0c, 0xd14, 0x085ee338, {0x085ee1db, 0x085ee1fe}},
    {22, 2, 0x0824dc64, 0xdc8, 0xdd0, 0x085ee302, {0x085ee221, 0x085ee241}},
    {28, 1, 0x082560a1, 0xdda, 0xdde, 0x085ee381, {0x085ee27c}},
    {31, 2, 0x082587f5, 0xde2, 0xdea, 0x085ee302, {0x085ee298, 0x085ee2b8}},
    {34, 1, 0x0825ba8f, 0xe04, 0xe08, 0x085ee35b, {0x085ee261}},
    {25, 1, 0x08250d51, 0xe1a, 0xe1e, 0x085ee39c, {0x085ee2d8}},
};

static unsigned score(const GameReadPort *g, unsigned p) {
  unsigned value = g->half(p);
  return value > 9999 ? 9999 : value;
}

static bool results(const GameReadPort *g, unsigned pc,
                    FrontierRecordsState *out) {
  if (g->half(0x020375e0) != 7)
    return false;
  unsigned index = g->half(0x020375e2);
  if (index >= sizeof desks / sizeof *desks)
    return false;
  const ResultDesk *desk = desks + index;
  // The three one-format signs leave the previous format variable intact.
  unsigned kind = desk->formats == 1 ? 0 : g->half(0x020375e4);
  if (kind >= desk->formats)
    return false;
  unsigned wait = desk->wait + kind * 25;
  if (pc != wait - 1 && pc != wait && pc != wait + 3)
    return false;
  unsigned map = g->word(0x03005d8c), save = g->word(0x03005d90);
  unsigned window = g->byte(0x0203ab74), slot = 0x02020004 + window * 12;
  if (!inWork(map, 6) || g->half(map + 4) != 26 + desk->room * 256 ||
      !inWork(save, 0xe22) || window >= 32 || g->word(slot) != 0x1c010100 ||
      g->word(slot + 4) != 0x00010f12 ||
      !inWork(g->word(slot + 8), 28 * 18 * 32))
    return false;
  FrontierRecordsState s = {.lobby = true, .category = index * 4 + kind};
  s.ready = pc == wait && g->byte(0x03000e41) == 2 &&
            g->word(0x03000e44) == 0x0809ac99;
  // Put the trainer in the ledger alongside the heading, omitting the
  // possessive placeholder. End metric strings before the score separator.
  if (!readPartyName(g, save, 7, s.level) ||
      !menuText(g, desk->titles[kind] + 5, 40, s.facility, sizeof s.facility) ||
      !menuTextUntil(g, desk->metric, 24, s.metric, sizeof s.metric, 0xf0) ||
      !menuText(g, 0x085ee319, 12, s.record, sizeof s.record))
    return false;
  if (index == 1 || index == 5) {
    unsigned extra = index == 1 ? 0x085ee349 : 0x085ee36d;
    if (!menuTextUntil(g, extra, 24, s.extra, sizeof s.extra, 0xf0) ||
        !menuText(g, 0x085ee332, 12, s.total, sizeof s.total))
      return false;
  } else if (index == 4 &&
             !menuText(g, 0x085ee326, 20, s.extra, sizeof s.extra))
    return false;

  // Seven single formats, then Tower double/multi/link, Dome double,
  // Palace double and Factory double. Each has one continuation bit per level.
  static const unsigned doubles[] = {7, 10, 11, 0, 12, 0, 0};
  unsigned pair = kind == 0 ? index : doubles[index] + kind - 1;
  unsigned active = g->word(save + 0xcdc) >> (2 * pair);
  for (unsigned level = 0; level < 2; level++) {
    FrontierResult *r = s.levels + level;
    unsigned pos = save + kind * 4 + level * 2;
    unsigned status = (active & (1u << level)) ? 0x085ee311 : 0x085ee320;
    if (!menuText(g, level ? 0x085ee2f9 : 0x085ee2f2, 14, r->level,
                  sizeof r->level) ||
        !menuText(g, status, 12, r->status, sizeof r->status))
      return false;
    r->current = score(g, pos + desk->current);
    r->best = score(g, pos + desk->best);
    if (index == 1 || index == 5)
      r->total = score(g, pos + (index == 1 ? 0xd1c : 0xe0c));
    if (index == 4) {
      r->swaps = score(g, pos + 0xdf2);
      r->bestSwaps = score(g, pos + 0xdfa);
    }
  }
  *out = s;
  return true;
}

bool frontierRecordsRead(FrontierRecordsState *out) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !out || !c->advanced || !emeraldCrcIsEN0(c) ||
      c->word(0x030022c4) != 0x08085e5d || !c->byte(0x03000f2c))
    return false;
  unsigned pc = c->word(0x03000e48);
  // Hold the last printed sheet through the next special, including the
  // multi-frame print. Only the native wait accepts a fresh A or B.
  if (pc != 0x0825e526 && pc != 0x0825e529 && pc != 0x0825e52a &&
      pc != 0x0825e52d)
    return results(c, pc, out);
  unsigned map = c->word(0x03005d8c), save = c->word(0x03005d90);
  unsigned category = c->half(0x020375e2); // VAR_0x8005, set by the sign
  unsigned window = c->byte(0x0203ab74);
  unsigned slot = 0x02020004 + 12 * window;
  if (!inWork(map, 6) || c->half(map + 4) != 0x281a || !inWork(save, 0xe22) ||
      category >= 9 || window >= 32 || c->word(slot) != c->word(0x08611c84) ||
      c->word(slot + 4) != c->word(0x08611c88) ||
      !inWork(c->word(slot + 8), 26 * 17 * 32))
    return false;

  FrontierRecordsState s = {.category = category,
                            .openLevel = pc >= 0x0825e52a};
  s.ready = (pc == 0x0825e526 || pc == 0x0825e52a) &&
            c->byte(0x03000e41) == 2 && c->word(0x03000e44) == 0x0809ac99;
  if (!headings(c, &s) || !rankings(c, save, &s))
    return false;
  *out = s;
  return true;
}
