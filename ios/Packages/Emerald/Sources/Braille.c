// BPEE. A braillemessage creates its own BG0 window. No field printer,
// substitutions or font lookup: sample six semantic points per live cell.
#include "Game.h"
#include "EmeraldVersion.h"

enum {
  desert = 0x0618,
  island = 0x4318,
  tomb = 0x4418,
  underwater = 0x4618,
  outer = 0x4718,
  inner = 0x4818,
  script = 0x03000e40,
  bg = 0x0600f800
};

static bool reading(int map, unsigned pc) {
  switch (map) {
  case desert:
    return pc == 0x0822d9eb || pc == 0x0822d9ff;
  case tomb:
    return pc == 0x08239043 || pc == 0x08239057;
  case island:
    return pc == 0x08238f42; // both branches join at waitbuttonpress
  case underwater:
    return pc == 0x08239103;
  case outer:
    return pc >= 0x08239173 && pc <= 0x082391f4;
  case inner:
    return pc == 0x082391ff || (pc >= 0x0823925c && pc <= 0x0823928e);
  default:
    return false;
  }
}

static bool tablet(const GameReadPort *c, BrailleState *s) {
  if ((c->half(0x04000000) & 0x180) != 0x100 || c->half(0x04000008) != 0x1f08)
    return false;
  // Centred window, tile 1 at top left. A cell occupies two tiles
  // horizontally. The first row has a one-tile inset above the dots.
  unsigned origin = 0, width = 0;
  for (unsigned y = 2; y <= 8 && !origin; y++)
    for (unsigned x = 1; x <= 14; x++) {
      unsigned p = bg + 64 * y + 2 * x;
      if (c->half(p) == 0xf001 && c->half(p - 66) == 0xe214) {
        origin = p;
        width = 30 - 2 * x;
        break;
      }
    }
  if (!origin)
    return false;
  unsigned height = 0;
  while (height <= 13 && c->half(origin + 64 * height - 2) == 0xe217) {
    for (unsigned i = 0; i < width; i++)
      if (c->half(origin + 64 * height + 2 * i) != 0xf001 + width * height + i)
        return false;
    if (c->half(origin + 64 * height + width * 2) != 0xe219)
      return false;
    height++;
  }
  if (height < 4 || height % 3 != 1 ||
      c->half(origin + 64 * height - 2) != 0xe21a)
    return false;
  s->rows = height / 3;
  s->columns = width / 2;
  bool any = false;
  for (int i = 0; i < s->columns * s->rows; i++) {
    unsigned empty = 0;
    for (int bit = 0; bit < 6; bit++) {
      unsigned x = 16 * (i % s->columns) + 4 + 6 * (bit / 3);
      unsigned y = 24 * (i / s->columns) + 9 + 6 * (bit % 3);
      unsigned tile = 1 + width * (y / 8) + x / 8;
      unsigned ink =
          c->byte(0x06008000 + tile * 32 + y % 8 * 4 + x % 8 / 2) & 15;
      if (ink == 2)
        s->cells[i] |= 1 << bit;
      else if (ink == 1)
        empty++;
      else if (ink != 3)
        return false;
    }
    if (empty && empty != 6)
      return false;
    any |= s->cells[i] != 0;
  }
  return any;
}

static unsigned task(const GameReadPort *c, unsigned fn) {
  for (unsigned t = 0x03005e00; t < 0x03006080; t += 40)
    if (c->byte(t + 4) == 1 && c->word(t) == fn)
      return t;
  return 0;
}

// The inner wall script stops for music, the earthquake, then three
// individual rumbles. Yield to ordinary dialogue at the following msgbox.
static bool chamber(const GameReadPort *c, BrailleState *s) {
  switch (s->script) {
  case 0x0823921b:
  case 0x08239222:
  case 0x08239225:
    break;
  case 0x08239229:
  case 0x0823922f:
    s->seals = 1;
    break;
  case 0x08239233:
  case 0x08239239:
    s->seals = 2;
    break;
  case 0x0823923d:
  case 0x08239243:
    s->seals = 3;
    break;
  default:
    return false;
  }
  s->shaking = task(c, 0x08179779) != 0;
  return true;
}

