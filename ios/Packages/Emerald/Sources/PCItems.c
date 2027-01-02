// English Emerald rev 0. All inventory changes, including reordering and
// debiting the source on receipt dismissal, belong to the cartridge.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "PCItems.h"
#include "BagIcon.h"
#include "BagText.h"
#include "Market.h"
#include <stdio.h>

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
static bool ram(unsigned p, unsigned size) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

enum {
    callback = 0x030022c4, tasks = 0x03005e00, windows = 0x02020004,
    menu = 0x0203cd90, text = 0x02021fc4, printer = 0x020201b0,
    pc = 0x0203bcb8, bag = 0x0203ce54, pockets = 0x02039dd8, products = 0x085839a0,
    field = 0x08085e5d, bagScreen = 0x081aad5d, returnToPC = 0x0816b31d,
    listTask = 0x081ae459, printTask = 0x08121f3d, emptyReturn = 0x0816b07d,
    pcSelect = 0x0816c30d, pcMove = 0x0816c4fd, pcAmount = 0x0816c819,
    pcYesNo = 0x08121fdd, pcResult = 0x0816cb05, pcDenied = 0x0816cb75,
    pcClose = 0x0816c3a5, bagSelect = 0x081abd29, bagFlip = 0x081ac10d,
    bagClose = 0x081ab8f9, bagFade = 0x081ab931, bagAmount = 0x081ada7d,
    bagResult = 0x081ad151, bagDenied = 0x081adc0d
};

static unsigned owner(const GameReadPort *c) {
    if (!c || !c->advanced || !byte(c, 0x03000f2c)) return 0;
    if (word(c, callback) == bagScreen)
        return word(c, bag+4) == returnToPC && byte(c, bag+8) == 6 &&
               byte(c, tasks+4) == 1 ? tasks : 0;
    if (word(c, callback) != field || word(c, windows) != 0x1b0f0200) return 0;
    for (unsigned t = tasks; t < tasks+40*16; t += 40) {
        if (byte(c, t+4) != 1) continue;
        switch (word(c, t)) {
            case pcSelect: case pcMove: case pcAmount: case pcResult:
            case pcDenied: case pcClose: return t;
            case pcYesNo:
                if (word(c, 0x0203a138) == 0x0816ca95 && word(c, 0x0203a13c) == 0x0816cac9)
                    return t;
                break;
            case printTask:
                if (word(c, 0x0300117c) == emptyReturn) return t;
                break;
        }
    }
    return 0;
}

// A frame can end inside a cursor redraw, list destruction or receipt debit.
// Keep the previous panel inert until the task and its list agree again.
static bool busy(PCItemsState *s) {
    s->mode = PCBusy;
    s->ready = false;
    return true;
}

static bool emptyPC(const GameReadPort *c, PCItemsState *s) {
    unsigned end = word(c, printer);
    if (byte(c, printer+4) || !byte(c, printer+27) || end < text || end > text+22 ||
        (byte(c, menu+2) != 0 && byte(c, menu+2) != 2)) return false;
    for (int i = 0; i < 22; i++)
        if (byte(c, text+i) != byte(c, 0x085eabd1+i)) return false;
    s->operation = byte(c, menu+2) ? PCToss : PCWithdraw;
    s->mode = PCEmpty;
    s->ready &= byte(c, printer+28) == 1;
    return menuTextUntil(c, text, 22, s->message, sizeof(s->message), 0xfc);
}

static const unsigned capacities[] = {30, 16, 64, 46, 30};

