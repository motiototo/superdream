#include "GameRead.h"
#include "EmeraldVersion.h"
#include "PartnerSelect.h"
#include "BagIcon.h"
#include "BagText.h"
#include "PartyName.h"
#include "PartyRoster.h"
#include "BattleReader.h"

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned half(const GameReadPort *c, unsigned a) { return c->half(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }
static bool ram(unsigned p, unsigned n) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - n;
}

enum {
    menu = 0x0203cec4, boxes = 0x0203cedc, order = 0x0203cef8, task = 0x03005e00,
    party = 0x020244ec, partySize = 0x020244e9, selection = 0x0203cd90,
    printer = 0x020201b0 + 6*36, text = 0x02021fc4,
    levelMode = 0x020375e0, maxEntries = 0x020375e2,
    actionTable = 0x08615c08, marks = 0x08615b64, icons = 0x0857bca8,
    roster = 0x081b1371, actions = 0x081b3731, resume = 0x081b36fd,
    cancelPrint = 0x081b16d5, cancelChoice = 0x081b1709,
    tooMany = 0x081b1c1d, rejected = 0x081b87e9, fade = 0x081b12f9
};

// The callback also runs ordinary Party, Battle Tent, link and script menus.
// Match the paused script *after* the select special and both return handlers.
// The caller slot on its stack is stale once the offer dialogue has returned.
enum Picker {
  unsupported,
  steven,
  towerSingles,
  towerDoubles,
  towerMulti,
  domeLobby,
  domeMatch,
  arena,
  palace,
  verdanturf,
  pike,
  pyramid,
  fallarbor
};
static enum Picker request(const GameReadPort *c) {
  if (word(c, menu + 8) != 0x081b879d || byte(c, menu + 12) != 4 ||
      byte(c, menu + 15) || !byte(c, 0x03000f2c) ||
      !emeraldHeaderIsBPEE0(c))
    return unsupported;
  unsigned save = word(c, 0x03005d8c);
  if (!ram(save, 6))
    return unsupported;
  unsigned pc = word(c, 0x03000e48), back = word(c, menu + 4);
  unsigned map = half(c, save + 4);
  if (map == 0x0a0e && pc == 0x0822401f && back == 0x080f9461)
    return steven;
  // Tower counters share both callbacks. Match the desk's paused script,
  // saved mode and facility, and live limits. Mode 2 is the local NPC partner.
  enum { mode = 0x139c + 2 * 0xce, facility = 0x139c + 2 * 0xcf };
  if (emeraldCrcIsEN0(c) && ram(save, facility + 2) &&
      palaceDesk(map, pc, back, half(c, save + mode), half(c, save + facility),
                 half(c, levelMode), half(c, maxEntries)))
    return palace;
  if (emeraldCrcIsEN0(c) && ram(save, facility + 2) &&
      verdanturfDesk(map, pc, back, half(c, save + mode),
                     half(c, save + facility), half(c, levelMode),
                     half(c, maxEntries)))
    return verdanturf;
  if (emeraldCrcIsEN0(c) && ram(save, facility + 2) &&
      pikeDesk(map, pc, back, half(c, save + facility), half(c, levelMode),
               half(c, maxEntries)))
    return pike;
  if (emeraldCrcIsEN0(c) && ram(save, facility + 2) &&
      fallarborDesk(map, pc, back, half(c, save + mode),
                    half(c, save + facility), half(c, levelMode),
                    half(c, maxEntries)))
    return fallarbor;
  if (back != 0x080f94b9 || !ram(save, facility + 2) || half(c, levelMode) > 1)
    return unsupported;
  if (emeraldCrcIsEN0(c)) {
    unsigned desk = half(c, save + facility), style = half(c, save + mode);
    unsigned limit = half(c, maxEntries);
    if (map == 0x051a && pc == 0x0823ecc6 && !desk && style == 2 && limit == 2)
      return towerMulti;
    if (desk == 1 && style <= 1) {
      if (map == 0x121a && pc == 0x08249b27 && limit == 3)
        return domeLobby;
      if (map == 0x141a && pc == 0x0824b489 && limit == 2 &&
          byte(c, partySize) == 3)
        return domeMatch;
    }
    if (map == PyramidLobby && pc == 0x0825096c && desk == 6 && !style &&
        limit == 3)
      return pyramid;
    if (map == 0x1c1a && pc == 0x08255eaf && desk == 3 && !style && limit == 3)
      return arena;
  }
  if (map != 0x051a || half(c, save + facility))
    return unsupported;
  if (pc == 0x0823e9f1 && half(c, save + mode) == 0 && half(c, maxEntries) == 3)
    return towerSingles;
  if (pc == 0x0823eb5a && half(c, save + mode) == 1 && half(c, maxEntries) == 4)
    return towerDoubles;
  return unsupported;
}

