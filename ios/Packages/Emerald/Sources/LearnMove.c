#include "GameRead.h"
#include "EmeraldVersion.h"
#include "LearnMove.h"
#include "BagIcon.h"
#include "BagText.h"
#include "PartyName.h"

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }

enum {
    callback = 0x030022c4, vblank = 0x030022e0, tasks = 0x03005e00, fade = 0x02037fdb,
    playerParty = 0x020244ec, partyCount = 0x020244e9, pendingMove = 0x020244e2,
    printer = 0x020201b0, displayed = 0x02022e2c, choice = 0x02024333,
    battle = 0x08038421, battleMain = 0x03005d04, script = 0x02024214,
    learnStep = 0x02024493, returnBattle = 0x080a92f9, reloadBattle = 0x080a933d,
    evolution = 0x0813e3a5, evolutionTask = 0x0813e571, returnEvolution = 0x0813dd7d,
    checkEvolution = 0x0803deb5, waitEvolution = 0x0803df49, endBattle = 0x0803df71,
    returnField = 0x080861cd, reloadField = 0x080860f5,
    summary = 0x0203cf1c, loadSummary = 0x081bfae5, runSummary = 0x081bfab5,
    enter = 0x081c171d, selectMove = 0x081c174d, rejectHM = 0x081c1941,
    turnPage = 0x081c0b8d, finishPage = 0x081c0c69, leave = 0x081c0485
};

static bool emerald(const GameReadPort *c) {
    if (!c || !c->advanced || !emeraldHeaderIsBPEE0(c)) return false;
    uint32_t crc = c->crc32;
    return emeraldCrc32IsEN0(crc);
}

static bool romText(const GameReadPort *c, unsigned p, char *out, unsigned capacity) {
    return p >= 0x08000000 && p <= 0x09000000 - capacity && menuText(c, p, capacity, out, capacity);
}

// Same display units as Party Summary. This screen's fifth row is a move
// ID, not a fifth party slot. It has no saved PP count or bonus bits.
bool learnMoveDetail(int id, int pp, int boosts, LearnMoveDetail *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out || id < 1 || id > 354 || boosts < 0 || boosts > 3 || pp < -1 ||
        (pp == -1 && boosts) || !emerald(c)) return false;
    unsigned data = 0x0831c898 + 12*id, contest = 0x0858c2b4 + 8*id;
    unsigned type = byte(c, data+2), effect = byte(c, contest), category = byte(c, contest+1) & 7;
    int base = byte(c, data+4), maximum = base + base*boosts/5;
    if (type > 17 || effect > 47 || category > 4 || !base || pp > maximum) return false;
    static const unsigned categories[] = {
        0x085eb0e8, 0x085eb0ed, 0x085eb0f4, 0x085eb0f9, 0x085eb0ff
    };
    *out = (LearnMoveDetail){.move = {
        .id = id, .pp = pp < 0 ? base : pp, .maxPP = maximum,
        .power = byte(c, data+1), .accuracy = byte(c, data+3), .category = category,
        .appeal = byte(c, 0x0858cdcc + 4*effect + 1)/10,
        .jam = byte(c, 0x0858cdcc + 4*effect + 2)/10
    }};
    for (int i = 0; i < 8; ++i)
        if (half(c, 0x08329eea + 2*i) == (unsigned)id) out->hm = true;
    PartyMove *m = &out->move;
    return romText(c, 0x0831977c + 13*id, m->name, sizeof(m->name)) &&
           romText(c, 0x0831ae38 + 7*type, m->type, sizeof(m->type)) &&
           romText(c, word(c, 0x0861c524 + 4*(id-1)), m->description, sizeof(m->description)) &&
           romText(c, categories[category], out->contest, sizeof(out->contest)) &&
           romText(c, word(c, 0x08587c50 + 4*effect), m->effect, sizeof(m->effect));
}

