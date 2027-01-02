#include "GameRead.h"
#include "TunnelExit.h"
#include "Game.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyName.h"
#include "PartyRoster.h"

enum {
    mainCallback = 0x030022c4, field = 0x08085e5d, party = 0x081b01b1,
    partyMenu = 0x0203cec4, partyMember = 0x020244ec, partyCount = 0x020244e9,
    fieldMove = 0x0203ceec, useDig = 0x08135761, dig = 91, digAction = 28,
    tasks = 0x03005e00, effect = 0x02038c08, selectedSpecies = 0x0203ccee,
    fromMenu = 0x081b5751, gesture = 0x0813552d, show = 0x08135579, finish = 0x0813561d,
    spinOut = 0x080b7ce5, spinIn = 0x080b7e95, escapeCallback = 0x080b7e49
};

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
static unsigned task(const GameReadPort *c, unsigned fn) {
    for (unsigned t = tasks; t < tasks + 16 * 40; t += 40)
        if (byte(c, t + 4) == 1 && word(c, t) == fn) return t;
    return 0;
}

static unsigned member(const GameReadPort *c, unsigned slot) {
    unsigned count = byte(c, partyCount);
    if (slot >= count || count > 6) return 0;
    unsigned p = partyMember + 100 * slot;
    return (byte(c, p + 19) & 7) == 2 ? p : 0;
}

// Called only after an observed confirmation. The return loaders are
// shared with other menus, so never claim them from a cold sample.
bool tunnelLeaving(uint32_t *tick) {
    const GameReadPort *c = gameReadFrame();
    if (!c || word(c, fieldMove) != useDig ||
        word(c, partyMenu + 4) != 0x080860c9) return false;
    if (tick) *tick = word(c, 0x030022e0);
    unsigned callback = word(c, mainCallback);
    if (callback == party) return byte(c, tasks + 4) == 1 && word(c, tasks) == 0x081b12f9;
    return callback == 0x080860c9 || callback == 0x080860f5;
}

bool tunnelMenuRead(TunnelMenu *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out) return false;
    *out = (TunnelMenu){0};
    if (!c || word(c, mainCallback) != party || word(c, partyMenu + 4) != 0x08086195 ||
        byte(c, partyMenu + 12) || (byte(c, 0x02037fdb) & 128)) return false;
    unsigned slot = byte(c, partyMenu + 13), mon = member(c, slot);
    unsigned p = word(c, partyMenu);
    if (!mon || p < 0x02000000 || p > 0x0203ffe8 || byte(c, tasks + 4) != 1) return false;
    TunnelMenu m = {.slot = slot, .cursor = byte(c, 0x0203cd92), .digRow = -1};
    if (word(c, tasks) == 0x081b3731) {
        m.count = byte(c, p + 23);
        if (m.count < 3 || m.count > 8) return false;
        for (int i = 0; i < m.count; ++i) {
            unsigned id = byte(c, p + 15 + i);
            if (id > 32) return false;
            // MenuActions stores a string pointer and a Thumb handler.
            unsigned label = word(c, 0x08615c08 + 8 * id);
            if (label < 0x08000000 || label >= 0x08ffffe0 ||
                !menuText(c, label, 32, m.labels[i], sizeof(m.labels[i]))) return false;
            if (id == digAction && label == 0x0831977c + 13 * dig) m.digRow = i;
        }
        if (m.digRow < 0) return false;
    } else if (word(c, tasks) == 0x081b56d9 && word(c, fieldMove) == useDig) {
        // The TM screen leaves its previous move in partyMenu + 18.
        // The field command and selected party member are authoritative.
        unsigned species = 0;
        if (growthData(c, mon, &species) < 0 || !species || species > 411 ||
            (species > 251 && species < 277)) return false;
        m.count = 2;
        m.species = species;
        if (!menuText(c, 0x085eae62, 4, m.labels[0], 32) ||
            !menuText(c, 0x085eae66, 3, m.labels[1], 32)) return false;
    } else return false;
    if (m.cursor >= m.count || byte(c, 0x0203cd94) != (unsigned)m.count - 1 ||
        !readPartyName(c, mon + 8, 10, m.name) ||
        !menuText(c, 0x02021fc4, 128, m.prompt, sizeof(m.prompt))) return false;
    *out = m;
    return true;
}

