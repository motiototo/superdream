#include "BerryUpdate.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "MailText.h"

// BPEE rev 0. 081bf7e8 prints window 1 instantly from this page's
// ROM pointer. Keep line breaks and consume the foreground/shadow pair.
static bool body(const GameReadPort *g, unsigned page, BerryUpdateState *s) {
  unsigned p = g->word(0x08618160 + 4 * page);
  if (p < 0x08000000 || p > 0x08ffff00)
    return false;
  size_t used = 0;
  for (unsigned i = 0; i < 160; ++i) {
    unsigned b = g->byte(p + i);
    if (b == 255)
      return used != 0;
    if (b == 0xfc && g->byte(p + i + 1) == 1 && g->byte(p + i + 2) == 4 &&
        g->byte(p + i + 3) == 0xfc && g->byte(p + i + 4) == 3 &&
        g->byte(p + i + 5) == 5) {
      i += 5;
      continue;
    }
    char ascii[2] = {0};
    const char *letter = b == 0xfe ? "\n" : glyph(b, false, ascii);
    if (!letter || used + strlen(letter) >= sizeof s->message)
      return false;
    memcpy(s->message + used, letter, strlen(letter));
    used += strlen(letter);
  }
  return false;
}

bool berryUpdateRead(BerryUpdateState *out) {
  const GameReadPort *g = gameReadFrame();
  if (!out || !g || !g->advanced || !emeraldCrcIsEN0(g) ||
      g->word(0x030022c4) != 0x081bf3dd)
    return false;
  // 081bf384 allocates 0x50 bytes. Check all four window templates
  // installed at 081bf654 before interpreting either state byte.
  unsigned p = g->word(0x030012b8);
  if (p < 0x02000000 || p > 0x0203ffb0 || (p & 3))
    return false;
  for (unsigned i = 0; i < 4; ++i) {
    unsigned w = 0x02020004 + i * 12, t = 0x08618110 + i * 8;
    unsigned data = g->word(w + 8);
    if (g->word(w) != g->word(t) || g->word(w + 4) != g->word(t + 4) ||
        data < 0x02000000 || (data & 3) ||
        data > 0x02040000 - g->byte(t + 3) * g->byte(t + 4) * 32)
      return false;
  }

  // Byte 0 is the next action, byte 1 the installed picture. On an
  // accepted A the old picture stays up for the rest of this frame.
  unsigned action = g->byte(p), picture = g->byte(p + 1);
  unsigned display = g->half(0x04000000);
  BerryUpdateState s = {.held = g->half(0x030022ec), .frame = g->frame};
  if (display == 0x40 &&
      ((picture == 6 && action >= 1 && action <= 3) ||
       (picture == 5 && action == 1) || (picture == 0 && action == 2) ||
       (picture == 1 && (action == 3 || action == 4)))) {
    *out = s;
    return true;
  }
  if (display != 0x340)
    return false;
  if (picture == 5 && (action == 1 || action == 2)) {
    s.page = BerryUpdateIntro;
    s.ready = action == 1;
    if (!menuText(g, 0x08617e78, 21, s.heading, sizeof s.heading))
      return false;
  } else if (picture == 0 && (action == 2 || action == 3)) {
    s.page = BerryUpdateCable;
    s.ready = action == 2;
    if (!menuText(g, 0x08617e9b, 8, s.heading, sizeof s.heading))
      return false;
  } else if (picture == 1 && (action == 3 || action == 4)) {
    // 081bf4bc polls the peer. Without one the consecutive-ready
    // counter resets, with no timeout, B handler or failure prompt.
    s.page = BerryUpdateWait;
    // Typeset the startup cue using the system name from the cable page.
    if (!pcText(g, 0x08617f2c, 8, s.heading, sizeof s.heading, WesternName))
      return false;
  } else {
    return false;
  }
  if (picture != 5 && !menuText(g, 0x08617e8d, 14, s.partner, sizeof s.partner))
    return false;
  if (!body(g, picture, &s))
    return false;
  *out = s;
  return true;
}