static enum Picker picker(const GameReadPort *c) {
  if (!c || word(c, 0x030022c4) != 0x081b01b1)
    return unsupported;
  unsigned data = word(c, menu);
  if (!ram(data, 24) || byte(c, task + 4) != 1)
    return unsupported;
  unsigned owner = word(c, data);
  return owner == roster || owner == resume ? request(c) : unsupported;
}

static unsigned sprite(const GameReadPort *c, unsigned slot) {
    unsigned list = word(c, boxes);
    if (!ram(list, 6*16) || slot >= 6 || slot >= byte(c, partySize)) return 0;
    unsigned box = list + slot*16, id = byte(c, box+9);
    unsigned obj = 0x02020630 + id*68;
    if (byte(c, box+8) != slot || id >= 64 || !(byte(c, obj+62) & 1) ||
        (half(c, obj+2) >> 14) != 2) return 0;
    return obj;
}

bool partnerSelectIcon(int slot, uint32_t pixels[1024]) {
    const GameReadPort *c = gameReadFrame();
    if (!pixels || picker(c) == unsupported) return false;
    unsigned obj = sprite(c, slot);
    return obj && menuIcon(c, obj, pixels);
}

static bool label(const GameReadPort *c, unsigned p, char out[16]) {
    return p >= 0x08000000 && p <= 0x08fffff0 && menuText(c, p, 16, out, 16);
}

static bool member(const GameReadPort *c, unsigned slot, PartnerMember *m,
                   bool tower, bool published) {
  unsigned mon = party + slot * 100, icon = 0;
  if (published) {
    unsigned obj = sprite(c, slot);
    if (!obj)
      return false;
    unsigned sheet = word(c, obj + 12);
    if (sheet < 0x08000000 || sheet >= 0x09000000)
      return false;
    icon = 1;
    while (icon < 440 && word(c, icons + 4 * icon) != sheet)
      ++icon;
    if (icon == 440)
      return false;
    unsigned item = byte(c, word(c, boxes) + slot * 16 + 10);
    m->held = icon != 412 && item < 64 &&
              (byte(c, 0x02020630 + item * 68 + 62) & 5) == 1;
  } else if ((byte(c, mon + 19) & 7) == 6) {
    icon = 412;
  } else if (!tower) {
    // Icon construction can interrupt GetMonData with a party record
    // unpacked. Use the same checked reader as Steven's battle preview.
    BattleMon entry;
    if (!battleReadPartySlot(slot, &entry))
      return false;
    icon = entry.species;
    m->held = entry.item != 0;
  } else {
    // The loader has no sprites yet and the return has already freed them.
    int item = growthData(c, mon, &icon);
    if (item < 0 || !icon || (icon > 251 && icon < 277) || icon > 411)
      return false;
    m->held = item != 0;
  }
  m->icon = icon;
  unsigned flags = byte(c, mon + 19) & 7;
  if (icon == 412) {
    if (flags != 6 || !menuText(c, 0x085e8264, 4, m->name, sizeof(m->name)))
      return false;
  } else {
    if (flags != 2 || byte(c, mon + 18) != 2 ||
        !readPartyName(c, mon + 8, 10, m->name))
      return false;
    m->level = byte(c, mon + 84);
    m->hp = half(c, mon + 86);
    m->maxHP = half(c, mon + 88);
    m->status = word(c, mon + 80);
    if (!m->level || m->level > 100 || !m->maxHP || m->hp > m->maxHP)
      return false;
  }
  // A fainted teammate is ineligible for Steven, but the Tower heals on
  // entry. The Tower instead checks the level cap and ROM species list.
  m->eligible = m->hp != 0;
  if (tower) {
    enum { banned = 0x08611c9a, length = 10 };
    if (half(c, banned + 2 * length) != 0xffff)
      return false;
    m->eligible = icon != 412 && (half(c, levelMode) || m->level <= 50);
    for (unsigned i = 0; i < length; ++i)
      if (icon == half(c, banned + 2 * i))
        m->eligible = false;
  }
  if (!m->eligible && m->rank)
    return false;
  return label(c, word(c, marks + 4 * (m->eligible ? m->rank : 6)), m->mark);
}

