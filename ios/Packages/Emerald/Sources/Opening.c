// English BPEE. No save, video or task writes. The intro owns task slot zero
// until it hands off to the naming screen or the overworld.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Opening.h"
#include "WaldaRead.h"
#include "NameRater.h"
#include "StartReturn.h"
#include "BattleReader.h"
#include "BagIcon.h"
#include "BagText.h"
#include <stdlib.h>
#include <string.h>

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned half(const GameReadPort *c, unsigned a) { return c->half(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }
enum {
    task = 0x03005e00, sprites = 0x02020630, printer = 0x020201b0, string4 = 0x02021fc4,
    windows = 0x02020004, menu = 0x0203cd90, bg0 = 0x030008fc, fade = 0x02037fd4,
    display = 0x04000000, vram = 0x0600f000
};
static bool ram(unsigned p, unsigned length) {
    return p >= 0x02000000 && p <= 0x02040000 - length && !(p & 3);
}
static bool window(const GameReadPort *c, int id, unsigned shape, unsigned tiles) {
    unsigned w = windows + 12 * id;
    return word(c, w) == shape && word(c, w + 4) == tiles &&
           ram(word(c, w + 8), byte(c, w + 3) * byte(c, w + 4) * 32);
}
static float fraction(int n, int d) { return n < 0 ? 0 : n > d ? 1 : (float)n / d; }

// Save status stays zero until the cartridge finishes scanning both banks.
// Before then, admit an empty chip or intact rotating save slots only. A
// foreign or partially written slot must leave cartridge warnings visible.
static bool erased(const uint32_t *data, size_t words) {
  return data[0] == UINT32_MAX &&
         !memcmp(data, data + 1, (words - 1) * sizeof *data);
}

static bool startupFlash(const GameReadPort *c) {
  static uint32_t data[128 * 1024 / 4];
  if (gameReadSize(GameSaveData) != sizeof data ||
      !gameReadCopy(GameSaveData, 0, data, sizeof data))
    return false;
  if (erased(data, sizeof data / sizeof *data))
    return true;
  if (!c)
    return false; // Status zero after the scan means no valid save.

  enum { sectors = 14, words = 4096 / 4 };
  bool occupied = false;
  for (unsigned i = 0; i < 2; ++i) {
    const uint32_t *slot = data + i * sectors * words;
    if (erased(slot, sectors * words))
      continue;
    uint32_t generation = slot[0xffc / 4];
    unsigned seen = 0;
    for (unsigned j = 0; j < sectors; ++j) {
      const uint32_t *part = slot + j * words;
      unsigned footer = part[0xff4 / 4], id = footer & 0xffff;
      if (id >= sectors || (seen & (1u << id)) ||
          part[0xff8 / 4] != 0x08012025 || part[0xffc / 4] != generation)
        return false;
      // Section lengths from this cartridge's save layout. Only the
      // payload is summed. Padding before the footer does not count.
      unsigned length = half(c, 0x085cdc02 + 4 * id);
      if (!length || length > 0xf80 || (length & 3))
        return false;
      uint32_t sum = 0;
      for (unsigned k = 0; k < length / 4; ++k)
        sum += part[k];
      if ((uint16_t)(sum + (sum >> 16)) != footer >> 16)
        return false;
      seen |= 1u << id;
    }
    occupied = true;
  }
  return occupied;
}

static bool knownSave(unsigned status) {
  return status == 1 || (!status && startupFlash(NULL));
}

// The intro task continues into the movie. Only its opening shot has the
// nine letter sprites, seal and dew. Use the uploaded OAM, not the next
// frame's sprite flags: the two groups of letters arrive out of order.
static bool studio(const GameReadPort *c, OpeningState *s) {
    unsigned blend = half(c, display+0x50), alpha = byte(c, display+0x52);
    if (blend && (blend != 0x3f40 || alpha > 16)) return false;
    if (word(c, task+40) == 0x0816f1e1 && byte(c, task+44) == 1 && half(c, task+48) == 2) {
      // The seal task outlives the letters by 13 frames. The last
      // expanding ring is still visible as the letters disappear.
      unsigned left = half(c, task + 50);
      if (!left || left > 16 || blend != 0x3f40 || alpha)
        return false;
      s->handoff = 1 - left / 16.f;
    } else if (word(c, sprites+28) != 0x0816fb39 || word(c, sprites+9*68+28) != 0x0816fd45 ||
               !(byte(c, sprites+62) & 1) || !(byte(c, sprites+9*68+62) & 1)) return false;
    static const unsigned tile[] = {0x50,0x54,0x58,0x5c,0x60,0x64,0x5c,0x54,0x68};
    unsigned oam = 0x07000000;
    for (unsigned i = 0; i < 13; ++i) {
        unsigned obj = oam + i*8, y = half(c, obj), x = half(c, obj+2), art = half(c, obj+4);
        unsigned matrix = (x >> 9) & 31;
        if (y == 160 && x == 304 && art == 0xc00) continue; // unused
        if (matrix >= 12 && matrix <= 20) {
            unsigned index = matrix - 12;
            unsigned inverse = half(c, oam + matrix*32 + 6);
            if ((y & 0xfbff) != 0x033c || (x >> 14) != 1 || art != 0x1000 + tile[index] ||
                inverse < 100 || inverse > 512 || s->letterScale[index]) return false;
            s->letterScale[index] = 256.f / inverse;
        } else if (y == 0x870a && x == 0xea58 && art == 0x1080) {
            s->emblem = blend ? alpha/16.f : 1;
        } else if (matrix >= 1 && matrix <= 3) {
            static const unsigned drop[] = {0, 0x10, 0x18};
            if ((x >> 14) == 2 && (y >> 8) == 3 && art == drop[matrix-1]) {
                if (matrix == 1) {
                    s->dropX = (x & 511) + 32;
                    s->dropY = (int8_t)y + 32;
                }
            } else if (y == 0x4361 && (x & 0xc1ff) == 0xc036 && (art & 0xfff) == 0x30) {
                unsigned inverse = half(c, oam + matrix*32 + 6);
                if (inverse < 200 || inverse > 1024) return false;
                s->rippleScale[matrix-1] = 256.f / inverse;
            } else return false;
        } else return false;
    }
    if (s->letterScale[0]) {
        s->light = (half(c, 0x0500023c) & 31) / 31.f;
        int white = half(c, 0x0500023e) & 31;
        if (s->light == 1) s->tint = fraction(31-white, 25);
        if (half(c, oam) & 0x400) s->light *= alpha/16.f;
    }
    return true;
}

// BPEE slot zero changes function at the cuts. A skip keeps the current
// function through the first white title load, including mid-scene loads.
static int movieShot(unsigned fn) {
  switch (fn) {
  case 0x0816d191:
    return FilmPool;
  case 0x0816d355:
  case 0x0816d459:
  case 0x0816d48d:
  case 0x0816d4e5:
    return FilmAscent;
  case 0x0816d651:
  case 0x0816d7e9:
  case 0x0816dbad:
    return FilmTrail;
  case 0x0816dc65:
  case 0x0816dcfd:
  case 0x0816dd29:
  case 0x0816ddd9:
    return FilmToken;
  case 0x0816de7d:
  case 0x0816ded1:
  case 0x0816deed:
  case 0x0816df2d:
  case 0x0816e2a1:
    return FilmEarth;
  case 0x0816e359:
  case 0x0816e889:
    return FilmSea;
  case 0x0816e955:
  case 0x0816e999:
  case 0x0816e9dd:
  case 0x0816eab9:
    return FilmCloud;
  case 0x0816eb45:
  case 0x0816ed21:
    return FilmStorm;
  case 0x0816edb5:
  case 0x0816ee91:
    return FilmReveal;
  default:
    return -1;
  }
}

static bool movie(const GameReadPort *c, OpeningState *s, unsigned fn,
                  unsigned control, unsigned vb) {
  int shot = movieShot(fn);
  if (shot < 0)
    return false;
  unsigned step = half(c, task + 8), timer = half(c, task + 20);
  unsigned bg = word(c, display + 8), layers = word(c, display + 12);
  if (vb != 0x0816cbe9 &&
      (vb || control || (fn != 0x0816d48d && fn != 0x0816d4e5)))
    return false;
  switch (shot) {
  case FilmPool: {
    // Same parent as the seal. Wait for its countdown to actually expire.
    unsigned child = word(c, task + 40);
    if (child != 0x0816d2a1 &&
        (child != 0x0816f1e1 || half(c, task + 48) != 2 || half(c, task + 50)))
      return false;
    for (unsigned i = 0; i < 6; i++) {
      unsigned sp = sprites + i * 68;
      if ((byte(c, sp + 62) & 5) != 1)
        continue;
      unsigned cb = word(c, sp + 28);
      if (cb == 0x0816f751) {
        s->rain[i / 3][0] = (int16_t)half(c, sp + 34) - 160;
      } else if (cb == 0x0816f319) {
        unsigned matrix = (half(c, sp + 2) >> 9) & 31;
        unsigned inv = half(c, 0x07000006 + matrix * 32);
        if (inv >= 192)
          s->rain[i / 3][i % 3] = 256.f / inv;
      }
    }
  }
  // fall through
  case FilmAscent:
    if (step != 10 || control != (vb ? 0x1f40 : 0) || bg != 0x92019000 ||
        layers != 0x96039402)
      return false;
    if (shot == FilmAscent) {
      s->camera = fraction(24 - (int16_t)half(c, task + 14), 171);
      s->flash = fraction(half(c, 0x05000000) & 31, 31);
    }
    break;
  case FilmTrail:
    if (step != 1 || word(c, sprites + 13 * 68 + 28) != 0x0816d9c1 ||
        word(c, sprites + 14 * 68 + 28) != 0x0816f9d5 ||
        (control != 0x1e40 && control) ||
        (control && (bg != 0x0f059000 || layers != 0x06030702)))
      return false;
    s->camera = fraction((int16_t)half(c, task + 14) + 147, 659);
    s->riderX = (int16_t)half(c, sprites + 14 * 68 + 32);
    s->runnerX = (int16_t)half(c, sprites + 13 * 68 + 32);
    s->flash = fraction(half(c, 0x05000000) & 31, 31);
    break;
  case FilmToken:
    if ((control && (control != 0x1441 || layers != 0x06034883)) ||
        step > 0xb000)
      return false;
    s->camera = fraction(step, 0xb000);
    break;
  case FilmEarth:
  case FilmSea:
    if (!(fn == 0x0816e889 && control == 0x3740) &&
        (control != 0x3641 || bg != 0x1c059000 || layers != 0x0603b880))
      return false;
    if (shot == FilmEarth)
      s->camera = fraction((int16_t)half(c, task + 18) + 217, 123);
    else {
      // The main substate loops back during the breach. Follow the
      // continuous phase of the first scanline wave instead.
      if (step > 13 || word(c, task + 40) != 0x080ba175 ||
          byte(c, task + 44) != 1 || half(c, task + 52) != 64)
        return false;
      s->camera = (half(c, task + 54) * 2 + half(c, task + 56)) / 128.f;
    }
    break;
  default:
    if (bg != 0x5a045800 || layers != 0x06031c06 ||
        control != (shot == FilmCloud || (shot == FilmStorm && !step) ? 0x3740
                                                                      : 0x3540))
      return false;
    if (shot == FilmCloud)
      s->camera = step == 1 ? 1 - fraction(timer, 0x5000) : 0;
    if (shot == FilmStorm)
      s->camera = step ? fraction((step == 1 ? 72 : 120) - (int)timer, 120) : 0;
    if (shot == FilmReveal)
      s->camera = fraction(half(c, task + 22), 205);
  }
  s->shot = shot;
  s->mode = OpeningMovie;
  return true;
}

// The white title setup takes several VBlanks with the old task still in
// slot zero. The new task is locked until control passes to the real title.
static bool logoSetup(const GameReadPort *c, OpeningState *s, unsigned phase, unsigned fn, unsigned vblank) {
    unsigned control = half(c, display);
    if (phase > 5 || control != (phase == 5 ? 0xb441 : 0) ||
        vblank != (phase >= 4 ? 0x080aa781 : 0) ||
        (phase < 5 && half(c, 0x05000000) != 0x7fff)) return false;
    if (phase == 1 && (movieShot(fn) >= 0 || fn == 0x0816d12d)) {
      if (byte(c, task + 4) != (fn != 0x0816ee91) || word(c, display + 8))
        return false;
    } else {
      if (word(c, 0x0600d800 + 5 * 64) != 0xe059e058)
        return false;
      if (phase <= 2) {
        if (fn != 0x080a9179 || byte(c, task + 4))
          return false;
      } else if (fn != 0x080aab45 || byte(c, task + 4) != 1 ||
                 word(c, task + 8) != 256 || word(c, task + 12) != 0xffe0fff0 ||
                 (phase == 5 && word(c, display + 8) != 0x1b0e1a0b))
        return false;
    }
    s->mode = OpeningLogo;
    s->flash = (half(c, 0x05000000) & 31) / 31.f;
    return true;
}

static bool bootSequence(const GameReadPort *c, OpeningState *s, unsigned cb) {
  unsigned frame = c->frame, tick = word(c, 0x030022e0);
  unsigned phase = byte(c, 0x030026f8), fn = word(c, task);
  unsigned control = half(c, display), vblank = word(c, 0x030022cc);
  if (!frame || word(c, 0x030022c0) || word(c, 0x030022c8) ||
      tick != word(c, 0x030022e4))
    return false;
  unsigned status = byte(c, 0x03006210);
  if (status > 1 || (status && tick < 192))
    return false;
  s->opacity = 1;
  // Rest in a Frontier challenge soft-resets Emerald. Its two VBlank
  // clocks restart, but the emulator continues counting. The first 12
  // frames run before gMain is installed and resets both clocks again.
  // Keep time local to this boot even on the second trip through it.
  s->bootFrame = tick + (cb ? 13 : 1);
  s->mode = OpeningCredits;
  if (!cb) {
    // Before gMain has a callback, require the actual startup code
    // (or its interrupt return), forced blank and both hardware clocks.
    uint32_t pc, lr;
    if (tick >= 12 || tick >= frame || phase || fn || vblank ||
        control != 0x80 || half(c, 0x05000000) != 0x7fff ||
        !c->reg("pc", &pc) || !c->reg("lr", &lr))
      return false;
    if (pc == 0x1c)
      pc = lr;
    return (pc >= 0x082e0600 && pc < 0x082e0900) ||
           (pc >= 0x082e6dc0 && pc < 0x082e6df0) ||
           (pc >= 0x082e1880 && pc < 0x082e1920);
  }
  if (frame < 13 || tick > frame - 13)
    return false;
  if (cb == 0x0816cead) {
    if (!tick)
      return !phase && !control && !fn && !vblank &&
             half(c, 0x05000000) == 0x7fff;
    if (tick > 162 || phase != (tick > 141 ? 141 : tick) || control != 0x140 ||
        vblank != 0x0816cbe9 || word(c, 0x030022d8) != 0x0816ccb9 ||
        fn != 0x080a9179 || byte(c, task + 4) ||
        half(c, display + 8) != (tick == 1 ? 0 : 0x700) ||
        word(c, 0x06003990) != 0x00040003 || word(c, 0x06003b20) != 0x00210020)
      return false;
    int bg = half(c, 0x05000000) & 31, fg = half(c, 0x0500001e) & 31;
    s->light = fraction(fg - bg, 31);
    return true;
  }
  if (tick < 163 || word(c, 0x030022d8) != 0x0800ba39)
    return false;
  if (cb == 0x080aa7a5 && phase)
    return logoSetup(c, s, phase, fn, vblank);
  // The natural ending destroys slot zero before installing the skip
  // callback.
  bool retired = fn == 0x0816ee91 && cb != 0x0816cc01;
  if (!phase && byte(c, task + 4) == (retired ? 0 : 1) &&
      movie(c, s, fn, control, vblank)) {
    if (cb == 0x0816cc55)
      s->flash += (1 - s->flash) * 0.18f;
    if (cb == 0x080aa7a5)
      s->flash += (1 - s->flash) * 0.55f;
    return true;
  }
  if (phase || byte(c, task + 4) != 1 || half(c, 0x05000000))
    return false;
  s->mode = OpeningStudio;
  if (fn == 0x0816cf19) {
    // Battery scan under the darkened credits, then VRAM decompression.
    if (cb != 0x0816cc01 || half(c, display + 8) != 0x700)
      return false;
    // A populated bank holds the old credit layer for longer. Use
    // the live display and interrupt owner, not the blank-file timing.
    if (control == 0x140 && vblank == 0x0816cbe9)
      return tick <= 201;
    return tick >= 192 && tick <= 204 && !control && !vblank;
  }
  if (word(c, display + 8) != 0x92019000 ||
      word(c, display + 12) != 0x96039402 ||
      word(c, 0x06008194) != 0x323b3000 || word(c, 0x0600b214) != 0x50075007 ||
      half(c, task + 8) != 10)
    return false;
  // Only the cartridge decides when to skip. Its two callbacks still
  // display the forest while the title takes ownership.
  if (cb == 0x0816cc55)
    s->flash = 0.18f;
  if (cb == 0x080aa7a5)
    s->flash = 0.55f;
  if (fn == 0x0816d12d)
    return !control && !vblank;
  return fn == 0x0816d191 && control == 0x1f40 && vblank == 0x0816cbe9 &&
         studio(c, s);
}

// Only the glyphs used by the introduction, registration and English keyboard.
static bool append(char *dst, size_t size, size_t *used, unsigned b) {
    static const char *const punctuation[] = {
        "!", "?", ".", "-", NULL, "…", "“", "”", "‘", "’", "♂", "♀", NULL, ",", NULL, "/"
    };
    char ascii[2] = {0};
    const char *s = ascii;
    if (b >= 187 && b <= 212) ascii[0] = 'A' + b - 187;
    else if (b >= 213 && b <= 238) ascii[0] = 'a' + b - 213;
    else if (b >= 161 && b <= 170) ascii[0] = '0' + b - 161;
    else if (b == 0) s = " ";
    else if (b == 0x1b) s = "é";
    else if (b == 0x5c) s = "(";
    else if (b == 0x5d) s = ")";
    else if (b == 0xfe) s = "\n";
    else if (b >= 0xab && b <= 0xba) s = punctuation[b - 0xab];
    else return false;
    if (!s || *used + strlen(s) >= size) return false;
    memcpy(dst + *used, s, strlen(s));
    *used += strlen(s);
    dst[*used] = 0;
    return true;
}

static bool speech(const GameReadPort *c, OpeningState *s, char *text) {
    unsigned end = word(c, printer), step = byte(c, printer + 28);
    bool printing = byte(c, printer + 27) == 1;
    if (end < string4 || end > string4 + 1000 || half(c, printer + 4) != 0x100 ||
        byte(c, printer + 27) > 1 || step > 6 || step == 5) return false;
    size_t n = 0;
    bool ended = false;
    for (unsigned p = string4; p < end;) {
        unsigned b = byte(c, p++);
        if (b == 0xff) {
            if (p != end) return false;
            ended = true;
            break;
        }
        if (b == 0xfc) { // The timed pause during Birch's Poké Ball release.
            if (p + 2 > end || byte(c, p) != 8) return false;
            p += 2;
            continue;
        }
        if (b == 0xfb) {
            if (p != end || step != 2) n = 0;
            continue;
        }
        if (b == 0xfa) {
            if (p == end && (step == 3 || step == 4)) continue;
            char *split = memchr(text, '\n', n);
            if (!split) return false;
            size_t drop = split + 1 - text;
            n -= drop;
            memmove(text, text + drop, n);
            b = 0xfe;
        }
        if (b == 0xfe && memchr(text, '\n', n)) return false;
        if (!append(text, 256, &n, b)) return false;
    }
    if (ended == printing) return false;
    text[n] = 0;
    s->dialogue = true;
    s->waiting = step == 1 || step == 2 || step == 3;
    if (step == 4) s->scroll = 1 - fraction(byte(c, printer + 31), 16);
    return true;
}

static bool readName(const GameReadPort *c, unsigned p, int length, char *text) {
  // Callers supply room for three bytes per glyph and a terminator.
  size_t n = 0;
  for (int i = 0; i < length; ++i) {
    unsigned b = byte(c, p + i);
    if (b == 255)
      break;
    if (b == 0xfe || !append(text, 3 * length + 1, &n, b))
      return false;
  }
    text[n] = 0;
    return true;
}

static bool subject(const GameReadPort *c, OpeningState *s, unsigned id) {
    if (!id || (id > 251 && id < 277) || id > 411) return false;
    s->species = id;
    return menuText(c, 0x083185c8 + id*11, 11, s->subject, sizeof(s->subject));
}

// Both the registration task and the nickname keyboard return through
// the ordinary catch script. Keep their existing owner checks below.
static bool catchSource(const GameReadPort *c) {
  unsigned flags = word(c, 0x02022fec);
  if (battleWildSingle(flags))
    return flags != BattleSummitWild || half(c, 0x020240dc) == 406;
  unsigned save = word(c, 0x03005d8c);
  return flags == BattleSafari && ram(save, 6) &&
         battleSafariMap(half(c, save + 4)) &&
         word(c, 0x03005d60) == 0x08159389;
}

// The lab and battle templates share the same title, but have different
// return callbacks, destinations and post-OK actions. Validate all three.
static bool namingOwner(const GameReadPort *c, OpeningState *s, unsigned p) {
    unsigned layout = word(c, p + 0x1e28), kind = byte(c, p + 0x1e2c);
    unsigned dest = word(c, p + 0x1e30), owner = word(c, p + 0x1e3c);
    unsigned id = half(c, p + 0x1e34);
    if (layout == 0x0858bfa8 && kind == 0) {
        s->limit = 7;
        s->girl = id == 1;
        return owner == 0x08031679 && dest == word(c, 0x03005d90) && ram(dest, 9) && id <= 1;
    }
    if (layout == 0x0858bfb4 && kind == 1) {
        unsigned storage = word(c, 0x03005d94);
        if (owner != 0x080c7ded || !ram(storage, 0x83d0)) return false;
        unsigned box = byte(c, storage);
        s->limit = 8;
        return box < 14 && dest == storage + 0x8344 + box*9 &&
            menuText(c, dest, 9, s->subject, sizeof(s->subject));
    }
    if (kind == 4 && waldaKeyboard(c, p)) {
      s->limit = byte(c, layout + 1);
      return s->limit == 15 && menuText(c, word(c, layout + 8), 24, s->subject,
                                        sizeof(s->subject));
    }
    if (layout != 0x0858bfc0 || !subject(c, s, id)) return false;
    s->limit = 10;
    s->gender = half(c, p + 0x1e36);
    if (s->gender != 0 && s->gender != 254 && s->gender != 255) return false;
    if (kind == 3) {
        // Hatching uses a separate script destination from gifts.
        return (owner == 0x080efe99 && dest == 0x02021dc4) ||
               (owner == 0x080719fd && dest == 0x02021ec4);
    }
    unsigned battle = word(c, 0x0202449c);
    return kind == 2 && owner == 0x08038421 && ram(battle, 0x78) &&
           dest == battle + 0x6d && catchSource(c) &&
           word(c, 0x02024214) == 0x082dbdaf && byte(c, 0x02024332) == 3;
}

bool openingIcon(int species, uint32_t pixels[1024]) {
    const GameReadPort *c = gameReadFrame();
    if (!c || !pixels || word(c, 0x030022c4) != 0x080e4f59) return false;
    unsigned p = word(c, 0x02039f94), icon = sprites + 17*68;
    OpeningState s = {0};
    return ram(p, 0x1e40) && namingOwner(c, &s, p) && s.species && s.species == species &&
        (byte(c, icon+62) & 1) && word(c, icon+28) == 0x08007429 && menuIcon(c, icon, pixels);
}

static bool naming(const GameReadPort *c, OpeningState *s, char *text, char *keys) {
    unsigned p = word(c, 0x02039f94);
    if (!ram(p, 0x1e40) || !namingOwner(c, s, p) ||
        word(c, task) != 0x080e465d || word(c, task + 80) != 0x080e31b1 ||
        byte(c, task + 84) != 1 || half(c, display) != 0x1f40 ||
        word(c, sprites + 28) != 0x080e3b31 || !(byte(c, sprites + 62) & 1)) return false;
    unsigned phase = byte(c, p + 0x1e10), index = byte(c, p + 0x1e22);
    if (!phase || phase > 9 || index > 2 ||
        !window(c, 3, 0x11060803, 0x00300a02) || !window(c, 4, 0x11040803, 0x00520a02) ||
        word(c, vram + 0x800 + 6*64 + 16) != 0xa031a030 ||
        word(c, vram + 0x800 + 4*64 + 16) != 0xa053a052 ||
        word(c, 0x0600e800 + 10*64 + 4) >> 16 != 0xa030 ||
        word(c, 0x0600e000 + 10*64 + 4) >> 16 != 0xa0c8) return false;
    s->mode = OpeningName;
    // On the turn, the two keyboard BGs exchange priority halfway through,
    // before the input task commits its new page and clamps the cursor.
    unsigned turnTask = task + 3*40;
    if (phase == 5 && (word(c, turnTask) != 0x080e375d || byte(c, turnTask + 4) != 1 ||
                       half(c, turnTask + 8) > 3)) return false;
    s->page = phase == 5 && half(c, turnTask + 8) >= 2 ? index : (index + 2) % 3;
    // The ROM stores lower, upper, symbols, but cycles upper, lower, symbols.
    static const unsigned tables[] = {1, 0, 2};
    unsigned table = tables[s->page];
    s->columns = byte(c, 0x0858bea0 + table);
    if (s->columns != (s->page == 2 ? 6 : 8)) return false;
    unsigned x = half(c, sprites + 46), y = half(c, sprites + 48);
    unsigned width = index == 0 ? 6 : 8;
    if (x > width || y > 3 || (x == width && y == 3)) return false;
    s->cursor = x == width ? 32 + y : 8*y + x;
    s->ready = phase == 2 && half(c, task + 8) == 1;
    if (phase == 5) {
        s->cursor = -1;
        int dy = (int16_t)half(c, p + 0x1e18);
        s->turn = fraction(abs(dy), 40);
    }
    if (!readName(c, p + 0x1800, s->limit, text)) return false;
    // With a full party the transfer is printed *inside* the keyboard's
    // callback. The last page needs a fresh A even after its printer stops.
    if (phase == 7 || (phase > 7 && byte(c, p + 0x1e2c) == 2 && byte(c, 0x020244e9) == 6)) {
        if (byte(c, p + 0x1e2c) != 2 || byte(c, 0x020244e9) != 6 ||
            !window(c, 0, 0x1b0f0200, 0x01940f04)) return false;
        s->mode = OpeningTransfer;
        strcpy(s->nickname,
               text); // Capture names have at most ten three-byte glyphs.
        s->ready = phase == 7;
        if (!speech(c, s, text)) return false;
        s->waiting |= s->ready && !byte(c, printer + 27);
    }
    size_t n = 0;
    for (int i = 0; i < 32; ++i)
        if (!append(keys, 128, &n, byte(c, 0x0858be40 + table*32 + i))) return false;
    return true;
}

// The registration task lives under BattleMain, not the standalone Pokédex.
// Its sprite survives the destruction of its windows and finishes sliding
// into the nickname prompt while the battle script still owns opcode F2.
static bool registration(const GameReadPort *c, OpeningState *s, char *text) {
    unsigned fn = word(c, task), phase = byte(c, 0x02024332);
    bool leaving = fn == 0x080c012d;
    unsigned step = half(c, task + 8), screen = half(c, display);
    // The new windows and identity are installed before sprite zero exists.
    // While uploads are in flight only a matching pack portrait can draw.
    // Safari can retain WIN0 and OBJWIN while the registration task
    // uploads the same two windows. Keep the normal and ready checks exact.
    unsigned loadingScreen = screen;
    if (word(c, 0x02022fec) == BattleSafari)
      loadingScreen &= ~0xa000u;
    bool setup =
        fn == 0x080bfe39 && step >= 1 && step <= 6 &&
        (loadingScreen == 0x40 || (step == 1 && loadingScreen == 0x1f40));
    if (phase < 2 || phase > 5 || word(c, 0x03005d04) != 0x0803d819 ||
        !catchSource(c) || byte(c, 0x0202406c) != 2 || byte(c, 0x0202433a) ||
        (!leaving && fn != 0x080bfe39 && fn != 0x080c0089))
      return false;
    if (!setup && (step != 6 || !(byte(c, sprites + 62) & 1) ||
                   half(c, sprites + 2) >> 14 != 3 ||
                   (leaving && word(c, sprites + 28) != 0x080c01cd)))
      return false;
    if (byte(c, task+4)) {
      if (phase != 2 || (!setup && screen != 0x1c40) ||
          !window(c, 0, 0x20000002, 0x00010014) ||
          !window(c, 1, 0x02081902, 0x02810f02))
        return false;
    } else {
        // The task frees the windows one frame before the script notices.
        unsigned x = half(c, sprites+32);
        if (!leaving || x < 92 || x > 120) return false;
    }
    unsigned id = battleCaughtSpecies(c), trainer = word(c, 0x03005d90);
    if (!ram(trainer, 0x60) || !subject(c, s, id)) return false;
    // Both the dex number and the two public identifiers must agree with
    // the actual captured mon before a new registration can cover the game.
    unsigned n = half(c, 0x0831dc82 + 2*(id-1));
    if (!n || n > 386 || half(c, task+10) != n ||
        word(c, task+32) != word(c, 0x020240dc+84) ||
        word(c, task+36) != word(c, 0x020240dc+72) ||
        !(byte(c, trainer+0x28+(n-1)/8) & (1u << ((n-1)%8)))) return false;
    bool national = byte(c, trainer+0x1a) == 0xda;
    s->number = national ? n : half(c, 0x0831d94c + 2*(id-1));
    if (!s->number || s->number > (national ? 386 : 202)) return false;
    unsigned entry = 0x0856b5b0 + 32*n;
    unsigned description = word(c, entry+16);
    if (!menuText(c, entry, 12, s->category, sizeof(s->category)) ||
        description < 0x08000000 || description > 0x08ffff40) return false;
    // Use the game's four original line breaks, including hyphenation.
    size_t used = 0;
    unsigned rows = 1;
    for (int i = 0; i < 192; i++) {
        unsigned b = byte(c, description+i);
        if (b == 255) break;
        if (i == 191 || !append(text, 256, &used, b)) return false;
        if (b == 0xfe) rows++;
    }
    if (rows != 4) return false;
    // Bring up the painted card during setup, then let the palette fade
    // finish the reveal. The reset palette between uploads isn't a flash.
    if (fn == 0x080bfe39)
      s->opacity =
          setup ? 0.25f + 0.25f * fraction(step, 6) : 0.5f + 0.5f * s->opacity;
    s->mode = OpeningRegistration;
    s->inches = (half(c, entry+12)*10000/254 + 5)/10;
    s->tenthsLb = (half(c, entry+14)*100000/4536 + 5)/10;
    s->ready = fn == 0x080c0089;
    if (leaving) {
        s->exitProgress = fraction((int)half(c, sprites+32) - 48, 72);
        s->opacity = 1; // The cartridge excludes the travelling sprite from its fade.
    }
    return true;
}

bool openingFront(int species, uint32_t pixels[4096]) {
    const GameReadPort *c = gameReadFrame();
    OpeningState s;
    char text[256], keys[128];
    return c && pixels && openingRead(&s, text, keys) &&
           s.mode == OpeningRegistration && half(c, task + 8) == 6 &&
           s.species == species && menuPortrait(c, sprites, 3, pixels);
}

static bool continueCard(const GameReadPort *c, OpeningState *s, char *text) {
    unsigned world = word(c,0x03005d8c), trainer = word(c,0x03005d90);
    if (!ram(world, 0x1380) || !ram(trainer, 0x60) || !readName(c, trainer, 7, text) || !text[0])
        return false;
    s->saved = true;
    s->hours = half(c, trainer + 14);
    s->minutes = byte(c, trainer + 16);
    s->girl = byte(c, trainer + 8) == 1;
    if (s->hours > 999 || s->minutes > 59 || byte(c, trainer+8) > 1) return false;
    unsigned flags = world + 0x1270;
    for (unsigned i = 0x867; i < 0x86f; i++)
        s->badges += (byte(c,flags+i/8) >> (i%8)) & 1;
    s->owned = -1;
    if (byte(c,flags+0x861/8) & 2) {
        // The owned bitmap is in national order even before the national
        // dex is unlocked. Use the cartridge's regional index for that case.
        bool national = byte(c,trainer+0x1a) == 0xda;
        s->owned = 0;
        for (unsigned i = 0; i < (national ? 386u : 202u); ++i) {
            unsigned id = national ? i : half(c,0x0831dfb8 + 2*i) - 1;
            if (id >= 386) return false;
            s->owned += (byte(c,trainer+0x28+id/8) >> (id%8)) & 1;
        }
    }
    return true;
}

static bool mainMenu(const GameReadPort *c, OpeningState *s, unsigned fn, char *text) {
  // Kind 2 adds the unlocked Gift row before Option (BPEE 0802fe52).
  unsigned status = byte(c, 0x03006210), kind = half(c, task + 8);
  unsigned row = half(c, task + 10);
  if (!knownSave(status) || half(c, display) != 0x3140 ||
      half(c, display + 8) != 0x1e08 || kind > 2 || row > 3 ||
      !window(c, 0, 0x1a010200, 0x00010f02) ||
      !window(c, 1, 0x1a050200, 0x00350f02))
    return false;
  s->mode = OpeningMenu;
  // Palette wash before the first window. Never draw rows over this, a
  // save-file warning, or an unrecognised tilemap.
  if (fn == 0x0802f8d9 || fn == 0x0802fab1 || fn == 0x0802fba5 ||
      (fn == 0x080300b1 && word(c, vram + 68) == 0)) {
    for (unsigned i = 0; i < 20 * 64; i += 4)
      if (word(c, vram + i))
        return false;
    s->cursor = -1;
    s->flash = 1 - s->opacity;
    s->opacity = 1;
    return true;
  }
  if (kind == 2) {
    unsigned world = word(c, 0x03005d8c);
    if (status != 1 || word(c, 0x030022c4) != 0x0802f6b1 ||
        !ram(world, 0x139c) || !(byte(c, world + 0x1270 + 0x8db / 8) & 8) ||
        !window(c, 5, 0x1a110200, 0x01050f02) ||
        word(c, vram + 17 * 64 + 4) != 0xf106f105 ||
        !menuText(c, 0x085e8295, 13, s->gift, sizeof(s->gift)))
      return false;
  }
  if ((kind != status && kind != 2) || half(c, task + 32) != 2 + kind ||
      row >= 2 + kind || row != byte(c, 0x02022d06) ||
      word(c, vram + 64 + 4) != 0xf002f001)
    return false;
  if (kind) {
    if (!window(c, 2, 0x1a010200, 0x00010f06) ||
        !window(c, 3, 0x1a090200, 0x009d0f02) ||
        !window(c, 4, 0x1a0d0200, 0x00d10f02) ||
        word(c, vram + 9 * 64 + 4) != 0xf09ef09d ||
        word(c, vram + 13 * 64 + 4) != 0xf0d2f0d1 || !continueCard(c, s, text))
      return false;
  } else if (word(c, vram + 5 * 64 + 4) != 0xf036f035)
    return false;
  s->cursor = row;
  // A is latched during the synchronous transition before the task changes.
  s->ready = fn == 0x0803024d && !(half(c, 0x030022ee) & 3);
  return true;
}

static bool options(const GameReadPort *c, OpeningState *s, unsigned fn) {
    unsigned back = word(c,0x030022c8);
    if ((back != 0x0802f6e9 && back != 0x08086195) ||
        (fn != 0x080ba83d && fn != 0x080ba86d && fn != 0x080baa65 && fn != 0x080bab09) ||
        half(c,display) != 0x3340 || word(c,display+8) != 0x1e041f05 ||
        !window(c,0,0x1a010201,0x00020102) || !window(c,1,0x1a050200,0x0036010e) ||
        word(c,vram+68) != 0x10031002 || word(c,0x0600f944) != 0x10371036 ||
        word(c,0x0600fc84) != 0x11891188) return false;
    s->mode = OpeningOptions;
    s->cursor = half(c,task+8);
    if (s->cursor > 6) return false;
    static const unsigned limit[] = {3,2,2,2,3,20};
    for (int i=0;i<6;i++) {
        unsigned value = half(c,task+10+2*i);
        if (value >= limit[i]) return false;
        s->options[i] = value;
    }
    s->ready = fn == 0x080ba86d && !(byte(c,fade+7) & 128);
    return true;
}

// Show the same frame design as the Options window, including its live
// palette. Read only when the user changes a frame type.
bool openingFrame(uint32_t pixels[576]) {
    const GameReadPort *c = gameReadFrame();
    OpeningState s;
    if (!pixels || !c || word(c,0x030022c4) != 0x080ba4b1 ||
        !options(c,&s,word(c,task)) || half(c,vram+2) != 0x71a2) return false;
    uint32_t colors[16]={0};
    for (int i=1;i<16;i++) {
        unsigned p = half(c,0x020377f4+2*i);
        colors[i] = 0xff000000u | (p&31)*255/31 | (((p>>5)&31)*255/31)<<8 |
                    (((p>>10)&31)*255/31)<<16;
    }
    for (int tile=0;tile<9;tile++) {
        for (int y=0;y<8;y++) {
            unsigned bits = word(c,0x06004000+32*(0x1a2+tile)+4*y);
            unsigned dest = (tile/3*8+y)*24 + tile%3*8;
            for (int x=0;x<8;x++) pixels[dest+x]=colors[(bits>>(4*x))&15];
        }
    }
    return true;
}

static bool birch(const GameReadPort *c, OpeningState *s, unsigned fn, float dim, char *text) {
    if (half(c, display) != 0x1340 || word(c, display + 8) != 0x07031e0c ||
        word(c, task + 24) != 0x00010000 || word(c, task + 28) != 0x00030002)
        return false;
    s->mode = OpeningBirch;
    bool printed = true;
    switch (fn) {
        case 0x080308b1: case 0x08030929: // spotlight
        case 0x0803261d: case 0x08031105: // return from naming, old printer still in RAM
            printed = false; break;
        case 0x080309cd: case 0x08030a2d: case 0x08030bcd: case 0x08030c19:
        case 0x08030e09: case 0x08031015: case 0x08031041: case 0x08031145:
        case 0x0803133d: case 0x080314c5:
            s->ready = true; break;
        case 0x08030e39: case 0x08030ed5: case 0x08030f7d:
            s->mode = OpeningTrainer;
            s->ready = fn == 0x08030e39;
            break;
        case 0x08031189:
            s->mode = OpeningConfirm;
            s->ready = true;
            break;
        case 0x08030c91: case 0x08030cd5: case 0x08030d85: case 0x08030dc9:
        case 0x08030fd5: case 0x08031091: case 0x08031221: case 0x08031259:
        case 0x080313e5: case 0x08031581: break;
        default: return false;
    }
    if (printed) {
        // BG0's live backing map is one VBlank ahead of VRAM on the very
        // frame a response becomes actionable. Check both ends of the window.
        unsigned map = word(c, bg0);
        if (!ram(map, 2048) || !window(c, 0, 0x1b0f0200, 0x00010f04) ||
            word(c, map + 15*64 + 4) != 0xf002f001 || half(c, map + 18*64 + 56) != 0xf06c ||
            !speech(c, s, text)) return false;
        if (s->mode == OpeningTrainer || s->mode == OpeningConfirm) {
            bool yes = s->mode == OpeningConfirm;
            if (byte(c, printer + 27) || byte(c, menu + 1) != 1 || byte(c, menu + 2) > 1 ||
                byte(c, menu + 4) != 1 || byte(c, menu + 5) != (yes ? 3 : 1)) return false;
            if (yes) {
                if (!window(c, 3, 0x05020300, 0x00df0f04) ||
                    half(c, map + 2*64 + 6) != 0xf0df || half(c, map + 5*64 + 6) != 0xf0ee)
                    return false;
            } else if (!window(c, 1, 0x06050300, 0x006d0f04) ||
                       half(c, map + 5*64 + 6) != 0xf06d || half(c, map + 8*64 + 6) != 0xf07f)
                return false;
            s->cursor = byte(c, menu + 2);
        }
        if (fn == 0x08031041) s->waiting = true;
        if (byte(c, printer + 28) == 6 || byte(c, printer + 28) == 4) s->ready = false;
    }
    for (int i = 0; i < 4; ++i) {
        unsigned sp = sprites + i*68;
        if (!(byte(c, sp + 62) & 1)) return false;
        if (byte(c, sp + 62) & 4) continue;
        if (i == 1) {
            // Lotad grows out of the ball, moving left before settling.
            s->lotad = fraction(113 - half(c, sp + 32), 13);
            continue;
        }
        if (s->actor) return false;
        s->actor = i == 0 ? 1 : i;
        if (i) s->shift = ((int)half(c, sp + 32) - 120) / 60.f;
        if (half(c, sp) & 0x400) s->light = fraction(byte(c, display + 0x52), 16);
        if (fn == 0x08031581) s->shrink = fraction(half(c, sp + 34) - 60, 12);
    }
    if (fn == 0x08030a2d) {
        s->ball = (byte(c, sprites + 4*68 + 62) & 5) == 1;
        s->flash = dim;
        s->opacity = 1;
    }
    if (fn == 0x08031581) s->dialogue = false;
    return true;
}

// A title selection fades to paper, removes its tasks, then brings up the
// menu. Do not accept the delete-save or link prompts that share the title.
static bool menuSetup(const GameReadPort *c, unsigned cb) {
  if (half(c, 0x05000000) != 0x7fff || word(c, 0x030022c0) ||
      word(c, 0x030022c8) || !knownSave(byte(c, 0x03006210)))
    return false;
  unsigned control = half(c, display), vblank = word(c, 0x030022cc),
           fn = word(c, task);
  if (cb == 0x0802f6dd) {
    if (control == 0x1741 && vblank == 0x080aa781)
      return fn == 0x080aad65 && byte(c, task + 4) == 1 &&
             word(c, display + 8) == 0x1b0e1a0b && half(c, fade + 4) == 0x8400;
    return !control && !vblank && fn == 0x080a9179 && !byte(c, task + 4) &&
           !word(c, display + 8) && half(c, fade + 4) == 0x400;
  }
  return cb == 0x0802f6b1 && !control && vblank == 0x0802f6c9 &&
         fn == 0x0802f8d9 && byte(c, task + 4) == 1 && !word(c, display + 8) &&
         half(c, fade + 4) == 0x400;
}

// Called only after a selected Continue card has completed its exit fade.
// Some of these loaders also serve other warps, so the callback alone must
// never be enough to start or resume the animation.
bool openingContinueLoad(void) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) ||
      byte(c, 0x03006210) != 1 || half(c, 0x05000000))
    return false;
  unsigned fn = word(c, task), phase = byte(c, 0x030026f8);
  switch (word(c, 0x030022c4)) {
  case 0x0802f6b1:
  case 0x08086231:
    return fn == 0x0803027d && word(c, task + 8) == 1 &&
           half(c, task + 32) == 3 && !byte(c, 0x02022d06) &&
           half(c, display) == 0x3140 && word(c, vram + 68) == 0xf000f000 &&
           half(c, fade + 4) == 0x8400;
  case 0x080860f5:
    return word(c, 0x030022c0) == 0x08085e05 && !word(c, 0x030022cc) &&
           phase <= 3 &&
           (fn == 0x0803027d || fn == 0x080a9179 || fn == 0x080ab161);
  // First Continue after the League relocates the player before loading.
  case 0x08085fcd:
  case 0x08137201:
    return fn == 0x0803027d && !phase && !byte(c, task + 4) &&
           !word(c, 0x030022c0);
  case 0x08085ffd:
    return word(c, 0x030022c8) == 0x08085ffd && phase <= 9 &&
           (fn == 0x080a9179 || fn == 0x080ab161);
  }
  return false;
}