static bool readList(const GameReadPort *c, unsigned t, unsigned save, unsigned mask,
                     PCItemsState *s, PCItemStack *rows) {
    bool deposit = s->operation == PCDeposit;
    unsigned id = half(c, t + (deposit ? 8 : 18));
    if (id >= 16) return false;
    unsigned list = tasks + 40*id;
    if (!byte(c, list+4) || word(c, list) != listTask) return false;
    unsigned count = half(c, list+20), visible = half(c, list+22);
    unsigned first = half(c, list+32), cursor = half(c, list+34);
    unsigned items = word(c, list+8), names, base, capacity;
    if (deposit) {
        unsigned slot = pockets + 8*s->pocket;
        base = word(c, slot);
        capacity = capacities[s->pocket];
        names = word(c, bag+36);
        if (word(c, windows) != 0x0f020e00 || !ram(word(c, bag), 0x834) ||
            items != word(c, bag+32) || word(c, list+12) != 0x081ab451 ||
            word(c, list+16) != 0x081ab521 || byte(c, slot+4) != capacity) return false;
    } else {
        base = save+0x498;
        capacity = PCSlots;
        names = items + 8*(PCSlots+1);
        mask = 0;
        if (word(c, windows+12) != 0x0d011000 || word(c, windows+24) != 0x0d0d0100 ||
            !ram(items, 0x670) || items != word(c, pc+12) ||
            word(c, list+12) != 0x0816bddd || word(c, list+16) != 0x0816be45 ||
            byte(c, pc+5) != count || byte(c, pc+4) != visible ||
            (s->ready && (half(c, pc) != cursor || half(c, pc+2) != first))) return false;
    }
    if (!count || count > capacity+1 || visible != (count < 8 ? count : 8) ||
        first+visible > count || cursor >= visible || !ram(base, capacity*4) ||
        !ram(items, count*8) || !ram(names, count*24)) return false;
    s->count = count;
    s->cursor = first+cursor;
    s->first = first;
    for (unsigned i = 0; i < count; i++) {
        PCItemStack *row = rows+i;
        bool close = i == count-1;
        unsigned name = names + i*24;
        if (word(c, items+8*i) != name || word(c, items+8*i+4) != (close ? 0xfffffffe : i))
            return false;
        row->id = row->stock = 0;
        if (!close) {
            int item = half(c, base+4*i);
            if (!item || item > 376 || half(c, products+44*item+14) != (unsigned)item ||
                (deposit && byte(c, products+44*item+26) != (unsigned)s->pocket+1)) return false;
            row->id = item;
            row->stock = half(c, base+4*i+2) ^ mask;
            if (!row->stock || row->stock > (deposit && s->pocket != 3 ? 99 : PCStackLimit))
                return false;
        }
        if (deposit && row->id >= 339 && row->id <= 346) {
            // HM badges are sprites. The printed line begins at the number.
            if (half(c, name) != 0x13fc || byte(c, name+2) != 17 ||
                byte(c, name+3) != (unsigned)row->id-338+0xa1) return false;
            strcpy(row->label, "HM0");
            if (!menuText(c, name+3, 21, row->label+3, sizeof(row->label)-3)) return false;
        } else if (!menuText(c, name, 24, row->label, sizeof(row->label))) return false;
    }
    return true;
}

// Read both sides independently. There can be several stacks of one ID.
// Berries and machines have only one Bag stack per ID, even with free slots.
static bool inventory(const GameReadPort *c, unsigned save, unsigned mask, int id, PCItemsState *s) {
    for (int i = 0; i < PCSlots; i++) {
        unsigned p = save + 0x498 + 4*i;
        int item = half(c, p), n = half(c, p+2);
        if (!item) continue;
        if (item > 376 || !n || n > PCStackLimit) return false;
        s->used++;
        if (item == id) {
            s->stored += n;
            s->room += PCStackLimit-n;
        }
    }
    if (s->operation != PCDeposit && s->count != s->used+1) return false;
    if (id) {
        unsigned product = products + 44*id, desc = word(c, product+20);
        s->important = byte(c, product+24) != 0;
        s->pocket = (int)byte(c, product+26)-1;
        if (desc < 0x08000000 || desc > 0x08ffff80 ||
            !menuText(c, desc, 128, s->detail, sizeof(s->detail))) return false;
    }
    if (s->pocket < 0) return !id;
    if (s->pocket >= 5) return false;
    unsigned slot = pockets+8*s->pocket, base = word(c, slot);
    s->pocketSize = capacities[s->pocket];
    s->bagLimit = s->pocket == 3 ? 999 : 99;
    if (byte(c, slot+4) != (unsigned)s->pocketSize || !ram(base, s->pocketSize*4)) return false;
    int bagRoom = 0;
    for (int i = 0; i < s->pocketSize; i++) {
        int item = half(c, base+4*i);
        if (!item) continue;
        s->pocketUsed++;
        if (item == id) {
            int n = half(c, base+4*i+2) ^ mask;
            if (!n || n > s->bagLimit) return false;
            s->carried += n;
            bagRoom += s->bagLimit-n;
        }
    }
    if (s->operation == PCDeposit) {
        if (s->count != s->pocketUsed+1) return false;
        s->room = !id || s->important ? 0 : s->room + (PCSlots-s->used)*PCStackLimit;
    } else {
        int free = s->pocketSize-s->pocketUsed;
        if (s->pocket == 2 || s->pocket == 3) free = !s->carried && free > 0;
        s->room = bagRoom + free*s->bagLimit;
    }
    return true;
}