// Spin-out and spin-in are also used by Escape Rope. Require Dig's retained
// party and field move callbacks, then match the live task or installed
// escape callback. A stale task function in an inactive slot is insufficient.
static bool crossing(const GameReadPort *c, unsigned callback, TunnelFrame *f) {
    if (word(c, 0x03005dac) != escapeCallback) return false;
    unsigned t;
    switch (callback) {
    case 0x08085fcd: f->step = 0; break;
    case 0x08137201: f->step = 1; break;
    case 0x081371d5: // Cave-to-daylight transition, in three timed passes.
        if (task(c, 0x08137405)) f->step = 2;
        else if (task(c, 0x08137421)) f->step = 3;
        else if ((t = task(c, 0x081374c5)) && half(c, t + 10) <= 17)
            f->step = 4 + half(c, t + 10);
        else if ((t = task(c, 0x0813750d)) && half(c, t + 12) <= 8)
            f->step = 22 + half(c, t + 12);
        else if ((t = task(c, 0x08137575)) && half(c, t + 12) <= 8)
            f->step = 39 - half(c, t + 12);
        else return false;
        break;
    case 0x08085ffd: {
        // gMain.state provides the resumption point if the app opens
        // inside the loader. Its states 1 and 6 can span two VBlanks.
        unsigned stage = byte(c, 0x030026f8);
        if (stage > 9) return false;
        if (stage < 2) f->step = 40 + stage;
        else if (stage < 6) f->step = 43;
        else if (stage == 6 && !half(c, 0x04000000)) f->step = 44;
        else f->step = 39 + stage;
        break;
    }
    default: return false;
    }
    f->phase = TunnelLoad;
    return true;
}

// Coefficient changes every other field update, followed by the five
// finishing frames. This also locates a resumed game within the fade.
static int fadeStep(const GameReadPort *c, bool out) {
    unsigned p = 0x02037fd8;
    int value = (half(c, p) >> 7) & 31;
    if (value > 8) return 0;
    if (!(byte(c, p + 3) & 128)) return out ? 21 : 22;
    if (byte(c, p + 6) & 2) return (out ? 16 : 17) + (byte(c, p + 5) >> 4);
    int step = out ? 2 * value - 2 : 15 - 2 * value;
    if (byte(c, p + 6) & 4) ++step;
    return step < 0 ? 0 : step;
}

static bool fieldStep(const GameReadPort *c, unsigned actor, TunnelFrame *f) {
    unsigned t;
    if ((t = task(c, spinIn))) {
        unsigned state = half(c, t + 8);
        if (!state) {
            f->phase = TunnelArrival;
            f->step = fadeStep(c, false);
            return true;
        }
        // One turn per frame initially, then the interval increases every
        // fourth turn. Reconstruct the exact subframe after a cold restore.
        int turn = half(c, t + 12), left = half(c, t + 10);
        if (state != 1 || turn > 32 || left > turn / 4) return false;
        f->phase = TunnelEmerge;
        f->face = half(c, t + 38);
        f->step = turn < 4 ? turn : 4 - left;
        for (int i = 4; i <= turn; ++i) f->step += i / 4;
        // An unfinished facing action holds the seventh turn for an update.
        if (turn >= 8 || (turn == 7 && (byte(c, actor) & 128))) ++f->step;
        return true;
    }
    if ((t = task(c, spinOut))) {
        int left = half(c, t + 36);
        if (half(c, t + 8) != 1 || left > 64 || half(c, t + 12) > 12) return false;
        f->face = half(c, t + 38);
        if (left) {
            f->phase = TunnelDive;
            f->step = 64 - left;
        } else {
            f->phase = TunnelFade;
            f->step = fadeStep(c, true);
        }
        return true;
    }
    if (task(c, fromMenu)) {
        f->phase = TunnelReturn;
        f->step = fadeStep(c, false);
        return true;
    }
    if (!(t = task(c, gesture)) && !(t = task(c, show)) && !(t = task(c, finish))) return false;
    // The field command's continuation is split high half first in data[8:9].
    if (half(c, t + 24) != 0x0813 || half(c, t + 26) != 0x57bd ||
        byte(c, actor + 28) != 57) return false;
    if (word(c, t) == gesture) {
        if (word(c, effect) != (unsigned)f->slot) return false;
        unsigned sprite = 0x02020630 + 68 * byte(c, actor + 4);
        int key = byte(c, sprite + 43), left = byte(c, sprite + 44) & 63;
        if (key > 4 || left > (key == 4 ? 7 : 3)) return false;
        f->phase = TunnelCommand;
        f->step = 4 * key + (key == 4 ? 7 : 3) - left;
        if (byte(c, sprite + 63) & 16) f->step = 24;
        if (half(c, sprite + 50) == 2) f->step = 25;
        return true;
    }
    f->phase = TunnelPartner;
    if (word(c, t) == finish) f->step = 89;
    else {
        if (word(c, effect + 4) != f->trainerID || word(c, effect + 8) != f->personality)
            return false;
        unsigned display = task(c, 0x080b88b5);
        if (!display) f->step = 88;
        else {
            int scroll = -(int16_t)half(c, display + 10);
            if (scroll < 0 || scroll > 1376 || scroll % 16) return false;
            f->step = half(c, display + 8) == 1 ? 0 : 1 + scroll / 16;
        }
    }
    return true;
}