// Read only what window zero has actually printed. Both callers expand
// the nickname, old move and new move into this buffer. The count-in has
// embedded pauses and a sound command, which are never text or input.
static bool message(const GameReadPort *c, LearnMoveState *s) {
    unsigned end = word(c, printer), active = byte(c, printer+27), step = byte(c, printer+28);
    if (byte(c, printer+4) || byte(c, printer+5) != 1 || active > 1 || step > 6 ||
        end < displayed || end > displayed+128) return false;
    size_t used = 0;
    for (unsigned p = displayed; p < end;) {
        unsigned ch = byte(c, p++);
        if (ch == 0xff) {
            if (p != end || active) return false;
            break;
        }
        if (ch == 0xfb) continue;
        if (ch == 0xfc) {
            if (p == end) return false;
            switch (byte(c, p++)) {
                case 8: p++; break;
                case 10: break;
                case 16: p += 2; break;
                default: return false;
            }
            if (p > end) return false;
            continue;
        }
        char glyph[32] = " ";
        if (ch != 0xfe && !readPartyName(c, p-1, 1, glyph)) return false;
        size_t n = strlen(glyph);
        if (used + n >= sizeof(s->message)) return false;
        memcpy(s->message + used, glyph, n);
        used += n;
    }
    if (!active && (!used || byte(c, end-1) != 0xff)) return false;
    s->waiting = active && (step == 1 || step == 2);
    if (s->mode == LearnMessage) {
        s->ready = active;
    } else {
        s->cursor = byte(c, choice);
        if (active || s->cursor > 1) return false;
        s->ready = true;
    }
    return true;
}

static bool battlePage(const GameReadPort *c, unsigned cb, LearnMoveState *s) {
    // PC and communication bytes can outlive their script. Only the
    // level-up script's exact print / choice instructions own this UI.
    if (word(c, battleMain) != 0x0803e019) return false;
    unsigned pc = word(c, script), step = byte(c, learnStep);
    if (cb != battle) return pc == 0x082dabf4 && step == 3;
    s->step = pc;
    switch (pc) {
        case 0x082dabe3: case 0x082dabe4: case 0x082dabf9:
        case 0x082dac08: case 0x082dac10:
            return true; // script dispatch, before the printer owns window zero
        case 0x082dabf4: // Delete a move?
        case 0x082dac03: // Stop learning?
            if (step != 1) return step <= 5;
            if (word(c, 0x02024068)) return false;
            s->mode = pc == 0x082dabf4 ? LearnReplace : LearnStop;
            break;
        case 0x082dac19: case 0x082dac1a: case 0x082dac1d:
            // Learning into an empty slot jumps straight to this fanfare.
            if (step != 4) return true;
            // fall through
        case 0x082dabe7: case 0x082dabea: case 0x082dabed: case 0x082dabee:
        case 0x082dabfc: case 0x082dabfd: case 0x082dac0b: case 0x082dac13:
        case 0x082dac16: case 0x082dac20: case 0x082dac23: case 0x082dac26:
            s->mode = LearnMessage;
            break;
        default: return false;
    }
    return message(c, s);
}

static unsigned activeTask(const GameReadPort *c, unsigned function) {
    for (unsigned p = tasks; p < tasks + 16*40; p += 40)
        if (byte(c, p+4) == 1 && word(c, p) == function) return p;
    return 0;
}

// The trainer script is suspended through evolution and the field loader.
// Its battle PC and expanded text can both persist long after control returns.
static bool trainerVictory(const GameReadPort *c) {
    return word(c, 0x02022fec) == 0x0c && byte(c, 0x0202433a) == 1 &&
           !word(c, 0x02024068) && word(c, script) == 0x082da96c &&
           word(c, callback+4) == 0x080b1919 && byte(c, 0x03000f2c);
}

// Phases 15 and 16 also close ordinary evolutions. Match the entire
// finished line against the ROM template, evolved nickname and move.
static bool finishedResult(const GameReadPort *c, unsigned t, unsigned step, LearnMoveState *s) {
    unsigned slot = half(c, t+28), count = byte(c, partyCount);
    if (!trainerVictory(c) || word(c, battleMain) != waitEvolution ||
        half(c, t+14) != 0x81 || half(c, t+26) || slot >= count || count > 6 ||
        byte(c, printer+27) || byte(c, printer+28)) return false;
    unsigned pattern = step == 9 ? 0x085c9bba : 0x085c9c59;
    unsigned p = displayed;
    for (;;) {
        unsigned ch = byte(c, pattern++);
        if (ch == 0xfd) {
            unsigned index = byte(c, pattern++);
            unsigned src = index ? 0x0831977c + 13*s->candidate : playerParty + 100*slot + 8;
            unsigned limit = index ? 12 : 10;
            for (unsigned i = 0; i < limit && byte(c, src+i) != 0xff; ++i)
                if (byte(c, p++) != byte(c, src+i)) return false;
        } else {
            if (byte(c, p++) != ch) return false;
            if (ch == 0xff) break;
        }
    }
    s->mode = LearnMessage;
    return word(c, printer) == p && message(c, s);
}