static bool cursor(const GameReadPort *c, PartnerSelectState *s, int n) {
    s->actionCount = n;
    s->cursor = byte(c, selection+2);
    return s->cursor < n && byte(c, selection+4) == (unsigned)n-1 &&
           byte(c, selection+5) == 9;
}

// Read only the prefix emitted by window 6. The over-limit refusal waits
// at FC 09. The cancel question instead prints to EOS, then creates a menu.
static bool message(const GameReadPort *c, unsigned fn, PartnerSelectState *s) {
    unsigned end = word(c, printer), active = byte(c, printer+27), step = byte(c, printer+28);
    if (byte(c, printer+4) != 6 || byte(c, printer+5) != 1 || active > 1 || step > 1 ||
        end < text || end > text+64) return false;
    if (!active && fn != cancelChoice) return true; // between tasks
    unsigned limit = end;
    if (fn == cancelChoice) {
        if (active || step || end == text || byte(c, end-1) != 255 || !cursor(c, s, 2) ||
            !label(c, 0x085eae62, s->actions[0].title) ||
            !label(c, 0x085eae66, s->actions[1].title)) return false;
        s->phase = PartnerQuestion;
        --limit;
    } else if (fn == tooMany && end >= text+2 && byte(c, end-2) == 0xfc && byte(c, end-1) == 9) {
        // Acknowledging clears the wait several frames before the printer
        // consumes EOS. Keep the old page inert during those frames.
        if (!step) return true;
        s->phase = PartnerRefusal;
        limit -= 2;
    } else {
        if (step) return false;
        s->phase = PartnerPrinting;
    }
    size_t used = 0;
    for (unsigned p = text; p < limit; ++p) {
        char glyph[4] = " ";
        if (byte(c, p) != 0xfe && !readPartyName(c, p, 1, glyph)) return false;
        size_t n = strlen(glyph);
        if (used+n >= sizeof(s->prompt)) return false;
        memcpy(s->prompt+used, glyph, n);
        used += n;
    }
    s->prompt[used] = 0;
    return used || s->phase == PartnerPrinting;
}

static bool readRoster(const GameReadPort *c, PartnerSelectState *s,
                       PartnerMember *members, bool published) {
  unsigned count = s->count, limit = s->limit;
  bool tower = s->tower;
  memset(members, 0, 6 * sizeof(*members));
  // gSelectedOrder is a packed, one-based list, not flags on party slots.
  for (unsigned i = 0; i < limit; ++i) {
    unsigned id = byte(c, order + i);
    if (!id)
      continue;
    if (id > count || (i && !byte(c, order + i - 1)) || members[id - 1].rank)
      return false;
    members[id - 1].rank = i + 1;
  }
  for (unsigned i = 0; i < count; ++i)
    if (!member(c, i, members + i, tower, published))
      return false;
  if (!label(c, tower ? 0x0859c6e3 : 0x085ead14, s->partner) ||
      !label(c, word(c, 0x081b24a8), s->confirm) ||
      !label(c, word(c, 0x081b255c), s->cancel))
    return false;
  return true;
}

// Facility name in the tent greeting, through the first exclamation mark.
static bool tentHeading(const GameReadPort *c, PartnerSelectState *s) {
  return menuTextUntil(c, 0x0820052a, 12, s->partner, sizeof(s->partner), 0xab);
}

static unsigned entryLimit(enum Picker kind) {
  if (kind == domeMatch || kind == towerMulti)
    return 2;
  return kind == towerDoubles ? 4 : 3;
}

static bool deskTitle(const GameReadPort *c, enum Picker kind,
                      PartnerSelectState *s) {
  switch (kind) {
  case verdanturf:
    return label(c, VerdanturfPlace, s->partner);
  case fallarbor:
    return tentHeading(c, s);
  case pyramid:
    return label(c, word(c, 0x0858bb64), s->partner);
  case pike:
    return label(c, word(c, 0x0858bb60), s->partner);
  case palace:
    return label(c, word(c, 0x0858bb58), s->partner);
  case arena:
    return label(c, word(c, 0x0858bb5c), s->partner);
  case domeLobby:
  case domeMatch:
    return label(c, word(c, 0x0858bb50), s->partner);
  default:
    return true;
  }
}