// Quantity digits and scrolling both overwrite gStringVar4. Expand the
// cartridge's single item-name placeholder from the live source stack.
static bool itemPrompt(const GameReadPort *c, unsigned p, int id, PCItemsState *s) {
    unsigned prefix = 0;
    while (prefix < 32 && byte(c, p+prefix) != 0xfd) prefix++;
    if (prefix == 32 || byte(c, p+prefix+1) != 2 ||
        !menuTextUntil(c, p, 32, s->message, sizeof(s->message), 0xfd)) return false;
    size_t n = strlen(s->message);
    if (!menuText(c, products+44*id, 14, s->message+n, sizeof(s->message)-n)) return false;
    n = strlen(s->message);
    return menuText(c, p+prefix+2, 32, s->message+n, sizeof(s->message)-n);
}

static bool transaction(const GameReadPort *c, unsigned t, unsigned fn, PCItemsState *s, PCItemStack *row) {
    if (!row->id) return false;
    if (s->operation == PCDeposit) {
        if (half(c, t+10) != (unsigned)s->cursor || half(c, t+12) != (unsigned)row->stock ||
            half(c, bag+40) != (unsigned)row->id) return false;
        s->quantity = half(c, t+24);
    } else {
        s->quantity = half(c, t+12);
    }
    unsigned message = text;
    switch (fn) {
        case pcDenied: case bagDenied:
            s->mode = PCRefusal;
            s->quantity = 0;
            // Dismissal redraws the description into gStringVar4 before
            // leaving the refusal task. Both tasks use fixed ROM prompts.
            if (fn == bagDenied) message = s->important ? 0x085e8e8e : 0x085e8e6e;
            else message = s->operation == PCToss ? 0x085e8eb9 : 0x085eabe7;
            break;
        case pcAmount: case bagAmount:
            if (row->stock < 2 || (fn == pcAmount && word(c, windows+60) != 0x06090800))
                return false;
            s->mode = PCQuantity;
            // The quantity redraw uses the message scratch buffer for digits.
            message = s->operation == PCDeposit ? 0x085e8e42 :
                      s->operation == PCToss ? 0x085e8ee0 : 0x085eac09;
            return s->quantity >= 1 && s->quantity <= row->stock &&
                   itemPrompt(c, message, row->id, s);
        case pcYesNo:
            if (s->operation != PCToss || s->important || word(c, windows+60) != 0x05070900 ||
                byte(c, menu+5) != 5 || byte(c, menu+4) != 1 || byte(c, menu+2) > 1)
                return false;
            s->mode = PCConfirm;
            s->choice = byte(c, menu+2);
            break;
        case pcResult: case bagResult: s->mode = PCReceipt; break;
        default: return false;
    }
    if (s->mode != PCRefusal && (s->quantity < 1 || s->quantity > row->stock)) return false;
    if (!menuText(c, message, 128, s->message, sizeof(s->message))) return false;
    if (s->mode == PCConfirm) {
      // Require the rendered question, the list and the task to identify
      // the same stack and amount before offering a destructive action.
      // The ROM inserts STR_VAR_2, a wrap and STR_VAR_1 in that order.
      char prefix[40], suffix[12], expected[144];
      if (!menuTextUntil(c, 0x085e8f0e, 26, prefix, sizeof(prefix), 0xfd) ||
          byte(c, 0x085e8f28) != 3 || byte(c, 0x085e8f29) != 0xfe ||
          byte(c, 0x085e8f2a) != 0xfd || byte(c, 0x085e8f2b) != 2 ||
          !menuText(c, 0x085e8f2c, 5, suffix, sizeof(suffix)))
        return false;
      int n = snprintf(expected, sizeof(expected), "%s%d %s%s", prefix,
                       s->quantity, row->label, suffix);
      if (n < 0 || (size_t)n >= sizeof(expected) ||
          strcmp(s->message, expected))
        return false;
    }
    return true;
}

