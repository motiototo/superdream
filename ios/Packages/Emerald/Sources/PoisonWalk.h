#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

typedef struct {
  float pulse;
  bool fainting;
  unsigned dim;
} PoisonWalkFrame;

// BPEE's field poison task owns the entire pulse, including the tail
// after the faint task has already cleared the last poisoned status.
static inline PoisonWalkFrame poisonWalkRead(void) {
  PoisonWalkFrame frame = {0};
  const GameReadPort *g = gameReadFrame();
  if (!g || !g->advanced || !emeraldCrcIsEN0(g) ||
      g->word(0x030022c4) != 0x08085e5d)
    return frame;

  unsigned pc = g->word(0x03000e48);
  for (unsigned t = 0x03005e00; t < 0x03006080; t += 40) {
    if (g->byte(t + 4) != 1)
      continue;
    switch (g->word(t)) {
    case 0x080fae39: {
      unsigned phase = g->half(t + 8), level = g->half(t + 10);
      if (level && !(level & 1) &&
          ((phase == 0 && level <= 8) || (phase == 1 && level <= 10))) {
        frame.pulse = level / 10.f;
        if (pc == 0x082736bd)
          frame.fainting = true;
      }
      break;
    }
    case 0x080f9655:
      if (pc == 0x082736c1)
        frame.fainting = true;
      break;
    }
  }
  // Only the out-of-usable-party branch fades into the whiteout callback.
  if (pc == 0x082736e6 && g->byte(0x03000f2c)) {
    unsigned dim = (g->half(0x02037fd8) >> 6) & 31;
    if (dim <= 16)
      frame.dim = dim;
  }
  return frame;
}