// The roster arrives before the menu task exists. Steven returns to the lineup
// separately.
bool partnerRegistrationRead(PartnerSelectState *s, PartnerMember members[6]) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !s || !members || !emeraldCrcIsEN0(c))
    return false;
  unsigned cb = word(c, 0x030022c4);
  bool opening = cb == 0x081b01e1;
  if (!opening && cb != 0x080f94b9 && cb != 0x080861cd && cb != 0x080860f5)
    return false;
  enum Picker kind = request(c);
  if (kind == unsupported || (kind == steven && !opening))
    return false;
  unsigned count = byte(c, partySize), slot = byte(c, menu + 13);
  unsigned limit = entryLimit(kind);
  if (count < limit || count > 6)
    return false;
  *s = (PartnerSelectState){0};
  if (opening) {
    unsigned data = word(c, menu);
    if (!ram(data, 24) || word(c, data) != roster || slot >= count ||
        byte(c, order) ||
        !menuText(c, 0x085ea02a, 64, s->prompt, sizeof(s->prompt)))
      return false;
  } else if (slot != 6 || half(c, 0x020375f0) != 1 ||
             !byte(c, order + limit - 1)) {
    return false;
  }
  s->phase = opening ? PartnerArriving : PartnerConfirmed;
  s->count = count;
  s->slot = s->cursor = slot;
  s->tower = kind != steven;
  s->limit = limit;
  if (readRoster(c, s, members, false))
    return deskTitle(c, kind, s);
  // The cartridge temporarily unpacks records while creating icons.
  // Only a previously decoded arrival can draw through these redraws.
  if (!s->tower || !opening || byte(c, 0x030026f8) != 16)
    return false;
  s->phase = PartnerRedraw;
  return true;
}

static bool decode(const GameReadPort *c, PartnerSelectState *s, PartnerMember *members, enum Picker kind) {
    bool tower = kind != steven;
    unsigned limit = entryLimit(kind);
    unsigned fn = word(c, task), data = word(c, menu), count = byte(c, partySize);
    unsigned slot = byte(c, menu+13);
    if (!count || count > 6 || (slot >= count && slot != 6 && slot != 7)) return false;
    *s = (PartnerSelectState){.phase = PartnerRedraw, .count = count, .slot = slot,
                              .cursor = slot, .tower = tower, .limit = limit};
    // Menu actions can span multiple VBlanks. Do not pair the old task or
    // cursor with the new order or with a partially rebuilt action window.
    if (fn == fade) { s->phase = PartnerLeaving; return true; }
    if (fn == resume) return word(c, data) == resume;
    if (fn == roster && byte(c, data+12) == 9) return true;
    if (fn == actions && byte(c, data+12) == 255) return true;
    if (fn == cancelChoice && byte(c, data+13) == 9) return true;

    if (!readRoster(c, s, members, true))
      return false;
    if (!deskTitle(c, kind, s))
      return false;
    s->ready = !(byte(c, 0x02037fdb) & 128) && !half(c, 0x030022ec);
    switch (fn) {
    case cancelPrint: case cancelChoice: case tooMany:
        return message(c, fn, s);
    case actions: {
        if (slot >= count || byte(c, data+12) != 9 || byte(c, data+13) != 10) return false;
        int n = byte(c, data+23);
        if (n != (members[slot].eligible ? 3 : 2) || !cursor(c, s, n)) return false;
        for (int i = 0; i < n; ++i) {
            int id = byte(c, data+15+i);
            int expected = i == n-1 ? 2 : i == n-2 ? 0 : members[slot].rank ? 13 : 12;
            if (id != expected || !label(c, word(c, actionTable+8*id), s->actions[i].title))
                return false;
            s->actions[i].id = id;
        }
        s->phase = PartnerActions;
        break;
    }
    case rejected:
        if (slot != 6 || (!tower && byte(c, order))) return false;
        s->phase = PartnerRefusal;
        break;
    case roster:
        if (byte(c, data+12) != 255 || byte(c, data+13) != 9) return false;
        s->phase = PartnerRoster;
        break;
    default: return false;
    }
    // The cartridge checks team size, duplicate species and held items.
    // Its message changes one frame apart from the task in both directions.
    // Show the actual reason, with no actionable controls during the redraw.
    if (!menuText(c, text, 64, s->prompt, sizeof(s->prompt))) return false;
    if (slot == 6) {
        char prompt[64];
        if (!menuText(c, 0x085ea02a, 64, prompt, sizeof(prompt))) return false;
        if ((fn == roster) != (strcmp(prompt, s->prompt) == 0)) s->phase = PartnerRedraw;
    }
    return true;
}

bool partnerSelectRead(PartnerSelectState *state, PartnerMember members[6]) {
    const GameReadPort *c = gameReadFrame();
    enum Picker kind = picker(c);
    if (!state || !members || kind == unsupported || !decode(c, state, members, kind)) return false;
    if (state->phase == PartnerRedraw) state->ready = false;
    return true;
}

