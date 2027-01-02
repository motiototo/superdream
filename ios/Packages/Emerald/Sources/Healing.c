#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Healing.h"
#include "Game.h"
#include "PartyName.h"

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }

enum {
    script = 0x03000e40, tasks = 0x03005e00, sprites = 0x02020630,
    party = 0x020244ec, printer = 0x020201b0, string4 = 0x02021fc4,
    intake = 0x08271973, turn = 0x0827199d, effect = 0x082719a3,
    facePlayer = 0x082719ad, restore = 0x082719b0, thanks = 0x082719f3
};

// All three rooms use the same layout. Match the calling nurse script
// as well as the common subroutine, never the map or the lock alone.
static bool counter(const GameReadPort *c) {
    unsigned save = word(c, 0x03005d8c), caller = word(c, script + 12);
    if ((save & 3) || save < 0x02000000 || save > 0x0203fff8 ||
        word(c, 0x02037318) != 0x08426f48) return false;
    switch (half(c, save + 4)) {
        case 0x0202: return caller == 0x081fc024; // Oldale
        case 0x0408: return caller == 0x08207a06; // Petalburg
        case 0x050b: return caller == 0x08214d80; // Rustboro
        default: return false;
    }
}

static bool member(const GameReadPort *c, unsigned p, HealingSlot *out) {
    if (byte(c, p + 18) != 2 || (byte(c, p + 19) & 7) != 2 ||
        !readPartyName(c, p + 8, 10, out->name)) return false;
    // As in BattleReader, the personality selects one of 24 block orders.
    // Only the Growth block's first halfword identifies the dex portrait.
    static const uint8_t growth[24] = {
        0,0,0,0,0,0, 1,1,2,3,2,3, 1,1,2,3,2,3, 1,1,2,3,2,3
    };
    uint32_t personality = word(c, p), key = personality ^ word(c, p + 4);
    unsigned sum = 0, id = 0;
    for (unsigned i = 0; i < 12; ++i) {
        uint32_t value = word(c, p + 32 + i * 4) ^ key;
        sum += (value >> 16) + (value & 0xffff);
        if (i == 3u * growth[personality % 24]) {
            id = value & 0xffff;
            out->held = (value >> 16) != 0;
        }
    }
    if ((uint16_t)sum != half(c, p + 28) || !id || id > 411 ||
        (id > 251 && id < 277)) return false;
    out->species = id;
    out->status = word(c, p + 80);
    out->level = byte(c, p + 84);
    out->hp = half(c, p + 86);
    out->maxHP = half(c, p + 88);
    return out->level && out->level <= 100 && out->maxHP && out->maxHP <= 714 &&
           out->hp <= out->maxHP && out->status < 0x1000;
}

// The task owns a controller sprite. Its data[2] counts deposited balls,
// then becomes a palette index. Read its actual countdown, including on
// the first sample after resume or a switch from Original.
static bool machine(const GameReadPort *c, HealingState *s) {
    unsigned task = tasks;
    for (; task < tasks + 16 * 40; task += 40)
        if (byte(c, task + 4) == 1 && word(c, task) == 0x080b61e5) break;
    if (task == tasks + 16 * 40) {
        // The task is destroyed before waitfieldeffect resumes the script.
        s->phase = HealingRelease;
        s->ticks = 30;
        return true;
    }
    unsigned slot = half(c, task + 20);
    if (slot >= 64 || half(c, task + 10) != (unsigned)s->count) return false;
    unsigned p = sprites + slot * 68;
    if (!(byte(c, p + 62) & 1) || word(c, p + 28) != 0x080b64c1) return false;
    int phase = half(c, p + 46), timer = half(c, p + 48);
    int index = half(c, p + 50), cycles = half(c, p + 52);
    if (phase < 2) {
        int delay = phase == 0 ? 25 : 32;
        if (index < 1 || index > s->count || (index == s->count) != (phase == 1) ||
            timer < 1 || timer > delay) return false;
        s->phase = HealingLoad;
        s->placed = index;
        s->ticks = delay - timer;
    } else if (phase < 4) {
        if (timer < 1 || timer > 8 || index > 3 || cycles > 3) return false;
        s->phase = HealingPulse;
        s->ticks = 32 * cycles + 8 * index + 8 - timer;
    } else {
        if (phase > 7 || timer > 30) return false;
        s->phase = HealingRelease;
        s->ticks = 30 - timer;
    }
    return true;
}

static bool readState(const GameReadPort *c, HealingState *s, HealingSlot *slots) {
    if (!c || !c->advanced || word(c, 0x030022c4) != 0x08085e5d ||
        !byte(c, 0x03000f2c)) return false;
    unsigned pc = word(c, script + 8);
    if (pc != intake && pc != turn && pc != effect && pc != facePlayer &&
        pc != restore && pc != thanks) return false;
    uint32_t crc = c->crc32;
    if (!emeraldCrc32IsEN0(crc) || !counter(c)) return false;
    bool nested = pc != intake && pc != thanks;
    if (byte(c, script) != (nested ? 2 : 1) ||
        (nested && word(c, script + 16) != 0x08271978)) return false;

    FieldDialogue line;
    if (!fieldDialogueRead(&line, s->text, sizeof(s->text)) || line.choice != -1) return false;
    s->count = byte(c, 0x020244e9);
    if (s->count < 1 || s->count > 6) return false;
    if (pc == restore) {
        s->phase = HealingCommit;
        return true;
    }
    if (pc == thanks) {
        // Only the first line, through its clear-page wait. From the very
        // first glyph of the next page the ordinary DialogueHUD owns input.
        unsigned cursor = word(c, printer);
        if (cursor > string4 + 23 || (cursor == string4 + 23 && !line.waiting)) return false;
        s->phase = HealingThanks;
        s->waiting = line.waiting;
        s->needsRelease = line.waiting && (half(c, 0x030022ec) & 1);
    } else if (pc == effect) {
        s->placed = s->count;
        if (!machine(c, s)) return false;
    } else if (pc == facePlayer) {
        s->phase = HealingRelease;
        s->placed = s->count;
        s->ticks = 30;
    } else {
        s->phase = HealingIntake;
    }
    // The exact center sign from line two of the cartridge greeting.
    char *title = s->title;
    for (unsigned i = 0; i < 14; ++i) {
        unsigned code = byte(c, 0x082726eb + 26 + i);
        if (code == 0) *title++ = ' ';
        else if (code == 0x1b && i == 3) { *title++ = (char)0xc3; *title++ = (char)0xa9; }
        else if (code >= 0xbb && code <= 0xd4) *title++ = 'A' + code - 0xbb;
        else return false;
    }
    *title = 0;
    for (int i = 0; i < s->count; ++i)
        if (!member(c, party + i * 100, &slots[i])) return false;
    return true;
}

bool healingRead(HealingState *out, HealingSlot slots[6]) {
    if (!out || !slots) return false;
    *out = (HealingState){0};
    return readState(gameReadFrame(), out, slots);
}

bool healingVisible(void) {
    HealingState s;
    HealingSlot slots[6];
    return healingRead(&s, slots);
}