// These loaders run between the old task releasing input and the next
// screen becoming drawable. Never extend a transition by elapsed time.
bool openingTransition(OpeningState *out, const OpeningState *previous) {
  const GameReadPort *c = gameReadFrame();
  if (!out || !c || !c->advanced || !emeraldCrcIsEN0(c) ||
      !emeraldCodeIsBPEE(c))
    return false;
  unsigned cb = word(c, 0x030022c4), fn = word(c, task);
  unsigned phase = byte(c, 0x030026f8), control = half(c, display);
  bool active = byte(c, task + 4) == 1;
  OpeningState s = {.mode = OpeningTransition,
                    .cursor = -1,
                    .opacity = 1,
                    .held = half(c, 0x030022ec),
                    .bootFrame = c->frame};
  // Start launches Options before its task owns a cursor. The six saved
  // settings are the exact inputs to that task, including the L=A mode.
  if (cb == 0x080ba4dd && word(c, 0x030022c8) == 0x08086195 &&
      selectedStartAction(c, 6)) {
    unsigned trainer = word(c, 0x03005d90);
    if (!ram(trainer, 22) || phase > 11)
      return false;
    unsigned bits = half(c, trainer + 20);
    s.options[0] = bits & 7;
    s.options[1] = (bits >> 10) & 1;
    s.options[2] = (bits >> 9) & 1;
    s.options[3] = (bits >> 8) & 1;
    s.options[4] = byte(c, trainer + 19);
    s.options[5] = (bits >> 3) & 31;
    if (s.options[0] > 2 || s.options[4] > 2 || s.options[5] >= 20)
      return false;
    s.mode = OpeningOptions;
    s.cursor = 0;
    s.opacity = 0.65f;
    *out = s;
    return true;
  }
  if (previous && previous->mode == OpeningOptions && !previous->ready &&
      word(c, 0x030022c8) == 0x08086195 && rebuildingStart(c, 6, 0x080bab09)) {
    *out = *previous;
    out->held = s.held;
    return true;
  }
  if (nameRaterTransition(c, cb)) {
    s.transition = NameRaterTag;
    if (!readName(c, 0x02021dc4, 10, s.nickname))
      return false;
    *out = s;
    return true;
  }
  switch (cb) {
  case 0x0802f6b1:
    if (!active)
      return false;
    if (fn == 0x080315bd || fn == 0x08031631) {
      if (control != (fn == 0x080315bd ? 0x1340 : 0x1040) ||
          word(c, task + 24) != 0x00010000 || word(c, task + 28) != 0x00030002)
        return false;
      s.transition = ToMovingVan;
      if (fn == 0x08031631)
        s.shrink = fraction((half(c, fade + 4) >> 6) & 31, 16);
      break;
    }
    // New Game on an empty cartridge, after the menu rows are erased.
    if (byte(c, 0x03006210) || word(c, task + 8) || half(c, task + 32) != 2 ||
        word(c, vram + 68) != 0xf000f000 ||
        !((fn == 0x0803027d && control == 0x3140 &&
           half(c, fade + 4) == 0x8400) ||
          (fn == 0x080307b1 && (control == 0x3140 || control == 0x1040)) ||
          (fn == 0x080308b1 && control == 0x1040)))
      return false;
    s.transition = ToBirch;
    s.light = fn == 0x0803027d ? 1 : control == 0x3140 ? .7f : .4f;
    break;
  case 0x080e2e05:
  case 0x080e4f59: {
    unsigned p = word(c, 0x02039f94);
    if (ram(p, 0x1e40) && byte(c, p + 0x1e2c) == 2) {
      // The captured monster's name editor uses the same upload tasks
      // as the player editor. It returns to the active catch script.
      if (word(c, 0x03005d04) != 0x0803d819 || !namingOwner(c, &s, p) ||
          s.species != battleCaughtSpecies(c))
        return false;
      if (cb == 0x080e2e05) {
        // A repeated catch skips registration and retires the battle
        // task instead. The keyboard clears either one in phase five.
        bool retired = fn == 0x080c012d || fn == 0x0805db35;
        if (!phase || phase > 8 || active ||
            (phase < 5 ? !retired : fn != 0x080a9179))
          return false;
      } else if (!active || fn != 0x080e465d || control != 0x1f40 ||
                 half(c, task + 8) || byte(c, p + 0x1e10) > 1 ||
                 word(c, vram + 68)) {
        return false;
      }
      s.transition = ToKeyboard;
      s.light = cb == 0x080e2e05 ? fraction(phase + 1, 9) : 1;
      break;
    }
    if (!ram(p, 0x1e40) || !ram(word(c, p + 0x1e30), 9) ||
        word(c, p + 0x1e3c) != 0x08031679 ||
        word(c, p + 0x1e30) != word(c, 0x03005d90) || byte(c, p + 0x1e2c) ||
        half(c, p + 0x1e34) > 1)
      return false;
    if (cb == 0x080e2e05) {
      if (phase > 8 || active || fn != (phase < 5 ? 0x08031091 : 0x080a9179))
        return false;
    } else {
      // Initial upload only. Never substitute for a rejected live keyboard.
      if (!active || fn != 0x080e465d || control != 0x1f40 ||
          half(c, task + 8) || byte(c, p + 0x1e10) > 1 || word(c, vram + 68) ||
          !namingOwner(c, &s, p))
        return false;
    }
    s.transition = ToKeyboard;
    s.girl = half(c, p + 0x1e34) == 1;
    s.light = cb == 0x080e2e05 ? fraction(phase + 1, 9) : 1;
    break;
  }
  case 0x08031679:
    if (!active || !((fn == 0x080e465d && control == 0x1f40) ||
                     (fn == 0x0803261d && control == 0x1040)))
      return false;
    s.transition = FromKeyboard;
    s.light = fn == 0x080e465d ? 1 : half(c, task + 12) ? .3f : .6f;
    break;
  case 0x08085ef9: // New game map construction
    if (!previous || previous->mode != OpeningTransition ||
        previous->transition != ToMovingVan || phase > 12 ||
        (fn != 0x08031631 && fn != 0x080a9179 && fn != 0x080ab161))
      return false;
    s.transition = ToMovingVan;
    s.shrink = 1;
    s.exitProgress = fraction(phase, 12);
    break;
  case 0x0809e8b5:
  case 0x080861cd:
  case 0x080860f5:
    if (word(c, 0x030022c8) != 0x0809e8b5 || phase > 3)
      return false;
    s.transition = FromClock;
    if (active && fn == 0x08134ee9 && control == 0x1d40 &&
        half(c, fade + 4) == 0x8400) {
      s.hours = half(c, task + 12);
      s.minutes = half(c, task + 14);
      if (s.hours >= 24 || s.minutes >= 60)
        return false;
    } else {
      // The loader has recycled the task. Keep only the confirmed hands.
      if (cb != 0x080860f5 || !active || fn != 0x080ab161 || !phase ||
          !previous || previous->mode != OpeningTransition ||
          previous->transition != FromClock)
        return false;
      s.hours = previous->hours;
      s.minutes = previous->minutes;
    }
    s.exitProgress = fraction(phase, 3);
    break;
  default:
    return false;
  }
  if (s.transition == FromKeyboard || s.transition == ToMovingVan) {
    unsigned trainer = word(c, 0x03005d90);
    if (!ram(trainer, 9) || byte(c, trainer + 8) > 1)
      return false;
    s.girl = byte(c, trainer + 8) == 1;
  }
  *out = s;
  return true;
}

