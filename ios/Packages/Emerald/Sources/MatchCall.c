// English BPEE, revision 0. Read only on the emulation thread.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "MatchCall.h"
#include "Game.h"
#include "MatchCallContacts.h"
#include "PartyName.h"
#include <stdio.h>

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
static bool ram(unsigned p, unsigned length) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - length;
}
static unsigned task(const GameReadPort *c, unsigned fn) {
    for (unsigned p = 0x03005e00; p < 0x03006080; p += 40)
        if (byte(c,p+4) == 1 && word(c,p) == fn) return p;
    return 0;
}
enum {
  script = 0x03000e40,
  scriptPC = script + 8,
  scriptReturn = script + 12,
  expanded = 0x02021fc4,
  printer1 = 0x020201d4,
  fade = 0x02037fd8,
  fanfare = 0x03000f4e,
  navRoot = 0x0203cf40,
  dial = 0x086227f4,
  ring = 0x0860ef70
};

static bool flag(const GameReadPort *c, unsigned save, unsigned id) {
    return byte(c,save+0x1270+id/8) & (1u << (id%8));
}

// Both call windows use printer 1. Its cursor starts in a timed ROM
// preamble, then moves to the expanded message in RAM. Never present
// later pages (or a previous call's printer) ahead of this cursor.
static const char *glyph(unsigned b, char single[2]) {
    if (b >= 187 && b <= 212) *single = 'A' + b - 187;
    else if (b >= 213 && b <= 238) *single = 'a' + b - 213;
    else if (b >= 161 && b <= 170) *single = '0' + b - 161;
    else switch (b) {
        case 0: return " "; case 6: return "É"; case 27: return "é";
        case 0x2d: return "&"; case 0x2e: return "+"; case 0x35: return "=";
        case 0x36: return ";"; case 0x5b: return "%"; case 0x5c: return "(";
        case 0x5d: return ")"; case 0xab: return "!"; case 0xac: return "?";
        case 0xad: return "."; case 0xae: return "-"; case 0xaf: return "·";
        case 0xb0: return "…"; case 0xb1: return "“"; case 0xb2: return "”";
        case 0xb3: return "‘"; case 0xb4: return "’"; case 0xb5: return "♂";
        case 0xb6: return "♀"; case 0xb8: return ","; case 0xba: return "/";
        case 0xf0: return ":"; case 0xfe: return "\n";
        default: return NULL;
    }
    return single;
}

static bool message(const GameReadPort *c, unsigned start, MatchCallState *s) {
    unsigned cursor = word(c,printer1), step = byte(c,printer1+28);
    bool active = byte(c,printer1+27) == 1;
    unsigned limit = start == dial ? 19 : start == ring ? 8 : 1000;
    if (cursor < start || cursor > start + limit || half(c,printer1+4) != 0x0101 ||
        step > 6 || byte(c,printer1+27) > 1) return false;
    char *text = s->message;
    size_t n = 0;
    bool ended = false;
    for (unsigned p = start; p < cursor;) {
        unsigned b = byte(c,p++);
        if (b == 0xff) {
            if (p != cursor) return false;
            ended = true;
            break;
        }
        if (b == 0xfc) {
            if (p + 2 > cursor || byte(c,p) != 8) return false; // pause
            p += 2;
            continue;
        }
        if (b == 0xfb) {
            if (p < cursor || step != 2) n = 0;
            continue;
        }
        if (b == 0xfa) {
            if (p == cursor && (step == 3 || step == 4)) continue;
            char *line = memchr(text,'\n',n);
            if (!line) return false;
            n -= (size_t)(line + 1 - text);
            memmove(text,line+1,n);
            b = 0xfe;
        }
        if (b == 0xfe && memchr(text,'\n',n)) return false;
        char single[2] = {0};
        const char *g = glyph(b,single);
        if (!g) return false;
        size_t length = strlen(g);
        if (n + length >= sizeof(s->message)) return false;
        memcpy(text+n,g,length);
        n += length;
    }
    if (!active && !ended) return false;
    text[n] = 0;
    // Call pages have no rows. During a scroll, expose the printer's
    // pixel displacement while both original lines are still in the buffer.
    if (step == 4) {
      unsigned remaining = byte(c, printer1 + 31);
      if (remaining > 16 || !memchr(text, '\n', n))
        return false;
      s->cursor = 16 - remaining;
    }
    s->ringing = start == dial || start == ring;
    s->waiting = !active || step == 1 || step == 2 || step == 3;
    s->ready = step != 4 && step != 6;
    return true;
}

