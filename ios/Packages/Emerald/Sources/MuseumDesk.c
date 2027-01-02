#include "GameRead.h"
#include "EmeraldVersion.h"
#include "MuseumDesk.h"
#include "BagText.h"

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
// Field script operands are byte packed, even for pointers and prices.
static unsigned operand(const GameReadPort *c, unsigned p) {
    unsigned result = 0;
    for (unsigned i = 0; i < 4; i++) result |= byte(c, p+i) << (8*i);
    return result;
}
static bool ram(unsigned p, unsigned n) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - n;
}

enum {
    bg = 0x0600f800, windows = 0x02020004, printer = 0x020201b0,
    digits = 0x02021cc4, string4 = 0x02021fc4, menu = 0x0203cd90,
    script = 0x03000e40, tasks = 0x03005e00,
    ask = 0x08271338, choose = 0x0827133b, reply = 0x08271330, dismiss = 0x08271331,
    offer = 0x0820adcd, paid = 0x0820ae0e, shortFunds = 0x0820ae29, group = 0x0820ae41,
    declineWalk = 0x0820ade6, refusalWalk = 0x0820ae37
};

static bool field(const GameReadPort *c) {
    if (!c || !c->advanced || word(c, 0x030022c4) != 0x08085e5d ||
        !byte(c, 0x03000f2c) || (half(c, 0x04000000) & 0x187) != 0x100 ||
        half(c, 0x04000008) != 0x1f08 || word(c, bg) != 0xe215e214) return false;
    uint32_t crc = c->crc32;
    return emeraldCrc32IsEN0(crc);
}

static bool window(const GameReadPort *c, unsigned id, unsigned shape, unsigned tiles) {
    unsigned w = windows + 12 * id;
    return word(c, w) == shape && word(c, w+4) == tiles &&
           ram(word(c, w+8), (shape >> 24) * (tiles & 255) * 32);
}

// Check the complete border and tile references. The wallet and Yes/No
// use the same frame tiles, with different dimensions and backing stores.
static bool box(const GameReadPort *c, unsigned x, unsigned y, unsigned w, unsigned h, unsigned first) {
    for (unsigned j = 0; j <= h+1; j++) {
        for (unsigned i = 0; i <= w+1; i++) {
            unsigned col = i == 0 ? 0 : i == w+1 ? 2 : 1;
            unsigned row = j == 0 ? 0 : j == h+1 ? 2 : 1;
            unsigned tile = col == 1 && row == 1 ? first + (j-1)*w + i-1
                                                  : 0xe214 + row*3 + col;
            if (half(c, bg + 64*(y+j) + 2*(x+i)) != tile) return false;
        }
    }
    return true;
}

// ShowMoneyBox formats the number in gStringVar1. Read that actual value
// and cross-check the two relocatable save blocks (also after UpdateMoneyBox).
static bool money(const GameReadPort *c, bool closing, FieldMoneyState *out) {
    if (!box(c, 0, 0, 10, 2, 0xf008)) return false;
    if (closing) {
        if (byte(c, windows+12) != 255) return false;
    } else if (!window(c, 1, 0x0a010100, 0x00080f02)) return false;
    unsigned save = word(c, 0x03005d8c), player = word(c, 0x03005d90);
    if (!ram(save, 0x494) || !ram(player, 0xb0)) return false;
    unsigned amount = 0, n = 0;
    while (n < 6 && byte(c, digits+n) != 255) {
        unsigned d = byte(c, digits+n++) - 0xa1;
        if (d > 9) return false;
        amount = amount * 10 + d;
    }
    if (!n || byte(c, digits+n) != 255 || (n > 1 && byte(c, digits) == 0xa1) ||
        amount != (word(c, save+0x490) ^ word(c, player+0xac))) return false;
    out->amount = (int)amount;
    return menuText(c, 0x085ecf7e, 6, out->title, sizeof out->title);
}

bool fieldMoneyRead(FieldMoneyState *out) {
    const GameReadPort *c = gameReadFrame();
    return out && field(c) && money(c, false, out);
}

static bool overlay(const GameReadPort *c, bool answers, bool opening) {
    if (answers && !box(c, 20, 8, 5, 4, 0xf125)) return false;
    for (unsigned y = 0; y < (opening ? 20u : 14u); y++) {
        for (unsigned x = y < 4 ? 12 : 0; x < 30; x++) {
            if (answers && y >= 8 && x >= 20 && x <= 26) continue;
            if (half(c, bg + 64*y + 2*x) & 0x3ff) return false;
        }
    }
    if (opening) return true;
    // Everything below row 13 must belong to the normal field message.
    for (unsigned y = 0; y < 6; y++) {
        for (unsigned x = 0; x < 30; x++) {
            unsigned tile;
            if (y == 0 || y == 5) {
                unsigned edge = x == 0 ? 1 : x == 1 ? 3 : x < 28 ? 4 : x-23;
                tile = (y == 0 ? 0xf200 : 0xfa00) + edge;
            } else {
                tile = x == 0 ? 0xf207 : x == 1 ? 0xf209 : x == 29 ? 0xf20a
                     : 0xf194 + (y-1)*27 + x-2;
            }
            if (half(c, bg + 64*(y+14) + 2*x) != tile) return false;
        }
    }
    return true;
}

