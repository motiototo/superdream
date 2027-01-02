// English Emerald. Only the Party field callbacks own these effects.
// The last selected move and gFieldEffectArguments both survive completion.
#include "Game.h"
#include "EmeraldVersion.h"
#include "PartyRoster.h"

enum {
  party = 0x0203cec4,
  effect = 0x02038c08,
  fade = 0x02037fd8,
  command = 0x0813552d,
  show = 0x08135579,
  finish = 0x0813561d,
  outdoors = 0x080b8555,
  indoors = 0x080b88b5
};

static unsigned task(const GameReadPort *c, unsigned fn) {
  for (unsigned t = 0x03005e00; t < 0x03006080; t += 40)
    if (c->byte(t + 4) == 1 && c->word(t) == fn)
      return t;
  return 0;
}

static float blend(const GameReadPort *c) {
  unsigned coefficient = (c->half(fade) >> 7) & 31;
  return coefficient >= 8 ? 1 : coefficient / 8.f;
}

static bool response(const GameReadPort *c, BloomFrame *f, unsigned actor,
                     unsigned sprite, unsigned slot, unsigned mon) {
  unsigned t = task(c, command);
  if (!t)
    t = task(c, show);
  if (!t)
    t = task(c, finish);
  if (!t || c->byte(actor + 28) != 57)
    return false;
  // The shared hand gesture stores its callback high half first in data[8:9].
  unsigned callback = (c->half(t + 24) << 16) | c->half(t + 26);
  if (callback != (f->teleport ? 0x0817c94d : 0x08159f5d))
    return false;
  if (c->word(t) == command) {
    unsigned key = c->byte(sprite + 43), left = c->byte(sprite + 44) & 63;
    if (c->word(effect) != slot || key > 4 || left > (key == 4 ? 7 : 3))
      return false;
    f->phase = BloomCall;
    f->progress = (4 * key + (key == 4 ? 7 : 3) - left) / 24.f;
    if (c->byte(sprite + 63) & 16)
      f->progress = 1;
    return true;
  }
  f->phase = BloomPartner;
  f->progress = 1;
  if (c->word(t) == finish)
    return true;
  if (c->word(effect + 4) != c->word(mon + 4) ||
      c->word(effect + 8) != c->word(mon))
    return false;
  unsigned child = task(c, outdoors);
  bool cave = !child;
  if (cave)
    child = task(c, indoors);
  if (!child)
    return true; // one frame between shutter release and finish
  int scroll = -(int16_t)c->half(child + (cave ? 10 : 18));
  int extent = cave ? 1376 : 1248;
  if (scroll < 0 || scroll > extent || scroll % 16)
    return false;
  f->progress = (float)scroll / extent;
  return true;
}

static bool teleport(const GameReadPort *c, BloomFrame *f, unsigned sprite) {
  unsigned t = task(c, 0x080b7fdd);
  if (t) {
    unsigned state = c->half(t + 8), turns = c->half(t + 12),
             rise = c->half(t + 16);
    if (state > 3 || turns > 8 || rise > 176)
      return false;
    if (state < 2) {
      f->phase = BloomSpin;
      // Each quarter turn holds for eight field ticks.
      unsigned left = c->half(t + 10);
      if (left > 8)
        return false;
      f->progress = turns ? (8 * turns - left) / 56.f : 0;
    } else {
      f->phase = BloomRise;
      f->height = rise / 40.f;
      f->progress = rise / 168.f;
      if (state == 3)
        f->opacity = 1 - blend(c);
    }
    return true;
  }
  t = task(c, 0x080b8251);
  if (!t)
    return false;
  unsigned state = c->half(t + 8);
  if (state > 2)
    return false;
  if (state == 2) {
    f->phase = BloomSettle;
    unsigned turns = c->half(t + 12), left = c->half(t + 10);
    if (turns > 8 || left > 8)
      return false;
    f->progress = turns ? (8 * turns - left) / 48.f : 0;
  } else {
    // The arrival object is culled while the screen opens. Once released
    // its signed sprite y offset follows the decelerating drop.
    int drop = state ? -(int16_t)c->half(sprite + 38) : 88;
    if (drop < 0 || drop > 160)
      return false;
    f->phase = BloomLand;
    f->height = drop / 22.f;
    f->progress = 1 - drop / 88.f;
    if (!state)
      f->opacity = 1 - blend(c);
  }
  return true;
}

bool fieldBloomRead(BloomFrame *out) {
  const GameReadPort *c = gameReadFrame();
  if (!out)
    return false;
  *out = (BloomFrame){.opacity = 1};
  // English-only addresses. Since stage 6 regionMap() also answers for
  // Japanese Emerald, so refuse a Japanese CRC here explicitly.
  if (!c || emeraldCrcIsJP(c) || c->word(party + 4) != 0x080860c9 || c->byte(party + 12))
    return false;
  unsigned move = c->word(0x0203ceec), cb = c->word(0x030022c4);
  if (move != BloomUseScent && move != BloomUseTeleport)
    return false;
  BloomFrame f = {.teleport = move == BloomUseTeleport, .opacity = 1};
  if (cb != 0x08085e5d) {
    if (!f.teleport || c->word(0x03005dac) != 0x080b8201 ||
        (cb != 0x08085fcd && cb != 0x08137201 && cb != 0x08085ffd))
      return false;
    *out = (BloomFrame){.phase = BloomLoad, .teleport = true};
    return true;
  }
  if (!gameLocked() || regionMap() < 0)
    return false;
  unsigned slot = c->byte(party + 13), count = c->byte(0x020244e9);
  unsigned mon = 0x020244ec + 100 * slot, species;
  if (slot >= count || count > 6 || growthData(c, mon, &species) < 0 ||
      !species || species > 411 || (species > 251 && species < 277))
    return false;
  f.species = species;
  unsigned index = c->byte(0x02037595), actor = 0x02037350 + 36 * index;
  if (index >= 16 || !(c->byte(actor) & 1) || c->byte(actor + 8) != 255 ||
      c->byte(actor + 4) >= 64)
    return false;
  unsigned sprite = 0x02020630 + 68 * c->byte(actor + 4);
  f.graphic = c->byte(actor + 5);
  f.face = c->byte(actor + 24) & 15;
  f.x = c->half(actor + 16) - 7;
  f.z = c->half(actor + 18) - 7;
  if (f.face < 1 || f.face > 4)
    return false;
  if (task(c, 0x081b5751)) {
    f.phase = BloomReturn;
    f.opacity = 1 - blend(c);
  } else {
    if (!response(c, &f, actor, sprite, slot, mon)) {
      if (f.teleport) {
        if (!teleport(c, &f, sprite))
          return false;
      } else {
        unsigned cloud = task(c, 0x08159fed);
        if (!cloud && !task(c, 0x0815a091))
          return false;
        if (c->byte(fade + 2) != 31)
          return false;
        f.phase = cloud ? BloomScent : BloomClear;
        // The task waits for the red blend, then counts to 64.
        unsigned delay = c->byte(fade) & 127;
        float red = 2 * blend(c);
        if (cloud) {
          unsigned held = c->half(cloud + 8);
          if (held > 64)
            return false;
          f.progress = (red + held / 64.f) * 0.5f;
        } else {
          f.progress = red + (5 - (int)delay) / 24.f;
        }
      }
    }
    if (f.phase != BloomCall &&
        (c->word(effect) != species || c->half(0x0203ccee) != species))
      return false;
  }
  *out = f;
  return true;
}
