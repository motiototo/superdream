// BPEE. The same field callback runs both the PC and the movable camera.
// Only the cartridge's decoration task can grant control of the cursor.
#include "Decorations.h"
#include "Game.h"
#include "EmeraldVersion.h"
#include "Bedroom.h"

enum {
  tasks = 0x03005e00,
  menu = 0x0203cd90,
  message = 0x02021fc4,
  printer = 0x020201b0,
  inventory = 0x0203bc40,
  action = 0x0203a150,
  category = 0x0203a173,
  room = 0x0203a17c,
  selected = 0x0203a190,
  catalog = 0x085a5c08,
  groups = 0x085a6b28,
  choices = 0x085a6b48,
  moveTask = 0x08128e19,
  printTask = 0x08121f3d,
  questionTask = 0x08121fdd
};

typedef struct {
  const GameReadPort *c;
  unsigned record, task, count, pc;
  DecorMode mode;
  bool editing, owner, bedroom;
  unsigned slots;
} Base;

static bool piece(const GameReadPort *c, unsigned id, DecorPiece *p) {
  if (!id || id > 120)
    return false;
  unsigned entry = catalog + 32 * id, shape = c->byte(entry + 18),
           group = c->byte(entry + 19);
  if (c->byte(entry) != id || group >= 8)
    return false;
  // Shapes used by this catalog, in tiles. The anchor is bottom left.
  int width, depth;
  switch (shape) {
  case 0:
    width = 1;
    depth = 1;
    break;
  case 1:
    width = 2;
    depth = 1;
    break;
  case 3:
    width = 4;
    depth = 2;
    break;
  case 4:
    width = 2;
    depth = 2;
    break;
  case 5:
    width = 1;
    depth = 2;
    break;
  case 7:
    width = 2;
    depth = 4;
    break;
  case 8:
    width = 3;
    depth = 3;
    break;
  case 9:
    width = 3;
    depth = 2;
    break;
  default:
    return false;
  }
  *p = (DecorPiece){id, group, width, depth, 0, 0};
  return true;
}

static bool baseRead(Base *b) {
  const GameReadPort *c = gameReadFrame();
  // English-only addresses. Since stage 6 regionMap() also answers for
  // Japanese Emerald, so refuse a Japanese CRC here explicitly.
  if (!c || !c->advanced || emeraldCrcIsJP(c))
    return false;
  unsigned save = c->word(0x03005d8c);
  if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0x27ca)
    return false;
  unsigned map = c->half(save + 4);
  if ((map & 255) == 25 && map >> 8 < 24) {
    // VarGet(0x4054) and the 160-byte record stride at 080e9012.
    unsigned index = c->half(save + 0x139c + 2 * 0x54);
    if (index >= 20)
      return false;
    *b = (Base){.c = c,
                .record = save + 0x1aae + 160 * index,
                .owner = index == 0,
                .slots = 16};
  } else if (personalBedroom(c, map)) {
    *b = (Base){.c = c,
                .record = save + bedroomPieces,
                .owner = true,
                .bedroom = true,
                .slots = bedroomSlots};
  } else {
    return false;
  }
  if (regionMap() != (int)map)
    return false;
  if (!b->owner || !c->byte(0x03000f2c))
    return true;
  for (unsigned t = tasks; t < tasks + 16 * 40; t += 40) {
    if (c->byte(t + 4) != 1)
      continue;
    unsigned fn = c->word(t);
    if (b->bedroom) {
      b->mode = bedroomPC(c, fn);
      if (b->mode != DecorIdle) {
        b->task = t;
        b->count = b->mode == DecorPC ? 4 : 0;
        break;
      }
    }
    if (!b->bedroom && fn == 0x080e2059) {
      unsigned pc = c->word(0x03000e48);
      if (pc != 0x0823b536 && pc != 0x0823b4f4)
        continue;
      b->count = pc == 0x0823b536 ? 3 : 4;
      b->pc = b->count == 3 ? 0x0858ac78 : 0x0858ac58;
      b->mode = DecorPC;
    } else {
      if (c->word(room) != b->record ||
          c->word(room + 4) != b->record + b->slots ||
          c->byte(room + 8) != b->slots || c->byte(action) > 2 ||
          (b->bedroom && c->byte(room + 9) != 1))
        continue;
      switch (fn) {
      case 0x08126b81:
        b->mode = DecorActions;
        b->count = 4;
        break;
      case 0x08127089:
        b->mode = DecorGroups;
        b->count = 9;
        break;
      case 0x0812764d:
        b->mode = DecorItems;
        break;
      case moveTask:
        b->mode = DecorMove;
        b->editing = true;
        break;
      case 0x081298ed:
        b->mode = DecorWait;
        b->editing = true;
        break;
      case 0x08127621:
      case 0x08128061:
      case 0x08129abd:
      case 0x08128bed:
      case 0x0812a25d:
      case 0x08128c65:
      case 0x0812a2c5:
        b->mode = DecorWait;
        break;
      case printTask:
        switch (c->word(0x0300117c)) {
        case 0x08126da5:
        case 0x08127181:
        case 0x08127a5d:
        case 0x0812a459:
          break;
        case 0x08129021:
        case 0x081289d1:
        case 0x08128b81:
        case 0x08129d65:
        case 0x0812a1a1:
        case 0x0812a1f1:
          b->editing = true;
          break;
        default:
          continue;
        }
        // Rebuilding the list after a bedroom refusal reuses the string
        // buffer for a formatted counter before retiring the printer task.
        if (b->bedroom && c->word(0x0300117c) == 0x08127a5d &&
            c->byte(message) == 0xfc) {
          b->mode = DecorWait;
          break;
        }
        b->mode = DecorNotice;
        break;
      case questionTask: {
        unsigned yes = c->word(0x0203a138), no = c->word(0x0203a13c);
        if ((no == 0x08128fd9 && (yes == 0x081289f1 || yes == 0x08128ba1)) ||
            (no == 0x08129b35 && (yes == 0x0812a1c1 || yes == 0x0812a211)))
          b->editing = true;
        else if (yes != 0x0812a479 || no != 0x08127a31)
          continue;
        b->mode = DecorConfirm;
        b->count = 2;
        break;
      }
      default:
        continue;
      }
    }
    b->task = t;
    break;
  }
  return true;
}

