// English Emerald rev 0. Read the working copy, never the caller's saved
// phrase.
#include "EasyChat.h"
#include "EmeraldVersion.h"
#include "BagText.h"

static bool ram(unsigned p, unsigned size) {
  return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}

static bool label(const GameReadPort *c, unsigned p, char *out) {
  return p >= 0x08000000 && p <= 0x08ffffe0 && menuText(c, p, 32, out, 48);
}

// 0811eb64: species and moves use their actual IDs, not group ordinals.
static bool decode(const GameReadPort *c, unsigned id, ChatCell *cell) {
  unsigned group = id >> 9, index = id & 511;
  if (group == 0 || group == 21)
    return index <= 411 && label(c, 0x083185c8 + 11 * index, cell->label);
  if (group == 18 || group == 19)
    return index <= 354 && label(c, 0x0831977c + 13 * index, cell->label);
  unsigned entry = 0x0859d004 + 8 * group;
  if (group >= 22 || index >= c->half(entry + 4))
    return false;
  return label(c, c->word(c->word(entry) + 12 * index), cell->label);
}

static bool prompt(const GameReadPort *c, EasyChatState *s, unsigned form,
                   unsigned kind, unsigned command) {
  unsigned a = c->word(form + 8), b = c->word(form + 12);
  switch (s->mode) {
  case 4:
    a = kind == 4 ? 0x085ec3b4 : 0x085ec3a6;
    b = 0;
    if (kind == 15 || kind == 16) {
      a = 0x085ec706;
      b = 0x085ec727;
    }
    break;
  case 5:
    a = 0x085ec410;
    b = 0x085ec42f;
    break;
  case 6:
  case 10:
    a = c->word(form + 16);
    b = c->word(form + 20);
    break;
  case 8:
    // 0811c170 dispatches the refusal currently waiting for A/B.
    b = 0;
    switch (command) {
    case 29:
      a = 0x085ec743;
      break;
    case 30:
      a = 0x085ec752;
      break;
    case 31:
      a = 0x085ec4c9;
      b = 0x085ec4e9;
      break;
    case 32:
      a = 0x085ec765;
      break;
    case 33:
      a = 0x085ec520;
      break;
    case 34:
      a = 0x085ec672;
      b = 0x085ec688;
      break;
    default:
      return false;
    }
  }
  return a && menuText(c, a, 64, s->first, sizeof s->first) &&
         (!b || c->byte(b) == 255 ||
          menuText(c, b, 64, s->second, sizeof s->second));
}

static bool groups(const GameReadPort *c, EasyChatState *s, unsigned p,
                   unsigned list, ChatCell *cells) {
  int x = (int8_t)c->byte(p + 10), y = c->byte(p + 11);
  int width = s->alphabet ? 7 : 2;
  s->top = c->byte(p + 12);
  s->total = s->alphabet ? 28 : c->half(list);
  if (x < -1 || x >= width || y > 3 || s->total < 1 ||
      (s->alphabet ? s->top != 0 : s->total > 22 || s->top * 2 >= s->total))
    return false;
  s->side = x == -1 ? y : -1;
  s->cursor = x == -1 ? -1 : width * y + x;
  for (int i = 0; i < 4 * width && width * s->top + i < s->total; i++) {
    if (s->alphabet) {
      // 0811b908 maps the uneven keyboard to 1...26 and the "other" bucket.
      unsigned key = c->byte(0x08597748 + i);
      if (key)
        cells[i].label[0] = 'A' + key - 1;
      else if (i == 6 && !label(c, c->word(0x08597c90) + 27, cells[i].label))
        return false;
    } else {
      unsigned g = c->half(list + 2 + 2 * (2 * s->top + i));
      if (g >= 22 || !label(c, c->word(0x0859e5d4 + 4 * g), cells[i].label))
        return false;
    }
  }
  if (x < 0)
    return y < 3 && s->mode == 2;
  if (!cells[s->cursor].label[0])
    return false;
  memcpy(s->group, cells[s->cursor].label, sizeof s->group);
  return true;
}

