// BPEE script-independent field Start menu. The action array is constructed
// by the core from the player's actual progress, including optional entries.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Game.h"
#include "PartyName.h"
#include "StartReturn.h"

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }

static unsigned startTask(const GameReadPort *c) {
    if (!c || word(c, 0x030022c4) != 0x08085e5d || !byte(c, 0x03000f2c)) return 0;
    for (unsigned i = 0; i < 16; i++) {
        unsigned task = 0x03005e00 + i * 40;
        if (!byte(c, task + 4)) continue;
        unsigned fn = word(c, task);
        // The field fade has redrawn Start and its cursor but has not yet
        // switched the task back to the menu's input handler.
        bool returned =
            fn == 0x0809fa35 && !byte(c, task + 8) &&
            (selectedStartAction(c, 1) || selectedStartAction(c, 4) ||
             selectedStartAction(c, 6));
        if ((fn == 0x080af661 || returned) &&
            word(c, 0x0600f828) == 0xe2140000 &&
            word(c, 0x0600f838) == 0xe216e215)
          return 0x080af661;
        if (fn == 0x0809f9b5 || fn == 0x0809fa35) {
            // The task changes before its callback is initialized.
            if (fn == 0x0809fa35 && !byte(c, task + 8)) return 0x0809f9b5;
            return fn;
        }
    }
    return 0;
}

bool startMenuRead(StartMenuState *out, uint8_t actions[8], char trainer[32]) {
    const GameReadPort *c = gameReadFrame();
    unsigned task = startTask(c);
    if (!out || !actions || !trainer || !c || !c->advanced ||
        !emeraldCrcIsEN0(c) || (task != 0x0809fa35 && task != 0x080af661))
      return false;
    unsigned count = byte(c, 0x0203760f), cursor = byte(c, 0x0203760e);
    if (count < 5 || count > 8 || cursor >= count ||
        byte(c, 0x0203cd92) != cursor || byte(c, 0x0203cd94) != count - 1) return false;
    for (unsigned i = 0; i < count; i++)
      actions[i] = byte(c, 0x02037610 + i);
    unsigned detail = 0;
    if (actions[0] == 8) {
      static const uint8_t safari[] = {8, 0, 1, 2, 4, 6, 7};
      unsigned save = word(c, 0x03005d8c);
      if ((save & 3) || save < 0x02000000 || save > 0x0203fff8 ||
          !battleSafariMap(c->half(save + 4)) || count != sizeof safari)
        return false;
      for (unsigned i = 0; i < count; ++i)
        if (actions[i] != safari[i])
          return false;
      detail = byte(c, 0x0203a04c);
      if (!detail || detail > 30)
        return false;
    } else if (actions[1] == 12) {
      detail = pyramidStartFloor(c);
      if (!detail)
        return false;
    } else {
      // The ordinary menu, Pike and Trainer Hill can omit rows.
      // Link play and unknown layouts have other action IDs.
      for (unsigned i = 0; i < count; ++i)
        if (actions[i] > 7 || (i && actions[i] <= actions[i - 1]))
          return false;
    }
    if (actions[count-1] != 7 || !readPartyName(c, word(c, 0x03005d90), 7, trainer)) return false;
    unsigned callback = word(c, 0x03005df4);
    switch (callback) {
    case 0x0809fd75: // Safari Retire
    case 0x0809fdf5: // Pyramid Bag
      if (callback != word(c, 0x08510544 + 8 * actions[cursor]))
        return false;
      // fall through
    case 0x0809fac5: // reading buttons
    case 0x0809fbb5:
    case 0x0809fbf1:
    case 0x0809fc25: // fading to dex, party, bag
    case 0x0809fc8d:
    case 0x0809fd21:
    case 0x0809fd65: // card, options, exit
      *out = (StartMenuState){
          count, cursor, task != 0x0809fa35 || callback != 0x0809fac5, detail};
      return true;
    default:
      return false;
    }
}

bool startMenuVisible(void) {
    // Keep the scene stable through the opening frames before the cursor
    // has been created. No controls are exposed until it can receive input.
    const GameReadPort *c = gameReadFrame();
    if (startTask(c) == 0x0809f9b5)
      return true;
    // Retire hands off to the gate script one frame before its printer.
    if (c && emeraldCrcIsEN0(c) && word(c, 0x030022c4) == 0x08085e5d &&
        byte(c, 0x03000f2c) && word(c, 0x03005df4) == 0x0809fd75 &&
        word(c, 0x03000e48) == 0x082a4b6f)
      return true;
    StartMenuState state;
    char name[32];
    uint8_t actions[8];
    return startMenuRead(&state, actions, name);
}
