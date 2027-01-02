// English Emerald. The designer suspends the script after the diploma
// special. Neither completing the Dex nor receiving the award owns a frame.
#include "Game.h"
#include "EmeraldVersion.h"
#include "BagText.h"
#include "PartyName.h"

enum {
  scriptPC = 0x03000e48,
  designerWait = 0x0821871e,
  callback = 0x030022c4,
  setup = 0x08177889,
  viewer = 0x08177a09,
  task = 0x03005e00,
  opening = 0x08177a21,
  reading = 0x08177a51,
  closing = 0x08177a99,
  certificate = 0x02021fc4,
  hoenn = 0x085ee84f,
  national = 0x085ee855
};

// Read the expanded print, including the actual award selected by the
// cartridge. The National Dex unlock alone does not determine this.
static bool inscription(const GameReadPort *c, DiplomaState *s) {
  // gStringVar4 is the expanded 0x085ee85e template. Its two variable
  // runs are the player at byte 17 and the Dex after three lines of prose.
  unsigned name = certificate + 17, length = 0;
  while (length < 8 && c->byte(name + length) != 0xfc)
    length++;
  if (!length || length > 7 || !readPartyName(c, name, length, s->player))
    return false;
  unsigned body = name + length + 8, award = body + 66;
  s->national = c->byte(award) == c->byte(national);
  unsigned source = s->national ? national : hoenn;
  unsigned size = s->national ? 8 : 5;
  for (unsigned i = 0; i < size; i++)
    if (c->byte(award + i) != c->byte(source + i))
      return false;
  // Preserve the original three line breaks in the citation.
  unsigned line = body;
  size_t used = 0;
  for (int i = 0; i < 3; i++) {
    if (!menuTextUntil(c, line, award - line, s->citation + used,
                       sizeof s->citation - used, 0xfe))
      return false;
    while (line < award && c->byte(line++) != 0xfe) {
    }
    used += strlen(s->citation + used);
    if (i < 2) {
      if (used + 1 >= sizeof s->citation)
        return false;
      s->citation[used++] = '\n';
    }
  }
  return line == award &&
         menuTextUntil(c, certificate, 9, s->label, sizeof s->label, 0xfc) &&
         menuTextUntil(c, award, size + 10, s->award, sizeof s->award, 0xfe) &&
         menuText(c, award + size + 20, 11, s->issuer, sizeof s->issuer);
}

// The motel room may not have a region pack. Its designer calls a
// shared message script, then waits through two separate fanfares. The
// stack depth matters: popped return addresses persist across messages.
static bool conversation(const GameReadPort *c, DiplomaState *s) {
  unsigned pc = c->word(scriptPC), depth = c->byte(scriptPC - 8);
  // Subsequent visits call the recognition script instead of jumping
  // to it. Account for that one extra return address on both waits.
  unsigned repeat = depth && c->word(scriptPC + 4) == 0x082186e7;
  switch (pc) {
  case 0x082186d4: // lock
  case 0x08218709: // award fanfare
    if (depth)
      return false;
    break;
  case 0x08218715: // recognition
    if (depth != repeat)
      return false;
    break;
  case 0x08271330:
  case 0x08271331: // standard message and button wait
    if (depth != 2 || c->word(scriptPC + 4) != 0x082186de ||
        c->word(scriptPC + 8) != 0x08218701)
      return false;
    break;
  case 0x08272082: // fanfare before the viewer
    if (depth != 1 + repeat || c->word(scriptPC + 4 + 4 * repeat) != 0x0821871a)
      return false;
    break;
  default:
    return false;
  }
  if (!gameLocked() || regionMap() != 0x010d)
    return false;
  s->designer = true;
  s->fade = 0;
  FieldDialogue d;
  if (pc != 0x082186d4 && fieldDialogueRead(&d, s->speech, sizeof s->speech)) {
    if (d.choice != -1)
      return false;
    s->speaking = pc == 0x08271330 || pc == 0x08271331 || pc == 0x08218715;
    s->waiting = s->speaking && d.waiting;
  } else {
    // The text printer starts before its first window is copied.
    s->speech[0] = 0;
    if (pc != 0x082186d4 && c->word(0x020201b0) != certificate)
      return false;
  }
  return true;
}

bool diplomaRead(DiplomaState *out) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !out || !c->advanced || !emeraldCrcIsEN0(c))
    return false;
  unsigned cb = c->word(callback);
  DiplomaState s = {.fade = 16, .frame = c->frame};
  if (cb == 0x08085e5d) {
    if (!conversation(c, &s))
      return false;
  } else if (c->word(scriptPC) != designerWait) {
    return false;
  } else if (cb == viewer) {
    if (c->byte(task + 4) != 1)
      return false;
    unsigned fn = c->word(task);
    if (fn != opening && fn != reading && fn != closing)
      return false;
    s.fade = (c->half(0x02037fd8) >> 6) & 31;
    if (s.fade > 16 || !inscription(c, &s))
      return false;
    s.ready = fn == reading && !s.fade && !(c->half(0x030022ec) & 3);
  } else if (cb != setup && cb != 0x080861e9 && cb != 0x080860f5) {
    return false;
  }
  *out = s;
  return true;
}
