// English Emerald. Only the pass opened by Start owns this allocation.
// Cover, page turn and directory run under the same main callback.
#include "FrontierPass.h"
#include "EmeraldVersion.h"
#include "RecordedBattle.h"
#include "StartReturn.h"
#include "PartyName.h"
#include "BagText.h"

enum {
  mainCallback = 0x030022c4,
  start = 0x08086195,
  opening = 0x080c544d,
  run = 0x080c5439,
  closing = 0x080c5471,
  resume = 0x080c5869,
  leave = 0x080c5935,
  passSlot = 0x02039cec,
  coverSlot = 0x02039cf0,
  mapSlot = 0x02039cf4,
  tasks = 0x03005e00,
  coverTask = 0x080c5a49,
  zoomTask = 0x080c5bd9,
  mapTask = 0x080c67bd,
  sprites = 0x02020630,
  hints = 0x08571614,
  facilities = 0x08571650
};

static bool work(unsigned p) {
  return p >= 0x02000000 && p <= 0x02040000 - 24 && !(p & 3);
}

static bool sprite(unsigned p) {
  return p >= sprites && p < sprites + 64 * 68 && (p - sprites) % 68 == 0;
}

static bool label(const GameReadPort *c, unsigned slot, char *out,
                  unsigned size) {
  unsigned p = c->word(slot);
  return p >= 0x08000000 && p <= 0x09000000 - size &&
         menuText(c, p, size, out, size);
}

bool frontierPassFacility(unsigned index, FrontierFacility *out) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !out || index >= 7)
    return false;
  unsigned row = facilities + index * 16;
  FrontierFacility f = {.x = c->half(row + 8), .y = c->half(row + 10)};
  if (f.x >= 160 || f.y >= 112 || !label(c, row, f.name, sizeof f.name) ||
      !label(c, row + 4, f.detail, sizeof f.detail) ||
      !label(c, hints + (7 + index) * 4, f.symbol, sizeof f.symbol))
    return false;
  *out = f;
  return true;
}

bool frontierPassRead(FrontierPassState *out) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !out)
    return false;
  unsigned cb = c->word(mainCallback);
  if (cb != run && cb != opening && cb != closing && cb != resume &&
      cb != leave)
    return false;
  unsigned p = c->word(passSlot), save = c->word(0x03005d90);
  if (!work(p) || c->word(p) != start || !work(save))
    return false;
  unsigned flags = c->byte(p + 14), destination = (flags >> 1) & 7;
  FrontierPassState s = {.frame = c->frame,
                         .points = c->half(p + 6),
                         .focus = c->byte(p + 12),
                         .record = flags & 1,
                         .closing = cb == closing,
                         .zoom = 256};
  if (destination > 3 || s.focus > 13 || !readPartyName(c, save, 7, s.trainer))
    return false;
  for (unsigned i = 0; i < 7; ++i) {
    s.symbols[i] = c->byte(p + 15 + i);
    if (s.symbols[i] > 2)
      return false;
  }
  // Before the sprite exists and during teardown the pass retains the
  // cursor coordinates it will use to reconstruct the cover.
  unsigned x = c->half(p + 8), y = c->half(p + 10);
  if (cb == run) {
    if (!c->byte(tasks + 4))
      return false;
    unsigned fn = c->word(tasks), phase = c->half(tasks + 8);
    if (fn == mapTask) {
      unsigned map = c->word(mapSlot);
      if (destination != 1 || !work(map) || c->word(map) != resume || phase > 5)
        return false;
      s.map = true;
      s.ready = phase == 1;
      s.moving = phase == 2 || phase == 3;
      s.closing = phase >= 4;
      s.row = c->byte(map + 16);
      if (s.row >= 7)
        return false;
      unsigned player = c->word(map + 8);
      if (sprite(player) && c->half(player + 32) < 160 &&
          c->half(player + 34) < 112) {
        s.located = true;
        s.playerX = c->half(player + 32);
        s.playerY = c->half(player + 34);
      }
    } else if (fn == coverTask) {
      unsigned cover = c->word(coverSlot);
      if (!work(cover))
        return false;
      unsigned cursor = c->word(cover);
      if (!sprite(cursor))
        return false;
      x = c->half(cursor + 32);
      y = c->half(cursor + 34);
      s.ready = true;
    } else if (fn == zoomTask) {
      unsigned scale = c->half(tasks + 10);
      if (scale)
        s.zoom = scale;
    } else
      return false;
  }
  if (x > 240 || y > 160)
    return false;
  s.x = x;
  s.y = y;
  if (!s.map && s.focus) {
    unsigned hint = s.focus == 3 && !s.record ? 0 : s.focus;
    if (!label(c, hints + 4 * hint, s.hint, sizeof s.hint))
      return false;
  }
  *out = s;
  return true;
}

bool frontierTransitRead(bool leavingPass, FrontierTransit *out) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !out || !c->advanced || !emeraldCrcIsEN0(c))
    return false;
  unsigned cb = c->word(mainCallback), stage = c->byte(0x030026f8);
  bool dome = cb == 0x08085ffd;
  unsigned remaining = 0;
  int recording = recordTransit(c, cb, &remaining);
  if (recording) {
    stage = remaining;
  } else if (dome) {
    // Only after the warp has installed the Dome lobby. The loader can
    // spend many VBlanks at stage 2 before finishing the room in 6..9.
    unsigned save = c->word(0x03005d8c);
    if (stage < 2 || stage > 9 || !work(save) ||
        c->half(0x020322e4) != 0x121a || c->half(save + 4) != 0x121a ||
        c->word(0x02037318) != 0x0845fd30 || c->word(0x030022c0))
      return false;
  } else {
    // Start's profile action is shared with Trainer Card. Require the
    // outgoing pass and its actual Start rebuild, never a generic reload.
    if (!leavingPass || c->word(passSlot) || !rebuildingStart(c, 4, 0x080a9179))
      return false;
  }
  unsigned save = c->word(0x03005d90);
  FrontierTransit s = {.frame = c->frame,
                       .stage = stage,
                       .dome = dome,
                       .recording = recording != RecordOff,
                       .facility = recording == RecordLoading
                                       ? recordVenue(c->word(0x02022fec)).row
                                       : -1,
                       .returning = recording == RecordReturning};
  if (!work(save) || save > 0x02040000 - 0xeba ||
      !readPartyName(c, save, 7, s.trainer))
    return false;
  s.points = c->half(save + 0xeb8);
  *out = s;
  return true;
}
