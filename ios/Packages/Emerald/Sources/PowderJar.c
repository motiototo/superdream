#include "GameRead.h"
#include "EmeraldVersion.h"
#include "PowderJar.h"
#include "BagText.h"

enum {
  tasks = 0x03005e00,
  windows = 0x02020004,
  printer = 0x020201b0,
  script = 0x03000e48,
  picker = 0x0203cd90,
  jar = 372
};

static unsigned active(const GameReadPort *g, unsigned fn) {
  for (unsigned p = tasks; p < tasks + 16 * 40; p += 40)
    if (g->byte(p + 4) == 1 && g->word(p) == fn)
      return p;
  return 0;
}

// Special 1be. A list's number selects one row of the cartridge's label
// table. Its owner names the ListMenu task, window and script. Several
// unrelated scenes share these tasks, so check all three before taking input.
typedef struct {
  unsigned pc, window, detail, confirmation;
  unsigned char slot, count;
} Counter;

static const Counter counters[] = {
    [2] = {0x0821ce64, 0x07010100, 0, 0, 1, 12},
    [3] = {0x0825f191, 0x10010d00, 0x085b3170, 0x0825f226, 3, 11},
    [4] = {0x0825f39a, 0x10010d00, 0x085b319c, 0x0825f3f8, 3, 6},
    [5] = {0x0825f4bd, 0x10010d00, 0x085b31b4, 0x0825f526, 3, 7},
    [6] = {0x0825f60e, 0x10010d00, 0x085b31d0, 0x0825f698, 3, 10},
    [7] = {0x081dd3d9, 0x11010c00, 0, 0, 2, 12},
    [8] = {0x0826632f, 0x0d011000, 0, 0, 1, 10},
    [9] = {0x082652a0, 0x0e010f00, 0x085b3228, 0x0826566d, 3, 11},
    [10] = {0x08265490, 0x0e010f00, 0x085b3254, 0x0826566d, 3, 11},
};

static bool stock(const GameReadPort *g, PowderState *s, PowderRow *rows) {
  const Counter *shop = counters + s->list;
  unsigned owner = active(g, 0x0813a4ed);
  if (!owner)
    owner = active(g, 0x0813a2dd);
  if (!owner || g->half(owner + 30) != (unsigned)s->list)
    return false;
  unsigned window = windows + 12 * shop->slot;
  bool drawing = g->word(owner) == 0x0813a2dd;
  unsigned pending = drawing ? active(g, 0x081ae459) : 0;
  if (drawing && !pending) {
    // Setup takes several ticks before the cartridge publishes any rows.
    s->mode = PowderMessage;
    return g->word(window) == 0xff || g->word(window) == shop->window;
  }
  if (g->half(owner + 8) != 6 || g->half(owner + 10) != shop->count ||
      g->half(owner + 34) != shop->slot || g->word(window) != shop->window ||
      g->byte(window + 4) != 12)
    return false;
  // data[0] is the row capacity, not the list task ID. A six-row
  // list has no scroll arrow task, so the two values can differ.
  // The task writes its handle only after the first redraw.
  unsigned id = drawing ? (pending - tasks) / 40 : g->half(owner + 36);
  unsigned list = tasks + 40 * id;
  if (id >= 16 || g->byte(list + 4) != 1 || g->word(list) != 0x081ae459 ||
      g->word(list + 12) != 0x0813a46d ||
      g->word(list + 20) != 0x60000u + shop->count ||
      g->byte(list + 24) != shop->slot)
    return false;
  unsigned items = g->word(list + 8), first = g->half(list + 32),
           row = g->half(list + 34);
  if (items < 0x02000000 || items > 0x02040000 - 8u * shop->count ||
      (items & 3) || first + 6 > shop->count || row >= 6)
    return false;
  for (unsigned i = 0; i < 6; i++) {
    unsigned index = first + i;
    unsigned entry = items + 8 * index, label = g->word(entry);
    if (g->word(entry + 4) != index || label < 0x08000000 ||
        label > 0x08ffffe0 ||
        label != g->word(0x085b2cf0 + s->list * 64 + index * 4))
      return false;
    PowderRow *r = &rows[i];
    if (index + 1 == shop->count || s->list == 2 || s->list == 8) {
      if (!menuText(g, label, 24, r->name, sizeof r->name))
        return false;
      r->price[0] = 0;
      continue;
    }
    if (!menuTextUntil(g, label, 20, r->name, sizeof r->name, 0xfc))
      return false;
    // Count cartridge bytes, not UTF-8. The apostrophe in a held item's
    // name is a single glyph on the cartridge.
    unsigned split = label;
    while (split < label + 20 && g->byte(split) != 0xfc)
      split++;
    if (g->byte(split + 1) != 0x13)
      return false;
    split += 3;
    if (s->list == 7) {
      if (g->byte(split) != 0xfc || g->byte(split + 1) != 6 ||
          g->byte(split + 2))
        return false;
      split += 3;
    }
    if (!menuText(g, split, 8, r->price, sizeof r->price))
      return false;
  }
  if (shop->detail) {
    unsigned detail = g->word(shop->detail + 4 * (first + row));
    if (detail < 0x08000000 || detail >= 0x08ffffc0 ||
        !menuText(g, detail, 64, s->message, sizeof s->message))
      return false;
  }
  s->mode = PowderList;
  s->count = shop->count;
  s->first = first;
  s->cursor = first + row;
  s->ready = g->word(owner) == 0x0813a4ed;
  return true;
}

