// English Emerald rev 0. Observe only the cartridge's displayed windows,
// task and viewer allocations. Save validation and all actions stay in ROM.
#include "MysteryGift.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "MailText.h"

enum {
  task = 0x03005e00,
  list = task + 40,
  windows = 0x02020004,
  printer = 0x020201b0 + 7 * 36,
  menu = 0x0203cd90,
  display = 0x04000000,
  expanded = 0x02021fc4
};

static bool ram(unsigned p, unsigned size) {
  return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

static bool window(const GameReadPort *g, unsigned id, unsigned shape,
                   unsigned tiles) {
  unsigned w = windows + 12 * id;
  return g->word(w) == shape && g->word(w + 4) == tiles &&
         ram(g->word(w + 8), (shape >> 24) * (tiles & 255) * 32);
}

static bool append(const GameReadPort *g, unsigned p, unsigned length,
                   char *out, unsigned capacity) {
  unsigned used = strlen(out);
  for (unsigned i = 0; i < length; i++) {
    unsigned b = g->byte(p + i);
    if (b == 255)
      return true;
    char ascii[2] = {0};
    const char *letter = b == 254 ? "\n" : glyph(b, false, ascii);
    if (!letter || used + strlen(letter) >= capacity)
      return false;
    strcpy(out + used, letter);
    used += strlen(letter);
  }
  return false;
}

static bool refusal(const GameReadPort *g, MysteryGiftState *s) {
  // 0803034c routes row 2 without an adapter to reason zero. Task data[1]
  // becomes the fade / printer / acknowledgement phase, not a cursor.
  unsigned phase = g->half(task + 10), next = g->word(printer);
  if ((g->word(task) != 0x080305a5 && g->word(task) != 0x08030545) ||
      g->half(task + 8) || phase < 1 || phase > 3 || g->half(0x03006210) != 1 ||
      g->half(task + 32) != 4 || g->byte(0x02022d06) != 2 ||
      g->half(display) != 0x3140 || !window(g, 7, 0x1a0f0200, 0x016d0f04) ||
      g->half(printer + 4) != 0x107 || next < 0x085e82be || next > 0x085e82e5 ||
      g->byte(printer + 27) != (phase != 3) ||
      (phase == 3 && next != 0x085e82e5))
    return false;
  s->mode = GiftRefusal;
  s->revealed = next - 0x085e82be;
  s->ready = phase == 3 && g->word(task) == 0x080305a5;
  return append(g, 0x085e82be, 39, s->message, sizeof s->message);
}

// ListMenu's task owns both the row and the active ROM item table.
// The action list varies with send permission and the document type.
static bool choices(const GameReadPort *g, MysteryGiftState *s, unsigned id) {
  unsigned items = g->word(list + 8), count = g->half(list + 20);
  unsigned shape;
  if (g->word(list) != 0x081ae459 || g->byte(list + 4) != 1 ||
      g->word(list + 12) != 0x081af079 || g->byte(list + 24) != id ||
      g->half(list + 22) != count || g->half(list + 32))
    return false;
  if (s->mode == GiftActions) {
    if (s->news ? !((items == 0x082f0688 && count == 3) ||
                    (items == 0x082f06a0 && count == 2))
                : !((items == 0x082f0650 && count == 4) ||
                    (items == 0x082f0670 && count == 3)))
      return false;
    shape = g->word(0x082f0600 - 8 * (count - 2));
    if (!window(g, id - 1, 0x130f0100, 0x00e50c04))
      return false;
  } else {
    bool root = s->mode == GiftDesk;
    if (count != 3 || items != (root ? 0x082f0608 : 0x082f0620))
      return false;
    shape = root ? 0x0a060a00 : 0x12060600;
  }
  if (!window(g, id, shape, 0x01550c00 + 2 * count))
    return false;
  s->count = count;
  s->cursor = g->half(list + 34);
  for (unsigned i = 0; i < count; i++)
    if (!menuText(g, g->word(items + i * 8), 48, s->choices[i],
                  sizeof s->choices[i]))
      return false;
  s->ready = true;
  return (unsigned)s->cursor < count;
}

static bool species(const GameReadPort *g, unsigned id, char *out) {
  return !id || (id <= 412 && menuText(g, 0x083185c8 + 11 * id, 11, out, 24));
}

// 0801bf10 prepares the actual print buffers, including the optional
// serial and the counter fragments. Never interpret a stored event script.
static bool card(const GameReadPort *g, MysteryGiftState *s) {
  unsigned p = g->word(0x02022c74);
  if (!ram(p, 0x145c) || !g->half(p) || g->half(display) != 0x1f40 ||
      !window(g, 3, 0x19010101, 0x029c0204) ||
      !window(g, 4, 0x1c060101, 0x01bc0208) ||
      !window(g, 5, 0x1c0e0101, 0x01300205))
    return false;
  unsigned kind = g->byte(p + 8) & 3;
  s->theme = (g->byte(p + 8) >> 2) & 15;
  if (s->theme > 7 || kind > 2 ||
      g->word(p + 368) != 0x082f1d60 + 16 * s->theme ||
      !species(g, g->half(p + 338), s->seal))
    return false;
  for (unsigned i = 0; i < 7; i++) {
    unsigned offset = i < 2 ? 395 + 41 * i : 484 + 41 * (i - 2);
    if (!append(g, p + offset, 41, s->lines[i], 192))
      return false;
  }
  if (g->word(p + 4) && !append(g, p + 477, 7, s->lines[8], 192))
    return false;
  if (!kind)
    return append(g, p + 689, 41, s->lines[7], 192);
  if (kind == 1) {
    s->slots = g->byte(p + 9);
    if (s->slots > 7)
      return false;
    for (int i = 0; i < s->slots; i++)
      if (!species(g, g->half(p + 340 + 2 * i), s->stamps[i]))
        return false;
  } else {
    unsigned count = g->byte(p + 373);
    if (count > 8)
      return false;
    for (unsigned i = 0; i < count; i++) {
      unsigned fragment = p + 732 + 48 * i;
      if (!append(g, fragment + 1, 41, s->lines[7], 192) ||
          !append(g, fragment + 42, 4, s->lines[7], 192))
        return false;
    }
  }
  return true;
}

static bool news(const GameReadPort *g, MysteryGiftState *s) {
  unsigned p = g->word(0x02022c78);
  if (!ram(p, 0x13a4) || !g->half(p) || g->half(display) != 0x3f40 ||
      !window(g, 3, 0x1c000100, 0x02ac0203) ||
      !window(g, 4, 0x1c030102, 0x007c0214))
    return false;
  s->theme = g->byte(p + 3);
  if (s->theme > 7 || g->word(p + 444) != 0x082f24c8 + 16 * s->theme)
    return false;
  // 0801ccd0 and 0801cfa4 scroll eight visible rows, 32 pixels per step.
  unsigned row = g->half(p + 454), moving = g->byte(p + 450) & 1;
  s->limit = g->half(p + 452);
  if (s->limit > 2 || row > (unsigned)s->limit)
    return false;
  s->scroll = row;
  if (moving) {
    unsigned progress = g->byte(p + 451);
    if (progress > 31)
      return false;
    s->scroll += (progress & 1 ? 1 : -1) * (progress >> 1) / 16.f;
    s->ready = false;
  }
  for (unsigned i = 0; i < 11; i++)
    if (!append(g, p + 462 + 41 * i, 41, s->lines[i], 192))
      return false;
  return true;
}

static bool desk(const GameReadPort *g, MysteryGiftState *s) {
  if (g->word(task) != 0x080191f5 || g->byte(0x02022c60) ||
      !window(g, 0, 0x1e000000, 0x00130c02) ||
      !window(g, 1, 0x1c0f0100, 0x004f0c04) ||
      !window(g, 2, 0x1e0f0000, 0x004f0d05))
    return false;

  // 080191f4 dispatches on data + 8. The byte at +9 is the subroutine
  // phase (not always interactive), +12 selects card or news.
  unsigned state = g->byte(task + 16), phase = g->byte(task + 17);
  if (g->byte(task + 20) > 1)
    return false;
  s->news = state != 1 && g->byte(task + 20);
  if (state != 0 && state != 1 && state != 37 &&
      !menuText(g, g->word(0x082f0608 + 8 * s->news), 32, s->title,
                sizeof s->title))
    return false;
  // The ROM removes the old window before the next list is installed.
  // Keep only the heading and envelope during those palette transitions.
  unsigned screen = g->half(display);
  if ((state == 0 || state == 1 || state == 3 || state == 4 || state == 5 ||
       state == 18 || state == 24 || state == 27 || state == 28 ||
       state == 29 || state == 37 || (state == 2 && !phase)) &&
      (screen == 0x1940 || (state == 18 && s->news && screen == 0x3940)) &&
      !((state == 1 || state == 4) && g->byte(list + 4)) &&
      (g->byte(windows + 36) == 255 ||
       (state == 18 && ((g->half(0x02037fd8) >> 6) & 31) == 16))) {
    s->mode = GiftTransition;
    return true;
  }
  switch (state) {
  case 1:
    s->mode = GiftDesk;
    return g->half(display) == 0x1940 && choices(g, s, 3);
  case 2:
  case 26:
    s->mode = GiftNotice;
    if (phase != 1 && phase != 2)
      return false;
    s->ready = phase == 1;
    break;
  case 4:
    s->mode = GiftSource;
    if (!choices(g, s, 3))
      return false;
    break;
  case 30:
    // Send from a shareable document also enters a local search. Stop
    // recognizing the instant the cartridge leaves the initial link tasks.
    s->mode = GiftAttempt;
    return g->byte(task + 21) == 1 && !g->byte(0x03003124) &&
           screen == 0x1940 && g->word(list) == 0x08014a41 &&
           g->byte(list + 4) == 1 && g->word(list + 40) == 0x0800e749 &&
           g->byte(list + 44) == 1 && g->half(list + 32) == 21 + s->news &&
           menuText(g, g->word(0x082f0658), 48, s->choices[0], 64);
  case 6: {
    // Only the two local search initializers, before any partner joins.
    unsigned source = g->byte(task + 21);
    s->mode = GiftAttempt;
    return source < 2 && !g->byte(0x03003124) &&
           g->word(list) == (source ? 0x08014f49 : 0x080152f5) &&
           g->byte(list + 4) == 1 && g->word(list + 40) == 0x0800e94d &&
           g->byte(list + 44) == 1 && g->half(display) == 0x1940 &&
           menuText(g, g->word(0x082f0620 + 8 * source), 48, s->choices[0], 64);
  }
  case 18:
  case 20:
  case 21:
  case 22:
  case 23:
  case 24:
  case 27:
  case 28:
  case 29: {
    s->mode = GiftViewer;
    s->ready = state == 20;
    if (!(s->news ? news(g, s) : card(g, s)))
      return false;
    unsigned id = s->news ? 5 : 6;
    if (state == 21 && phase == 1) {
      s->mode = GiftActions;
      if (g->byte(list + 4) == 1) {
        if (!choices(g, s, id + 1))
          return false;
      } else if (!window(g, id, 0x130f0100, 0x00e50c04))
        return false;
    } else if (state == 22 || state == 23) {
      if (!phase)
        return true;
      if (!window(g, id, 0x140f0100, 0x00e50c04))
        return false;
      s->mode = GiftDiscard;
      if (phase == 2) {
        if (!window(g, id + 1, 0x060f1700, 0x01550c04) ||
            g->byte(menu + 5) != id + 1 || g->byte(menu + 4) != 1 ||
            g->byte(menu + 2) > 1)
          return false;
        s->cursor = g->byte(menu + 2);
        s->count = 2;
        s->ready = true;
        if (!menuTextUntil(g, 0x085ee491, 4, s->choices[0], 64, 254) ||
            !append(g, 0x085ee495, 3, s->choices[1], 64))
          return false;
      }
    } else
      return true;
    return append(g, expanded, 128, s->message, sizeof s->message);
  }
  case 25:
    if (!phase || phase > 4)
      return false;
    s->mode = GiftSaving;
    s->ready = phase == 3;
    break;
  default:
    return false;
  }
  return g->half(display) == 0x1940 &&
         append(g, expanded, 128, s->message, sizeof s->message);
}

bool mysteryGiftRead(MysteryGiftState *out, bool *followingAttempt) {
  const GameReadPort *g = gameReadFrame();
  if (!out || !followingAttempt)
    return false;
  bool attempt = *followingAttempt;
  *followingAttempt = false;
  if (!g || !g->advanced || !emeraldCrcIsEN0(g))
    return false;
  unsigned cb = g->word(0x030022c4);
  if (cb != 0x08018439 && cb != 0x0802f6b1 && !attempt)
    return false;
  MysteryGiftState s = {.cursor = -1, .revealed = -1};
  if (cb == 0x08018439 || cb == 0x0802f6b1) {
    if (g->byte(task + 4) != 1 || !menuText(g, 0x085e8295, 13, s.title, 64) ||
        !(cb == 0x08018439 ? desk(g, &s) : refusal(g, &s)))
      return false;
  } else {
    // Link errors are shared with other activities. Follow the Gift handoff
    // through the blank display reset without claiming those blank frames.
    if ((cb == 0x0800af31 &&
         (g->word(task) == 0x080191f5 || g->byte(0x030030fc) == 3)) ||
        (cb == 0x0800b1a1 && !g->half(display) && g->byte(0x030026f8) <= 2)) {
      *followingAttempt = true;
      return false;
    }
    if (cb != 0x0800b1a1 || g->half(display) != 0x100 ||
        g->byte(0x030030fc) != 3 || g->byte(0x02022b06) ||
        g->byte(0x030026f8) < 3 || !window(g, 0, 0x1e000000, 0x00020f05) ||
        !window(g, 1, 0x1e060000, 0x00980f07) ||
        !window(g, 2, 0x1e0d0000, 0x016a0f07) ||
        !append(g, 0x085ee4a4, 83, s.message, sizeof s.message))
      return false;
    if (!menuText(g, 0x085e8295, 13, s.title, 64))
      return false;
    s.mode = GiftError;
  }
  unsigned dim = (g->half(0x02037fd8) >> 6) & 31;
  if (dim > 16)
    return false;
  s.opacity = 1 - dim / 16.f;
  s.held = g->half(0x030022ec);
  *followingAttempt = s.mode == GiftAttempt || s.mode == GiftError;
  *out = s;
  return true;
}