// The result is still on screen while Emerald blends BG and OBJ on
// alternating VBlanks. Derive the intermediate tick from the palette half.
static bool resultFade(const GameReadPort *c, LearnMoveState *s) {
    unsigned blend = half(c, fade-3), mix = (blend >> 6) & 31;
    unsigned flags = byte(c, fade+3);
    if (half(c, fade-1) != 0x8000 || blend >> 11 != 16 || mix > 16) return false;
    if (flags & 2) {
        if (mix != 16) return false;
        s->dim = 16;
    } else {
        if (word(c, fade-7) != 0xffffffff) return false;
        s->dim = mix < 2 ? 0 : mix - 2 + ((flags & 4) != 0);
    }
    s->frame = word(c, vblank);
    return true;
}

bool learnMoveReturning(int candidate, uint32_t fadedAt) {
    const GameReadPort *c = gameReadFrame();
    if (!emerald(c) || !trainerVictory(c) || candidate < 1 || candidate > 354 ||
        half(c, pendingMove) != (unsigned)candidate || byte(c, printer+27) ||
        word(c, vblank) - fadedAt > 20) return false;
    unsigned main = word(c, battleMain);
    switch (word(c, callback)) {
        case battle:
            return (main == waitEvolution || main == checkEvolution || main == endBattle) &&
                   !activeTask(c, evolutionTask) && ((half(c, fade-3) >> 6) & 31) == 16;
        case returnField: case reloadField:
            // The loader resets palettes and installs overworld tasks under black.
            return main == endBattle && word(c, callback-4) == 0x08085e05 &&
                   byte(c, 0x030026f8) <= 3;
        default: return false;
    }
}

static bool evolutionPage(const GameReadPort *c, unsigned cb, LearnMoveState *s) {
    unsigned t = activeTask(c, evolutionTask);
    if (!t) return false;
    unsigned state = half(c, t+8), step = half(c, t+20);
    s->step = state*256 + step;
    s->evolution = true;
    if (cb == returnEvolution) return state == 22 && step == 6;
    if ((state == 15 && step == 9) || (state == 16 && (step == 9 || step == 11))) {
        return finishedResult(c, t, step, s) && (state == 15 || resultFade(c, s));
    }
    if (state == 22) {
        switch (step) {
            case 0: case 5: case 6: case 7: case 10: case 11: return true;
            case 1: case 2: case 3: case 8: case 9: s->mode = LearnMessage; break;
            case 4:
                if (half(c, t+22) == 5 && half(c, t+24) == 10) s->mode = LearnReplace;
                else if (half(c, t+22) == 11 && !half(c, t+24)) s->mode = LearnStop;
                else return false;
                break;
            default: return false;
        }
    } else if (state == 20 || state == 21 || (state == 15 && step == 11)) {
        s->mode = LearnMessage;
    } else return false;
    return message(c, s);
}

#include "TeachReader.h"