static bool question(const GameReadPort *g, PowderState *s, unsigned slot) {
  bool printing = g->byte(printer + 27) == 1;
  unsigned task = active(g, 0x080e215d);
  if (!task)
    return !printing; // answer accepted, script resumes next frame
  s->mode = PowderQuestion;
  s->cursor = g->byte(picker + 2);
  s->ready = g->half(task + 12) >= 5;
  return !printing && g->word(windows + 12 * slot) == 0x05091500 &&
         g->byte(picker + 1) == 1 && s->cursor < 2;
}

static unsigned listAt(unsigned map, unsigned object) {
  switch (map) {
  case 0x090d:
    return object == 9 ? 2 : 0; // fan interview
  case 0x321a:
    return object == 2 ? 8 : 0; // reception guide
  case 0x311a:
    return object == 2 ? 9 : object == 3 ? 10 : 0;
  case 0x2a1a:
    if (object == 1)
      return 3;
    if (object >= 6 && object <= 8)
      return object - 2;
    break;
  }
  return 0;
}

static bool counterRead(const GameReadPort *g, PowderState *s,
                        PowderRow *rows) {
  const Counter *shop = counters + s->list;
  unsigned pc = g->word(script), caller = g->word(script + 4);
  bool tutor = s->list == 9 || s->list == 10;
  bool list = pc == shop->pc || (s->list == 9 && pc == 0x08265348) ||
              (s->list == 10 && pc == 0x08265538);
  if (shop->detail) {
    unsigned trainer = g->word(0x03005d90);
    if (trainer < 0x02000000 || trainer > 0x02040000 - 0xeba ||
        g->word(windows + 12) != 0x06010100 || g->byte(windows + 16) != 2)
      return false;
    s->balance = g->half(trainer + 0xeb8);
  } else if (!list) {
    return false;
  }
  if (!emeraldPrinterText(s->message, sizeof s->message))
    return false;
  s->mode = PowderMessage;
  bool printing = g->byte(printer + 27) == 1;
  if (list && !printing) {
    if (g->half(0x020375e0) != (unsigned)s->list)
      return false;
    if (!g->byte(0x03000e38) && g->word(windows + 12 * shop->slot) == 0xff)
      return true;
    return stock(g, s, rows);
  }
  if (!shop->detail || (printing && !active(g, 0x08098155)))
    return false;
  unsigned step = g->byte(printer + 28);
  s->ready = printing ? step >= 1 && step <= 3 : pc == 0x08271331;
  if (pc == 0x08271338 || pc == 0x0827133b) {
    // Each prize has a separate 35-byte script. Both tutors share a
    // single question and have already set the cost variable.
    unsigned delta = caller - shop->confirmation;
    if (tutor) {
      if (delta)
        return false;
      s->cost = g->half(0x020375e8);
    } else {
      if (delta % 35 != 0 || delta / 35 + 1 >= shop->count)
        return false;
      // The script operands are unaligned on every other choice.
      s->cost = g->byte(caller + 14) | (g->byte(caller + 15) << 8);
    }
    return pc == 0x08271338 || question(g, s, tutor ? 3 : 2);
  }
  if (tutor && ((s->list == 9 && pc == 0x08265335) ||
                (s->list == 10 && pc == 0x08265525)))
    return true; // prompt before returning to the list
  if (pc != 0x08271330 && pc != 0x08271331)
    return false;
  if (tutor)
    return caller == 0x08265690 || caller == 0x0826569e;
  // Farewell, insufficient points, delivery, full PC, prize and full Bag.
  return caller == 0x0825f085 || caller == 0x0825f0a2 || caller == 0x0825f10c ||
         caller == 0x0825f125 || caller == 0x0825f155 || caller == 0x0825f16e;
}