static bool cursor(const Base *b, DecorPiece *p) {
  const GameReadPort *c = b->c;
  unsigned t = b->task;
  if (c->byte(action) == 1)
    *p = (DecorPiece){0, 0, 1, 1, 0, 0};
  else {
    unsigned item = c->word(selected);
    if (item <= catalog || item > catalog + 120 * 32 || (item - catalog) % 32 ||
        !piece(c, (item - catalog) / 32, p) ||
        p->width != (int)c->half(t + 18) || p->depth != (int)c->half(t + 20))
      return false;
  }
  p->x = (int)c->half(t + 8) - 7;
  p->z = (int)c->half(t + 10) - 7;
  // The task commits its target on the first of eight two-pixel steps.
  unsigned slot = c->byte(0x0203aa38);
  if (slot < 64 && c->word(t) == moveTask) {
    unsigned sprite = 0x02020630 + 68 * slot;
    int dx = (int16_t)c->half(sprite + 50), dz = (int16_t)c->half(sprite + 52);
    unsigned phase = c->half(sprite + 54);
    if (phase && phase < 8 &&
        ((dx == 0 && (dz == 2 || dz == -2)) ||
         (dz == 0 && (dx == 2 || dx == -2)))) {
      p->x -= dx * (8 - (int)phase) / 16.f;
      p->z -= dz * (8 - (int)phase) / 16.f;
    }
  }
  return true;
}

bool decorRoomRead(DecorRoom *out, DecorPiece pieces[16]) {
  Base b;
  if (!out || !pieces || !baseRead(&b))
    return false;
  const GameReadPort *c = b.c;
  *out = (DecorRoom){.map = regionMap(),
                     .tick = c->word(0x030022e0),
                     .active = b.mode != DecorIdle};
  if (b.bedroom && bedroomBoot(c, out->map))
    out->active = true;
  // The choice task is already gone for one tick before the script resumes.
  unsigned pc = c->word(0x03000e48);
  if (!b.bedroom && b.owner && c->byte(0x03000f2c) &&
      (pc == 0x0823b536 || pc == 0x0823b4f4 || pc == 0x0823b4e8))
    out->active = true;
  for (unsigned i = 0; i < b.slots; i++) {
    unsigned id = c->byte(b.record + i), pos = c->byte(b.record + b.slots + i);
    if (!id)
      continue;
    DecorPiece *p = pieces + out->count;
    if (!piece(c, id, p) || (b.bedroom && p->group < 6))
      return false;
    p->x = pos >> 4;
    p->z = pos & 15;
    out->count++;
  }
  out->editing = b.editing && cursor(&b, &out->cursor);
  out->removing = out->editing && !out->cursor.id;
  return true;
}

static bool label(const GameReadPort *c, unsigned ptr, char name[48]) {
  return ptr >= 0x08000000 && ptr < 0x08ffffd0 &&
         menuText(c, ptr, 40, name, 48);
}

