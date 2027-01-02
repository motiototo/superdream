#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Evolution.h"
#include "BagText.h"
#include "PartyName.h"
#include "PartyRoster.h"

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }

enum {
    mainCallback = 0x030022c4, tasks = 0x03005e00, animationID = 0x02024334,
    party = 0x020244ec, names = 0x083185c8, printer = 0x020201b0,
    var1 = 0x02021cc4, var2 = 0x02021dc4, message = 0x02021fc4,
    speciesInfo = 0x083203cc, starting = 0x085cc990, completed = 0x085cc9a6, stopped = 0x085cc9d3
};

// BattleMain waits both during setup and after the task is gone. Only
// accept a live EvolutionScene call from the battle evolution check.
// BPEE saves the caller's r4 (target), r5 (mon), r6 (slot) and lr.
static bool mounting(const GameReadPort *c, EvolutionState *s) {
  unsigned sp;
  const unsigned saved = 0x03007dec;
  // Below the saved low registers are r8-r10 and nine local words.
  const unsigned locals = saved - 12 - 36;
  if (word(c, 0x03005d04) != 0x0803df49 || !c->reg || !c->reg("sp", &sp) ||
      sp < 0x03000000 || (sp & 3) || sp > locals ||
      word(c, saved + 16) != 0x0803df0b || word(c, locals + 24) != 1)
    return false;
  unsigned slot = word(c, saved + 8), mon = word(c, saved + 4), source;
  if (slot >= 6 || word(c, locals + 28) != slot || mon != party + slot * 100 ||
      growthData(c, mon, &source) < 0)
    return false;
  s->slot = slot;
  s->source = source;
  s->target = word(c, saved);
  s->phase = 1; // same opening shot, before the task owns the fade
  return true;
}

static unsigned evolutionTask(const GameReadPort *c) {
    for (unsigned t = tasks; t < tasks + 16*40; t += 40) {
        if (byte(c, t+4) != 1 || word(c, t) != 0x0813e571) continue;
        // The same callback hosts learning, replacing and forgetting moves.
        // Bit 7 stays set on the way back from those screens.
        unsigned phase = half(c, t+8);
        // First move offer: the result printer has closed but the
        // learner has yet to start its own message. Never cover a choice.
        if (phase == 22 && (half(c, t + 14) & ~1u) == 0x80 &&
            !half(c, t + 20) && !byte(c, printer + 27) && !half(c, t + 26)) {
          unsigned move = half(c, 0x020244e2);
          if (move && move <= 354)
            return t;
        }
        if (phase >= 1 && phase <= 19 && !(half(c, t+14) & ~1u)) return t;
    }
    return 0;
}

bool evolutionVisible(void) {
  EvolutionState s;
  return evolutionRead(&s);
}

static bool species(const GameReadPort *c, unsigned id, char *name) {
    return id && id <= 411 && (id <= 251 || id >= 277)
        && menuText(c, names + id*11, 11, name, 32);
}

// Validate the expanded message against this cartridge's actual template.
// Only reveal bytes passed by window zero's printer. State 15 is shared by
// both endings, even on a cold restore with a custom nickname.
static bool caption(const GameReadPort *c, EvolutionState *s) {
    if (s->phase == 1) return true; // old battle printer during fade-in
    unsigned end = word(c, printer), step = byte(c, printer+28);
    if (end < message || end > message+80 || half(c, printer+4) != 0x100 ||
        byte(c, printer+27) > 1 || (step != 0 && step != 2 && step != 5)) return false;
    unsigned pattern = starting;
    if (s->phase == 15 || s->phase == 16 || s->phase == 22)
      pattern = s->cancelled ? stopped : completed;
    unsigned p = message, substitution = 0;
    size_t used = 0;
    for (unsigned i = 0; i < 80; ++i) {
        unsigned b = byte(c, p);
        if (substitution && byte(c, substitution) == 0xff) substitution = 0;
        if (!substitution && byte(c, pattern) == 0xfd) {
            unsigned index = byte(c, pattern+1);
            if (index != 2 && index != 3) return false;
            substitution = index == 2 ? var1 : var2;
            pattern += 2;
        }
        if (b != byte(c, substitution ? substitution++ : pattern++)) return false;
        if (b == 0xff) {
            bool active = byte(c, printer+27);
            if (end > p+1 || active != (end <= p)) return false;
            s->waiting = active && step == 2 && end == p && byte(c, end-1) == 0xfb;
            s->printing = active && step == 0 && end < p &&
                (byte(c, end) < 0xfb || byte(c, end) == 0xfe);
            s->text[used] = 0;
            return true;
        }
        ++p;
        if (b == 0xfc) { // wait for fanfare
            if (byte(c, p++) != 10 || byte(c, pattern++) != 10) return false;
            continue;
        }
        if (p > end || b == 0xfb) continue;
        char ch[2] = {0};
        const char *glyph = ch;
        if (b >= 0xbb && b <= 0xd4) ch[0] = 'A' + b - 0xbb;
        else if (b >= 0xd5 && b <= 0xee) ch[0] = 'a' + b - 0xd5;
        else if (b >= 0xa1 && b <= 0xaa) ch[0] = '0' + b - 0xa1;
        else if (!b) glyph = " ";
        else if (b == 0xfe) glyph = "\n";
        else if (b == 0x1b) glyph = "é";
        else if (b >= 0xab && b <= 0xba) {
            static const char *const marks[] = {
                "!", "?", ".", "-", "·", "…", "“", "”", "‘", "’", "♂", "♀", "₽", ",", "×", "/"
            };
            glyph = marks[b-0xab];
        } else return false;
        size_t n = strlen(glyph);
        if (used+n >= sizeof(s->text)) return false;
        memcpy(s->text+used, glyph, n);
        used += n;
    }
    return false;
}

