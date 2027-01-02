// BPEE rev 0. The same printer and yes/no menu are reused by scripts.
// Identify the owner before reading the common nested save callback.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "SavePrompt.h"
#include "BattlePyramid.h"
#include "SlateportTent.h"
#include "Verdanturf.h"
#include "FallarborTent.h"
#include "BagText.h"

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }

enum {
  mainCallback = 0x030022c4,
  held = 0x030022ec,
  newKeys = 0x030022ee,
  tasks = 0x03005e00,
  startCallback = 0x03005df4,
  startRow = 0x0203760e,
  saveCallback = 0x0203761c,
  timer = 0x02037620,
  summaryWindow = 0x02037622,
  windows = 0x02020004,
  printer = 0x020201b0,
  string4 = 0x02021fc4,
  menu = 0x0203cd90,
  yesNoWindow = 0x0203cd9f,
  rest = 0x08252ca7,
  retire = 0x08252cfb,
  ask = 0x082c87b4,
  overwrite = 0x082c87d5,
  saving = 0x082c8810,
  saved = 0x082c8832,
  warning = 0x082c8845,
  failed = 0x082c892a
};

static bool ram(unsigned p, unsigned length) {
    return p >= 0x02000000 && p <= 0x02040000 - length && !(p & 3);
}

static bool window(const GameReadPort *c, unsigned id, unsigned shape, unsigned tiles) {
    unsigned p = windows + 12 * id;
    return id < 32 && word(c, p) == shape && word(c, p + 4) == tiles &&
           ram(word(c, p + 8), (shape >> 24) * (tiles & 255) * 32);
}

static bool startSave(const GameReadPort *c, unsigned *prompt, bool *closing) {
  unsigned action = word(c, startCallback);
  bool save =
      action == 0x0809fcfd || action == 0x0809fe29 || action == 0x0809fe45;
  bool quit = action == 0x0809fdc1 || action == 0x0809fe9d ||
              action == 0x0809fed5 || action == 0x0809feb9;
  if (!save && !quit)
    return false;
  unsigned count = byte(c, startRow + 1), row = byte(c, startRow);
  if (count < 5 || count > 8 || row >= count ||
      byte(c, startRow + 1 + count) != 7 ||
      !window(c, 0, 0x1b0f0200, 0x01940f04))
    return false;
  unsigned id = byte(c, startRow + 2 + row);
  if (save && id == 5) {
    for (unsigned i = 1; i < count; i++)
      if (byte(c, startRow + 2 + i) <= byte(c, startRow + 1 + i))
        return false;
  } else {
    if (id != (quit ? 11u : 10u) || !pyramidStartFloor(c))
      return false;
    *prompt = quit ? retire : rest;
    if (action == 0x0809feb9)
      *closing = true;
    // Accepting Retire destroys Start's task before the lobby transfer.
    // The old yes/no cursor must never receive taps during this fade.
    unsigned pc = word(c, 0x03000e48);
    if (action == 0x0809fed5 && word(c, saveCallback) == 0x080a03a5 &&
        (pc == 0x08252c88 || pc == 0x08252b83 || pc == 0x08252b8b ||
         pc == 0x08252b8c) &&
        byte(c, windows + 12) == 255) {
      *closing = true;
      return true;
    }
  }
  for (unsigned t = tasks; t < tasks + 16 * 40; t += 40)
    if (byte(c, t + 4) == 1 && word(c, t) == 0x0809fa35 && half(c, t + 8))
      return true;
  return false;
}