static bool callField(const GameReadPort *c, unsigned save) {
    return flag(c,save,0x862) && half(c,0x04000008) == 0x1f08 &&
           (half(c,0x04000000) & 0x180) == 0x100;
}

// Step-triggered calls can start in different towns or on different
// routes. Identify the suspended call instruction, not the player's tile.
// Scott has two such scripts, after Fortree Gym and before the S.S. Tidal.
static bool callerInfo(const GameReadPort *c, unsigned save, unsigned pc, MatchCallState *s) {
    unsigned id, trigger;
    switch (pc) {
        // The rival's scripted call dispatches through a nested branch
        // for the opposite trainer. Validate both the return address and
        // the live contact record before showing the radio.
        case 0x08224199: case 0x082241a0: {
            bool may = pc == 0x08224199;
            if (word(c,scriptReturn) != (may ? 0x08224182 : 0x0822418d)) return false;
            unsigned p = word(c,contactTable + 4*(may ? 3 : 2));
            return p >= 0x08624d7c && p < contactTable && !(p & 3) &&
                   byte(c, p) == 4 && matchLabel(c, word(c, p + 4), s->role) &&
                   matchLabel(c, word(c, p + 8), s->name);
        }
        case 0x081ed106: id = 5; trigger = 0; break; // Dad on Briney's boat
        case 0x08213082: id = 9; trigger = 0x80; break; // Roxanne
        case 0x081df7c1: id = 4; trigger = 0x88; break; // Wally
        case 0x081f49f3: id = 8; trigger = 0x8a; break;
        case 0x081fa4dd: id = 8; trigger = 0x72; break;
        default: return false;
    }
    if (trigger) {
        if (!flag(c,save,trigger)) return false;
    } else if (half(c,save+4) != 0x1400) return false;
    unsigned p = word(c,contactTable+4*id);
    if (p < 0x08624d7c || p >= contactTable || (p & 3)) return false;
    // Scott's two labels follow the flags. The other contacts have a
    // rematch index there. Only Dad overrides his trainer name.
    unsigned labels = p + (id == 8 ? 4 : 8);
    if (!matchLabel(c, word(c, labels), s->role))
      return false;
    if (id == 8 || id == 5)
      return matchLabel(c, word(c, labels + 4), s->name);
    unsigned trainer = trainerRecord(c,half(c,p+4));
    return trainer && menuText(c,trainer+4,12,s->name,sizeof(s->name));
}

static bool radioPage(const GameReadPort *c, unsigned radio, MatchCallState *s) {
    unsigned phase = radio ? half(c,radio+8) : 7;
    if (phase > 7) return false;
    if (phase >= 2 && phase <= 6) {
        unsigned child = half(c,radio+18);
        if (child >= 16 || task(c,0x08196695) != 0x03005e00+40*child) return false;
    }
    s->mode = NavIncoming;
    s->ringing = phase < 5;
    s->closing = phase >= 6;
    unsigned window = word(c,0x0600fb80);
    if (phase < 3 || phase == 7)
        return !(window & 0x03ff03ff) || (radio && phase == 7 && window == 0xe271e270);
    if (window != 0xe271e270) return false;
    if (s->closing) return true;
    return message(c,phase == 5 ? expanded : ring,s);
}

static bool incoming(const GameReadPort *c, unsigned save, unsigned pc, MatchCallState *s) {
    // Scripted calls keep the field task for one tick after the radio
    // disappears.
    return callField(c,save) && callerInfo(c,save,pc,s) && task(c,0x08098215) &&
           radioPage(c,task(c,0x081960e1),s);
}

// Trainers ring on their own while the player walks. They use the same radio
// with neither the waiting script nor its field task. The call state holds
// the caller, and a flag that is set for scripted calls only.
static bool trainerCall(const GameReadPort *c, unsigned save, unsigned radio, MatchCallState *s) {
    unsigned id = half(c,0x0203cd84);
    if (!callField(c,save) || !id || id >= 855) return false;
    unsigned trainer = 0x08310030+40*id, cls = byte(c,trainer+1);
    return cls <= 65 && menuText(c,trainer+4,12,s->name,sizeof(s->name)) &&
           menuText(c,0x0830fcd4+13*cls,13,s->role,sizeof(s->role)) && radioPage(c,radio,s);
}

