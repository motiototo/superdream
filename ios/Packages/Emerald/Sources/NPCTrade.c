#include "NPCTrade.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyRoster.h"

enum {
  setup = 0x0807b271,
  animate = 0x0807b60d,
  selected = 0x020375e2,
  seats = 0x02032298,
  scene = 0x020322a0,
  party = 0x020244ec,
  guest = 0x02024744,
  message = 0x02021fc4
};

static bool speciesName(const GameReadPort *c, unsigned id, char *name) {
  return id && id <= 411 && (id <= 251 || id >= 277) &&
         menuText(c, 0x083185c8 + 11 * id, 11, name, 32);
}

static unsigned sprite(const GameReadPort *c, unsigned index) {
  unsigned id = c->byte(index);
  if (id >= 64)
    return 0;
  unsigned p = 0x02020630 + 68 * id;
  return (c->byte(p + 62) & 1) ? p : 0;
}

static int height(const GameReadPort *c, unsigned p) {
  return (int16_t)c->half(p + 34) + (int16_t)c->half(p + 38);
}

bool npcTradeRead(NPCTradeState *out) {
  const GameReadPort *c = gameReadFrame();
  if (!out || !c || !c->advanced || !emeraldCrcIsEN0(c))
    return false;
  unsigned cb = c->word(0x030022c4);
  bool reload = cb == 0x080860c9 || cb == 0x080860f5;
  if (cb != setup && cb != animate && !reload && cb != 0x081b01e1 &&
      cb != 0x081b9391)
    return false;

  // Each trader suspends at two waitstates, first to pick, then to
  // exchange. VAR_0x8008 keeps the offer index across the party picker.
  static const unsigned pick[] = {0x08215975, 0x082162f1, 0x08203c47,
                                  0x08265023};
  unsigned index = c->half(0x020375e8), pc = c->word(0x03000e48);
  if (index >= 4 || !c->byte(0x03000f2c) || c->byte(0x03000e41) != 1)
    return false;
  unsigned offer = 0x08338ed0 + 60 * index;
  unsigned requested = c->half(offer + 56), offered = c->half(offer + 12);
  if (pc == pick[index]) {
    // Noninteractive bookends only. The normal script roster still
    // owns every frame of 81b01b0, including wrong choices and Back.
    if ((!reload && cb != 0x081b01e1 && cb != 0x081b9391) ||
        c->word(0x0203cec8) != 0x081b9391 || c->byte(0x0203ced0) != 3 ||
        c->byte(0x0203ced3) != 11 || c->half(0x020375ea) != requested)
      return false;
    NPCTradeState card = {.frame = c->word(0x030022e0),
                          .slot = -1,
                          .offer = true,
                          .source = requested,
                          .target = offered};
    if (!speciesName(c, requested, card.before) ||
        !speciesName(c, offered, card.after))
      return false;
    *out = card;
    return true;
  }
  if (pc != pick[index] + 0x3b || (cb != setup && cb != animate && !reload))
    return false;

  // BPEE 7b2d0 copies the script slot and fixes the other seat to six.
  // Only the NPC loader installs 7b60c. Do not claim the link driver,
  // which calls the same animation dispatcher at 7bbc8.
  unsigned slot = c->half(selected), count = c->byte(party - 3);
  if (slot >= count || count > 6)
    return false;
  unsigned data = c->word(scene), phase = 0;
  if (cb == animate) {
    if (data < 0x02000000 || data > 0x0201ff00 || (data & 3) ||
        c->half(seats) != (slot | 0x600) || c->byte(data + 238) ||
        c->byte(data + 250))
      return false;
    phase = c->half(data + 148); // cable dispatch at 7cfc8
    switch (phase) {
    case 0 ... 1:
    case 10 ... 14:
    case 20 ... 23:
    case 26 ... 48:
    case 50 ... 52:
    case 60 ... 74:
    case 124 ... 126:
    case 144 ... 146:
    case 167:
    case 200:
    case 267:
      break;
    default:
      return false;
    }
  }
  // 7e328 commits the exchange in state 72. The same records stay
  // readable in opposite parties until the field takes over.
  bool exchanged = reload || phase == 73 || phase == 74;
  unsigned ours = party + 100 * slot;
  unsigned from = exchanged ? guest : ours, to = exchanged ? ours : guest;
  unsigned a, b;
  NPCTradeState s = {.frame = c->word(0x030022e0),
                     .held = c->half(0x030022ec),
                     .phase = phase,
                     .returning = reload,
                     .slot = slot,
                     .level = c->byte(to + 84)};
  if (growthData(c, from, &a) < 0 || growthData(c, to, &b) < 0 ||
      a != requested || b != offered || !speciesName(c, a, s.before) ||
      !speciesName(c, b, s.after) || !s.level || s.level > 100 ||
      (unsigned)s.level != c->byte(from + 84))
    return false;
  s.source = a;
  s.target = b;
  unsigned key = c->word(from) ^ c->word(from + 4);
  s.shiny = ((key >> 16) ^ (key & 65535)) < 8;
  key = c->word(to) ^ c->word(to + 4);
  s.receivedShiny = ((key >> 16) ^ (key & 65535)) < 8;
  s.element = c->byte(0x083203cc + 28 * b + 6);
  if (cb == animate) {
    if (c->half(data + 240) != a || c->half(data + 242) != b)
      return false;
    // 7d834 and 7d6b2: shaft scroll and affine scale, reversed
    // on the way back. Neither counter measures elapsed time.
    s.scroll = c->half(data + 224);
    s.zoom = c->half(data + 234);
    s.timer = c->word(data + 100);
    s.waiting = phase == 71; // 7e312 tests newKeys & A only
    unsigned old = sprite(c, data + 142), next = sprite(c, data + 143);
    if (phase == 1 && old)
      s.entry = (int16_t)c->half(old + 36);
    if (phase == 12 && old)
      s.lift = (int16_t)c->half(old + 38);
    if (phase == 13 || phase == 65) {
      unsigned ball = sprite(c, data + 211);
      if (ball)
        s.shellY = height(c, ball);
    }
    // The energy sprites flank the actor sprites in the trade
    // struct. They travel in opposite directions at the junction.
    if (phase == 200 || phase == 43 || (phase >= 32 && phase <= 37) ||
        phase == 39) {
      old = sprite(c, data + 144);
      next = sprite(c, data + 145);
    }
    if (old && next) {
      s.outgoingY = height(c, old);
      s.incomingY = height(c, next);
    }
    // 7f1a8 prints the entire expansion immediately. The first frame
    // of 10 still has the old party prompt, before the colour triplet.
    if (((phase == 10 && c->byte(data + 246)) || (phase >= 11 && phase <= 13) ||
         phase == 167 || phase == 267 || (phase >= 68 && phase <= 74)) &&
        !menuText(c, message, 64, s.text, sizeof s.text))
      return false;
  }
  // menuText treats a line break as a space. Keep the trade window's
  // two lines without counting UTF-8 bytes as cartridge glyphs.
  if (s.text[0]) {
    char line[sizeof s.text];
    if (menuTextUntil(c, message, 64, line, sizeof line, 0xfe))
      s.text[strlen(line)] = '\n';
  }
  *out = s;
  return true;
}
