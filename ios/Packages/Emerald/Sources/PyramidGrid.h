#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// The BPEE Pyramid header always describes a single square. Resolve the
// installed MapView for both movement and touch lookups, including after
// a same-map transfer. The seven-cell border has a spare column at right.
enum { PyramidFloorMap = 0x1a1a };

static inline bool pyramidGridSize(const GameReadPort *c, unsigned *width,
                                   unsigned *height) {
  unsigned save = c->word(0x03005d8c);
  if (!c->advanced || !emeraldCrcIsEN0(c) || (save & 3) ||
      save < 0x02000000 || save > 0x0203c000 ||
      c->half(save + 4) != PyramidFloorMap || c->half(save + 0x32) != 361 ||
      c->half(0x0203732a) != 361 || c->word(0x02037318) != 0x08469688 ||
      c->word(0x0203731c) != 0x0853c7ac || c->word(0x03005dc8) != 0x02032318)
    return false;
  *width = c->word(0x03005dc0) - 15;
  *height = c->word(0x03005dc4) - 14;
  return *width == 32 && *height == 32;
}
