// BPEE rev 0. All addresses below belong to this specific cartridge.
#include "BootService.h"
#include "EmeraldVersion.h"
#include "GameRead.h"
#include "BagText.h"
#include "MailText.h"

enum {
  task = 0x03005e00,
  windows = 0x02020004,
  status = 0x03006210,
  printer7 = 0x020201b0 + 7 * 36,
  menu = 0x0203cd90
};

static bool window(const GameReadPort *g, unsigned id, unsigned shape,
                   unsigned tiles) {
  unsigned w = windows + id * 12, data = g->word(w + 8);
  return g->word(w) == shape && g->word(w + 4) == tiles && !(data & 3) &&
         data >= 0x02000000 &&
         data <= 0x02040000 - (shape >> 24) * (tiles & 255) * 32;
}

// Decode one complete ROM page. The window 7 printer advances past the
// paragraph marker while still waiting for input on the preceding page.
static bool message(const GameReadPort *g, BootServiceState *s,
                    unsigned source) {
  unsigned used = 0, chars = 0;
  s->source = source;
  for (unsigned i = 0; i < 160; ++i) {
    unsigned b = g->byte(source + i);
    if (b == 255 || b == 0xfb) {
      if (s->mode != BootNotice)
        s->revealed = chars;
      else {
        unsigned next = g->word(printer7);
        if (next < source || next > source + i + 1)
          return false;
        s->revealed = next > source + i ? i : next - source;
        bool active = g->byte(printer7 + 27);
        unsigned step = g->byte(printer7 + 28);
        s->ready = next == source + i + 1 &&
                   (b == 0xfb ? active && step == 2 : !active && !step);
        if (!active && !s->ready)
          return false;
      }
      return used != 0;
    }
    if (b == 0xfc && g->byte(source + i + 1) == 1 &&
        g->byte(source + i + 2) == 4) {
      i += 2; // blue emphasis on backup notices
      continue;
    }
    char ascii[2] = {0};
    const char *letter = b == 0xfe ? "\n" : glyph(b, false, ascii);
    // Status 4 uses a Japanese-encoded diagnostic under the English
    // font. Preserve its actual blank and box glyphs, without translating.
    if (source == 0x085e8440 && !letter) {
      if (b == 0x50)
        letter = "▯";
      if (b == 0x98 || b == 0x46 || b == 0x37 || b == 0x1f)
        letter = " ";
    }
    if (!letter || used + strlen(letter) >= sizeof s->message)
      return false;
    memcpy(s->message + used, letter, strlen(letter));
    used += strlen(letter);
    chars++;
  }
  return false;
}

static bool notice(const GameReadPort *g, BootServiceState *s, unsigned fn) {
  if (g->half(0x04000000) != 0x3140 || g->byte(task + 4) != 1 ||
      !window(g, 7, 0x1a0f0200, 0x016d0f04) || g->half(printer7 + 4) != 0x107 ||
      g->byte(printer7 + 27) > 1)
    return false;
  s->mode = BootNotice;
  if (fn == 0x0802fb51 && (g->half(0x03000db8) & 0xff0)) {
    unsigned next = g->word(printer7);
    bool second =
        next > 0x085e848d || (next == 0x085e848d && !g->byte(printer7 + 28));
    return message(g, s, second ? 0x085e848d : 0x085e8453);
  }
  if (fn != 0x0802fa5d)
    return false;
  switch (g->half(status)) {
  case 2:
    return message(g, s, 0x085e8405);
  case 4:
    return message(g, s, 0x085e8440);
  case 255:
    return message(g, s, 0x085e83c2);
  default:
    return false;
  }
}

static bool erase(const GameReadPort *g, BootServiceState *s, unsigned cb,
                  unsigned fn) {
  bool closing = cb == 0x0817afd5;
  if (g->half(0x04000000) != 0x1940 || !window(g, 0, 0x1a0f0300, 0x000b0f04) ||
      g->byte(task + 4) != !closing)
    return false;
  // The instant printer removes the choice window before publishing
  // its successor function. That VBlank already shows the busy text.
  bool accepted = !closing && fn == 0x0817ad41 &&
                  g->byte(windows + 12) == 255 && (g->half(0x030022ee) & 1) &&
                  !g->byte(menu + 2);
  if (fn == 0x0817adc1 || accepted) {
    s->mode = BootClearing;
    s->busy = !closing;
    return message(g, s, 0x085efaaa);
  }
  if (fn != 0x0817ad41)
    return false;
  s->mode = BootErase;
  if (!closing) {
    s->cursor = g->byte(menu + 2);
    if (!window(g, 1, 0x05020300, 0x00730f04) || g->byte(menu + 15) != 1 ||
        g->byte(menu + 1) != 1 || s->cursor > 1 || g->byte(menu + 3) ||
        g->byte(menu + 4) != 1 ||
        !menuText(g, 0x085ee491, 7, s->answers, sizeof s->answers))
      return false;
    s->ready = true;
  }
  return message(g, s, 0x085efa8f);
}

// Immediate printers leave no text pointer. Where several results share a
// callback, distinguish the line lengths in the owned 4bpp window. Only
// occupancy is observed; no pixels enter the presentation.
static bool ink(const GameReadPort *g, unsigned id, unsigned row,
                unsigned column) {
  unsigned w = windows + id * 12;
  unsigned p = g->word(w + 8) + 32 * (row * g->byte(w + 3) + column);
  for (unsigned i = 0; i < 32; i += 4)
    if (g->word(p + i) != 0x11111111)
      return true;
  return false;
}

