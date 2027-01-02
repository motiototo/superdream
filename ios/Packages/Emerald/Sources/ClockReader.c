// BPEE wall-clock task. Hours are already 0...23. Task data[5] is the AM/PM
// artwork, not a second source of time. Read both setting and return visits.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "ClockReader.h"

bool bedroomClockRead(BedroomClockState *out) {
    const GameReadPort *c = gameReadFrame();
    const unsigned task = 0x03005e00;
    if (!c || !out)
      return false;
    unsigned callback = c->word(0x030022c4);
    if (callback != 0x08134c9d && callback != 0x081349f5)
      return false;
    if (!emeraldHeaderIsBPEE0(c))
      return false;
    unsigned display = c->half(0x04000000);
    // The setting script installs the callback before it creates the hands.
    // Reveal the bezel as the field display and then its tasks retire.
    // Four dim frames lead into the first visible palette step (1/8).
    if (callback == 0x081349f5) {
      if (!emeraldCrcIsEN0(c) || c->word(0x030022c8) != 0x0809e8b5 ||
          c->word(0x03000e48) != 0x0829284f || c->byte(0x030026f8))
        return false;
      unsigned fn = c->word(task), active = c->byte(task + 4),
               fade = c->half(0x02037fd8);
      unsigned phase;
      if (fn == 0x080ab1b1 && active == 1 && fade == 0x8400 &&
          (!display || display == 0x7f60))
        phase = display ? 1 : 2;
      else if (fn == 0x080a9179 && !active && !display && !fade)
        phase = 3;
      else
        return false;
      *out = (BedroomClockState){
          .mode = BedroomClockMount, .cursor = -1, .opacity = phase / 40.f};
      return true;
    }
    if (c->byte(task + 4) != 1)
      return false;
    if (display && display != 0x1d40) return false;
    BedroomClockState s = {
        .hour = c->half(task + 12),
        .minute = c->half(task + 14),
        .moving = c->half(task + 16) != 0,
        .held = c->half(0x030022ec),
        .cursor = -1
    };
    if (s.hour >= 24 || s.minute >= 60) return false;
    switch (c->word(task)) {
    case 0x08134cb9: s.mode = BedroomClockEdit; break;
    case 0x08134ce9: s.mode = BedroomClockEdit; s.ready = true; break;
    case 0x08134dc5: s.mode = BedroomClockConfirm; break;
    case 0x08134e31:
        s.mode = BedroomClockConfirm;
        s.cursor = c->byte(0x0203cd92);
        if (s.cursor > 1) return false;
        s.ready = true;
        break;
    case 0x08134ea5: case 0x08134ee9:
        s.mode = BedroomClockConfirm;
        s.cursor = 0;
        break;
    case 0x08134f11: case 0x08134f79: case 0x08134fb1:
        s.mode = BedroomClockView;
        break;
    case 0x08134f41: s.mode = BedroomClockView; s.ready = true; break;
    default: return false;
    }
    unsigned dim = (c->half(0x02037fd8) >> 6) & 31;
    if (dim > 16 || (!display && s.ready)) return false;
    s.opacity = display ? 1 - dim / 16.f : 0;
    if (!display && c->word(task) == 0x08134cb9)
      s.opacity = 4 / 40.f;
    *out = s;
    return true;
}
