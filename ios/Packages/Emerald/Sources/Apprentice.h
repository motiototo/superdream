// Private to Emerald.c. BPEE special 0x197 opens its own printer and
// choice task. Keep the field reader's normal text, scroll and input path.
#pragma once
#include "BagText.h"
#include "EmeraldVersion.h"

enum { apprenticePrint = 0x081a0a35, apprenticePick = 0x081a070d };

static bool apprenticeLobby(void) {
  return emeraldCrcIsEN0(gameReadFrame()) &&
         half(saveBlock() + 4) == 0x051a && word(map + 4) == 0x0853b764 &&
         half(0x020375f2) == 6;
}

// Only on blank BG0. The field reload tasks also serve unrelated scripts.
// Easy Chat is a shared subroutine, so check the caller on the script stack.
static bool apprenticeReturn(unsigned fn) {
  unsigned pc = word(0x03000e48);
  if (!apprenticeLobby())
    return false;
  bool phrase = pc == 0x08271e83 && byte(0x03000e40) == 1 &&
                word(0x03000e4c) == 0x082b6df9 && half(0x020375e0) == 19;
  switch (fn) {
  case 0x080af149:
    return phrase;
  case 0x08199b85:
    return phrase || pc == 0x082b6b19;
  case 0x080ab161:
    return phrase || pc == 0x082b6b19 || pc == 0x082b6bb3 || pc == 0x082b6b5c ||
           pc == 0x082b6c50 ||
           ((pc == 0x082b6e8f || pc == 0x082b6e71) && activeTask(taskMovement));
  default:
    return false;
  }
}

// Like Start's Bag return, the first one or two field frames may cull
// the stationary player sprite while rebuilding the object list.
static bool apprenticeAvatar(unsigned index, unsigned slot, unsigned object) {
  return word(0x030022c4) == 0x08085e5d && gameLocked() &&
         byte(0x02037594) == index && byte(0x02037595) == slot &&
         word(object + 16) == word(object + 20) &&
         ((activeTask(0x080ab161) && apprenticeReturn(0x080ab161)) ||
          (activeTask(0x080af149) && apprenticeReturn(0x080af149)));
}

static bool apprenticeWait(unsigned operation) {
  unsigned pc = word(0x03000e48);
  unsigned op = pc - (operation == 7 ? 14 : 19);
  // setvar 8004, op ... special 0197; waitstate. The last talked object
  // is local ID 6 even after returning from the held-item picker.
  return pc >= 0x082b6925 && pc <= 0x082b6e28 && apprenticeLobby() &&
         half(0x020375e0) == (int)operation && byte(op) == 0x16 &&
         byte(op + 1) == 4 && byte(op + 2) == 0x80 &&
         byte(op + 3) == operation && !byte(op + 4) && byte(pc - 4) == 0x25 &&
         byte(pc - 3) == 0x97 && byte(pc - 2) == 1 && byte(pc - 1) == 0x27;
}

static bool apprenticePrinting(void) {
  return apprenticeWait(8) && activeTask(apprenticePrint);
}

// 081a04e4 builds a variable-width window. 080e2d5c shifts the left
// edge for long names. Validate the visible border and reject other UI.
static bool apprenticeBorder(unsigned kind, unsigned width) {
  if (kind > 4 && kind != 6)
    return false;
  unsigned left = kind == 6 ? 20 : kind == 3 ? 17 : 18;
  unsigned top = kind == 1 ? 6 : 8;
  if (width < 4 || width > 14)
    return false;
  if (left + width > 28)
    left = 28 - width;
  if (byte(0x02020010) != 0xff &&
      word(0x02020010) != (width << 24 | (top + 1) << 16 | (left + 1) << 8))
    return false;
  for (unsigned y = 0; y < 14; ++y) {
    for (unsigned x = 0; x < 30; ++x) {
      unsigned tile = (uint16_t)half(bg0 + y * 64 + 2 * x);
      if (y < top || x < left || x > left + width + 1) {
        if (tile & 1023)
          return false;
      } else if (y == top || y == 13 || x == left || x == left + width + 1) {
        unsigned edge = (y == top  ? 0
                         : y == 13 ? 6
                                   : 3) +
                        (x == left               ? 0
                         : x == left + width + 1 ? 2
                                                 : 1);
        if (tile != 0xe214 + edge)
          return false;
      }
    }
  }
  return true;
}

