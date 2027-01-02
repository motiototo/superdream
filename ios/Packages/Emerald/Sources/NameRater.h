#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// BPEE, Slateport 9.5. The layout is shared by several houses. Require
// the suspended script and its speaker, including the caller of the shared
// nickname special. The script stays suspended across both field reloads.
static inline bool nameRaterWait(const GameReadPort *c, unsigned pc) {
  return c->advanced && emeraldCrcIsEN0(c) && c->word(0x03000e48) == pc &&
         c->byte(0x03000e41) == 1 && c->byte(0x03000f2c) &&
         c->word(0x02037318) == 0x08428fe8 && c->half(0x020375f2) == 1;
}

static inline bool nameRaterResume(const GameReadPort *c, unsigned fn) {
  for (unsigned t = 0x03005e00; t < 0x03005e00 + 16 * 40; t += 40)
    if (c->byte(t + 4) == 1 && c->word(t) == fn)
      return true;
  return false;
}

static inline bool nameRaterParty(const GameReadPort *c, unsigned cb) {
  if (!nameRaterWait(c, 0x08209ad2) || c->byte(0x03000e40) ||
      c->word(0x0203cec8) != 0x081b9391 || c->byte(0x0203ced0) != 3 ||
      c->byte(0x0203ced3) != 11)
    return false;
  return cb == 0x081b01e1 || cb == 0x081b9391 || cb == 0x080860c9 ||
         cb == 0x080860f5 ||
         (cb == 0x08085e5d && nameRaterResume(c, 0x081b93e1));
}

static inline bool nameRaterTransition(const GameReadPort *c, unsigned cb) {
  if (!nameRaterWait(c, 0x082723e3) || c->byte(0x03000e40) != 1 ||
      c->word(0x03000e4c) != 0x08209b67)
    return false;
  // The naming allocation has already been freed on the way back.
  if (cb == 0x080efe99 || cb == 0x080860f5 || cb == 0x08085e5d)
    return !c->word(0x02039f94) &&
           (cb != 0x08085e5d || nameRaterResume(c, 0x080af149));
  if (cb != 0x080e2e05 && cb != 0x080e4f59)
    return false;
  unsigned p = c->word(0x02039f94);
  if (p < 0x02000000 || p > 0x02040000 - 0x1e40 || (p & 3) ||
      c->byte(p + 0x1e2c) != 3 || c->word(p + 0x1e30) != 0x02021dc4 ||
      c->word(p + 0x1e3c) != 0x080efe99)
    return false;
  // Only the initial upload. A failed live keyboard read must fall through.
  if (cb == 0x080e2e05)
    return c->byte(0x030026f8) <= 8;
  return c->byte(p + 0x1e10) <= 1 && !c->word(0x0600f990) &&
         c->word(p + 0x1e28) == 0x0858bfc0 &&
         c->word(0x03005e00) == 0x080e465d && c->byte(0x03005e04) == 1 &&
         !c->half(0x03005e08);
}
