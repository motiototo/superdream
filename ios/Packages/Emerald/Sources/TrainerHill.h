#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
  char title[24], courses[4][32];
  uint32_t times[4];
  bool ready;
} HillBoard;

bool hillBoardRead(HillBoard *out);
int hillClock(void);
bool hillFloorRead(int map, uint16_t *cells, uint8_t *traits, uint8_t *styles);

// The ROM event count stays zero. Only extend the distant actor scan for
// the installed pair of generated templates on a matching Hill floor.
static inline bool hillTemplates(const GameReadPort *c, unsigned p) {
  if (p < 0x02000000 || p > 0x0203c000 || (p & 3) || !emeraldCrcIsEN0(c))
    return false;
  unsigned id = c->half(p + 4);
  if ((id & 255) != 26 || id < 0x3d1a || id > 0x401a ||
      c->word(0x0203731c) != 0x0853d944 + 36 * ((id - 0x3d1a) >> 8))
    return false;
  for (unsigned i = 0; i < 2; ++i) {
    unsigned t = p + 0xc70 + 24 * i;
    if (c->byte(t) != i + 1 || c->word(t + 16) != 0x082c83f0 ||
        c->half(t + 4) >= 16 || c->half(t + 6) >= 21)
      return false;
  }
  return true;
}

// Party and Bag replace the battle callback while keeping the course
// installed. Verify the same trainer cache as the battlefield does.
static inline unsigned hillTrainerRecord(const GameReadPort *c, unsigned save,
                                         unsigned id) {
  if (!hillTemplates(c, save) || c->half(save + 0x1548) != 1 ||
      c->word(0x03000e48) != 0x08271455 || id < 1 || id > 2)
    return 0;
  unsigned cache = c->word(0x0203cf58);
  if (cache & 3 || cache < 0x02000000 || cache > 0x0203ffe8)
    return 0;
  unsigned course = c->byte(save + 0x3d6e) >> 6;
  unsigned floor = c->byte(save + 5) - 61;
  unsigned base = c->word(0x0862a5f8 + 4 * course);
  unsigned p = base + 12 + 952 * floor + 328 * (id - 1);
  unsigned facility = c->byte(cache + 22 + id - 1);
  if (facility >= 82 || facility != c->byte(p + 11))
    return 0;
  for (unsigned i = 0; i < 11; ++i)
    if (c->byte(cache + 11 * (id - 1) + i) != c->byte(p + i))
      return 0;
  return p;
}
