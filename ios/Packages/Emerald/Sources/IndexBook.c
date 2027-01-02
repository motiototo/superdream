// English Emerald rev. 0. Read the list Emerald actually built, including
// gaps, alternate sort orders, and the results of its seen-bit consistency checks.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "IndexBook.h"
#include <string.h>

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned half(const GameReadPort *c, unsigned a) { return c->half(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }

enum {
    viewPtr = 0x02039b4c, task = 0x03005e00, mainCallback = 0x030022c4,
    build = 0x080bb78d, list = 0x080bb7d5, scroll = 0x080bba29, shortcuts = 0x080bba79,
    opening = 0x080bbbf5, info = 0x080bbc75, closing = 0x080bbde9,
    drawInfo = 0x080bea25, readInfo = 0x080bedf5, turnPage = 0x080bf039, leaveInfo = 0x080bf071,
    names = 0x083185c8, hoenn = 0x0831d94c, national = 0x0831dc82,
    entries = 0x0856b5b0, prints = 0x0856e694, fronts = 0x0830a18c, palettes = 0x08303678
};

static unsigned snapshot(const GameReadPort *c, IndexBookState *s) {
    if (!c || !c->advanced || word(c, mainCallback) != 0x080bb775 ||
        !byte(c, task + 4)) return 0;
    uint32_t crc = c->crc32;
    if (!emeraldCrc32IsEN0(crc)) return 0;
    unsigned p = word(c, viewPtr), fn = word(c, task);
    if (p < 0x02000000 || p > 0x02040000 - 0x664 || (p & 3)) return 0;
    // State 3 resets the length and appends sorted rows across VBlanks.
    // Neither the old cursor nor the partial list is usable at this point.
    if (fn == build && byte(c, 0x030026f8) <= 3) {
        *s = (IndexBookState){.menu = -1};
        return p;
    }
    int mode = half(c, p + 0x612);
    *s = (IndexBookState){
        .count = half(c, p + 0x60c), .cursor = half(c, p + 0x60e),
        .seen = half(c, p + 0x61a), .caught = half(c, p + 0x61c),
        .order = half(c, p + 0x616), .menu = -1, .national = mode == 1
    };
    if (mode > 1 || s->order > 5 || s->count > (mode ? 386 : 202) ||
        s->cursor >= s->count || s->seen > 386 || s->caught > s->seen) return 0;

    // Redrawing seven rows can span multiple VBlanks without a task change.
    // Wait for a real neutral ReadKeys sample, including after the menu slides out.
    bool neutral = !half(c, 0x030022ec) && !(byte(c, 0x02037fdb) & 128);
    switch (fn) {
        case build: case scroll: break;
        case list:
            s->ready = neutral && !half(c, p + 0x652);
            break;
        case shortcuts:
            s->menu = byte(c, p + 0x650);
            if (s->menu > 3) return 0;
            s->ready = neutral && half(c, p + 0x652) == 80;
            break;
        case opening:
            s->detail = true;
            break;
        case info: {
            // The list owner survives under the map, size and other viewers.
            // Its child, not the main callback, identifies the entry screen.
            unsigned id = half(c, task + 8);
            if (!id || id >= 16) return 0;
            unsigned child = task + id * 40;
            if (!byte(c, child + 4)) break; // one frame before list reconstruction
            unsigned sub = word(c, child);
            if (sub != drawInfo && sub != readInfo && sub != turnPage && sub != leaveInfo) return 0;
            if (byte(c, p + 0x64d) > 3)
              return 0;
            s->detail = true;
            s->ready = neutral && sub == readInfo;
            break;
        }
        case closing: s->leaving = true; break;
        default: return 0; // search, search results and their own task tree
    }
    return p;
}

bool indexBookRead(IndexBookState *out) {
  const GameReadPort *c = gameReadFrame();
  if (!out || !c || !c->advanced || !emeraldCrcIsEN0(c))
    return false;
  unsigned cb = word(c, mainCallback);
  if (cb == 0x080bb775)
    return snapshot(c, out) != 0;

  // The view doesn't exist yet on entry and has already been freed on
  // return. Require Start's Dex action, not just the shared field loader.
  if ((cb != 0x080bb535 && cb != 0x08086195 && cb != 0x080860f5) ||
      word(c, 0x03005df4) != 0x0809fbb5 || byte(c, 0x030026f8) > 3)
    return false;
  if (cb == 0x08086195 && word(c, task) != closing)
    return false;
  if (cb == 0x080860f5 && word(c, 0x03005db0) != 0x080af6a5 &&
      word(c, 0x03005db0) != 0x0809fa01) {
    bool start = false;
    for (unsigned t = task; t < task + 16 * 40; t += 40)
      if (byte(c, t + 4) == 1 && word(c, t) == 0x080af661)
        start = true;
    if (!start || word(c, 0x03005db0))
      return false;
  }
  *out = (IndexBookState){.menu = -1, .leaving = cb != 0x080bb535};
  return true;
}

// A dot for each unlocked index position. Only show the survey when the three
// seen bitmaps agree. Never expose names, order or a speculative cursor.
int indexBookSurvey(uint8_t marks[386], uint32_t *frame) {
  IndexBookState s;
  if (!marks || !frame || !indexBookRead(&s) || s.count)
    return 0;
  const GameReadPort *c = gameReadFrame();
  unsigned a = word(c, 0x03005d8c), b = word(c, 0x03005d90);
  if ((a | b) & 3 || a < 0x02000000 || a > 0x02040000 - 0x3b55 ||
      b < 0x02000000 || b > 0x02040000 - 0x8d)
    return 0;
  for (unsigned i = 0; i < 49; i++) {
    unsigned seen = byte(c, b + 0x5c + i), caught = byte(c, b + 0x28 + i);
    if (seen != byte(c, a + 0x988 + i) || seen != byte(c, a + 0x3b24 + i) ||
        (caught & ~seen))
      return 0;
    for (unsigned bit = 0; bit < 8 && 8 * i + bit < 386; bit++)
      marks[8 * i + bit] = ((seen >> bit) & 1) + ((caught >> bit) & 1);
  }
  *frame = c->frame;
  if (byte(c, b + 0x1a) == 0xda)
    return 386;
  uint8_t regional[202];
  for (unsigned i = 0; i < 202; i++) {
    unsigned n = half(c, 0x0831dfb8 + 2 * i);
    if (!n || n > 386)
      return 0;
    regional[i] = marks[n - 1];
  }
  memcpy(marks, regional, sizeof(regional));
  return 202;
}

int indexBookTab(void) {
  const GameReadPort *c = gameReadFrame();
  IndexBookState s;
  unsigned p = snapshot(c, &s);
  return p && s.detail ? (int)byte(c, p + 0x64d) : -1;
}

bool indexBookVisible(void) {
    IndexBookState s;
    return indexBookRead(&s);
}

// Only codes used in BPEE names, classifications and descriptions. Reflow
// the four cartridge lines, preserving words already joined by a hyphen.
static bool decode(const GameReadPort *c, unsigned a, int limit, char *out, size_t size) {
    static const char *const special[256] = {
        [0] = " ", [0x1b] = "é", [0x5c] = "(", [0x5d] = ")", [0xad] = ".",
        [0xae] = "-", [0xb4] = "’", [0xb5] = "♂", [0xb6] = "♀", [0xb8] = ",", [0xfe] = " "
    };
    if (a < 0x08000000 || a > 0x09000000u - limit) return false;
    size_t n = 0;
    for (int i = 0; i < limit; i++) {
        unsigned b = byte(c, a + i);
        if (b == 255) {
            out[n] = 0;
            return n > 0;
        }
        if (b == 0xfe && n && out[n-1] == '-') continue;
        char ascii[2] = {0};
        if (b >= 0xbb && b <= 0xd4) ascii[0] = 'A' + b - 0xbb;
        if (b >= 0xd5 && b <= 0xee) ascii[0] = 'a' + b - 0xd5;
        if (b >= 0xa1 && b <= 0xaa) ascii[0] = '0' + b - 0xa1;
        const char *text = ascii[0] ? ascii : special[b];
        if (!text || n + strlen(text) >= size) return false;
        memcpy(out + n, text, strlen(text));
        n += strlen(text);
    }
    return false;
}

static bool validID(int id) {
    return (id >= 1 && id <= 251) || (id >= 277 && id <= 411);
}

bool indexBookList(IndexBookRow *rows, int count) {
    const GameReadPort *c = gameReadFrame();
    IndexBookState s;
    unsigned p = snapshot(c, &s);
    if (!rows || !p || !count || count != s.count) return false;
    // The ROM list stores national numbers even in Hoenn mode. Invert the
    // species table once per list, skipping the unused old Unown slots.
    uint16_t ids[387] = {0};
    for (int id = 1; id <= 411; id++) {
        if (!validID(id)) continue;
        unsigned n = half(c, national + 2 * (id - 1));
        if (!n || n > 386 || ids[n]) return false;
        ids[n] = id;
    }
    // National numerical order starts at the first seen species. The
    // cursor is relative to that row, while numbers remain absolute.
    int first = s.national ? half(c, p) : 1;
    if (s.national && !s.order &&
        (!(byte(c, p + 2) & 1) || !(byte(c, p + 4 * (count - 1) + 2) & 1)))
      return false;
    for (int i = 0; i < count; i++) {
        int n = half(c, p + i * 4), flags = byte(c, p + i * 4 + 2) & 3;
        if (!n || n > 386 || flags == 2) return false;
        int id = ids[n], number = s.national ? n : (int)half(c, hoenn + 2 * (id - 1));
        if (number < 1 || number > (s.national ? 386 : 202) ||
            (!s.order && number != i + first))
          return false;
        rows[i] = (IndexBookRow){.number = number};
        if (!(flags & 1)) continue;
        rows[i].species = id;
        rows[i].caught = flags == 3;
        if (!decode(c, names + id * 11, 11, rows[i].name, sizeof(rows[i].name))) return false;
    }
    return true;
}

// Validate again at use time. A reusable cell can outlive a sort, a closed
// menu, or the session it came from.
static int visibility(const GameReadPort *c, int row, int id) {
    IndexBookState s;
    unsigned p = snapshot(c, &s);
    if (!p || row < 0 || row >= s.count || !validID(id)) return 0;
    if (half(c, p + 4 * row) != half(c, national + 2 * (id - 1))) return 0;
    return byte(c, p + 4 * row + 2) & 3;
}

bool indexBookEntry(int row, int species, IndexBookEntry *out) {
    if (!out) return false;
    *out = (IndexBookEntry){0};
    const GameReadPort *c = gameReadFrame();
    int flags = visibility(c, row, species);
    if (!(flags & 1)) return false;
    unsigned foot = word(c, prints + 4 * species);
    if (foot < 0x08000000 || foot > 0x08ffffe0) return false;
    for (int i = 0; i < 32; i++) out->footprint[i] = byte(c, foot + i);
    if (!(flags & 2)) return true;
    unsigned a = entries + 32 * half(c, national + 2 * (species - 1));
    // Match the cartridge's integer conversions before rounding.
    out->inches = (half(c, a + 12) * 10000 / 254 + 5) / 10;
    out->tenthsLb = (half(c, a + 14) * 100000 / 4536 + 5) / 10;
    return decode(c, a, 12, out->category, sizeof(out->category)) &&
        decode(c, word(c, a + 16), 192, out->text, sizeof(out->text));
}

// Missing portrait pack: unpack only the first 64x64 frame of the GBA
// front picture. LZ77 copies may overlap or straddle the end of that frame.
static bool unpack(const GameReadPort *c, unsigned a, uint8_t *out, int length) {
    if (a < 0x08000000 || a > 0x08fffffc || (a & 3) || byte(c, a) != 0x10 ||
        (word(c, a) >> 8) < (unsigned)length) return false;
    a += 4;
    int i = 0;
    while (i < length) {
        if (a >= 0x09000000) return false;
        unsigned bits = byte(c, a++);
        for (int mask = 128; mask && i < length; mask >>= 1) {
            if (a >= 0x08ffffff) return false;
            int b = byte(c, a++);
            if (bits & mask) {
                int back = 1 + (b & 15) * 256 + byte(c, a++);
                if (back > i) return false;
                for (int j = 0; j < (b >> 4) + 3 && i < length; j++, i++) out[i] = out[i-back];
            } else out[i++] = b;
        }
    }
    return true;
}

bool indexBookSprite(int row, int species, uint32_t pixels[4096]) {
    const GameReadPort *c = gameReadFrame();
    if (!pixels || !(visibility(c, row, species) & 1)) return false;
    uint8_t image[2048], colors[32];
    if (!unpack(c, word(c, fronts + species * 8), image, sizeof(image)) ||
        !unpack(c, word(c, palettes + species * 8), colors, sizeof(colors))) return false;
    uint32_t palette[16] = {0};
    for (int i = 1; i < 16; i++) {
        unsigned rgb = colors[i*2] + 256 * colors[i*2+1];
        palette[i] = 0xff000000u | ((rgb & 31) * 255 / 31) |
            (((rgb >> 5 & 31) * 255 / 31) << 8) | (((rgb >> 10 & 31) * 255 / 31) << 16);
    }
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int offset = (y / 8 * 8 + x / 8) * 32 + y % 8 * 4 + x % 8 / 2;
            pixels[64*y + x] = palette[(image[offset] >> (4 * (x & 1))) & 15];
        }
    }
    return true;
}
