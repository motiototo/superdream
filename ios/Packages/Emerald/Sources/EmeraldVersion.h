#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "GameRead.h"

// The single place that knows cartridge identities. Readers keep asking for
// English rev 0 exactly as before. Since stage 6 the field readers also accept
// Japanese Emerald through emeraldFieldAddrs() (EmeraldAddrs.h); every other
// reader either checks English rev 0 or refuses a Japanese CRC outright.
//
// The narrow predicates exist so each call site keeps exactly the checks it
// had: CRC only, header only, or both. Do not swap one for another.
#define EMERALD_CRC32_EN0 0x1f1c08fbu
#define EMERALD_CRC32_JP 0x4881f3f8u
#define EMERALD_CODE_BPEE 0x45455042u
#define EMERALD_CODE_BPEJ 0x4a455042u
#define EMERALD_HEADER_CODE 0x080000acu
#define EMERALD_HEADER_REVISION 0x080000bcu

typedef enum {
  EmeraldUnknown = 0,
  EmeraldEN0 = 1,
  EmeraldJP = 2,
} EmeraldVersion;

// CRC32 of the whole cartridge matches English rev 0.
static inline bool emeraldCrc32IsEN0(uint32_t crc) {
  return crc == EMERALD_CRC32_EN0;
}
static inline bool emeraldCrcIsEN0(const GameReadPort *c) {
  return emeraldCrc32IsEN0(c->crc32);
}
// CRC32 of the whole cartridge matches Japanese rev 0. Used to refuse, never
// to accept: a reader that reads English-only addresses returns its usual
// 'nothing here' value for this CRC. Accepting JP needs emeraldVersion().
static inline bool emeraldCrcIsJP(const GameReadPort *c) {
  return c->crc32 == EMERALD_CRC32_JP;
}
// Header game code is BPEE. Says nothing about the revision byte.
static inline bool emeraldCodeIsBPEE(const GameReadPort *c) {
  return c->word(EMERALD_HEADER_CODE) == EMERALD_CODE_BPEE;
}
// Header game code is BPEE and the revision byte is 0. No CRC check.
static inline bool emeraldHeaderIsBPEE0(const GameReadPort *c) {
  return emeraldCodeIsBPEE(c) && !c->byte(EMERALD_HEADER_REVISION);
}
// CRC, game code and revision all match English rev 0.
static inline bool emeraldIsEN0(const GameReadPort *c) {
  return emeraldCrcIsEN0(c) && emeraldHeaderIsBPEE0(c);
}

static inline EmeraldVersion emeraldVersion(const GameReadPort *c) {
  if (!c)
    return EmeraldUnknown;
  if (emeraldIsEN0(c))
    return EmeraldEN0;
  if (c->crc32 == EMERALD_CRC32_JP &&
      c->word(EMERALD_HEADER_CODE) == EMERALD_CODE_BPEJ &&
      !c->byte(EMERALD_HEADER_REVISION))
    return EmeraldJP;
  return EmeraldUnknown;
}