// Frontier and Tent clerks invoke the save dialog directly. Start's cursor
// and callback can still contain unrelated values from a previous menu.
static bool towerSave(const GameReadPort *c, bool *closing) {
  unsigned world = word(c, 0x03005d8c), script = word(c, 0x03000e48);
  if (!ram(world, 6))
    return false;
  unsigned map = half(c, world + 4);
  if (map == 0x051a) {
    if (!ram(world, 0x153c) || half(c, world + 0x1538) > 2 ||
        half(c, world + 0x153a))
      return false;
  } else if (map != FallarborLobby && map != SlateportTentLobby) {
    if (!ram(world, 0x153c) || half(c, world + 0x1538) > 1 ||
        (half(c, world + 0x1538) && (map == 0x1c1a || map == VerdanturfLobby)))
      return false;
    unsigned facility = half(c, world + 0x153a);
    if (!((map == 0x121a && facility == 1) ||
          ((map == 0x161a || map == VerdanturfLobby) && facility == 2) ||
          (map == 0x1c1a && facility == 3) || (map == 0x1f1a && facility == 4)))
      return false;
  }
  for (unsigned t = tasks; t < tasks + 16 * 40; t += 40)
    if (byte(c, t + 4) == 1 && word(c, t) == 0x0809ffd1)
      return script == 0x08271353 && window(c, 0, 0x1b0f0200, 0x01940f04);

  // The clerk dismisses the summary before the display has cleared it.
  // This is only a visual handoff. No choice can survive the save task.
  unsigned w = byte(c, summaryWindow), fn = word(c, saveCallback);
  if (w >= 32 || byte(c, windows + w * 12) != 255 ||
      word(c, 0x0600f800) != 0xe215e214)
    return false;
  unsigned keys = half(c, newKeys);
  bool cancelled = script == 0x08271353 &&
                   (fn == 0x080a0109 || fn == 0x080a01ed) &&
                   (keys & 2 || (keys & 1 && byte(c, menu + 2) == 1));
  bool saved = fn == 0x080a02d9 &&
               (!byte(c, timer) || half(c, world + 4) == SlateportTentLobby) &&
               (script == 0x08271353 ||
                (half(c, world + 4) == 0x051a && script == 0x0823f113) ||
                script == 0x08271330);
  *closing = saved || cancelled;
  return *closing;
}

// These are the sources of the save window's five rows. The owned bitmap
// is national even when the window counts only entries in the Hoenn index.
static bool summary(const GameReadPort *c, SavePromptState *s) {
    unsigned world = word(c, 0x03005d8c), trainer = word(c, 0x03005d90);
    unsigned section = byte(c, 0x0203732c);
    if (!ram(world, 0x1380) || !ram(trainer, 0x60) || section > 212)
      return false;
    unsigned place = word(c, 0x085a147c + section * 8 + 4);
    if (section == 0x56) place = 0x085ec9d8; // SECRET BASE
    if (section == 0x57) place = 0x085ec9d2; // FERRY
    if (place < 0x08000000 || place > 0x09000000 - 64 ||
        !menuText(c, place, 64, s->place, sizeof s->place) ||
        !menuText(c, trainer, 8, s->trainer, sizeof s->trainer) ||
        !menuText(c, 0x085ee6e2, 5, s->title, sizeof s->title) ||
        !menuText(c, 0x085eed26, 7, s->player, sizeof s->player) ||
        !menuText(c, 0x085eed2d, 7, s->badgeLabel, sizeof s->badgeLabel) ||
        !menuText(c, 0x085eed34, 8, s->dex, sizeof s->dex) ||
        !menuText(c, 0x085eed3c, 5, s->time, sizeof s->time) ||
        !menuText(c, 0x085ee491, 7, s->answers, sizeof s->answers)) return false;
    s->hours = half(c, trainer + 14);
    s->minutes = byte(c, trainer + 16);
    s->leftIsA = byte(c, trainer + 19) == 2;
    if (s->hours > 999 || s->minutes > 59) return false;
    unsigned flags = world + 0x1270;
    for (unsigned i = 0x867; i <= 0x86e; i++)
        s->badges += (byte(c, flags + i/8) >> (i%8)) & 1;
    s->owned = -1;
    if (byte(c, flags + 0x861/8) & 2) {
        bool national = byte(c, trainer + 0x1a) == 0xda;
        s->owned = 0;
        for (unsigned i = 0; i < (national ? 386u : 202u); i++) {
            unsigned id = national ? i : half(c, 0x0831dfb8 + 2*i) - 1;
            if (id >= 386) return false;
            s->owned += (byte(c, trainer + 0x28 + id/8) >> (id%8)) & 1;
        }
    }
    return true;
}

