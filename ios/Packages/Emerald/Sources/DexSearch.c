// English Emerald rev. 0. The picker and the filtered list are owned by
// the cartridge. In particular, never re-run a filter against the save.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "DexSearch.h"
#include "BagIcon.h"
#include "BagText.h"

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned half(const GameReadPort *c, unsigned a) { return c->half(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }

enum {
    task = 0x03005e00, viewPtr = 0x02039b4c, callback = 0x030022c4,
    search = 0x080bbd1d, initSearch = 0x080c12e1, drawTabs = 0x080c1571, tabs = 0x080c15b1,
    drawFields = 0x080c16cd, fields = 0x080c170d, drawOptions = 0x080c1b65, options = 0x080c1bcd,
    filter = 0x080c19a5, waitSound = 0x080c1a4d, report = 0x080c1ab9,
    exitSearch = 0x080c1d39, fadeSearch = 0x080c1d71,
    build = 0x080bbe71, list = 0x080bbeb9, scroll = 0x080bc0a9, shortcuts = 0x080bc0f9,
    openEntry = 0x080bc2d5, entry = 0x080bc361, backToBook = 0x080bc3dd, closeBook = 0x080bc47d,
    drawInfo = 0x080bea25, readInfo = 0x080bedf5, turnInfo = 0x080bf039, leaveInfo = 0x080bf071,
    hints = 0x0856ed30, parameters = 0x0856efc8, names = 0x083185c8,
    hoenn = 0x0831d94c, national = 0x0831dc82, entries = 0x0856b5b0, prints = 0x0856e694
};

static bool ram(unsigned p, unsigned size) {
    return p >= 0x02000000 && p <= 0x02040000 - size && !(p & 3);
}

static bool text(const GameReadPort *c, unsigned p, unsigned max, char *out, size_t size) {
    return p >= 0x08000000 && p <= 0x09000000 - max && menuText(c, p, max, out, size);
}

static unsigned childTask(const GameReadPort *c) {
    unsigned id = half(c, task + 8);
    return id > 0 && id < 16 ? task + id * 40 : 0;
}

// Same three-part test as IsNationalPokedexEnabled. The current listing
// alone cannot distinguish a locked Hoenn Dex from a chosen Hoenn Dex.
static bool unlocked(const GameReadPort *c) {
    unsigned a = word(c, 0x03005d8c), b = word(c, 0x03005d90);
    return ram(a, 0x142a) && ram(b, 0x1b) && byte(c, b + 0x1a) == 0xda &&
        half(c, a + 0x139c + 2 * 0x46) == 0x302 && (byte(c, a + 0x1270 + 0x896 / 8) & 64);
}

static bool form(const GameReadPort *c, unsigned p, DexSearchState *s) {
    unsigned t = childTask(c);
    if (!t) return false;
    if (!byte(c, t + 4)) { // DestroyTask precedes the parent handoff by one frame.
        if (word(c, t) != fadeSearch) return false;
        s->mode = DexLeaving;
        return true;
    }
    unsigned fn = word(c, t), data = t + 8, help = 0;
    s->tab = half(c, data);
    s->field = half(c, data + 2);
    if (s->tab > 2 || s->field > 6) return false;
    s->canSwitch = unlocked(c);
    for (int i = 0; i < 6; i++) {
        // The ROM descriptor indexes a pair of task data slots. Scrolling
        // moves the window under a stationary cursor after the sixth line.
        unsigned desc = parameters + 8 * i;
        unsigned line = half(c, data + 2 * byte(c, desc + 4));
        unsigned top = half(c, data + 2 * byte(c, desc + 5));
        unsigned count = byte(c, desc + 6);
        if (line >= 6 || line + top >= count || (top && top + 6 > count)) return false;
        s->values[i] = line + top;
    }
    switch (fn) {
        case initSearch:
            // The defaults come from the book's saved listing, even when
            // opening SELECT a second time from a differently sorted result.
            s->values[4] = half(c, p + 0x618);
            s->values[5] = half(c, p + 0x614);
            if (s->values[4] > 5 || s->values[5] > 1) return false;
            // fall through
        case drawTabs: case tabs:
            s->mode = DexTabs;
            help = word(c, hints + 8 * s->tab);
            break;
        case drawFields: case fields: case drawOptions: case options:
            if (s->tab == 2 || (s->tab == 1 && s->field < 4) ||
                (s->field == 5 && !s->canSwitch)) return false;
            s->mode = (fn == drawOptions || fn == options) ? DexOptions : DexFields;
            help = word(c, hints + 24 + 12 * s->field);
            if (s->mode == DexOptions) {
                if (s->field == 6) return false;
                unsigned texts = word(c, parameters + 8 * s->field);
                unsigned detail = word(c, texts + 8 * s->values[s->field]);
                if (byte(c, detail) != 255) help = detail;
            }
            break;
        case filter: case waitSound:
            s->mode = DexSearching;
            help = 0x085e875b;
            break;
        case report:
            // The old book cursor can exceed the new count until A is pressed.
            s->count = half(c, p + 0x60c);
            if (s->count > (s->values[5] ? 386 : 202)) return false;
            s->mode = s->count ? DexComplete : DexEmpty;
            help = s->count ? 0x085e8773 : 0x085e8785;
            break;
        case exitSearch: case fadeSearch:
            s->mode = DexLeaving;
            return true;
        default: return false;
    }
    if (s->values[5] && !s->canSwitch) return false;
    s->ready = fn == tabs || fn == fields || fn == options || fn == report;
    return text(c, help, 96, s->help, sizeof(s->help));
}

static unsigned snapshot(const GameReadPort *c, DexSearchState *s) {
    if (!c || !c->advanced || word(c, callback) != 0x080bb775 ||
        !byte(c, task + 4)) return 0;
    unsigned fn = word(c, task);
    if (fn != search && (fn < build || fn > closeBook)) return 0;
    uint32_t crc = c->crc32;
    unsigned p = word(c, viewPtr);
    if (!emeraldCrc32IsEN0(crc) || !ram(p, 0x664)) return 0;
    *s = (DexSearchState){.menu = -1};
    if (fn == search) {
        if (!form(c, p, s)) return 0;
    } else {
        unsigned mode = half(c, p + 0x612);
        s->national = mode == 1;
        s->order = half(c, p + 0x616);
        s->count = half(c, p + 0x60c);
        s->cursor = half(c, p + 0x60e);
        if (mode > 1 || s->order > 5 || s->count > (mode ? 386 : 202) ||
            s->cursor >= s->count || !(byte(c, p + 4 * s->cursor + 2) & 1)) return 0;
        s->mode = DexResults;
        switch (fn) {
            case build: case scroll: break;
            case list:
                s->ready = !half(c, p + 0x652);
                break;
            case shortcuts:
                s->mode = DexShortcuts;
                s->menu = byte(c, p + 0x650);
                if (s->menu > 4) return 0;
                s->ready = half(c, p + 0x652) == 96;
                break;
            case openEntry:
                s->mode = DexResultEntry;
                break;
            case entry: {
                unsigned child = childTask(c);
                if (!child) return 0;
                unsigned sub = word(c, child);
                if (!byte(c, child + 4)) {
                    if (sub != leaveInfo) return 0;
                    break;
                }
                // The same parent lives under Area, Cry and Size.
                s->tab = byte(c, p + 0x64d);
                if (s->tab > 3 || (sub != drawInfo && sub != readInfo &&
                                   sub != turnInfo && sub != leaveInfo))
                  return 0;
                s->mode = DexResultEntry;
                s->ready = sub == readInfo;
                break;
            }
            case backToBook: case closeBook: s->mode = DexLeaving; break;
            default: return 0;
        }
    }
    // Some redraws span multiple VBlanks. A releasing Pad is not sufficient
    // until ReadKeys has actually sampled it and the palette fade is done.
    s->ready = s->ready && !half(c, 0x030022ec) && !(byte(c, 0x02037fdb) & 128);
    return p;
}

bool dexSearchRead(DexSearchState *out) {
    return out && snapshot(gameReadFrame(), out);
}

bool dexSearchVisible(void) {
    DexSearchState state;
    return dexSearchRead(&state);
}

int dexSearchOptions(int field, DexSearchOption out[18]) {
    const GameReadPort *c = gameReadFrame();
    DexSearchState s;
    if (!out || field < 0 || field >= 6 || !snapshot(c, &s) || s.mode == DexLeaving ||
        (field == 5 && !s.canSwitch)) return 0;
    unsigned desc = parameters + field * 8, table = word(c, desc);
    int n = byte(c, desc + 6);
    if (n < 1 || n > 18) return 0;
    for (int i = 0; i < n; i++) {
        if (!text(c, word(c, table + i * 8 + 4), 24, out[i].label, sizeof(out[i].label))) return 0;
    }
    return n;
}

static bool results(const DexSearchState *s) {
    return s->mode == DexResults || s->mode == DexShortcuts || s->mode == DexResultEntry;
}

bool dexSearchList(IndexBookRow *rows, int count) {
    const GameReadPort *c = gameReadFrame();
    DexSearchState s;
    unsigned p = snapshot(c, &s);
    if (!p || !rows || !results(&s) || count != s.count) return false;
    // Like IndexBook, resolve national IDs through the ROM. Here numerical
    // results are compacted, so the displayed number is never the row index.
    uint16_t ids[387] = {0};
    for (int i = 1; i <= 411; i++) {
        if (i > 251 && i < 277) continue;
        unsigned n = half(c, national + 2 * (i - 1));
        if (!n || n > 386 || ids[n]) return false;
        ids[n] = i;
    }
    for (int i = 0; i < count; i++) {
        unsigned n = half(c, p + i * 4), flags = byte(c, p + i * 4 + 2) & 3;
        if (!n || n > 386 || !ids[n] || !(flags & 1)) return false;
        unsigned id = ids[n];
        ids[n] = 0;
        int number = s.national ? n : half(c, hoenn + 2 * (id - 1));
        if (number < 1 || number > (s.national ? 386 : 202)) return false;
        rows[i] = (IndexBookRow){.species = id, .number = number, .caught = flags == 3};
        if (!text(c, names + id * 11, 11, rows[i].name, sizeof(rows[i].name))) return false;
    }
    return true;
}

static unsigned focused(const GameReadPort *c, int row, int species, DexSearchState *s) {
    unsigned p = snapshot(c, s);
    if (!p || !results(s) || row != s->cursor || species < 1 || species > 411 ||
        (species > 251 && species < 277) ||
        half(c, p + row * 4) != half(c, national + 2 * (species - 1))) return 0;
    return p;
}

bool dexSearchEntry(int row, int species, IndexBookEntry *out) {
    if (!out) return false;
    *out = (IndexBookEntry){0};
    const GameReadPort *c = gameReadFrame();
    DexSearchState s;
    unsigned p = focused(c, row, species, &s);
    if (!p || s.mode != DexResultEntry) return false;
    unsigned foot = word(c, prints + 4 * species);
    if (foot < 0x08000000 || foot > 0x08ffffe0) return false;
    for (int i = 0; i < 32; i++) out->footprint[i] = byte(c, foot + i);
    if (!(byte(c, p + 4 * row + 2) & 2)) return true;
    unsigned a = entries + 32 * half(c, p + 4 * row);
    out->inches = (half(c, a + 12) * 10000 / 254 + 5) / 10;
    out->tenthsLb = (half(c, a + 14) * 100000 / 4536 + 5) / 10;
    return text(c, a, 12, out->category, sizeof(out->category)) &&
        text(c, word(c, a + 16), 192, out->text, sizeof(out->text));
}

// Missing portrait pack: use the focused OBJ. Never borrow a neighbouring
// sprite while the carousel is turning or an entry is being reconstructed.
bool dexSearchPortrait(int row, int species, uint32_t pixels[4096]) {
    const GameReadPort *c = gameReadFrame();
    DexSearchState s;
    unsigned p = focused(c, row, species, &s);
    if (!p || !pixels || !s.ready) return false;
    bool detail = s.mode == DexResultEntry;
    for (int i = 0; i < (detail ? 1 : 4); i++) {
        unsigned id = detail ? half(c, childTask(c) + 16) : half(c, p + 0x61e + 2 * i);
        if (id >= 64) continue;
        unsigned sp = 0x02020630 + id * 68;
        if (!detail && (half(c, sp + 50) != (unsigned)species || half(c, sp + 38))) continue;
        if ((byte(c, sp + 62) & 5) == 1 && menuPortrait(c, sp, 3, pixels)) return true;
    }
    return false;
}