bool pcItemsRead(PCItemsState *s, PCItemStack rows[PCRows]) {
    const GameReadPort *c = gameReadFrame();
    unsigned t = owner(c);
    if (!t || !s || !rows) return false;
    uint32_t crc = c->crc32;
    if (!emeraldCrc32IsEN0(crc)) return false;
    *s = (PCItemsState){.moving = -1, .choice = -1, .pocket = -1};
    bool neutral = !half(c, 0x030022ec);
    s->ready = neutral && !(byte(c, 0x02037fdb) & 128);
    unsigned fn = word(c, t), save = word(c, 0x03005d8c), player = word(c, 0x03005d90);
    if (!ram(save, 0x848) || !ram(player, 0xb0)) return false;
    unsigned mask = half(c, player+0xac);
    if (fn == printTask) return !half(c, save+0x498) && emptyPC(c, s);
    if (word(c, callback) == bagScreen) {
        s->operation = PCDeposit;
        s->pocket = byte(c, bag+9);
        if (s->pocket >= 5) return false;
        if (fn == bagClose || fn == bagFade) return busy(s);
        if (fn == bagFlip) {
            s->mode = PCFlip;
            s->ready = false;
            return true;
        }
        if (fn != bagSelect && fn != bagAmount && fn != bagResult && fn != bagDenied)
            return false;
        unsigned id = half(c, t+8);
        if (fn == bagSelect && id < 16 && !byte(c, tasks+40*id+4)) {
            s->mode = PCFlip;
            s->ready = false;
            return true;
        }
    } else {
        if (half(c, t+14) > 1) return false;
        s->operation = half(c, t+14) ? PCToss : PCWithdraw;
        if (fn == pcClose) return busy(s);
    }
    if (!readList(c, t, save, mask, s, rows)) return !neutral && busy(s);
    int index = s->cursor;
    if (fn == pcMove) {
        s->mode = PCMove;
        index = s->moving = byte(c, word(c, pc+12)+0x666);
        if (index >= s->count-1 || !itemPrompt(c, 0x085e8dfe, rows[index].id, s))
            return !neutral && busy(s);
    }
    if (!inventory(c, save, mask, rows[index].id, s)) return !neutral && busy(s);
    if (fn == pcMove) return true;
    if (fn == pcSelect || fn == bagSelect) {
        s->mode = PCList;
        return true;
    }
    return transaction(c, t, fn, s, rows+index) || (!neutral && busy(s));
}

bool pcItemsVisible(void) {
    PCItemsState state;
    PCItemStack rows[PCRows];
    return pcItemsRead(&state, rows);
}

// Reuse the shop's cartridge icon reader for all rows. For descriptions
// outside its alphabet (e.g. POKéBLOCK ingredients), use the selected OBJ.
bool pcItemsIcon(int item, uint32_t pixels[576]) {
    if (!pixels || item < 1 || item > 376) return false;
    char name[48], detail[256];
    if (marketProductRead(item, name, detail, pixels)) return true;
    PCItemsState s;
    PCItemStack rows[PCRows];
    if (!pcItemsRead(&s, rows) || !s.ready || !s.count || s.mode == PCMove ||
        rows[s.cursor].id != item)
        return false;
    const GameReadPort *c = gameReadFrame();
    bool deposit = s.operation == PCDeposit;
    unsigned ptr = deposit ? word(c, bag)+0x806 : word(c, pc+12)+0x667;
    for (int i = 0; i < (deposit ? 2 : 1); i++) {
        unsigned id = byte(c, ptr+i);
        if (id >= 64) continue;
        unsigned obj = 0x02020630+68*id;
        uint32_t icon[1024];
        if ((byte(c, obj+62)&5) != 1 || (half(c, obj)&255) != (deposit ? 72u : 64u) ||
            (half(c, obj+2)&511) != 8 || !menuIcon(c, obj, icon)) continue;
        for (int y = 0; y < 24; y++) memcpy(pixels+24*y, icon+32*y, 24*sizeof(*pixels));
        return true;
    }
    return false;
}
