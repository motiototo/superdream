#include "GameRead.h"
#include "EmeraldVersion.h"
#include "SellMenu.h"
#include "BagIcon.h"
#include <stdio.h>
#include <string.h>

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
static bool ram(unsigned p, unsigned size) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

enum {
    task = 0x03005e00, bag = 0x0203ce54, pockets = 0x02039dd8, products = 0x085839a0,
    menu = 0x0203cd90, printer = 0x020201b0, text = 0x02021fc4, next = 0x0300117c,
    choose = 0x081abd29, flip = 0x081ac10d, closing = 0x081ab8f9, fade = 0x081ab931,
    listTask = 0x081ae459, printing = 0x08121f3d, quantity = 0x081ad795,
    yesNo = 0x08121fdd, receipt = 0x081ad9c1,
    refused = 0x081abbbd, askQuantity = 0x081ad731, askConfirm = 0x081ad6e5,
    credit = 0x081ad8c9
};

static bool selling(const GameReadPort *c) {
    // Bag callback alone also matches field, battle, tutorial and PC Bags.
    if (!c || !c->advanced || word(c, 0x030022c4) != 0x081aad5d ||
        word(c, bag + 4) != 0x080dfc49 || byte(c, bag + 8) != 3 ||
        !byte(c, 0x03000f2c) || byte(c, task + 4) != 1) return false;
    uint32_t crc = c->crc32;
    return emeraldCrc32IsEN0(crc);
}

// A printer prefix is bounded by its current glyph pointer. Once the
// money window overwrites gStringVar4, expand the original ROM prompt
// with the same item and amount instead. Never advance the printer.
static bool decode(const GameReadPort *c, unsigned p, unsigned length, char *out, size_t capacity,
                   const SellState *sale) {
    static const char *const glyphs[256] = {
        [0] = " ", [0x1b] = "é", [0x2d] = "&", [0x2e] = "+", [0x5b] = "%",
        [0x5c] = "(", [0x5d] = ")", [0x77] = " ", [0xab] = "!", [0xac] = "?",
        [0xad] = ".", [0xae] = "-", [0xb4] = "’", [0xb7] = "₽", [0xb8] = ",",
        [0xba] = "/", [0xf0] = ":", [0xfe] = " "
    };
    size_t used = 0;
    for (unsigned i = 0; i < length; ++i) {
        unsigned b = byte(c, p + i);
        if (b == 255) {
            out[used] = 0;
            return used != 0;
        }
        char buffer[48] = {0};
        const char *s = buffer;
        if (b >= 187 && b <= 212) buffer[0] = 'A' + b - 187;
        else if (b >= 213 && b <= 238) buffer[0] = 'a' + b - 213;
        else if (b >= 161 && b <= 170) buffer[0] = '0' + b - 161;
        else if (b >= 0x55 && b <= 0x59) {
            static const char *const block[] = {"PO", "Ké", "BL", "OC", "K"};
            s = block[b - 0x55];
        } else if (b == 0xf9 && i + 1 < length && byte(c, p+i+1) == 8) {
            s = "№";
            ++i;
        } else if (b == 0xfc && i + 1 < length) {
            unsigned code = byte(c, p + ++i);
            if (code == 9) continue; // wait for A/B after refusal
            if ((code != 0x11 && code != 0x13) || ++i >= length) return false;
            if (code == 0x13) continue; // indent HM label
            s = " ";
        } else if (b == 0xfd && i + 1 < length) {
            unsigned arg = byte(c, p + ++i);
            if (p == 0x085e91c0 && arg == 2) {
                if (!decode(c, 0x085e916f, 16, buffer, sizeof(buffer), NULL)) return false;
            } else if (!sale) return false;
            else if (arg == 2) snprintf(buffer, sizeof(buffer), "%d", sale->total);
            else if (arg != 3 || !decode(c, products + 44*sale->item.id, 14,
                                         buffer, sizeof(buffer), NULL)) return false;
        } else s = glyphs[b];
        if (!s) return false;
        size_t n = strlen(s);
        if (used + n >= capacity) return false;
        memcpy(out + used, s, n);
        used += n;
    }
    out[used] = 0;
    return p == text;
}

bool sellLabelsRead(char labels[256]) {
    const GameReadPort *c = gameReadFrame();
    if (!labels || !selling(c)) return false;
    for (int i = 0; i < 5; i++) {
        unsigned p = word(c, 0x085e91fc + 4*i);
        if (p < 0x08000000 || p > 0x08ffffe0 ||
            !decode(c, p, 32, labels + 32*i, 32, NULL)) return false;
    }
    return decode(c, 0x085e93cb, 16, labels + 160, 32, NULL) &&
           decode(c, 0x085eae62, 16, labels + 192, 32, NULL) &&
           decode(c, 0x085eae66, 16, labels + 224, 32, NULL);
}