// The task frees window 1 one VBlank before its tiles disappear.
// Preserve only the balloon, never a cursor, on that frame.
static bool apprenticeDismissed(void) {
  if (!apprenticeWait(7) || activeTask(apprenticePick) ||
      byte(0x02020010) != 0xff)
    return false;
  unsigned left = 0;
  while (left < 30 && (uint16_t)half(bg0 + 13 * 64 + 2 * left) != 0xe21a)
    ++left;
  unsigned right = left + 1;
  while (right < 30 && (uint16_t)half(bg0 + 13 * 64 + 2 * right) != 0xe21c)
    ++right;
  return right < 30 && apprenticeBorder(half(0x020375e2), right - left - 1);
}

static bool apprenticeMenu(void) {
  if (!apprenticeWait(7))
    return false;
  unsigned task = activeTask(apprenticePick);
  unsigned kind = half(0x020375e2), count = kind == 1 ? 3 : 2;
  unsigned pc = word(0x03000e48);
  return task && byte(0x02020010) == 0 && half(task + 20) == 1 &&
         half(task + 16) == 1 && byte(pc - 9) == 0x16 && byte(pc - 8) == 5 &&
         byte(pc - 7) == 0x80 && byte(pc - 6) == kind && !byte(pc - 5) &&
         word(0x02020014) == 0x00640f00 + 2 * count && byte(0x0203cd91) == 1 &&
         byte(0x0203cd94) == count - 1 && byte(0x0203cd92) < count &&
         apprenticeBorder(kind, byte(0x02020013));
}

// Resolve the same ROM pointers as the switch at 081a050c. The two
// alternatives are temporary heap records. The lead list instead uses
// the three earlier species decisions in the current SaveBlock2.
static bool apprenticeLabels(char *out, size_t capacity) {
  unsigned rows[3] = {0}, count = 2;
  unsigned kind = half(0x020375e2);
  switch (kind) {
  case 0: // level
    rows[0] = 0x085eaeb1;
    rows[1] = 0x085eaeb8;
    break;
  case 1: {
    unsigned save = word(0x03005d90);
    if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0xb8)
      return false;
    unsigned id = byte(save + 0xb0), selected = byte(save + 0xb2);
    if (id >= 16)
      return false;
    count = 3;
    for (unsigned i = 0; i < count; ++i) {
      unsigned slot =
          (byte(save + 0xb4 + i) >> (4 * ((selected >> i) & 1))) & 15;
      if (slot >= 10)
        return false;
      unsigned species = half(0x086109a4 + 88 * id + 2 * slot);
      if (!species || species > 411)
        return false;
      rows[i] = 0x083185c8 + 11 * species;
    }
    break;
  }
  case 2:
  case 3: {
    unsigned pair = word(0x030062f0);
    if ((pair & 3) || pair < 0x02000000 || pair > 0x0203fff8)
      return false;
    for (unsigned i = 0; i < count; ++i) {
      unsigned id = half(pair + (kind == 3 ? 4 : 0) + 2 * i);
      if (!id || id > (kind == 3 ? 354u : 411u))
        return false;
      rows[i] = kind == 3 ? 0x0831977c + 13 * id : 0x083185c8 + 11 * id;
    }
    break;
  }
  case 4: // held item
    rows[0] = 0x085ed193;
    rows[1] = 0x085ed198;
    break;
  case 6: // accept advice request
    rows[0] = 0x085eae62;
    rows[1] = 0x085eae66;
    break;
  default:
    return false;
  }
  for (unsigned i = 0; i < count; ++i) {
    if (i) {
      if (capacity < 2)
        return false;
      *out++ = '\n';
      --capacity;
    }
    if (!menuText(gameReadFrame(), rows[i], 13, out, capacity))
      return false;
    size_t length = strlen(out);
    out += length;
    capacity -= length;
  }
  return true;
}