bool openingRead(OpeningState *out, char text[256], char keys[128]) {
    const GameReadPort *c = gameReadFrame();
    if (!out || !text || !keys) return false;
    *out = (OpeningState){0};
    text[0] = keys[0] = 0;
    if (!c || !c->advanced) return false;
    unsigned cb = word(c, 0x030022c4);
    bool boot = !cb || cb == 0x0816cead || cb == 0x0816cc01 || cb == 0x0816cc55 || cb == 0x080aa7a5;
    bool entry = cb == 0x08038421 && word(c, 0x02024214) == 0x082dbda4;
    if (!boot && !entry && cb != 0x0802f6dd && cb != 0x080aab2d &&
        cb != 0x080aaeb9 && cb != 0x0802f6b1 && cb != 0x080e4f59 &&
        cb != 0x080ba4b1)
      return false;
    uint32_t crc = c->crc32;
    if (!emeraldCrc32IsEN0(crc) || !emeraldCodeIsBPEE(c)) return false;
    if (boot) {
        OpeningState s = {.held = half(c, 0x030022ec)};
        if (!bootSequence(c, &s, cb))
          return false;
        if (!byte(c, 0x03006210)) {
          bool scanning = !cb || cb == 0x0816cead ||
                          (cb == 0x0816cc01 && word(c, task) == 0x0816cf19 &&
                           half(c, display) == 0x140);
          if (!startupFlash(scanning ? c : NULL))
            return false;
        }
        *out = s;
        return true;
    }
    if (cb == 0x0802f6dd || (cb == 0x0802f6b1 && !half(c, display))) {
      if (!menuSetup(c, cb))
        return false;
      *out = (OpeningState){.mode = OpeningMenu,
                            .cursor = -1,
                            .opacity = 1,
                            .light = 1,
                            .flash = 1,
                            .held = half(c, 0x030022ec)};
      return true;
    }
    if (!entry && byte(c, task + 4) != 1) return false;
    unsigned fn = word(c, task);
    float dim = fraction((half(c, fade + 4) >> 6) & 31, 16);
    OpeningState s = {.opacity = 1 - dim, .light = 1, .held = half(c, 0x030022ec)};
    if (entry) {
        if (!registration(c, &s, text)) return false;
    } else if (cb == 0x080aab2d || cb == 0x080aaeb9) {
        if (!knownSave(byte(c, 0x03006210)) || word(c, display + 8) != 0x1b0e1a0b ||
            word(c, 0x0600d800 + 5*64) != 0xe059e058)
            return false;
        unsigned control = half(c, display);
        if (fn == 0x080aab45 && control == 0xb441) s.light = 0;
        else if (fn == 0x080aac51 && control == 0x1441)
            s.light = fraction(144 - half(c, task + 8), 60);
        else if (fn == 0x080aad65 && control == 0x1741) s.ready = cb == 0x080aab2d;
        else return false;
        s.mode = OpeningTitle;
        if (cb == 0x080aaeb9) { s.flash = dim; s.opacity = 1; }
    } else if (cb == 0x080ba4b1) {
        if (!options(c,&s,fn)) return false;
        if (word(c, 0x030022c8) == 0x08086195)
          s.opacity = 0.65f + 0.35f * s.opacity;
    } else if (cb == 0x080e4f59) {
        if (!naming(c, &s, text, keys)) return false;
    } else if (fn == 0x0802f8d9 || fn == 0x0802fab1 || fn == 0x0802fba5 ||
               fn == 0x0803024d || fn == 0x080300b1 || fn == 0x0803027d || fn == 0x08030545) {
        if (!mainMenu(c, &s, fn, text)) return false;
    } else if (!birch(c, &s, fn, dim, text)) return false;
    *out = s;
    return true;
}