// Ordinary trainer scripts call the registration routine with their own
// trainer ID, then the routine calls the standard message box. Match the
// nested return and its two agreeing operands, regardless of map or trainer.
static bool trainerRegistration(const GameReadPort *c, unsigned caller) {
  if (caller < 0x0800000f || caller >= 0x09000000 ||
      word(c, scriptReturn + 4) != 0x082742e0 || byte(c, caller - 15) != 0x16 ||
      byte(c, caller - 14) != 4 || byte(c, caller - 13) != 0x80 ||
      byte(c, caller - 10) != 0x25 || byte(c, caller - 9) != 0xe9 ||
      byte(c, caller - 8) != 1 || byte(c, caller - 7) != 0x1a ||
      byte(c, caller - 6) || byte(c, caller - 5) != 0x80 ||
      byte(c, caller - 2) != 9 || byte(c, caller - 1) != 8)
    return false;
  unsigned trainer = byte(c, caller - 4) | (byte(c, caller - 3) << 8);
  return trainer && trainer < 855 &&
         byte(c, caller - 4) == byte(c, caller - 12) &&
         byte(c, caller - 3) == byte(c, caller - 11);
}

// These scripts all run the standard message box between the registration
// fanfare and WaitFanfare. Scott and Birch can register in person without
// a radio. Both the return address and the text pointer outlive the box.
static bool registration(const GameReadPort *c, unsigned map, unsigned pc, unsigned caller) {
    // Native waits switch back to bytecode one frame before advancing
    // the PC. Keep that frame on the ribbon through each handoff.
    unsigned mode = byte(c,script+1);
    if (mode != 1 && mode != 2) return false;
    unsigned wait = word(c,script+4);
    unsigned text = word(c, 0x03000ea4);
    unsigned depth = 0;
    if (text == 0x08272e0f) {
      if (!trainerRegistration(c, caller))
        return false;
      caller = word(c, scriptReturn + 4);
      depth = 1;
    }
    if (byte(c, script) == depth + 1) {
      if (!(pc == 0x08271330 && wait == 0x0809833d) &&
          !(pc == 0x08271331 && wait == 0x0809ac99))
        return false;
    } else if (byte(c, script) != depth ||
               !((pc == caller + 1 && wait == 0x0809a509) ||
                 (pc == caller + 5 && wait == 0x08099d95)))
      return false;
    if (depth)
      return true;
    switch (caller) {
        case 0x081ed114: return map == 0x1400 && text == 0x081ee463; // Dad
        case 0x08213090: return text == 0x08213c01; // Roxanne
        case 0x081df7cf: return text == 0x081dfeb4; // Wally
        case 0x081dcd70: return map == 0x0100 && text == 0x081df1a6; // Scott
        case 0x081efa91: return map == 0x1900 && text == 0x081f0c0c; // Birch, Route 110
        case 0x081fa2e9: return map == 0x0401 && text == 0x082b603a; // Birch, lab
        default: return false;
    }
}

// Stone calls the shared rest script *after* explaining the PokéNav. The
// first fade tick still has his dialogue on BG0. Leave it with the field
// printer until the window actually clears, including on a restored frame.
static bool stoneRest(const GameReadPort *c, unsigned save, unsigned pc, MatchCallState *s) {
    if (byte(c,script) != 1 || word(c,0x02037318) != 0x0844d37c ||
        !flag(c,save,0x862) || !flag(c,save,0xbc) ||
        half(c,0x04000008) != 0x1f08 || (word(c,0x0600fb80) & 0x03ff03ff) ||
        byte(c,0x020201b0+27)) return false;
    unsigned dim = (half(c,fade) >> 6) & 31, wait = word(c,script+4);
    if (!dim || dim > 16) return false;
    // On rowless closing pages the cursor drives the instrument. The
    // palette runs 0..16..0. Only at full dim does the fanfare counter run.
    unsigned remaining = 0;
    if (pc == 0x08272089 && wait == 0x0809a509 && dim == 16) {
        remaining = half(c,fanfare);
        // The script resumes after the task has released its zero counter.
        if (remaining > 160 || (remaining && !task(c,0x080a3141))) return false;
    } else if ((pc != 0x08272085 && pc != 0x0827208e) || wait != 0x08099ca9) {
        return false;
    }
    s->mode = NavGift;
    s->closing = true;
    s->cursor = dim + remaining;
    return true;
}