bool brailleRead(BrailleState *s, int previousMap, bool closing, bool opening) {
  const GameReadPort *c = gameReadFrame();
  // English-only addresses. Since stage 6 regionMap() also answers for
  // Japanese Emerald, so refuse a Japanese CRC here explicitly.
  if (!s || !c || emeraldCrcIsJP(c) || c->word(0x030022c4) != 0x08085e5d)
    return false;
  if (!closing && !opening && !gameLocked())
    return false;
  int map = regionMap();
  if (map != desert && map != island && map != tomb && map != outer &&
      map != inner && map != underwater)
    return false;
  unsigned pc = c->word(script + 8);
  *s = (BrailleState){.frame = c->frame, .script = pc, .map = map};
  // The wait ends before the visible BG upload is cleared. Only carry
  // that last tilemap from a previously identified wait on the same map.
  if (reading(map, pc) && gameLocked() && c->word(script + 4) == 0x0809ac99 &&
      c->byte(pc - 1) == 0x6d && c->byte(pc) == 0xda &&
      (map == island || c->byte(pc - 6) == 0x78)) {
    s->waiting = c->byte(script + 1) == 2;
    return tablet(c, s);
  }
  if (closing && previousMap == map && tablet(c, s))
    return true;
  if (map == inner)
    return gameLocked() && chamber(c, s);
  if (map == underwater)
    return false;

  // Confirm the live doorway metatile in the padded field grid. Island
  // Cave commits in a single script tick at the end of the circuit.
  unsigned width = c->word(c->word(0x02037318));
  unsigned x = map == outer ? 10 : 8, y = map == outer ? 2 : 20;
  unsigned tile =
      c->half(0x02032318 + 2 * ((y + 7) * (width + 15) + x + 7)) & 0x3ff;
  if (tile == 0x233) {
    s->opening = (opening && previousMap == map && !gameLocked()) ||
                 (gameLocked() && map == island && pc == 0x08238ee8);
    if (s->opening)
      return true;
  }
  if (!gameLocked() || map == island || pc || (tile != 0x235 && tile != 0x233))
    return false;
  // Rock Smash, Flash and Dig share the party call. Check the selected
  // move AND its split task continuation, including Dig's puzzle position.
  unsigned move = map == desert ? 0x08179835
                  : map == tomb ? 0x08179919
                                : 0x08135761;
  if (c->word(0x0203ceec) != move)
    return false;
  unsigned save = c->word(0x03005d8c);
  if (map == outer &&
      (c->half(save) < 9 || c->half(save) > 11 || c->half(save + 2) != 3))
    return false;
  unsigned t = task(c, 0x0813552d);
  if (!t)
    t = task(c, 0x08135579);
  if (!t)
    t = task(c, 0x0813561d);
  if (!t)
    return tile == 0x235 && task(c, 0x081b5751);
  unsigned continuation = (c->half(t + 24) << 16) | c->half(t + 26);
  if (continuation != (map == outer ? 0x081357bd : move + 28))
    return false;
  // A subsequent Dig at an already open wall belongs to normal travel.
  if (tile == 0x233) {
    s->opening = c->word(t) == 0x0813561d && previousMap == map;
    return s->opening;
  }
  // Same signed partner-show scroll as TunnelExit. Drive the strike
  // from the live sweep, including a resume part way through the call.
  unsigned show = task(c, 0x080b88b5);
  if (show && c->word(t) == 0x08135579) {
    s->scroll = -(int16_t)c->half(show + 10);
    if (s->scroll < 0 || s->scroll > 1376)
      return false;
    s->shaking = true;
  }
  return true;
}