bool sellPortraitRead(bool backpack, uint32_t pixels[4096]) {
    const GameReadPort *c = gameReadFrame();
    if (!pixels || !selling(c) || word(c, task) != choose) return false;
    unsigned info = word(c, bag);
    if (!ram(info, 0x834)) return false;
    // Only the active one of two alternating item slots is visible.
    for (int i = backpack ? 4 : 6; i <= (backpack ? 4 : 7); ++i) {
        unsigned id = byte(c, info + 0x800 + i);
        if (id >= 64) continue;
        unsigned sprite = 0x02020630 + 68*id;
        if ((byte(c, sprite+62) & 5) != 1) continue;
        if (backpack) return menuPortrait(c, sprite, 3, pixels);
        if ((half(c, sprite) & 255) == 72 && (half(c, sprite+2) & 511) == 8)
            return menuIcon(c, sprite, pixels);
    }
    return false;
}

bool sellItemRead(int index, int id, char label[72], char detail[256]) {
    const GameReadPort *c = gameReadFrame();
    if (!label || !detail || !selling(c) || index < -1 || index >= SellCapacity ||
        id < 0 || id >= 377) return false;
    unsigned item = products + 44*id;
    if (index >= 0) {
        unsigned names = word(c, bag + 36);
        if (!ram(names, (index+1)*24) ||
            !decode(c, names + index*24, 24, label, 72, NULL)) return false;
    } else if (!id || !decode(c, item, 14, label, 72, NULL)) return false;
    if (!id) {
        // The last entry uses the "return to" template with location 3.
        return decode(c, 0x085e91c0, 32, detail, 256, NULL);
    }
    unsigned desc = word(c, item + 20);
    return desc >= 0x08000000 && desc <= 0x08ffff80 &&
           decode(c, desc, 128, detail, 256, NULL);
}

static bool stack(const GameReadPort *c, int pocket, unsigned id, unsigned count, SellItem *out) {
    if (!id || id >= 377 || !count || count > (pocket == 3 ? 999 : 99)) return false;
    unsigned item = products + 44*id;
    if (half(c, item + 14) != id || byte(c, item + 26) != (unsigned)pocket + 1) return false;
    *out = (SellItem){id, count, half(c, item + 16) / 2};
    return true;
}

static bool browse(const GameReadPort *c, unsigned data, unsigned mask, SellState *s, SellItem *rows) {
    static const unsigned capacities[] = {30, 16, 64, 46, 30};
    unsigned pocket = s->pocket, slot = pockets + pocket*8, base = word(c, slot);
    unsigned limit = capacities[pocket], count = half(c, data+12), visible = half(c, data+14);
    unsigned first = half(c, data+24), cursor = half(c, data+26);
    unsigned list = word(c, data), names = word(c, bag+36);
    if (byte(c, slot+4) != limit || !ram(base, limit*4) || !count || count > limit+1 ||
        visible != (count < 8 ? count : 8) || first + visible > count || cursor >= visible ||
        !ram(list, count*8) || list != word(c, bag+32) || !ram(names, count*24) ||
        word(c, data+4) != 0x081ab451 || word(c, data+8) != 0x081ab521) return false;

    for (unsigned i = 0; i < count; ++i) {
        bool close = i == count-1;
        if (word(c, list + i*8) != names + i*24 ||
            word(c, list + i*8 + 4) != (close ? 0xfffffffe : i)) return false;
        if (close) rows[i] = (SellItem){0};
        else if (!stack(c, pocket, half(c, base + 4*i),
                        half(c, base + 4*i + 2) ^ (mask & 65535), &rows[i])) return false;
    }
    s->mode = SellBrowse;
    s->count = count;
    s->cursor = first + cursor;
    s->item = rows[s->cursor];
    return true;
}