bool partnerSelectVisible(void) {
    PartnerSelectState state;
    PartnerMember members[6];
    return partnerSelectRead(&state, members);
}

// The multi-battle preview uses the Party callback but has no cursor.
// Only its slide, automatic display and exit tasks belong to this panel.
static bool preview(const GameReadPort *c, unsigned cb, PartnerLineup *out) {
  switch (cb) {
  case 0x08036761:
  case 0x08037d2d: // battle init and preview trampoline
  case 0x080367d5:
  case 0x08037459: // battle graphics after the preview
    return true;
  case 0x081b01e1:
  case 0x081b01b1:
    if (word(c, menu + 4) != 0x08037d2d || byte(c, menu + 12) != 0x35)
      return false;
    if (cb == 0x081b01e1) {
      out->spread = 256;
      return true;
    }
    if (byte(c, task + 4) != 1)
      return false;
    switch (word(c, task)) {
    case 0x081b917d:
      out->spread = 256;
      break;
    case 0x081b91b5:
      out->spread = half(c, task + 8);
      break;
    case 0x081b9241:
      break;
    case fade:
      out->spread = ((half(c, 0x02037fd8) >> 6) & 31) * 16;
      break;
    default:
      return false;
    }
    return out->spread <= 256;
  case 0x08038421:
    // Stop before the first trainer controller packet. From there
    // PairedBattle owns the entrance, speech and all player commands.
    switch (word(c, 0x03005d04)) {
    case 0x08039ecd:
    case 0x0803abc1:
    case 0x0803ac35:
    case 0x0803ac85:
      // Controller command zero requests initial mon attributes.
      for (unsigned i = 0; i < 4; ++i)
        if ((word(c, 0x02024068) & (1u << i)) && byte(c, 0x02023064 + i * 512))
          return false;
      return true;
    }
  }
  return false;
}

bool partnerLineupRead(PartnerLineup *out, PartnerMember members[6]) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !out || !members || !emeraldCrcIsEN0(c))
    return false;
  unsigned pc = word(c, 0x03000e48), cb = word(c, 0x030022c4);
  if (pc != 0x0822401f && pc != 0x08224050)
    return false;
  unsigned save = word(c, 0x03005d8c);
  if (!ram(save, 6) || half(c, save + 4) != 0x0a0e)
    return false;
  *out = (PartnerLineup){0};
  if (pc == 0x0822401f) {
    // Before the script compacts the party, use the confirmed order.
    if ((cb != 0x080f9461 && cb != 0x080861cd && cb != 0x080860f5) ||
        word(c, menu + 4) != 0x080f9461 || byte(c, menu + 13) != 6 ||
        half(c, 0x020375f0) != 1)
      return false;
    out->count = 3;
  } else {
    unsigned a = half(c, 0x02038bca), b = half(c, 0x02038bcc);
    if ((word(c, 0x02022fec) | 4) != BattleStevenTeam || a != 734 || b != 514 ||
        half(c, 0x02038bce) != 3075 || !preview(c, cb, out) ||
        !label(c, 0x08310034 + a * 40, out->opponent) ||
        !label(c, 0x08310034 + b * 40, out->opponentB))
      return false;
    out->count = 6;
  }
  // Steven's half is populated before the engine recounts the party.
  unsigned seen = 0;
  for (int i = 0; i < out->count; ++i) {
    unsigned slot = out->count == 3 ? byte(c, order + i) - 1 : (unsigned)i;
    if (slot >= 6 || (out->count == 3 && slot >= byte(c, partySize)) ||
        (seen & (1u << slot)))
      return false;
    seen |= 1u << slot;
    BattleMon mon;
    if (!battleReadPartySlot(slot, &mon) || !mon.hp)
      return false;
    PartnerMember *m = members + i;
    *m = (PartnerMember){.icon = mon.species,
                         .level = mon.level,
                         .hp = mon.hp,
                         .maxHP = mon.maxHP,
                         .status = mon.status,
                         .held = mon.item != 0,
                         .eligible = true};
    memcpy(m->name, mon.nickname, sizeof(m->name));
    if (i >= 3) {
      unsigned entry = 0x085dd6d0 + 20 * (i - 3);
      if (half(c, entry) != (unsigned)mon.species ||
          byte(c, entry + 3) != (unsigned)m->level)
        return false;
    }
  }
  return label(c, 0x085ead14, out->partner);
}