// The cashier waits for the field fade before it starts the recipient
// screen. Keep only the last prompt, without controls, through setup.
int powderTutorDim(int list) {
  const GameReadPort *g = gameReadFrame();
  if (!g || !g->advanced || !emeraldCrcIsEN0(g) ||
      (list != 9 && list != 10) || !g->byte(0x03000f2c) ||
      g->word(script + 4) != 0x0826569e ||
      g->half(0x020375e0) != (unsigned)list)
    return -1;
  unsigned save = g->word(0x03005d8c);
  if (save < 0x02000000 || save > 0x0203fff8 || (save & 3) ||
      g->half(save + 4) != 0x311a ||
      listAt(0x311a, g->half(0x020375f2)) != (unsigned)list)
    return -1;
  unsigned pc = g->word(script), cb = g->word(0x030022c4);
  if (cb == 0x081b01e1 && pc == 0x082656ad && g->word(0x0203cec8) == 0x080861cd)
    return 16;
  if (cb != 0x08085e5d || pc != 0x082656a3)
    return -1;
  unsigned blend = g->half(0x02037fd8), mix = (blend >> 6) & 31;
  if (blend >> 11 != 16 || mix > 16)
    return -1;
  if (g->word(0x02037fd4) != 0xffffffff)
    return mix == 16 ? 16 : -1;
  return mix < 2 ? 0 : (int)mix - 2 + ((g->byte(0x02037fde) & 4) != 0);
}

// Lounge 3 runs normal script multichoice 87 alongside a live BP window.
// Retain the balance through the insufficient-funds retry and debit text.
static bool lounge(const GameReadPort *g, PowderState *s, PowderRow *rows) {
  unsigned pc = g->word(script), caller = g->word(script + 4);
  unsigned trainer = g->word(0x03005d90);
  if (trainer < 0x02000000 || trainer > 0x02040000 - 0xeba ||
      g->word(windows + 12) != 0x06010100 ||
      g->word(windows + 16) != 0x00080f02 ||
      !emeraldPrinterText(s->message, sizeof s->message))
    return false;
  s->list = 87;
  s->balance = g->half(trainer + 0xeb8);
  s->mode = PowderMessage;
  bool printing = g->byte(printer + 27) == 1;
  if (pc != 0x08261dee) {
    bool retry = pc == 0x08261e6f && caller == 0x08261e69;
    bool result =
        (pc == 0x08261e9a || pc == 0x08261e9b) && caller == 0x08261e90;
    bool line = (pc == 0x08271330 || pc == 0x08271331) &&
                (caller == 0x08261e69 || caller == 0x08261e90);
    unsigned step = g->byte(printer + 28);
    s->ready = printing ? step >= 1 && step <= 3
                        : pc == 0x08271331 || pc == 0x08261e9b;
    return (retry || result || line) && (!printing || active(g, 0x08098155));
  }
  if (printing || (caller != 0x08261dcf && caller != 0x08261e69))
    return false;
  unsigned task = active(g, 0x080e2059), widget = g->word(windows + 24);
  // The script can yield before publishing or just after dismissing its task.
  if (!task)
    return widget == 0xff || widget == 0x05051500;
  if (widget != 0x05051500 || g->word(windows + 28) != 0x00640f08 ||
      g->word(task + 20) != 0x00570002 || g->half(0x020375f0) != 255 ||
      g->half(picker + 4) != 0x0203 || g->byte(picker + 2) >= 4)
    return false;
  unsigned entry = 0x0858b760 + 8 * s->list;
  unsigned labels = g->word(entry);
  if (labels != 0x0858b408 || g->byte(entry + 4) != 4)
    return false;
  s->mode = PowderList;
  s->count = 4;
  s->cursor = g->byte(picker + 2);
  s->ready = g->byte(0x02039f90) == 0; // cartridge menu delay
  for (int i = 0; i < s->count; i++) {
    unsigned label = g->word(labels + i * 8);
    if (label < 0x08000000 || label > 0x08fffff0)
      return false;
    if (!menuText(g, label, 16, rows[i].name, sizeof rows[i].name))
      return false;
    rows[i].price[0] = 0;
  }
  return true;
}