// All four desk messages are literal strings. Match the expanded buffer
// against the caller's loadword operand. Fit only the current page and
// retain the old page until the cartridge acknowledges its clear token.
static bool readPage(const GameReadPort *c, unsigned caller, MuseumDeskState *s) {
    unsigned src = operand(c, caller-6);
    unsigned cursor = word(c, printer), step = byte(c, printer+28);
    bool active = byte(c, printer+27) == 1;
    if (src < 0x0820afd5 || src > 0x0820b075 || half(c, printer+4) != 0x0100 ||
        cursor < string4 || cursor > string4+128 || (step && step != 2)) return false;
    unsigned start = 0, end = 0, n = 0, printed = cursor - string4;
    for (; n < 128; n++) {
        unsigned b = byte(c, string4+n);
        if (b != byte(c, src+n)) return false;
        if (b == 255) break;
        if (b == 0xfb) {
            if (printed <= n || (printed == n+1 && step == 2)) end = n;
            else start = n+1;
        }
    }
    if (n == 128 || printed > n+1 || (!active && printed != n+1) ||
        (step && (!active || !end || printed != end+1))) return false;
    if (!end) end = n;
    s->revealed = (int)((printed < end ? printed : end) - start);
    s->waiting = step == 2;
    size_t used = 0;
    for (unsigned i = start; i < end; i++) {
        unsigned b = byte(c, string4+i);
        char ch[2] = {0};
        const char *glyph = ch;
        if (b >= 187 && b <= 212) ch[0] = 'A' + b - 187;
        else if (b >= 213 && b <= 238) ch[0] = 'a' + b - 213;
        else if (b >= 161 && b <= 170) ch[0] = '0' + b - 161;
        else switch (b) {
            case 0: glyph = " "; break;
            case 0xab: glyph = "!"; break;
            case 0xac: glyph = "?"; break;
            case 0xad: glyph = "."; break;
            case 0xb4: glyph = "’"; break;
            case 0xb7: glyph = "₽"; break;
            case 0xb8: glyph = ","; break;
            case 0xfe: glyph = "\n"; break;
            default: return false;
        }
        size_t count = strlen(glyph);
        if (used + count >= sizeof s->message) return false;
        memcpy(s->message + used, glyph, count);
        used += count;
    }
    return used != 0;
}

bool museumDeskRead(MuseumDeskState *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out || !field(c) || word(c, 0x02037318) != 0x084297c4) return false;
    unsigned pc = word(c, script+8), caller = word(c, script+12);
    bool leaving = pc == declineWalk || pc == refusalWalk;
    if (pc == ask || pc == choose || pc == declineWalk) {
        if (caller != offer) return false;
    } else if (pc == reply || pc == dismiss) {
        if (caller != paid && caller != shortFunds && caller != group) return false;
    } else if (pc != refusalWalk || caller != shortFunds) return false;

    MuseumDeskState s = {.choice = -1, .held = half(c, 0x030022ec)};
    if (byte(c, script) != (leaving ? 0 : 1) || !money(c, leaving, &s.money) ||
        half(c, word(c, 0x03005d8c)+4) != 0x0709 || !window(c, 0, 0x1b0f0200, 0x01940f04) ||
        !readPage(c, caller, &s) || !menuText(c, 0x085ee491, 7, s.answers, sizeof s.answers))
        return false;
    // checkmoney and removemoney have the same immediate in BPEE.
    unsigned fee = operand(c, 0x0820ade9);
    if (!fee || fee > 999999 || operand(c, 0x0820adfd) != fee) return false;
    s.fee = (int)fee;

    unsigned message = 0, yesNo = 0;
    for (unsigned t = tasks; t < tasks+16*40; t += 40) {
        if (!byte(c, t+4)) continue;
        if (byte(c, t+4) != 1) return false;
        switch (word(c, t)) {
            case 0x080ab1b1: case 0x0809d88d: case 0x0809e639: case 0x0809d909:
            case 0x080d3661: break; // field and player movement
            case 0x08098155:
                if (message) return false;
                message = t;
                break;
            case 0x080e215d:
                if (yesNo) return false;
                yesNo = t;
                break;
            default: return false;
        }
    }
    if (byte(c, printer+27) != (message != 0) ||
        (message && pc != ask && pc != reply) || (yesNo && pc != choose)) return false;
    bool hasBorder = false;
    if (yesNo) {
        unsigned age = half(c, yesNo+12);
        if (!age || age > 5 || half(c, 0x020375f0) != 255 ||
            !window(c, 2, 0x05091500, 0x01250f04) || byte(c, menu+15) != 2 ||
            byte(c, menu+1) != 1 || byte(c, menu+4) != 1 || byte(c, menu+2) > 1)
            return false;
        hasBorder = age > 1;
        s.choice = byte(c, menu+2);
        s.ready = age == 5;
    } else if (pc == choose) {
        // The task has delivered a result. For one VBlank its border is
        // still visible but no longer accepts a selection.
        if (half(c, 0x020375f0) > 1 || byte(c, windows+24) != 255) return false;
        hasBorder = true;
    }
    bool opening = pc == ask && word(c, printer) == string4 && message && half(c, message+8) == 2;
    if (!overlay(c, hasBorder, opening)) return false;
    s.waiting |= pc == dismiss && byte(c, script+1) == 2;
    s.speaking = message || s.waiting || pc == reply;
    *out = s;
    return true;
}

bool museumDeskVisible(void) {
    MuseumDeskState s;
    return museumDeskRead(&s);
}