// The same reload callbacks also return from battles and ordinary menus.
// Only the suspended Rustboro tutorial has this script, its registered
// contact and a released PokéNav. The loader resets both tasks and palettes.
static bool stoneReturn(const GameReadPort *c, unsigned save, unsigned cb, MatchCallState *s) {
    if (word(c,scriptPC) != 0x081e0825 || half(c,script) != 0x0100 ||
        !byte(c,0x03000f2c) || half(c,save+4) != 0x0300 ||
        word(c,0x02037318) != 0x083e3144 || word(c,navRoot) ||
        !flag(c,save,0x130) || !flag(c,save,0x158)) return false;
    unsigned dim = 16;
    if (cb == 0x08085e5d) {
        // Reveal the field with Emerald's own fade. Stop at full light,
        // before the scientist resumes, even if his script stays locked.
        dim = (half(c,fade) >> 6) & 31;
        if (!dim || dim > 16 || !task(c,0x080af149) || !(byte(c,fade+3) & 128) ||
            (word(c,0x0600fb80) & 0x03ff03ff)) return false;
    } else if (cb == 0x080861cd) {
        unsigned t = task(c,0x081c742d);
        if (!t || half(c,t+8) != 5) return false;
    } else if (cb != 0x080860f5 || byte(c,0x030026f8) > 3) return false;
    s->mode = NavPower;
    s->closing = true;
    s->cursor = dim;
    return true;
}

static bool field(const GameReadPort *c, unsigned save, MatchCallState *s, MatchCallRow *rows) {
    if (!byte(c,0x03000f2c)) return false;
    unsigned map = half(c,save+4), pc = word(c,scriptPC), caller = word(c,scriptReturn);
    if (map == 0x020b && caller == 0x08212504) return stoneRest(c,save,pc,s);
    if (word(c,script+4) == 0x0809833d &&
        (half(c,script) == 0x0200 ||
         (half(c,script) == 0x0201 && (pc == 0x08224199 || pc == 0x082241a0))))
        return incoming(c,save,pc,s);
    unsigned radio = task(c,0x081960e1);
    if (radio && !byte(c,0x0203cd87)) return trainerCall(c,save,radio,s);
    if (map == 0x0300 && pc == 0x081e07c4) {
        // The scientist uses a scripted multichoice, not the Start task.
        unsigned t = task(c,0x080e2059);
        // On the accepting frame the task is already gone, but both
        // endcaps of this exact menu are still on BG0 until VBlank.
        bool residual = !t && word(c,0x0600f8a8) == 0xe2170000 &&
                        word(c,0x0600fc78) == 0xe219f0da;
        if ((!residual && (!t || half(c,t+22) != 0x56)) || byte(c,0x0203cd94) != 7 ||
            byte(c,0x0203cd91) != 9 || byte(c,0x0203cd92) >= 8) return false;
        s->mode = NavScriptMenu;
        s->cursor = byte(c,0x0203cd92);
        s->count = 8;
        s->ready = !residual;
        s->closing = residual;
        for (int i = 0; i < s->count; ++i) {
            rows[i].id = i;
            if (i == 4) {
                if (!readPartyName(c,word(c,0x03005d90),7,rows[i].label)) return false;
            } else if (!matchLabel(c, word(c, 0x0858b3c8 + 8 * i),
                                   rows[i].label))
              return false;
        }
        return true;
    }
    // Pin these to script instructions as well as the live field window.
    // Both the string buffer and the script stack survive returning to sea.
    if (map == 0x020b && pc == 0x082124ed && word(c,script+4) == 0x0809a509 &&
        !flag(c,save,0x862)) s->mode = NavGift;
    else if (map == 0x0300 && caller == 0x081e07a3 && word(c,0x03000ea4) == 0x081e2331)
        s->mode = NavFeature;
    else if (map == 0x0300 && caller == 0x081e07b4 && word(c,0x03000ea4) == 0x081e2449)
        s->mode = NavPrompt;
    else if (registration(c,map,pc,caller) && callField(c,save))
        s->mode = NavRegistration;
    else return false;
    // The registration fanfare locks the field two frames before BG0
    // arrives. Blank tiles can retain their palette bits on land.
    if (s->mode == NavRegistration && pc == 0x08271330 &&
        word(c,0x020201b0) == expanded && byte(c,0x020201b0+27) == 1 &&
        task(c,0x080a3141) && task(c,0x08098155) && !(word(c,0x0600fb80) & 0x03ff03ff)) return true;
    FieldDialogue d;
    if (!fieldDialogueRead(&d,s->message,sizeof(s->message)) || d.choice >= 0) return false;
    // End-of-text precedes the script's WaitButton by two frames. A tap
    // on that earlier frame is lost. The gift even advances on its own.
    bool printing = byte(c,0x020201b0+27) == 1;
    bool waitButton = pc == 0x08271331 && word(c,script+4) == 0x0809ac99 &&
                      byte(c,script+1) == 2;
    s->ready = printing || waitButton;
    s->waiting = d.waiting && s->ready;
    return true;
}