static bool picker(const GameReadPort *c, unsigned cb, LearnMoveState *s) {
    unsigned p = word(c, summary);
    if (p < 0x02000000 || p > 0x0203be00 || (p & 3) || word(c, p) != playerParty ||
        byte(c, p+0x40bc) != 3 || half(c, p+0x40c4) != (unsigned)s->candidate) return false;
    unsigned dest = word(c, p+4);
    if (dest == returnEvolution) {
        if (!evolutionPage(c, dest, s)) return false;
    } else if (dest == returnTeaching) {
      if ((!s->machine && !s->tutor) ||
          byte(c, p + 0x40be) != byte(c, partyState + 13))
        return false;
    } else if (dest == returnReminder) {
        if (!s->reminder || byte(c, p+0x40be) != half(c, reminderSlot)) return false;
    } else if (dest != returnBattle || !battlePage(c, dest, s)) return false;
    // The loader publishes the pointer several frames before it copies
    // the Pokémon. Keep the prior page inert until the task takes over.
    if (cb == loadSummary) return true;

    // Task zero is still the evolution task in the second flow.
    unsigned t = activeTask(c, selectMove);
    if (!t && !activeTask(c, enter) && !activeTask(c, leave)) {
        unsigned turn = activeTask(c, turnPage);
        if (!turn) turn = activeTask(c, finishPage);
        // Machine teaching and the Reminder share the Contest -> Battle scroll.
        // Both retain the picker continuation but neither accepts input.
        if (!turn && (s->reminder || dest == returnTeaching) &&
            byte(c, p + 0x40c0) == 2) {
          turn = activeTask(c, 0x081c0cc5);
          if (!turn)
            turn = activeTask(c, 0x081c0d45);
        }
        if (turn) {
            if (word(c, turn+36) != selectMove) return false;
        } else if (!activeTask(c, rejectHM)) return false;
        else s->mode = LearnBlocked;
    }
    unsigned slot = byte(c, p+0x40be), count = byte(c, partyCount);
    unsigned tab = byte(c, p+0x40c0), cursor = byte(c, p+0x40c6);
    unsigned species = half(c, p+0x70), level = byte(c, p+0x75);
    if (slot >= count || count > 6 || (tab != 2 && tab != 3) || cursor > 4 ||
        !species || (species > 251 && species < 277) || species > 411 ||
        species != half(c, p+0x72) || !level || level > 100 || byte(c, p+0x1e) != 2 ||
        word(c, p+12) != word(c, playerParty+100*slot) ||
        !readPartyName(c, p+0x14, 10, s->nickname)) return false;
    s->slot = slot;
    s->species = species;
    s->level = level;
    s->cursor = cursor;
    s->contest = tab == 3;
    for (int i = 0; i < 4; ++i) {
        int id = half(c, p+0x84+2*i);
        if (!id || id > 354 || id == s->candidate) return false;
        s->known[i] = (LearnSlot){id, byte(c, p+0x8c+i), (byte(c, p+0x78) >> (2*i)) & 3};
    }
    if (s->mode == LearnBlocked) {
        if (!romText(c, 0x085ea4cb, s->message, sizeof(s->message))) return false;
    } else s->mode = LearnPicker;
    s->ready = (t || s->mode == LearnBlocked) && !(byte(c, fade) & 128);
    return true;
}

bool learnMoveRead(LearnMoveState *out) {
    if (!out) return false;
    *out = (LearnMoveState){0};
    const GameReadPort *c = gameReadFrame();
    if (!c || !c->advanced) return false;
    unsigned cb = word(c, callback);
    LearnMoveState s = {.cursor = -1};
    bool (*readPage)(const GameReadPort *, unsigned, LearnMoveState *);
    switch (cb) {
        case loadSummary: case runSummary: {
            unsigned p = word(c, summary);
            if (p < 0x02000000 || p > 0x0203be00 || (p&3)) return false;
            if (word(c, p+4) == returnTeaching && !teaching(c, cb, &s)) return false;
            if (word(c, p+4) == returnReminder) {
                if (!atReminder(c, 0x08201418)) return false;
                s.reminder = true;
                s.candidate = half(c, p+0x40c4);
            }
            readPage = picker;
            break;
        }
        case reminderMenu: case returnReminder: readPage = reminder; break;
        case teachParty: readPage = reminderTeam(c) ? reminder : teaching; break;
        case fieldBag: case reloadBag: case openTeaching: case openParty:
        case openPicker: case returnTeaching: case returnBag: readPage = teaching; break;
        case battle: case returnBattle: case reloadBattle: readPage = battlePage; break;
        case evolution: case returnEvolution: readPage = evolutionPage; break;
        default: return false;
    }
    if (!s.machine && !s.tutor && !s.reminder && readPage != reminder)
      s.candidate = half(c, pendingMove);
    if (readPage != teaching && readPage != reminder && (!s.candidate || s.candidate > 354)) return false;
    if (!emerald(c) || !readPage(c, cb, &s) || (!s.reminder && !s.candidate) || s.candidate > 354) return false;
    // Some summary redraws span several VBlanks. A neutral emulated
    // frame is insufficient until gMain has actually sampled the release.
    s.keysHeld = half(c, 0x030022ec) != 0;
    *out = s;
    return true;
}

bool learnMoveVisible(void) {
    LearnMoveState state;
    return learnMoveRead(&state);
}

bool learnMovePortrait(uint32_t pixels[4096]) {
    LearnMoveState s;
    if (!pixels || !learnMoveRead(&s) || (s.mode != LearnPicker && s.mode != LearnBlocked)) return false;
    const GameReadPort *c = gameReadFrame();
    unsigned id = byte(c, word(c, summary) + 0x40d3), sprite = 0x02020630 + id*68;
    if (id >= 64 || (byte(c, sprite+62) & 5) != 1 || !menuPortrait(c, sprite, 3, pixels)) return false;
    // During entry the sprite can be bound two frames before OBJ DMA.
    // Don't let a valid but still transparent tile sheet enter the UI cache.
    for (int i = 0; i < 4096; ++i)
        if (pixels[i]) return true;
    return false;
}