// Match the expanded buffer to this callback's ROM string, including the
// player's substitution. A stale shared printer must never authorize a tap.
static bool message(const GameReadPort *c, unsigned source, SavePromptState *s) {
    unsigned cursor = word(c, printer), step = byte(c, printer + 28);
    bool active = byte(c, printer + 27) == 1;
    if (cursor < string4 || cursor > string4 + 256 || half(c, printer + 4) != 0x100 ||
        byte(c, printer + 27) > 1 || (step != 0 && step != 2 && step != 3 && step != 4))
        return false;
    // During flash I/O the printer is stopped. The game may already be
    // expanding the next string into its scratch buffer, while the screen
    // and the callback still belong to SAVING. Keep that exact ROM line.
    unsigned text = source == saving && !active ? saving : string4;
    unsigned start = string4, second = 0, end = 0;
    unsigned p = string4;
    if (source == saved) {
        if (half(c, source) != 0x01fd) return false;
        source += 2;
        unsigned name = word(c, 0x03005d90);
        while (p < string4 + 7 && byte(c, name) != 255) {
            if (byte(c, p++) != byte(c, name++)) return false;
        }
    }
    unsigned body = p;
    // A clear keeps both lines until acknowledged. A scroll keeps the
    // second line after the cartridge finishes moving it into the first.
    for (; p < string4 + 256; p++, source++) {
        unsigned b = byte(c, text + (p - string4));
        if (b != byte(c, source)) return false;
        if (b == 255) break;
        if (end) continue;
        if (b == 0xfe) {
            if (second) return false;
            second = p + 1;
        } else if (b == 0xfb || b == 0xfa) {
            if (cursor <= p || (cursor == p + 1 && step)) {
                end = p;
            } else if (b == 0xfb) {
                start = p + 1;
                second = 0;
            } else {
                if (!second) return false;
                start = second;
                second = p + 1;
            }
        }
    }
    if (p == string4 + 256 || cursor > p + 1 || (!active && cursor != p + 1)) return false;
    if (!end) end = p;
    if (end < start || end - start > 80 || cursor < start) return false;
    if (step && (!active || cursor != end + 1 ||
                 byte(c, end) != (step == 2 ? 0xfb : 0xfa))) return false;
    s->waiting = step == 2 || step == 3;
    s->revealed = (cursor > end ? end : cursor) - start;
    char *out = s->message;
    if (s->mode == SavePromptSaved) {
        // Player names can contain punctuation and multi-byte glyphs.
        size_t n = strlen(s->trainer);
        memcpy(out, s->trainer, n);
        out += n;
        start = body;
    }
    for (unsigned i = start; i < end; i++) {
        if (out >= s->message + sizeof s->message - 1) return false;
        unsigned b = byte(c, text + (i - string4));
        if (b >= 187 && b <= 212) *out++ = 'A' + b - 187;
        else if (b >= 213 && b <= 238) *out++ = 'a' + b - 213;
        else {
            const char *glyph;
            switch (b) {
                case 0: glyph = " "; break;
                case 0x1b: glyph = "é"; break;
                case 0xab: glyph = "!"; break;
                case 0xac: glyph = "?"; break;
                case 0xad: glyph = "."; break;
                case 0xb0: glyph = "…"; break;
                case 0xb4: glyph = "’"; break;
                case 0xb8: glyph = ","; break;
                case 0xfe: case 0xfa: glyph = "\n"; break;
                default: return false;
            }
            size_t n = strlen(glyph);
            if (n >= (size_t)(s->message + sizeof s->message - out)) return false;
            memcpy(out, glyph, n);
            out += n;
        }
    }
    *out = 0;
    return true;
}