static bool listRead(const Base *b, DecorMenu *s, DecorRow *rows) {
  const GameReadPort *c = b->c;
  unsigned group = c->byte(category), slot = c->half(b->task + 34);
  if (group >= 8 || slot >= 16 ||
      !label(c, c->word(groups + 4 * group), s->title))
    return false;
  unsigned list = tasks + 40 * slot, items = c->word(inventory + 8 * group);
  if (c->word(list) != 0x081ae459 || c->byte(list + 4) != 1 ||
      c->word(list + 12) != 0x08127481 || c->word(list + 16) != 0x081274a1 ||
      items != c->word(0x0203a14c) || items < 0x02000000 ||
      items > 0x02040000 - 40)
    return false;
  unsigned size = c->half(list + 20), first = c->half(list + 32),
           row = c->half(list + 34);
  s->count = c->half(list + 22);
  if (size != c->byte(action + 1) + 1 ||
      size > 1 + c->byte(inventory + 8 * group + 4) || s->count > 8 ||
      first + s->count > size || row >= (unsigned)s->count)
    return false;
  s->cursor = first + row;
  for (int i = 0; i < s->count; i++) {
    DecorRow *r = rows + i;
    r->index = first + i;
    if (first + i == size - 1) {
      if (!label(c, 0x085e8cf0, r->name))
        return false;
      continue;
    }
    unsigned id = c->byte(items + first + i), entry = catalog + id * 32;
    if (!id || id > 120 || c->byte(entry + 19) != group ||
        !label(c, entry + 1, r->name))
      return false;
    r->group = group + 1;
    // Emerald assigns each in-use copy a one-based inventory slot,
    // separately for the base (16) and bedroom (12).
    for (int j = 0; j < 28; j++)
      if (c->byte(0x0203a152 + j) == first + i + 1)
        r->used = true;
    if ((unsigned)i == row)
      menuText(c, c->word(entry + 24), 128, s->detail, sizeof s->detail);
  }
  return true;
}

bool decorMenuRead(DecorMenu *s, DecorRow rows[9]) {
  Base b;
  if (!s || !rows || !baseRead(&b) || !b.mode)
    return false;
  const GameReadPort *c = b.c;
  *s = (DecorMenu){.mode = b.mode, .editing = b.editing, .count = b.count};
  memset(rows, 0, 9 * sizeof *rows);
  s->ready = !(c->byte(0x02037fdb) & 128);
  if (b.mode == DecorPC && fieldDialogueVisible())
    s->ready = false;
  if (b.mode == DecorWait) {
    s->ready = false;
    return true;
  }
  if (b.mode == DecorItems) {
    if (!listRead(&b, s, rows))
      *s = (DecorMenu){.mode = DecorWait};
    return true;
  }
  if (b.mode == DecorMove) {
    DecorPiece p;
    if (!cursor(&b, &p))
      return false;
    return label(c, p.id ? catalog + p.id * 32 + 1 : c->word(choices + 8),
                 s->title);
  }
  if (b.mode == DecorNotice || b.mode == DecorConfirm) {
    if (!menuText(c, message, 160, s->detail, sizeof s->detail) &&
        !menuTextUntil(c, message, 160, s->detail, sizeof s->detail, 0xfc))
      return false;
    if (b.mode == DecorNotice) {
      unsigned head = c->word(printer);
      s->ready &= !c->byte(printer + 27) || c->byte(printer + 28) == 1;
      if (b.bedroom && c->word(0x0300117c) == 0x0816aed9)
        s->ready = false; // Question advances automatically to the four rows.
      // Keep the typewriter aligned with printer zero. Control bytes
      // and accents aren't necessarily one UTF-8 byte each.
      if (!s->ready && head > message && head < message + 160) {
        size_t remaining = head - message;
        char *end = s->detail;
        while (*end && remaining) {
          end++;
          while ((*end & 0xc0) == 0x80)
            end++;
          remaining--;
        }
        *end = 0;
      }
      return true;
    }
  }
  s->cursor = c->byte(menu + 2);
  if (s->cursor >= s->count || (int)c->byte(menu + 4) != s->count - 1) {
    *s = (DecorMenu){.mode = DecorWait};
    return true;
  }
  if (b.mode == DecorPC && b.bedroom)
    return bedroomOptions(c, s, rows);
  if (b.mode == DecorConfirm)
    return true;
  if (b.mode == DecorActions)
    menuText(c, c->word(0x085a6b68 + 4 * s->cursor), 96, s->detail,
             sizeof s->detail);
  if (b.mode == DecorGroups &&
      !label(c, c->word(choices + 8 * c->byte(action)), s->title))
    return false;
  for (int i = 0; i < s->count; i++) {
    DecorRow *r = rows + i;
    r->index = i;
    unsigned name;
    if (b.mode == DecorPC)
      name = c->word(b.pc + 8 * i);
    else if (b.mode == DecorActions)
      name = c->word(choices + 8 * i);
    else if (i == 8)
      name = 0x085e8cf0;
    else {
      name = c->word(groups + 4 * i);
      r->group = i + 1;
      unsigned items = c->word(inventory + 8 * i),
               capacity = c->byte(inventory + 8 * i + 4);
      if (items < 0x02000000 || items > 0x02040000 - 40 || capacity > 40)
        return false;
      for (unsigned j = 0; j < capacity; j++)
        r->quantity += c->byte(items + j) != 0;
    }
    if (!label(c, name, r->name))
      return false;
  }
  return true;
}