// Normal/Flying is a flyer and Ground/Dragon a dragon. Otherwise the first type leads.
static int element(const GameReadPort *c, unsigned id) {
    unsigned first = byte(c, speciesInfo+28*id+6), other = byte(c, speciesInfo+28*id+7);
    return !first || (first == 4 && other == 16) ? other : first;
}

bool evolutionRead(EvolutionState *out) {
    if (!out) return false;
    *out = (EvolutionState){0};
    const GameReadPort *c = gameReadFrame();
    if (!c || !c->advanced)
      return false;
    unsigned cb = word(c, mainCallback);
    if ((cb != 0x0813e3a5 && cb != 0x08038421) || !emeraldIsEN0(c))
      return false;
    EvolutionState s = {0};
    unsigned t = 0;
    if (cb == 0x08038421) {
      if (!mounting(c, &s))
        return false;
    } else {
      t = evolutionTask(c);
      if (!t)
        return false;
      s.slot = half(c, t + 28);
      s.phase = half(c, t + 8);
      s.source = half(c, t + 10);
      s.target = half(c, t + 12);
    }
    unsigned count = byte(c, party - 3);
    if (s.slot >= count || count > 6)
      return false;
    unsigned mon = party + 100 * s.slot;
    s.level = byte(c, mon + 84);
    s.frame = word(c, 0x030022e0);
    s.held = half(c, 0x030022ec);
    // var1 retains the pre-evolution nickname after an automatic rename.
    char target[32];
    if (s.level < 1 || s.level > 100 || byte(c, mon + 18) != 2 ||
        s.source == s.target || !species(c, s.source, s.before) ||
        !species(c, s.target, s.after) ||
        !readPartyName(c, t ? var1 : mon + 8, 10, s.nickname))
      return false;
    if (t && (!menuText(c, var2, 11, target, 32) || strcmp(target, s.after)))
      return false;
    s.element = element(c, s.target);
    unsigned id = word(c, mon) ^ word(c, mon+4);
    s.shiny = ((id & 65535) ^ (id >> 16)) < 8;
    if (!t) {
      *out = s;
      return true;
    }
    s.cancelled = (s.phase >= 17 && s.phase <= 19) || half(c, t + 26) == 1;
    s.transformed = s.phase >= 9 && !s.cancelled;
    if (!caption(c, &s)) return false;
    if (s.phase == 22)
      s.text[0] = 0;
    if (s.phase == 16 && s.transformed && !s.waiting && !s.printing) {
      unsigned blend = half(c, 0x02037fd8);
      if (blend >> 11 == 16 && ((blend >> 6) & 31) <= 16)
        s.fade = (blend >> 6) & 31;
    }

    // The B check tests heldKeys == B, data[3] bit 0 and the live animation
    // task. The latter dies several frames before data[0] leaves phase 8.
    unsigned index = byte(c, animationID);
    if (s.phase == 8 && (half(c, t+14) & 1) && index < 16) {
        unsigned a = tasks + 40*index, fn = word(c, a);
        s.canCancel = byte(c, a+4) == 1 && (fn == 0x0817c511 || fn == 0x0817c561);
    }
    // The background task counts from the first gathered spark, including
    // after a restore halfway through the alternating silhouettes.
    for (unsigned a = tasks; a < tasks + 16*40; a += 40)
        if (byte(c, a+4) == 1 && word(c, a) == 0x0813fded) s.effect = half(c, a+18);
    *out = s;
    return true;
}

// A plain evolution destroys its task before the trainer battle hands back
// to the field. Follow that result only while the same script is suspended.
// A move offer, another evolution or the first overworld frame ends the shot.
bool evolutionReturn(EvolutionState *s) {
  if (!s || s->phase != 16 || !s->transformed || s->fade != 16)
    return false;
  const GameReadPort *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) ||
      word(c, mainCallback + 4) != 0x080b1919 || !byte(c, 0x03000f2c) ||
      byte(c, 0x0202433a) != 1 || word(c, 0x02024068) ||
      word(c, 0x02024214) != 0x082da96c || byte(c, printer + 27))
    return false;
  unsigned frame = word(c, 0x030022e0);
  if (frame - s->frame > 1)
    return false;
  unsigned main = word(c, 0x03005d04);
  int stage;
  switch (word(c, mainCallback)) {
  case 0x08038421:
    if (main == 0x0803df49)
      stage = 1;
    else if (main == 0x0803deb5)
      stage = 2;
    else if (main == 0x0803df71)
      stage = 3;
    else
      return false;
    for (unsigned t = tasks; t < tasks + 16 * 40; t += 40)
      if (byte(c, t + 4) && word(c, t) == 0x0813e571)
        return false;
    break;
  case 0x080861cd:
  case 0x080860f5:
    if (main != 0x0803df71 || word(c, mainCallback - 4) != 0x08085e05 ||
        byte(c, 0x030026f8) > 3)
      return false;
    stage = 4 + byte(c, 0x030026f8);
    break;
  default:
    return false;
  }
  if (stage < s->returning || stage > s->returning + 1 || !caption(c, s))
    return false;
  s->returning = stage;
  s->frame = frame;
  s->held = half(c, 0x030022ec);
  return true;
}