bool savePromptRead(SavePromptState *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out || !c || !c->advanced || !emeraldCrcIsEN0(c) ||
        word(c, mainCallback) != 0x08085e5d || !byte(c, 0x03000f2c) ||
        (half(c, 0x04000000) & 0x180) != 0x100 || half(c, 0x04000008) != 0x1f08)
      return false;
    bool closing = false;
    bool tower = towerSave(c, &closing);
    unsigned prompt = ask;
    if (!tower && !startSave(c, &prompt, &closing))
      return false;
    SavePromptState s = {.mode = SavePromptOpening, .choice = -1, .held = half(c, held)};
    if (!summary(c, &s)) return false;
    if (prompt != ask &&
        !menuText(c, prompt == rest ? 0x085ee6fa : 0x085ee6f3,
                  prompt == rest ? 5 : 7, s.title, sizeof s.title))
      return false;
    if (closing) {
      s.mode = SavePromptClosing;
      *out = s;
      return true;
    }
    // The old nested callback outlives the menu. Ignore it on both entry frames.
    unsigned owner = word(c, startCallback);
    if (!tower && owner != 0x0809fe45 && owner != 0x0809fed5) {
      *out = s;
      return true;
    }
    unsigned fn = word(c, saveCallback);
    if (prompt == retire) {
      if (fn == 0x080a035d) {
        *out = s;
        return true;
      }
      if (fn != 0x080a0389 && fn != 0x080a03a5)
        return false;
    } else {
      if (fn == 0x080a00a1) {
        *out = s;
        return true;
      }
      if (fn == 0x080a0389 || fn == 0x080a03a5)
        return false;
    }
    unsigned w = byte(c, summaryWindow);
    if (prompt != retire &&
        !window(c, w, 0x0e010100, s.owned < 0 ? 0x00080f08 : 0x00080f0a)) {
      if (tower)
        return false;
      // Synchronous Start redraw spans several VBlanks. The old yes/no
      // callback and the latched B or NO survive until Start owns input.
      unsigned keys = half(c, newKeys), count = byte(c, startRow + 1);
      if ((fn != 0x080a0109 && fn != 0x080a01ed) ||
          !(keys & 2 || (keys & 1 && byte(c, menu + 2) == 1)) || w >= 32 ||
          (byte(c, windows + w * 12) != 255 &&
           !window(c, w, 0x07011600, 0x01390f00 + 2 * count + 2)))
        return false;
      s.mode = SavePromptClosing;
      *out = s;
      return true;
    }
    unsigned source;
    switch (fn) {
        case 0x080a00ed: case 0x080a0109:
        case 0x080a0389:
        case 0x080a03a5:
          s.mode = SavePromptQuestion;
          source = prompt;
          break;
        case 0x080a017d: // Accepted. The next message has not started.
            *out = s; return true;
        case 0x080a01b5: case 0x080a01d1: case 0x080a01ed:
            if (byte(c, 0x020322d4) == 1) {
                s.mode = SavePromptWarning; source = warning;
            } else {
                s.mode = SavePromptOverwrite; source = overwrite;
            }
            break;
        case 0x080a0235:
            s.mode = SavePromptWriting; *out = s; return true;
        case 0x080a024d:
            s.mode = SavePromptWriting; source = saving; break;
        case 0x080a02b1: case 0x080a02d9:
            s.mode = SavePromptSaved; source = saved; break;
        case 0x080a02fd: case 0x080a0325:
            s.mode = SavePromptError; source = failed; break;
        default: return false;
    }
    if (!message(c, source, &s)) return false;
    if (fn == 0x080a0109 || fn == 0x080a01ed || fn == 0x080a03a5) {
      unsigned cursor = byte(c, menu + 2);
      if (byte(c, printer + 27) ||
          !window(c, byte(c, yesNoWindow), 0x05091500, 0x01250f04) ||
          byte(c, menu + 1) != 1 || cursor > 1 || byte(c, menu + 3) ||
          byte(c, menu + 4) != 1)
        return false;
      s.choice = cursor;
    }
    // Success counts down only once the cartridge's sound has finished.
    // On error the full delay must expire before A can dismiss the message.
    if (fn == 0x080a02d9) s.waiting = byte(c, timer) < 60;
    if (fn == 0x080a0325) s.waiting = !byte(c, timer);
    *out = s;
    return true;
}

bool savePromptVisible(void) {
    SavePromptState state;
    return savePromptRead(&state);
}
