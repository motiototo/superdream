#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Market.h"
#include <string.h>

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned half(const GameReadPort *c, unsigned a) { return c->half(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }
static bool rom(unsigned p, unsigned size) { return p >= 0x08000000 && p <= 0x09000000 - size; }
static bool ram(unsigned p, unsigned size) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

enum {
    shop = 0x02039f60, pockets = 0x02039dd8, products = 0x085839a0, icons = 0x08614410,
    menu = 0x0203cd90, tasks = 0x03005e00, script = 0x03000e48,
    string4 = 0x02021fc4, printer = 0x020201b0, printNext = 0x0300117c,
    field = 0x08085e5d, buy = 0x080dfd65, loading = 0x080dfd95,
    counter = 0x080dfb89, leaving = 0x080dfca5, returning = 0x080dfcf9,
    browse = 0x080e0ac9, chooseAmount = 0x080e0d89, receipt = 0x080e100d,
    messaging = 0x08121f3d, yesNo = 0x08121fdd, closeList = 0x080e11b1,
    askAmount = 0x080e0ca5, askConfirm = 0x080e0ead, deduct = 0x080e0f89,
    resumeList = 0x080e10a1, resumeCounter = 0x080dfd45
};

// Cartridge text is either a terminated string or exactly the prefix
// emitted by a printer. Don't expose the rest of a line during a pause.
static bool decode(const GameReadPort *c, unsigned start, unsigned length, bool prefix,
                   char *out, size_t capacity) {
    unsigned used = 0;
    for (unsigned i = 0; i < length; ++i) {
        unsigned b = byte(c, start + i);
        if (b == 0xff) {
            out[used] = 0;
            return used && (!prefix || i + 1 == length);
        }
        if (b == 0xfb && prefix) {
            if (i + 1 < length) used = 0;
            continue;
        }
        if (b == 0xfc && i + 1 < length && byte(c, start + i + 1) == 9) {
            ++i; // Wait for a button
            continue;
        }
        char ascii[2] = {0};
        const char *glyph = ascii;
        if (b >= 187 && b <= 212) ascii[0] = 'A' + b - 187;
        else if (b >= 213 && b <= 238) ascii[0] = 'a' + b - 213;
        else if (b >= 161 && b <= 170) ascii[0] = '0' + b - 161;
        else switch (b) {
            case 0: case 0x77: glyph = " "; break;
            case 0xfe: glyph = prefix ? "\n" : " "; break;
            case 0x1b: glyph = "é"; break;
            case 0x2d: glyph = "&"; break;
            case 0x2e: glyph = "+"; break;
            case 0x5b: glyph = "%"; break;
            case 0x5c: glyph = "("; break;
            case 0x5d: glyph = ")"; break;
            case 0xab: glyph = "!"; break;
            case 0xac: glyph = "?"; break;
            case 0xad: glyph = "."; break;
            case 0xae: glyph = "-"; break;
            case 0xb4: glyph = "’"; break;
            case 0xb7: glyph = "₽"; break;
            case 0xb8: glyph = ","; break;
            case 0xba: glyph = "/"; break;
            default: return false;
        }
        size_t n = strlen(glyph);
        if (used + n >= capacity) return false;
        memcpy(out + used, glyph, n);
        used += n;
    }
    out[used] = 0;
    return prefix;
}

// The shop alternates between two OBJ slots and replaces the previous
// icon on scroll. Read the same 3x3 tile sheet and palette by item ID so
// every row can have its own icon, even before its first selection.
static bool unpack(const GameReadPort *c, unsigned src, uint8_t *dest, unsigned size) {
    if (!rom(src, 4 + size * 2) || (src & 3) || word(c, src) != (size << 8 | 0x10)) return false;
    src += 4;
    unsigned n = 0;
    while (n < size) {
        unsigned flags = byte(c, src++);
        for (unsigned bit = 128; bit && n < size; bit >>= 1) {
            if (!(flags & bit)) {
                dest[n++] = byte(c, src++);
                continue;
            }
            unsigned hi = byte(c, src++);
            unsigned distance = ((hi & 15) << 8) + byte(c, src++) + 1;
            unsigned count = (hi >> 4) + 3;
            if (distance > n || count > size - n) return false;
            for (unsigned j = 0; j < count; j++, n++) dest[n] = dest[n - distance];
        }
    }
    return true;
}

bool marketProductRead(int id, char name[48], char detail[256], uint32_t pixels[576]) {
    const GameReadPort *c = gameReadFrame();
    if (!c || !name || !detail || !pixels || id < 0 || id >= 377) return false;
    if (!id) {
        memset(pixels, 0, 576 * sizeof(*pixels));
        return decode(c, 0x085e93e0, 32, false, detail, 256) &&
               decode(c, 0x085e8cf7, 16, false, name, 48);
    }
    unsigned item = products + 44 * id, desc = word(c, item + 20);
    if (half(c, item + 14) != (unsigned)id || !rom(desc, 128) ||
        !decode(c, item, 14, false, name, 48) || !decode(c, desc, 128, false, detail, 256))
        return false;
    uint8_t tiles[288], palette[32];
    if (!unpack(c, word(c, icons + id * 8), tiles, sizeof(tiles)) ||
        !unpack(c, word(c, icons + id * 8 + 4), palette, sizeof(palette))) return false;
    uint32_t colors[16] = {0};
    for (int i = 1; i < 16; i++) {
        unsigned p = palette[2*i] | palette[2*i+1] << 8;
        colors[i] = 0xff000000u | ((p & 31) * 255 / 31) |
            ((((p >> 5) & 31) * 255 / 31) << 8) | ((((p >> 10) & 31) * 255 / 31) << 16);
    }
    for (int y = 0; y < 24; y++) {
        for (int x = 0; x < 24; x++) {
            int tile = (y / 8) * 3 + x / 8;
            unsigned pair = tiles[tile * 32 + (y % 8) * 4 + (x % 8) / 2];
            pixels[y * 24 + x] = colors[(pair >> (x % 2 * 4)) & 15];
        }
    }
    return true;
}

static unsigned task(const GameReadPort *c, unsigned fn) {
    for (unsigned p = tasks; p < tasks + 16 * 40; p += 40)
        if (byte(c, p + 4) == 1 && word(c, p) == fn) return p;
    return 0;
}

// POKEMART's unaligned script operand must still point at the active
// inventory. Other scripts share the message and Yes/No task functions.
static bool stockScript(const GameReadPort *c, unsigned pc) {
    unsigned stock = word(c, shop + 8), count = byte(c, shop + 12);
    if (!rom(pc - 5, 6) || byte(c, pc - 5) != 0x86 ||
        word(c, shop) != 0x08098f3d || word(c, shop + 4) != 0x08589a10 ||
        byte(c, shop + 15) != 0 || !count || count >= MarketCapacity ||
        !rom(stock, 2 * (count + 1)) || (stock & 1) || half(c, stock + count * 2)) return false;
    for (unsigned i = 0; i < 4; i++)
        if (byte(c, pc - 4 + i) != ((stock >> (i * 8)) & 255)) return false;
    return true;
}

static bool printed(const GameReadPort *c, unsigned window, MarketState *s, char *message) {
    unsigned p = printer + window * 36, end = word(c, p);
    unsigned active = byte(c, p + 27), step = byte(c, p + 28);
    if (byte(c, p + 4) != window || byte(c, p + 5) != 1 ||
        end < string4 || end > string4 + 128 || active > 1 || step > 2) return false;
    if (!active && (end == string4 || byte(c, end - 1) != 255)) return false;
    s->waiting = step == 1 || step == 2;
    if (active && step == 0 && end > string4 && byte(c, end - 1) == 0xfb) {
        // Clear acknowledged, first glyph of the new page still pending.
        message[0] = 0;
        return true;
    }
    return decode(c, string4, end - string4, true, message, 256);
}

static bool clerk(const GameReadPort *c, unsigned pc, MarketState *s, char *message) {
    // Welcome uses the common clerk string followed by waitmessage.
    // The exit text runs in a standard subroutine. Check its return PC.
    bool greeting = rom(pc - 6, 6) && byte(c, pc - 6) == 0x67 &&
        byte(c, pc - 5) == 0x21 && byte(c, pc - 4) == 0x2a &&
        byte(c, pc - 3) == 0x27 && byte(c, pc - 2) == 8 && byte(c, pc - 1) == 0x66;
    bool farewell = (pc == 0x08271330 || pc == 0x08271331) &&
        byte(c, 0x03000e40) == 1 && stockScript(c, word(c, script + 4) - 8);
    if (greeting || farewell) {
        if (byte(c, printer + 27) && !task(c, 0x08098155)) return false;
        s->mode = MarketSpeech;
        if (!printed(c, 0, s, message)) return false;
        if (farewell && pc == 0x08271331) s->waiting = true;
        return true;
    }
    if (!stockScript(c, pc)) return false;
    if (task(c, leaving) || task(c, returning)) {
        s->mode = MarketHandoff;
        s->ready = false;
        return true;
    }
    if (task(c, counter)) {
        s->mode = MarketCounter;
        s->cursor = byte(c, menu + 2);
        if (s->cursor > 2 || byte(c, menu + 4) != 2 || byte(c, printer + 27)) return false;
    } else if (task(c, messaging) && word(c, printNext) == resumeCounter &&
               byte(c, 0x0203a140) == 0) {
        s->mode = MarketSpeech;
    } else if (word(c, 0x0600f804) == 0xe215e215 &&
               word(c, 0x0600fb80) == 0xf203f201 && !byte(c, printer + 27)) {
        // Quit destroys the menu task one VBlank before the farewell.
        s->mode = MarketHandoff;
        s->ready = false;
        return true;
    } else return false;
    return printed(c, 0, s, message);
}

// Pockets can move with the two save blocks. Read all stacks, including
// multiple stacks for the same item. Never infer inventory from purchases.
static bool readStock(const GameReadPort *c, unsigned list, MarketState *s, MarketItem *items,
                      unsigned mask) {
  // After Buy frees its list only the script stock and live pockets
  // survive. Do not follow the stale list or name allocations.
  unsigned stock = word(c, shop + 8), count = byte(c, shop + 12) + 1;
  unsigned rows = 0, names = 0;
  if (list) {
    rows = word(c, list);
    names = word(c, shop + 24);
    unsigned visible = half(c, list + 14);
    unsigned first = half(c, list + 24), row = half(c, list + 26);
    if (count != half(c, list + 12) || !visible || visible > 8 ||
        first + visible > count || row >= visible || !ram(rows, 8 * count) ||
        rows != word(c, shop + 20) || !ram(names, 16 * count) ||
        word(c, list + 4) != 0x080e003d || word(c, list + 8) != 0x080e0115)
      return false;
    s->cursor = first + row;
  }
    s->count = count;
    bool machines = false;
    int index[377];
    memset(index, -1, sizeof(index));
    for (unsigned i = 0; i < count; ++i) {
        unsigned id = half(c, stock + 2*i);
        if (list && (word(c, rows + i * 8) != names + i * 16 ||
                     word(c, rows + i * 8 + 4) != (id ? id : 0xfffffffe)))
          return false;
        if (id >= 377 || index[id] >= 0 || (!id && i != count - 1))
          return false;
        unsigned item = products + 44*id;
        int price = half(c, item + 16);
        if (id) {
            unsigned pocket = byte(c, item + 26);
            if (!price || half(c, item + 14) != id || pocket < 1 || pocket > 3) return false;
            if (pocket == 3) machines = true;
        }
        items[i] = (MarketItem){id, price, 0};
        index[id] = i;
    }
    // Lilycove 4F sells TMs. Count owned copies from the third pocket
    // only when this counter actually sells them.
    const unsigned capacities[] = {30, 16, 64};
    for (unsigned pocket = 0; pocket < (machines ? 3 : 2); pocket++) {
        unsigned p = pockets + pocket*8;
        unsigned base = word(c, p), size = byte(c, p + 4);
        if (size != capacities[pocket] || !ram(base, size * 4)) return false;
        for (unsigned i = 0; i < size; i++) {
            unsigned id = half(c, base + 4*i);
            if (!id) continue;
            if (id >= 377) return false;
            if (index[id] < 0) continue;
            unsigned units = half(c, base + 4*i + 2) ^ (mask & 65535);
            if (!units || units > 99 || byte(c, products + id*44 + 26) != pocket+1) return false;
            items[index[id]].owned += units;
        }
    }
    return true;
}

static bool buying(const GameReadPort *c, MarketState *s, MarketItem *items, char *message, unsigned mask) {
    unsigned data = word(c, shop + 16);
    if (!ram(data, 0x2010)) return false;
    unsigned list = task(c, 0x081ae459);
    if (!list || !readStock(c, list + 8, s, items, mask)) return false;
    data += 0x2000;
    unsigned t = 0;
    for (unsigned p = tasks; p < tasks + 16*40; p += 40) {
        if (byte(c, p+4) != 1 || p == list || word(c, p) == 0x081af505) continue;
        if (t || half(c, p+22) != (list-tasks)/40) return false;
        t = p;
    }
    if (!t) return false;
    unsigned fn = word(c, t);
    if (fn == closeList) {
        s->mode = MarketHandoff;
        s->ready = false;
        return true;
    }
    if (fn == browse) {
        s->mode = MarketBrowse;
        return true;
    }
    MarketItem selected = items[s->cursor];
    if (!selected.id || half(c, t + 18) != (unsigned)selected.id) return false;
    unsigned after = word(c, printNext);
    if (fn == messaging) {
        if (byte(c, 0x0203a140) != 5 ||
            (after != askAmount && after != askConfirm && after != deduct && after != resumeList))
            return false;
        // The scratch string is overwritten with "×01" one frame before
        // the quantity task begins. No button may cross this boundary.
        if (!byte(c, printer + 5*36 + 27) && after == askAmount) {
            s->mode = MarketHandoff;
            s->ready = false;
            return true;
        }
        s->mode = MarketPrinting;
        if (!printed(c, 5, s, message)) return false;
        if (after == askAmount || after == resumeList) return true;
    } else if (fn == chooseAmount) {
        s->mode = MarketQuantity;
        // The same prompt is still on screen, but gStringVar4 now holds
        // the count. Read its ROM template after the item substitution.
        if (!decode(c, products + 44*selected.id, 14, false, message, 48)) return false;
        size_t used = strlen(message);
        if (!decode(c, 0x085e93ef + 2, 64, false, message + used, 256 - used)) return false;
    } else if (fn == yesNo && word(c, 0x0203a138) == 0x080e0edd &&
               word(c, 0x0203a13c) == resumeList && byte(c, menu + 4) == 1) {
        s->mode = MarketConfirm;
        s->choice = byte(c, menu + 2);
        if (s->choice > 1 || !printed(c, 5, s, message)) return false;
    } else if (fn == receipt) {
        s->mode = MarketReceipt;
        s->waiting = true;
        // Drawing the new balance also overwrites the receipt buffer.
        if (!decode(c, 0x085e94c5, 64, false, message, 256)) return false;
    } else return false;
    s->quantity = half(c, t + 10);
    s->limit = byte(c, data + 10);
    s->total = word(c, data);
    return s->quantity > 0 && s->quantity <= s->limit && s->limit <= 99 &&
           s->total == selected.price * s->quantity;
}

bool marketMenuRead(MarketState *out, MarketItem items[MarketCapacity], char message[256]) {
    const GameReadPort *c = gameReadFrame();
    if (!c || !out || !items || !message || !byte(c, 0x03000f2c)) return false;
    unsigned cb = word(c, 0x030022c4);
    bool reload = cb == 0x080860c9 || cb == 0x080860f5;
    if (cb != field && cb != buy && cb != loading && !reload)
      return false;
    // Ordinary marts and the three floors that use the same purchase
    // script. Decorations on 5F and rooftop vendors have different menus.
    switch (word(c, 0x02037318)) {
        case 0x08427150:
        case 0x08448f98: case 0x084490d8: case 0x08449218:
            break;
        default: return false;
    }
    unsigned save = word(c, 0x03005d8c), player = word(c, 0x03005d90);
    if (!ram(save, 0x494) || !ram(player, 0xb0)) return false;
    unsigned mask = word(c, player + 0xac), money = word(c, save + 0x490) ^ mask;
    if (money > 999999) return false;
    *out = (MarketState){.money = money, .choice = -1, .ready = !(byte(c, 0x02037fdb) & 128)};
    message[0] = 0;
    unsigned pc = word(c, script);
    if (cb == field) return clerk(c, pc, out, message);
    if (!stockScript(c, pc)) return false;
    if (reload) {
      unsigned stage = byte(c, 0x030026f8), after = word(c, 0x03005dac);
      if (!c->advanced || !emeraldCrcIsEN0(c) || stage > 3 ||
          (cb == 0x080860c9 && (stage || !task(c, 0x081ae459))))
        return false;
      // FieldCB_ReturnToShop gives way to the clerk task on the
      // last reload step. The loader itself is shared with battles.
      if (stage < 3 ? after != 0x080dfce1 : (after || !task(c, returning)))
        return false;
      out->mode = MarketBrowse;
      out->ready = false;
      out->returnStep = cb == 0x080860c9 ? 1 : 2 + stage;
      return readStock(c, 0, out, items, mask);
    }
    if (cb == loading) {
        out->ready = false;
        return true;
    }
    return buying(c, out, items, message, mask);
}

bool marketMenuVisible(void) {
    MarketState s;
    MarketItem items[MarketCapacity];
    char message[256];
    return marketMenuRead(&s, items, message);
}