static bool mainMenu(const GameReadPort *c, unsigned root, MatchCallState *s, MatchCallRow *rows) {
    unsigned menu = word(c,root+20);
    if (!ram(menu,16)) return false;
    unsigned type = half(c,menu), fn = word(c,menu+12);
    if (type > 2 || (fn != 0x081c943d && fn != 0x081c9521 &&
                     fn != 0x081c9589 && fn != 0x081c97bd)) return false;
    s->mode = NavMain;
    s->count = 3 + type;
    s->cursor = half(c,menu+2);
    if (s->cursor >= s->count) return false;
    s->ready &= fn != 0x081c97bd;
    // These five headings are graphics in BPEE. Use the live layout's
    // sprite IDs (including the pre-upgrade layout), and ROM help text.
    static const char *const headings[] = {
        "HOENN MAP", "CONDITION", "MATCH CALL", "RIBBONS", "SWITCH OFF"
    };
    for (int i = 0; i < s->count; ++i) {
        unsigned p = word(c,0x08620244 + type*28 + i*4);
        if (p < 0x0862020c || p > 0x0862021c || (p & 3)) return false;
        unsigned id = (p - 0x0862020c) / 4;
        rows[i].id = id;
        strcpy(rows[i].label,headings[id]);
    }
    unsigned selected = half(c,menu+4);
    return selected == (unsigned)rows[s->cursor].id &&
        menuText(c,word(c,0x086202d4+4*selected),96,s->message,sizeof(s->message));
}

// The map-type check in the call dispatcher returns a ROM string
// directly on failure (literal at 081cafa0), bypassing gStringVar4.
static bool reply(const GameReadPort *c, MatchCallState *s) {
  unsigned cursor = word(c, printer1);
  if (cursor >= 0x085eeb0b && cursor <= 0x085eeb2b) {
    if (!message(c, 0x085eeb0b, s))
      return false;
    s->unreachable = true;
    return true;
  }
  return message(c, expanded, s);
}