bool easyChatRead(EasyChatState *s, ChatCell draft[9], ChatCell window[28]) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) ||
      c->word(0x030022c4) != 0x0811a279)
    return false;
  // Task 0811a2fc runs the input dispatcher only in state 1. State 2
  // drives animation, 0 and 3...5 are entry/exit and handoff.
  unsigned task = 0x03005e00;
  while (task < 0x03006080 &&
         (!c->byte(task + 4) || c->word(task) != 0x0811a2fd))
    task += 40;
  if (task == 0x03006080)
    return false;
  unsigned phase = c->half(task + 8);
  unsigned p = c->word(0x0203a118), ui = c->word(0x0203a11c),
           list = c->word(0x0203a120);
  if (phase > 5 || !ram(p, 80) || !ram(ui, 0x1300) || !ram(list, 0x3ba4))
    return false;
  unsigned kind = c->byte(p), index = c->byte(p + 1),
           form = 0x08597550 + 24 * index;
  if (index > 20 || kind != c->half(task + 10) || c->byte(form) != kind ||
      c->byte(p + 2) != c->byte(form + 1) ||
      c->byte(p + 3) != c->byte(form + 2))
    return false;

  // 0811ba3c reads the descriptor's high bit for the fourth action.
  *s = (EasyChatState){.kind = kind,
                       .quizSwitch = (c->byte(form + 3) & 128) != 0,
                       .mode = c->byte(p + 4),
                       .columns = c->byte(p + 2),
                       .slots = c->byte(p + 7),
                       .alphabet = c->byte(p + 9),
                       .side = -1,
                       .choice = -1};
  int count = c->byte(p + 3) * s->columns;
  if (s->mode > 10 || s->slots != (count > 9 ? 9 : count))
    return false;
  // The task waits for the palette fade in both directions. Keep the
  // sheet opaque to cartridge video until the callback hands off.
  if (phase == 0)
    s->fade = 16;
  else if (phase >= 3)
    s->fade = (c->half(0x02037fd8) >> 6) & 31;
  s->ready = phase == 1 && !c->half(0x030022ec) &&
             !(c->byte(0x02037fdb) & 128) && s->mode != 9;
  s->slot = c->byte(p + 6) * s->columns + c->byte(p + 5);
  if (s->mode == 1) {
    s->action = c->byte(p + 5);
    if (s->action > (s->quizSwitch ? 3 : 2))
      return false;
  } else if (s->mode <= 3 && s->slot >= s->slots)
    return false;
  unsigned title = c->word(p + 0x34);
  if (title && title != p + 0x14 && title != c->word(form + 4))
    return false;
  if (title && c->byte(title) != 255 &&
      !menuText(c, title, 64, s->title, sizeof s->title))
    return false;
  memset(draft, 0, 9 * sizeof *draft);
  for (int i = 0; i < s->slots; i++) {
    unsigned id = c->half(p + 0x3c + 2 * i);
    if (id != 0xffff && !decode(c, id, draft + i))
      return false;
  }
  if (s->mode != 2 && s->mode != 3) {
    if ((s->mode >= 4 && s->mode <= 6) || s->mode == 10) {
      if (c->byte(0x0203cd94) == 1 && c->byte(0x0203cd92) <= 1)
        s->choice = c->byte(0x0203cd92);
      else
        s->ready = false;
    }
    return prompt(c, s, form, kind, c->half(ui + 4));
  }
  memset(window, 0, 28 * sizeof *window);
  if (!groups(c, s, p, list, window))
    return false;
  if (s->mode == 2)
    return true;

  // 0811f578 indexes the already filtered, sorted word IDs in this allocation.
  s->top = c->byte(p + 14);
  s->total = c->half(list + 0x3ba0);
  s->cursor = c->byte(p + 16) + 2 * c->byte(p + 17);
  if (s->total > 270 || s->cursor >= 8 || s->top * 2 + s->cursor >= s->total)
    return false;
  for (int i = 0; i < 8 && 2 * s->top + i < s->total; i++)
    if (!decode(c, c->half(list + 0x3984 + 2 * (2 * s->top + i)), window + i))
      return false;
  return true;
}
