#include "ContestAppeal.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyName.h"

// BPEE 1.0. CB2 and the task id recorded at 080d7c36 belong to the
// secondary judging screen. The lobby, primary vote and results all keep
// contestant records alive, so none of those records establish ownership.
enum {
  mons = 0x02039e00,
  player = 0x02039f25,
  positions = 0x02039f26,
  link = 0x02039f2a,
  resources = 0x02039f34,
  tasks = 0x03005e00,
  announcing = 0x080d833d,
  prompt = 0x080d8425,
  picker = 0x080d8611,
  performance = 0x080d8b39,
  verdict = 0x080da3cd,
  closing = 0x080da6b5,
  moves = 0x0858c2b4,
  names = 0x0831977c,
  printer = 0x020201b0 + 36 * 4
};

static bool work(unsigned p, unsigned size) {
  return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

static bool category(const GameReadPort *c, unsigned index, char *out) {
  static const unsigned labels[] = {0x085eb0e8, 0x085eb0ed, 0x085eb0f4,
                                    0x085eb0f9, 0x085eb0ff};
  return index < 5 && menuText(c, labels[index], 12, out, 16);
}

// Same highlight tests as 080d84c8, 080de1e8 and 080e5414. The previous
// move alone isn't sufficient. Another performer may have broken attention.
static bool option(const GameReadPort *c, unsigned status, unsigned id,
                   AppealOption *out) {
  unsigned prev = c->half(status + 8), data = moves + 8 * id,
           effect = c->byte(data);
  if (id > 354 || prev > 354 || effect > 47)
    return false;
  unsigned stats = 0x0858cdcc + 4 * effect;
  *out = (AppealOption){.id = id,
                        .appeal = c->byte(stats + 1) / 10,
                        .jam = c->byte(stats + 2) / 10};
  unsigned flags = c->byte(status + 21);
  if (prev && (flags & 17) == 16 && !(c->byte(status + 12) & 1)) {
    unsigned start = c->byte(moves + 8 * prev + 2);
    for (unsigned i = 3; start && i <= 6; i++)
      if (c->byte(data + i) == start)
        out->combo = true;
  }
  out->repeatPenalty = !out->combo && prev == id && effect != 3;
  return menuText(c, names + 13 * id, 13, out->name, sizeof(out->name)) &&
         category(c, c->byte(data + 1) & 7, out->category) &&
         menuText(c, c->word(0x08587c50 + 4 * effect), 128, out->effect,
                  sizeof(out->effect));
}

// Window 4 normally prints the expanded string. Combo verdicts at 080d9796,
// 080d97a4 and 080d97b4 instead point directly into ROM. Strip trailing pause
// codes.
static void commentary(const GameReadPort *c, AppealFrame *f) {
  unsigned pc = c->word(printer), start = 0x02021fc4;
  if (pc >= 0x0827e32e && pc < 0x0827e35b)
    start = 0x0827e32e;
  else if (pc >= 0x0827e35b && pc < 0x0827e38d)
    start = 0x0827e35b;
  else if (pc >= 0x0827e38d && pc < 0x0827e3c2)
    start = 0x0827e38d;
  if (pc < start || pc >= start + 256)
    return;
  for (unsigned i = 0; i < 256; i++) {
    unsigned b = c->byte(start + i);
    if (b != 255 && b != 252)
      continue;
    if (!menuTextUntil(c, start, i + 1, f->message, sizeof(f->message), b))
      f->message[0] = 0;
    break;
  }
  f->waiting = c->byte(printer + 27) && c->byte(printer + 28) == 1;
}

static bool entrant(const GameReadPort *c, unsigned index, AppealEntry *e) {
  unsigned mon = mons + 64 * index;
  e->species = c->half(mon);
  return e->species && e->species <= 411 &&
         readPartyName(c, mon + 2, 10, e->name) &&
         readPartyName(c, mon + 13, 7, e->trainer);
}

bool contestAppealRead(AppealFrame *f, AppealEntry entries[4],
                       AppealOption choices[4]) {
  const GameReadPort *c = gameReadFrame();
  if (!f || !entries || !choices || !c || !c->advanced ||
      !emeraldCrcIsEN0(c) || c->byte(link) || c->byte(player) != 3)
    return false;
  unsigned callback = c->word(0x030022c4);
  if (callback == 0x080d7b25) {
    // 080d7b52 has not necessarily allocated the workspace yet.
    // Entry numbers are stable. Turn order and ratings are not.
    *f = (AppealFrame){.frame = c->frame, .actor = -1, .loading = true};
    for (unsigned i = 0; i < 4; i++) {
      entries[i] = (AppealEntry){.order = i};
      if (!entrant(c, i, &entries[i]))
        return false;
    }
    return category(c, c->half(0x02039f2c), f->category);
  }
  if (callback != 0x080d823d)
    return false;
  unsigned r = c->word(resources);
  if (!work(r, 40))
    return false;
  unsigned state = c->word(r), status = c->word(r + 4), order = c->word(r + 8);
  if (!work(state, 24) || !work(status, 112) || !work(order, 4))
    return false;
  unsigned slot = c->byte(state + 8), task = tasks + 40 * slot;
  if (slot >= 16 || !c->byte(task + 4))
    return false;
  unsigned fn = c->word(task), step = c->half(task + 8),
           turn = c->byte(state + 1);
  if (turn > 5)
    return false;
  *f = (AppealFrame){.frame = c->frame,
                     .round = turn + 1,
                     .finished = turn == 5,
                     .actor = -1,
                     .crowd = c->byte(state + 19),
                     .held = c->half(0x030022ec),
                     .prompt = fn == prompt,
                     .choosing = fn == picker,
                     .cursor = c->byte(state)};
  if (!category(c, c->half(0x02039f2c), f->category))
    return false;
  // 080d8c74 resolves the next performer only after dispatching step 0.
  if (fn == performance && step && c->byte(state + 16) < 4) {
    f->actor = c->byte(state + 17);
    if (f->actor >= 4)
      return false;
    unsigned id = c->half(status + 28 * f->actor + 6);
    // data[2] holds the appeal sprite (080d8e16, 080d9fca).
    unsigned sprite = c->byte(task + 12);
    if (sprite < 64 && step >= 4) {
      unsigned obj = 0x02020630 + 68 * sprite;
      if (c->byte(obj + 62) & 1) {
        f->slide = (int16_t)c->half(obj + 36);
        f->lift = (int16_t)c->half(obj + 38);
      }
    }
    f->offstage =
        step == 20 || step == 21 || step == 22 || step == 2 || step == 3;
    if (id && id <= 354 && step > 5) {
      f->style = c->byte(moves + 8 * id + 1) & 7;
      menuText(c, names + 13 * id, 13, f->move, sizeof(f->move));
    }
    f->performing = step == 8;
    f->judge = (c->byte(state + 6) & 16) != 0; // reaction sprite, 080dd91e
  }
  if (f->prompt || (fn == announcing && step) || (fn == verdict && step) ||
      fn == closing || (fn == performance && f->actor >= 0 && step > 5))
    commentary(c, f);

  // 080d79fa allocates the BG0 work map. Decode only the 2x8 signed
  // counters written at 080dc210..080dc24e. Status +2 already includes
  // other contestants' jam losses before the judge announces any of them.
  unsigned board = c->word(r + 36);
  if (fn == performance && !work(board, 4096))
    return false;
  unsigned seen = 0;
  for (unsigned i = 0; i < 4; i++) {
    unsigned s = status + 28 * i;
    unsigned pos = c->byte((fn == performance ? order : positions) + i);
    if (pos >= 4 || (seen & (1u << pos)))
      return false;
    seen |= 1u << pos;
    AppealEntry *e = &entries[i];
    *e =
        (AppealEntry){.order = pos,
                      .total = (int16_t)c->half(s + 4),
                      .condition = (int8_t)c->byte(s + 13) / 10,
                      .attention = (c->byte(s + 21) & 16) != 0,
                      .skip = (c->byte(s + 12) & 6) || (c->byte(s + 11) & 128)};
    if (!entrant(c, i, e))
      return false;
    if (fn == performance) {
      unsigned row = c->byte(positions + i);
      if (row >= 4)
        return false;
      unsigned first = board + 64 * (2 + 5 * row) + 2 * 22;
      for (unsigned j = 0; j < 16; j++) {
        unsigned symbol = c->half(first + 64 * (j / 8) + 2 * (j % 8)) & 1023;
        if (symbol == 0x12)
          e->hearts++;
        else if (symbol == 0x14)
          e->hearts--;
        else
          break;
      }
    }
  }
  for (unsigned t = tasks; t < tasks + 16 * 40; t += 40) {
    if (!c->byte(t + 4) || c->word(t) != 0x080dc0f5)
      continue;
    unsigned target = c->byte(t + 14);
    if (target < 4) {
      f->scoring = true;
      f->awarded = entries[target].hearts;
    }
  }
  if (f->choosing) {
    for (int i = 0; i < 4; i++) {
      unsigned id = c->half(mons + 64 * 3 + 30 + 2 * i);
      if (!id)
        break;
      if (!option(c, status + 28 * 3, id, &choices[i]))
        return false;
      f->count++;
    }
    if (f->cursor >= f->count)
      return false;
  }
  return true;
}
