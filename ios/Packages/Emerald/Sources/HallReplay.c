#include "HallReplay.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyName.h"

enum {
  pcInit = 0x08174195,
  hallMain = 0x08173561,
  pcScript = 0x08271e64,
  load = 0x08174325,
  assemble = 0x081743ed,
  focus = 0x081745fd,
  browse = 0x08174729,
  errorPrint = 0x081749a1,
  errorWait = 0x08174a09,
  exitStart = 0x08174899,
  exitWait = 0x081748f1,
  openWindow = 0x080f9c91,
  closeWindow = 0x080f9dfd
};

static unsigned task(const GameReadPort *c, unsigned fn) {
  for (unsigned t = 0x03005e00; t < 0x03006080; t += 40)
    if (c->byte(t + 4) == 1 && c->word(t) == fn)
      return t;
  return 0;
}

// The PC reads up to 50 teams into the Hall buffer. These records have
// their own trainer, personality and level, independent of today's party.
static bool records(const GameReadPort *c, HallReplayState *s,
                    HallRecord *team) {
  unsigned base = c->word(0x0203bcd8), trainer = c->word(0x03005d90);
  unsigned save = c->word(0x03005d8c);
  if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0x142a ||
      (base & 3) || base < 0x02000000 || base > 0x02040000 - 6000 ||
      (trainer & 3) || trainer < 0x02000000 || trainer > 0x02040000 - 0x1b ||
      s->page >= 50 || s->count < 1 || s->count > 6 || s->cursor >= s->count)
    return false;

  bool national = c->byte(trainer + 0x1a) == 0xda &&
                  c->half(save + 0x139c + 2 * 0x46) == 0x302 &&
                  (c->byte(save + 0x1270 + 0x896 / 8) & 64);
  for (int i = 0; i < 6; ++i) {
    unsigned p = base + 120 * s->page + 20 * i;
    unsigned packed = c->half(p + 8), id = packed & 511, level = packed >> 9;
    if (i >= s->count) {
      if (id)
        return false;
      continue;
    }
    if (!id || id > 411 || (id > 251 && id < 277) || !level || level > 100)
      return false;
    unsigned ratio = c->byte(0x083203cc + 28 * id + 16);
    HallRecord r = {
        .trainer = c->word(p),
        .personality = c->word(p + 4),
        .species = id,
        .level = level,
        .gender = ratio == 255                             ? 0
                  : ratio == 254 || c->byte(p + 4) < ratio ? 2
                                                           : 1,
        .number = c->half((national ? 0x0831dc82 : 0x0831d94c) + 2 * (id - 1))};
    if (!national && r.number > 202)
      r.number = 0;
    if (!readPartyName(c, p + 10, 10, r.nick) ||
        !menuText(c, 0x083185c8 + 11 * id, 11, r.name, sizeof(r.name)))
      return false;
    team[i] = r;
  }
  return true;
}

bool hallReplayRead(HallReplayState *out, HallRecord team[6]) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !out || !team || !emeraldCrcIsEN0(c))
    return false;
  unsigned cb = c->word(0x030022c4);
  if (cb != pcInit && cb != hallMain && cb != 0x080860c9 && cb != 0x080860f5)
    return false;
  if (c->word(0x03000e48) != pcScript)
    return false;

  HallReplayState s = {.frame = c->frame};
  unsigned window = 0;
  if (cb == pcInit || cb == 0x080860c9 || cb == 0x080860f5) {
    // The field reload is black until the field callback resumes.
    s.closing = cb != pcInit;
    if (s.closing && c->word(0x03005dac) != 0x08137c5d && !task(c, 0x08137c95))
      return false;
    if (!s.closing)
      window = task(c, openWindow);
    s.insetX = 120;
    s.insetY = 80;
  } else {
    // HallMain also runs the induction. Only the PC creates these tasks.
    unsigned t = 0x03005e00, fn = c->word(t);
    if (c->byte(t + 4) != 1)
      return false;
    switch (fn) {
    case load:
    case assemble:
      // A has already decremented the page here. Count and cursor
      // still describe the old team until the sprites are assembled.
      break;
    case errorPrint:
    case errorWait:
      s.damaged = true;
      s.ready = fn == errorWait;
      if (!menuText(c, 0x085e8bdc, 40, s.error, sizeof(s.error)))
        return false;
      break;
    case exitStart:
    case exitWait:
      s.closing = true;
      window = task(c, closeWindow);
      if (fn == exitWait && !window) {
        s.insetX = 120;
        s.insetY = 80;
      }
      if (!c->half(t + 16))
        break; // leaving the read error
               // fall through
    case focus:
    case browse:
      s.page = c->half(t + 8);
      s.number = c->half(t + 10);
      s.cursor = c->half(t + 12);
      s.count = c->half(t + 16);
      s.ready = fn == browse;
      if (!records(c, &s, team))
        return false;
      break;
    default:
      return false;
    }
  }

  // The horizontal and vertical wipes are driven by a second task.
  if (window) {
    s.insetX = c->half(window + 14);
    s.insetY = c->half(window + 18);
    if (s.insetX > 120 || s.insetY > 80)
      return false;
  }
  HallLabels *l = &s.labels;
  if (!menuTextUntil(c, 0x085e8c00, 20, l->title, sizeof(l->title), 0xfd) ||
      !menuText(c, 0x085e8c36, 8, l->number, sizeof(l->number)) ||
      !menuText(c, 0x085e8c3b, 8, l->level, sizeof(l->level)) ||
      !menuText(c, 0x085e8c4d, 8, l->identifier, sizeof(l->identifier)))
    return false;
  *out = s;
  return true;
}
