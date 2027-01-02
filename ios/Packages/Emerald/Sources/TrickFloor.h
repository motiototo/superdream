#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "OrbitGym.h"

enum { TrickWheels = 0x091d, TrickIce = 0x0a1d };

typedef struct {
  int map;
  uint8_t bank, phase;
  bool sliding;
} TrickFloor;

// Called with regionMap(), which already checks the field callback and
// installed layout. Room 8 has plain slippery tiles, no switch interpreter.
static inline TrickFloor trickFloorRead(int map) {
  TrickFloor floor = {0};
  if (map != TrickWheels && map != TrickIce)
    return floor;
  const GameReadPort *c = gameReadFrame();
  if (!c || !emeraldCrcIsEN0(c) || c->word(0x030022c4) != 0x08085e5d)
    return floor;
  unsigned events = c->word(0x0203731c);
  if (map == TrickIce) {
    if (events == 0x0853e98c && c->word(0x02037318) == 0x08448bc4) {
      floor.map = map;
      floor.sliding = (c->byte(0x02037590) & 0x40) != 0;
    }
    return floor;
  }
  if (events != 0x0853e8f4 || c->word(0x02037318) != 0x08448910)
    return floor;
  floor.map = map;
  if (!c->byte(0x03000f2c))
    return floor;
  unsigned save = c->word(0x03005d8c);
  if ((save & 3) || save < 0x02000000 || save > 0x0203fff8 ||
      c->half(save + 4) != map)
    return floor;

  // Follow the actual coordinate event. D5 selects the workshop arrows
  // (operand 1, versus 0 for Mossdeep), D3 moves its zero-based bank and
  // D4 changes facing. Only the three wait continuations own the field.
  unsigned xy = c->word(save), pc = c->word(0x03000e48);
  unsigned coords = c->word(events + 12);
  for (unsigned i = 0; i < c->byte(events + 2); ++i) {
    unsigned event = coords + 16 * i;
    if (c->word(event) != xy)
      continue;
    unsigned script = c->word(event + 12);
    if (script < 0x08000000 || script > 0x08ffffea ||
        c->byte(script + 7) != 0xd5 || c->byte(script + 8) != 1 ||
        c->byte(script + 10) != 0xd3 || c->byte(script + 11) >= 4 ||
        c->byte(script + 16) != 0xd4)
      return floor;
    switch (pc - script) {
    case 4:
      floor.phase = OrbitPress;
      break;
    case 16:
      floor.phase = OrbitSlide;
      break;
    case 20:
      floor.phase = OrbitTurn;
      break;
    default:
      return floor;
    }
    floor.bank = 1 + c->byte(script + 11);
    break;
  }
  return floor;
}
