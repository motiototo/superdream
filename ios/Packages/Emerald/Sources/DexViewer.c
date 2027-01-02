// English Emerald rev 0. The list and search result tasks share the same
// entry child. Area delegates its input to a further, short-lived map task.
#include "DexViewer.h"
#include "EmeraldVersion.h"
#include "BagText.h"

enum {
  tasks = 0x03005e00,
  view = 0x02039b4c,
  current = 0x02039b54,
  toViewer = 0x080befd1,
  drawArea = 0x080bf0ad,
  waitArea = 0x080bf1b5,
  leaveArea = 0x080bf1ed,
  drawCry = 0x080bf251,
  playCry = 0x080bf5cd,
  leaveCry = 0x080bf791,
  drawSize = 0x080bf82d,
  showSize = 0x080bfbb1,
  leaveSize = 0x080bfc79,
  mapBuild = 0x0813d42d,
  mapInput = 0x0813d5a1
};

static bool heap(unsigned p, unsigned size) {
  return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

static bool area(const GameReadPort *c, unsigned p, unsigned result,
                 DexViewerState *s) {
  unsigned map = 0;
  for (unsigned t = tasks + 40; t < tasks + 16 * 40; t += 40) {
    if (c->byte(t + 4) != 1)
      continue;
    unsigned fn = c->word(t);
    if (fn == mapBuild || fn == mapInput) {
      if (map)
        return false;
      map = t;
    }
  }
  // The child writes the result and frees the object before the owner runs.
  if (!map) {
    s->leaving = result == 1 || result == 2;
    return s->leaving;
  }
  unsigned m = c->word(0x0203ab7c), phase = c->half(map + 8);
  if (result || !heap(m, 0x15bc) || c->word(m + 0x6e8) != p + 0x64e ||
      c->half(m + 14) != (unsigned)s->species)
    return false;

  if (c->word(map) == mapBuild)
    return phase <= 11;
  if (phase > 3)
    return false;

  // 0813cf0c marks interiors separately from the feathered outline. The
  // 32x20 working grid includes a one-column, two-row margin (0812386c).
  for (unsigned i = 0; i < 420; ++i) {
    unsigned tile = (i / 28 + 2) * 32 + i % 28 + 1;
    s->habitat[i] = c->half(m + 0x116 + tile * 2) == 0xa010;
  }
  // 0813d6d0 centers special locations on the full section rectangle.
  unsigned count = c->half(m + 0x112);
  if (count > 32)
    return false;
  for (unsigned i = 0; i < count; ++i) {
    unsigned id = c->half(m + 0x620 + 2 * i);
    if (id >= 213)
      return false;
    unsigned r = 0x085a147c + 8 * id;
    unsigned x = c->byte(r), y = c->byte(r + 1), w = c->byte(r + 2),
             h = c->byte(r + 3);
    if (!w || !h || x + w > 28 || y + h > 15)
      return false;
    s->points[2 * i] = 2 * x + w - 1;
    s->points[2 * i + 1] = 2 * y + h - 1;
  }
  s->landmarks = count;
  s->loaded = true;
  s->leaving = phase >= 2;
  s->ready = phase == 1;
  return true;
}

static bool scope(const GameReadPort *c, DexViewerState *s) {
  unsigned q = c->word(0x0203ab90);
  if (!heap(q, 28))
    return false;
  // 0814545c advances AFTER drawing a pair from the 16-byte buffer.
  // State 1 is armed, with the previous buffer still present.
  unsigned next = c->byte(q + 16);
  if (next > 9)
    return false;
  if (next >= 2) {
    unsigned pair = q + (next - 2) * 2;
    s->samples[0] = (int8_t)c->byte(pair);
    s->samples[1] = (int8_t)c->byte(pair + 1);
    s->sounding = true;
  }
  s->loaded = s->ready = true;
  s->replay =
      !c->byte(q + 26) && !c->byte(q + 27) && (c->word(0x03007424) >> 31);
  return true;
}

bool dexViewerRead(DexViewerState *out) {
  if (!out)
    return false;
  *out = (DexViewerState){0};
  const GameReadPort *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) ||
      c->word(0x030022c4) != 0x080bb775 || c->byte(tasks + 4) != 1)
    return false;
  unsigned parent = c->word(tasks), id = c->half(tasks + 8), p = c->word(view);
  if ((parent != 0x080bbc75 && parent != 0x080bc361) || !id || id >= 16 ||
      !heap(p, 0x664))
    return false;
  unsigned t = tasks + 40 * id, fn = c->word(t);
  if (c->byte(t + 4) != 1)
    return false;
  unsigned tab = c->byte(p + 0x64d), result = c->byte(p + 0x64e);
  DexViewerState s = {.frame = c->frame};
  if (tab > 2 || result > 3)
    return false;
  switch (fn) {
  case toViewer:
    if (result != tab + 1)
      return false;
    s.size = tab == 2;
    s.cry = tab == 1;
    break;
  case drawArea:
    if (result != 1 && result != 2)
      return false;
    break;
  case waitArea:
    if (tab != 0)
      return false;
    break;
  case leaveArea:
    if (result != 1 && result != 2)
      return false;
    s.leaving = true;
    break;
  case drawCry:
    if (result != 2)
      return false;
    s.cry = true;
    break;
  case playCry:
    if (tab != 1 || result)
      return false;
    s.cry = true;
    break;
  case leaveCry:
    if (!result || tab != 1)
      return false;
    s.cry = s.leaving = true;
    break;
  case drawSize: {
    // Cry retains its tab until the first Size initialization step.
    unsigned stage = c->byte(0x030026f8);
    if (stage > 9 || result != 3 || (tab != 2 && !(tab == 1 && !stage)))
      return false;
    s.size = true;
    s.loaded = stage >= 8;
    break;
  }
  case showSize:
    if (tab != 2 || result)
      return false;
    s.size = s.loaded = s.ready = true;
    break;
  case leaveSize:
    if (tab != 2 || (result != 1 && result != 2))
      return false;
    s.size = s.loaded = s.leaving = true;
    break;
  default:
    return false;
  }
  unsigned cursor = c->half(p + 0x60e), count = c->half(p + 0x60c),
           row = p + 4 * cursor;
  unsigned mode = c->half(p + 0x612);
  if (mode > 1 || cursor >= count || count > (mode ? 386 : 202) ||
      c->word(current) != row || !(c->byte(row + 2) & 1))
    return false;
  unsigned n = c->half(row);
  if (!n || n > 386)
    return false;
  for (unsigned i = 1; i <= 411; ++i) {
    if (i > 251 && i < 277)
      continue;
    if (c->half(0x0831dc82 + 2 * (i - 1)) == n) {
      s.species = i;
      break;
    }
  }
  if (!s.species ||
      !menuText(c, 0x083185c8 + s.species * 11, 11, s.name, sizeof(s.name)))
    return false;
  s.caught = (c->byte(row + 2) & 2) != 0;
  if (s.size &&
      (!s.caught || (s.loaded && !dexSizeFigures(c, t, n, &s.comparison))))
    return false;
  if (fn == waitArea && !area(c, p, result, &s))
    return false;
  if (fn == playCry && !scope(c, &s))
    return false;
  s.dim = (c->half(0x02037fd8) >> 6) & 31;
  if (c->half(0x030022ec) || (c->byte(0x02037fdb) & 128))
    s.ready = false;
  *out = s;
  return true;
}