static bool timeAt(const GameReadPort *g, BootTime *t, unsigned p,
                   unsigned stride) {
  t->day = g->half(p);
  t->hour = g->byte(p + 2);
  t->minute = g->byte(p + 2 + stride);
  t->second = g->byte(p + 2 + stride * 2);
  return t->day <= 9999 && t->hour < 24 && t->minute < 60 && t->second < 60;
}

static bool clockPage(const GameReadPort *g, BootServiceState *s, unsigned fn) {
  if (fn != 0x0809f201 || g->byte(task + 4) != 1 ||
      g->half(0x04000000) != 0x1140 || !window(g, 0, 0x13010100, 0x01550f09) ||
      !window(g, 1, 0x1b0f0200, 0x00e90f04))
    return false;
  unsigned phase = g->half(task + 8);
  s->mode = BootClockMessage;
  if (phase == 5 || phase == 6) {
    s->ready = phase == 5;
    if (g->half(status) == 0 || g->half(status) == 2)
      return message(g, s, 0x085ecaa7);
    // TrySavingData (08153338) records 1 or FF on the two return
    // paths. Require the matching single-line result in the window.
    if (!ink(g, 1, 1, 1) || ink(g, 1, 2, 1))
      return false;
    switch (g->half(0x03006294)) {
    case 1:
      return ink(g, 1, 1, 10) && message(g, s, 0x085eca8a);
    case 255:
      return ink(g, 1, 1, 8) && !ink(g, 1, 1, 10) && message(g, s, 0x085eca9a);
    default:
      return false;
    }
  }
  if (phase == 4) {
    s->busy = true;
    return message(g, s, 0x085eca4f);
  }
  if ((phase != 2 && phase != 3) || g->half(task + 10) != 1 ||
      !menuText(g, 0x085ee68a, 4, s->day, sizeof s->day))
    return false;
  unsigned child = task + 40, action = g->word(child);
  if (phase == 2 && action == 0x0809f0f9 && g->half(child + 8) == 1) {
    unsigned block = g->word(0x03005d90);
    s->mode = BootCompare;
    s->ready = g->byte(child + 4) == 1;
    return block >= 0x02000000 && block <= 0x0203ff58 &&
           timeAt(g, &s->now, 0x03005cf8, 1) &&
           timeAt(g, &s->previous, block + 0xa0, 1) &&
           menuText(g, 0x085eca0d, 24, s->present, sizeof s->present) &&
           menuText(g, 0x085eca22, 24, s->prior, sizeof s->prior) &&
           message(g, s, 0x085ec9ec);
  }
  // B discards the edit. The ROM closes the field window and
  // reinitializes it from the previous time, leaving the prompt up.
  if ((phase == 3 && action == 0x0809ef01) ||
      (action == 0x0809eda1 && g->half(child + 12) == 6 &&
       g->byte(windows + 24) == 255))
    return message(g, s, 0x085eca38);
  if (phase != 3 || (action != 0x0809ede9 && action != 0x0809edb9) ||
      g->byte(child + 4) != 1 || g->half(child + 24) != 2 ||
      !window(g, 2, 0x15090400, 0x00bf0f02))
    return false;
  s->mode = BootEdit;
  s->cursor = g->half(child + 12);
  s->ready = action == 0x0809ede9;
  return s->cursor >= 1 && s->cursor <= (s->ready ? 5 : 6) &&
         timeAt(g, &s->now, child + 14, 2) &&
         menuText(g, 0x085ee690, 8, s->confirm, sizeof s->confirm) &&
         message(g, s, 0x085eca38);
}

static bool backup(const GameReadPort *g, BootServiceState *s, unsigned cb) {
  if (g->half(0x04000000) != 0x1d40 || g->byte(0x0203bd0e) ||
      !window(g, 0, 0x1c0d0100, 0x00010f06) ||
      !window(g, 1, 0x02090e00, 0x00a90f02))
    return false;
  s->mode = BootBackup;
  s->ready = cb == 0x08179391 || cb == 0x081793e1;
  s->busy = cb == 0x08178fdd || cb == 0x08179289;
  if (cb == 0x08178fdd)
    return message(g, s, 0x085ec816);
  // The check, retries and flash writes run inside one callback across
  // many VBlanks. Its temporary message changes before the callback does.
  if (cb == 0x08179289)
    return message(g, s, ink(g, 0, 1, 22) ? 0x085ec816 : 0x085ec917);
  if (cb == 0x08179391 || ink(g, 0, 5, 21))
    return message(g, s, 0x085ec86f);
  if (!ink(g, 0, 5, 20) && ink(g, 0, 1, 16))
    return message(g, s, 0x085ec8d4);
  return message(g, s, g->word(0x03006214) ? 0x085ec9a2 : 0x085ec94f);
}

bool bootServiceRead(BootServiceState *out) {
  const GameReadPort *g = gameReadFrame();
  if (!out || !g || !g->advanced || !emeraldCrcIsEN0(g))
    return false;
  unsigned cb = g->word(0x030022c4), fn = g->word(task);
  BootServiceState s = {.cursor = -1};
  bool ok;
  switch (cb) {
  case 0x0817ade5:
  case 0x0817afd5:
    ok = erase(g, &s, cb, fn);
    break;
  case 0x0802f6b1:
    ok = notice(g, &s, fn);
    break;
  case 0x0809f091:
    ok = clockPage(g, &s, fn);
    break;
  case 0x08178fdd:
  case 0x08179289:
  case 0x08179391:
  case 0x081793e1:
  case 0x08179429:
    ok = backup(g, &s, cb);
    break;
  default:
    return false;
  }
  if (!ok)
    return false;
  unsigned dim = (g->half(0x02037fd8) >> 6) & 31;
  if (dim > 16)
    return false;
  s.opacity = 1 - dim / 16.f;
  s.held = g->half(0x030022ec);
  *out = s;
  return true;
}