static bool directory(const GameReadPort *c, unsigned root, unsigned save, bool loading,
                      MatchCallState *s, MatchCallRow *rows) {
    unsigned mc = word(c,root+36), list = word(c,root+84);
    if (!ram(mc,28+4*MatchCallCapacity)) return false;
    unsigned fn = word(c,mc+24);
    if (fn != 0x081cab45 && fn != 0x081cac05 && fn != 0x081cacf9 &&
        fn != 0x081cabfd) return false;
    // The renderer allocates the list before it initializes its descriptor.
    // +28 in the list is a moving print pointer, not the list origin.
    if (loading && fn == 0x081cab45) return true; // NavPower until the list is drawn
    unsigned n = half(c,mc+10), save2 = word(c,0x03005d90);
    bool popup = fn == 0x081cac05 || fn == 0x081cacf9;
    if (!ram(list, 0x89c) || !ram(save2, 0xb0) || !n || n > 21 + 78 ||
        !ram(mc, 28 + 4 * n) || // special profiles + rematch records
        half(c, list + 0x88a) != n || word(c, list + 0x898) != mc + 28)
      return false;
    // +0x88c is the maximum scroll, not the current top row.
    unsigned top = half(c, list + 0x888), offset = half(c, list + 0x88e);
    unsigned cursor = top + offset;
    if (cursor >= n || offset >= MatchCallCapacity ||
        top > half(c, list + 0x88c))
      return false;
    s->registered = n;
    s->battles = word(c,save+0x15c0) ^ word(c,save2+0xac);
    unsigned area = byte(c,mc+29+cursor*4);
    if (area > 0xd5 ||
        !matchLabel(c,
                    area == 0xd5 ? 0x085ec00f : word(c, 0x085a1480 + area * 8),
                    s->location))
      return false;
    // Keep the selected contact in a stable group of touch targets.
    // The cartridge scrolls one row at a time at either viewport edge.
    unsigned first = cursor / MatchCallGroup * MatchCallGroup;
    unsigned count = n - first < MatchCallGroup ? n - first : MatchCallGroup;
    MatchCallRow selected = {0};
    if (popup) {
      if (!matchContact(c, save, mc + 28 + 4 * cursor, &selected))
        return false;
    } else {
      for (unsigned i = 0; i < count; ++i)
        if (!matchContact(c, save, mc + 28 + 4 * (first + i), rows + i))
          return false;
      selected = rows[cursor - first];
    }
    s->rematch = selected.rematch;
    strcpy(s->name, selected.label);
    strcpy(s->role, selected.role);
    if (fn == 0x081cacf9) {
        s->mode = NavOutgoing;
        unsigned loop = task(c,0x081c7171);
        if (loop) {
            if (half(c,loop+10) != 0xb7a1 || half(c,loop+12) != 0x081c) return false;
            unsigned stage = half(c,loop+8);
            if (stage == 1) { s->ringing = true; return true; }
            if (stage != 2 && stage != 3) return false;
            return stage == 2 ? message(c, dial, s) : reply(c, s);
        }
        return reply(c, s);
    }
    if (fn == 0x081cac05) {
        s->mode = NavOptions;
        s->cursor = half(c,mc);
        s->count = half(c,mc+2)+1;
        unsigned actions = word(c,mc+4);
        if (s->cursor >= s->count || !((actions == 0x08622508 && s->count == 2) ||
                                      (actions == 0x0862250a && s->count == 3))) return false;
        for (int i = 0; i < s->count; ++i) {
            unsigned id = byte(c,actions+i);
            if (id > 2 ||
                !matchLabel(c, word(c, 0x086227e8 + 4 * id), rows[i].label))
              return false;
            rows[i].id = id;
            rows[i].role[0] = 0;
        }
        return true;
    }
    s->mode = NavDirectory;
    s->first = first;
    s->cursor = cursor - first;
    s->count = count;
    s->ready &= fn != 0x081cabfd;
    char registered[48], battles[48];
    if (!matchLabel(c, 0x085ebe5f, registered) ||
        !matchLabel(c, 0x085ebe6e, battles))
      return false;
    snprintf(s->message,sizeof(s->message),"%s  %d     •     %s  %u",
             registered,s->registered,battles,s->battles);
    return true;
}

bool matchCallRead(MatchCallState *s, MatchCallRow rows[MatchCallCapacity]) {
    const GameReadPort *c = gameReadFrame();
    if (!c || !s || !rows) return false;
    unsigned cb = word(c,0x030022c4);
    if (cb != 0x08085e5d && cb != 0x081c72bd && cb != 0x081c7401 &&
        cb != 0x080861cd && cb != 0x080860f5) return false;
    unsigned save = word(c,0x03005d8c);
    if (!ram(save,0x15c4) || !emeraldHeaderIsBPEE0(c)) return false;
    *s = (MatchCallState){0};
    memset(rows,0,sizeof(*rows)*MatchCallCapacity);
    if (cb == 0x08085e5d && word(c,scriptPC) != 0x081e0825) return field(c,save,s,rows);
    if (!flag(c,save,0x862)) return false;
    if (cb != 0x081c72bd && cb != 0x081c7401) return stoneReturn(c,save,cb,s);
    s->mode = NavPower;
    if (cb == 0x081c72bd) return word(c,scriptPC) == 0x081e0825;
    unsigned root = word(c,navRoot), t = task(c,0x081c742d);
    if (!t || !ram(root,88)) return false;
    unsigned state = half(c,t+8), handler = word(c,root);
    if (state > 5) return false;
    s->ready = state == 3;
    s->closing = state == 5;
    s->forced = byte(c,root+8) == 1;
    if (!handler && state <= 1) return true;
    if (handler == 0x081c941d) return mainMenu(c,root,s,rows);
    if (handler == 0x081cab25 && word(c,root+4) == 11)
        return directory(c,root,save,state == 4,s,rows);
    return false;
}

bool matchCallVisible(void) {
    MatchCallState s;
    MatchCallRow rows[MatchCallCapacity];
    return matchCallRead(&s,rows);
}