bool powderRead(PowderState *s, PowderRow rows[6]) {
  const GameReadPort *g = gameReadFrame();
  if (!s || !rows || !g || !g->advanced || !emeraldCrcIsEN0(g) ||
      g->word(0x030022c4) != 0x08085e5d || !g->byte(0x03000f2c) ||
      g->word(windows) != 0x1b0f0200 || (g->byte(0x02037fdb) & 128))
    return false;
  unsigned save = g->word(0x03005d8c);
  if (save < 0x02000000 || save > 0x0203fb68)
    return false;
  *s = (PowderState){.keysHeld = g->half(0x030022ec) != 0};
  unsigned step = g->byte(printer + 28);
  bool printing = g->byte(printer + 27) == 1;

  // ItemUse at 080fdca4 shares its return callback with other items.
  // Bag use has its own printer, already handled by BagMenu.
  if (g->half(save + 0x496) == jar && g->half(0x0203ce7c) == jar &&
      g->word(0x0300117c) == 0x080fd1f9 && active(g, 0x08121f3d)) {
    s->mode = PowderRegistered;
    s->ready = printing && step == 1;
    return printing && emeraldPrinterText(s->message, sizeof s->message);
  }

  if (g->half(save + 4) == 0x2c1a && g->half(0x020375f2) == 1)
    return lounge(g, s, rows);
  s->list = listAt(g->half(save + 4), g->half(0x020375f2));
  if (s->list)
    return counterRead(g, s, rows);
  s->list = 7;
  // Slateport, object 34. Special 1cf creates the powder window, 1d0 removes
  // it.
  if (g->half(save + 4) != 0x0100 || g->half(0x020375f2) != 34 ||
      g->word(windows + 12) != 0x07010100 || g->byte(windows + 16) != 4 ||
      g->word(0x0600f840) != 0xf01cd220)
    return false;
  unsigned trainer = g->word(0x03005d90);
  if (trainer < 0x02000000 || trainer > 0x0203fe08)
    return false;
  // GetBerryPowder (080247bc -> 08024668), including the full save key.
  s->balance = g->word(trainer + 500) ^ g->word(trainer + 0xac);
  unsigned pc = g->word(script), caller = g->word(script + 4);
  if (!emeraldPrinterText(s->message, sizeof s->message))
    return false;
  if (pc == 0x081dd3d9 && !printing) {
    // The list closes one frame before waitstate resumes the script.
    if (!g->byte(0x03000e38) && g->word(windows + 24) == 0xff) {
      s->mode = PowderMessage;
      return true;
    }
    return stock(g, s, rows);
  }
  if (printing && !active(g, 0x08098155))
    return false;
  s->mode = PowderMessage;
  s->ready = printing ? step >= 1 && step <= 3 : pc == 0x08271331;
  switch (pc) {
  case 0x081dd3d0:
    return true; // exchange prompt
  case 0x08271b9b:
    return caller == 0x081dd58b; // receipt fanfare
  case 0x08271330:
  case 0x08271331:
    return caller == 0x081dd552 || caller == 0x081dd58b ||
           caller == 0x081dd5bc || caller == 0x081dd5c9 || caller == 0x081dd5d6;
  case 0x08271338:
  case 0x0827133b:
    if (caller != 0x081dd55f && caller != 0x081dd5a9)
      return false;
    // Each option script sets VAR_0x8009 before the confirmation.
    if (caller == 0x081dd55f)
      s->cost = g->half(0x020375ea);
    if (pc == 0x08271338)
      return true;
    return question(g, s, 2);
  default:
    return false;
  }
}