bool tunnelExitRead(TunnelFrame *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out) return false;
    *out = (TunnelFrame){0};
    // English-only addresses. Since stage 6 regionMap() also answers for
    // Japanese Emerald, so refuse a Japanese CRC here explicitly.
    if (!c || emeraldCrcIsJP(c) || word(c, fieldMove) != useDig || word(c, partyMenu + 4) != 0x080860c9) return false;
    unsigned cb = word(c, mainCallback), save = word(c, 0x03005d8c);
    if (save < 0x02000000 || save > 0x0203ffd0) return false;
    unsigned slot = byte(c, partyMenu + 13), mon = member(c, slot);
    // Before the gesture, selectedSpecies can still be the last opponent.
    unsigned species = 0;
    if (!mon || growthData(c, mon, &species) < 0 || !species || species > 411 ||
        (species > 251 && species < 277)) return false;
    TunnelFrame f = {.slot = slot, .species = species, .clock = word(c, 0x030022e0),
                     .personality = word(c, mon), .trainerID = word(c, mon + 4)};
    if (cb == field ? !gameLocked() : !crossing(c, cb, &f)) return false;
    // The avatar object survives both visibility flicker and the replacement
    // of the sprite table. Only the object graphic is needed in transit.
    unsigned index = byte(c, 0x02037595);
    if (index >= 16) return false;
    unsigned actor = 0x02037350 + 36 * index;
    if (!(byte(c, actor) & 1) || byte(c, actor + 8) != 255 || byte(c, actor + 4) >= 64)
        return false;
    f.graphic = byte(c, actor + 5);
    if (f.graphic != 0 && f.graphic != 89 && f.graphic != 3 && f.graphic != 93) return false;
    f.face = byte(c, actor + 24) & 15;
    f.map = half(c, save + 4);
    f.x = half(c, save);
    f.z = half(c, save + 2);
    if (cb == field) {
        if (regionMap() != f.map || half(c, actor + 16) != (unsigned)f.x + 7 ||
            half(c, actor + 18) != (unsigned)f.z + 7 || !fieldStep(c, actor, &f)) return false;
    }
    if (f.phase >= TunnelPartner &&
        (word(c, effect) != species || half(c, selectedSpecies) != species)) return false;
    if (f.phase >= TunnelDive && (word(c, effect + 4) < 1 || word(c, effect + 4) > 4))
        return false;
    if (f.phase >= TunnelLoad && (half(c, save + 36) != (unsigned)f.map ||
        half(c, save + 40) != (unsigned)f.x || half(c, save + 42) != (unsigned)f.z)) return false;
    if (f.face < 1 || f.face > 4) return false;
    *out = f;
    return true;
}