static bool transaction(const GameReadPort *c, unsigned fn, unsigned data, unsigned mask,
                        SellState *s, char *message) {
    unsigned after = word(c, next), win = half(c, task+28);
    if (!stack(c, s->pocket, half(c, bag+40), half(c, task+12), &s->item)) return false;
    s->cursor = half(c, task+10);
    s->quantity = half(c, task+24);
    if (s->item.price == 0) {
        if (fn != printing || after != refused) return false;
        s->quantity = 0; // the task can retain the previous sale's quantity
    } else if (s->quantity < 1 || s->quantity > s->item.owned) return false;
    s->total = s->item.price * s->quantity;
    if (win != 6 && win != 7) return false;
    unsigned pr = printer + win*36, end = word(c, pr);
    if (byte(c, pr+4) != win || byte(c, pr+5) != 1 || end < text || end > text+128 ||
        byte(c, pr+27) > 1 || byte(c, pr+28) > 1) return false;
    if (fn == printing) {
        if (after == refused) {
            if (s->item.price != 0) return false;
        } else if (after != askQuantity && after != askConfirm && after != credit) return false;
        // On the final tick the list may already be gone and the scratch
        // string may contain a balance instead of the last printed line.
        if (!byte(c, pr+27)) {
            s->ready = false;
            return true;
        }
        if (byte(c, 0x0203a140) != win) return false;
        s->mode = SellPrinting;
        s->waiting = byte(c, pr+28) == 1;
        return decode(c, text, end-text, message, 256, NULL);
    }
    if (byte(c, pr+27) || !s->item.price) return false;
    if (fn == receipt && after == credit) {
        // No dependency on the new cursor, which may now point to CLOSE BAG.
        s->mode = SellReceipt;
        s->waiting = true;
        return decode(c, 0x085e9677, 64, message, 256, s);
    }
    // Only publish action buttons while the task, list and Bag agree on
    // which stack is for sale. This deliberately excludes the receipt.
    unsigned pocket = pockets + 8*s->pocket, base = word(c, pocket);
    if (!data || s->cursor != (int)(half(c, data+24) + half(c, data+26)) ||
        s->cursor + 1 >= (int)half(c, data+12) || s->cursor >= (int)byte(c, pocket+4) ||
        !ram(base, 4*(s->cursor+1)) || half(c, base+4*s->cursor) != (unsigned)s->item.id ||
        (half(c, base+4*s->cursor+2) ^ (mask & 65535)) != (unsigned)s->item.owned) return false;
    if (fn == quantity && after == askQuantity && s->item.owned > 1) {
        s->mode = SellQuantity;
        return decode(c, 0x085e962f, 64, message, 256, s);
    }
    if (fn != yesNo || after != askConfirm || word(c, 0x0203a138) != 0x081ad84d ||
        word(c, 0x0203a13c) != 0x081ad6fd || byte(c, menu+4) != 1) return false;
    s->choice = byte(c, menu+2);
    s->mode = SellConfirm;
    char offer[256];
    return s->choice < 2 && end > text && byte(c, end-1) == 255 &&
           decode(c, text, end-text, message, 256, NULL) &&
           decode(c, 0x085e9654, 64, offer, sizeof(offer), s) && !strcmp(message, offer);
}

bool sellMenuRead(SellState *s, SellItem rows[SellCapacity], char message[256]) {
    const GameReadPort *c = gameReadFrame();
    if (!s || !rows || !message || !selling(c)) return false;
    unsigned save = word(c, 0x03005d8c), player = word(c, 0x03005d90);
    unsigned pocket = byte(c, bag+9), info = word(c, bag);
    if (pocket >= 5 || !ram(info, 0x834) || !ram(save, 0x494) || !ram(player, 0xb0)) return false;
    unsigned mask = word(c, player+0xac), money = word(c, save+0x490) ^ mask;
    if (money > 999999) return false;
    *s = (SellState){.mode = SellChanging, .pocket = pocket, .money = money, .choice = -1};
    message[0] = 0;
    unsigned fn = word(c, task);
    if (fn == closing || fn == fade) {
        s->mode = SellLeaving;
        return true;
    }
    if (fn == flip) return true;
    unsigned id = half(c, task + 8);
    if (!id || id >= 16) return false;
    unsigned list = task + 40*id;
    if (word(c, list) != listTask) return false;
    unsigned data = byte(c, list+4) == 1 ? list+8 : 0;
    if (!data && fn == choose) return true; // VBlank in DestroyListMenuTask
    s->ready = !(byte(c, 0x02037fdb) & 128);
    // Redrawing a long list or dismissing a receipt can span several
    // VBlanks before ReadKeys samples the controller's release.
    s->neutral = !half(c, 0x030022ec);
    if (fn == choose) return browse(c, data, mask, s, rows);
    if (fn != printing && fn != quantity && fn != yesNo && fn != receipt) return false;
    return transaction(c, fn, data, mask, s, message);
}

bool sellMenuVisible(void) {
    SellState state;
    SellItem items[SellCapacity];
    char message[256];
    return sellMenuRead(&state, items, message);
}
