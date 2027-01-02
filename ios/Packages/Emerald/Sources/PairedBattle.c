#include "GameRead.h"
#include "EmeraldVersion.h"
#include "PairedBattle.h"
#include "RecordedBattle.h"

// BPEE rev 0. battleRead verifies the cartridge, script, controller callbacks,
// party checksums and the live identity during SwitchInDataUpdate (opcode 4d).
enum {
    battleType = 0x02022fec, sprites = 0x02020630, spriteIDs = 0x020241e4,
    actions = 0x0202421c, chosenMoves = 0x02024274, communication = 0x02024332,
    battleStruct = 0x0202449c, moveData = 0x0831c898,
    choose = 0x0803be75, orderTurn = 0x0803d2e9, beginTurn = 0x0803d6f1,
    moveTargets = 0x0c, switchSlots = 0x5c, moveSlots = 0x80,
    selectionDone = 5, usedMove = 4
};

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned bit(int id) { return id >= 0 && id < 4 ? 1u << id : 0; }
static bool sharedPlayerParty(unsigned flags) {
  return flags == BattleTrainerDouble || flags == BattleTwoTrainers ||
         flags == PikePair || flags == BattleHillPair || challengeDouble(flags);
}

// The saved target byte is just the first target of a spread move. Never
// treat an automatic target as a request for another tap. Special/scripted
// moves can still redirect. Only the controller and HP deltas establish hits.
static unsigned footprint(unsigned alive, int user, int target, int kind) {
    switch (kind) {
        case 8:  return alive & ((user & 1) ? 5u : 10u); // both opponents
        case 32: return alive & ~bit(user);              // everyone else
        case 16: return bit(user);                       // user / own side
        case 64: return 0;                               // opposing field
        default: return bit(target);
    }
}

static bool menu(PairedBattleFrame *p) {
    const BattleFrame *f = &p->battle;
    if (f->menu == BattleNoCursor) return true;
    int id = f->owner;
    if (f->menu == BattleYesNoCursor) return id == -1 || (p->controlled & bit(id));
    if (!(p->controlled & p->alive & bit(id)) || f->mainFunction != choose)
        return false;
    if (f->menu == BattleActionCursor) return true;
    if (f->moveSlot < 0 || f->moveSlot >= BattleMoves) return false;
    const BattleMove *m = &f->battlers[id].mon.moves[f->moveSlot];
    if (f->menu == BattleMoveCursor) {
      if (!f->reorder.active)
        p->preview = footprint(p->alive, id, -1, m->target);
      return true;
    }
    if (f->menu != BattleTargetCursor || (m->target != 0 && m->target != 2)) return false;
    p->selectable = p->alive;
    if (m->target != 2) p->selectable &= ~bit(id);
    if (!(p->selectable & bit(f->cursor))) return false;
    p->selectedTarget = f->cursor;
    p->preview = bit(f->cursor);
    return true;
}

static bool orders(const GameReadPort *c, PairedBattleFrame *p) {
    const BattleFrame *f = &p->battle;
    if (f->mainFunction != choose && f->mainFunction != orderTurn &&
        f->mainFunction != beginTurn) return true;
    unsigned work = c->word(battleStruct);
    if ((work & 3) || work < 0x02000000 || work > 0x02040000 - moveSlots - 4) return false;
    for (int i = 0; i < 4; ++i) {
        // All three AI choices can already be in memory while the player
        // is deciding. Only the player has a reviewable order in this fight.
        if (battleSplitSide(f->flags, 0) && !(p->controlled & bit(i)))
          continue;
        // B from the second controller reopens the first. The old move and
        // target remain in memory, but the first controller is no longer done.
        if (!(p->alive & bit(i)) || byte(c, communication+i) != selectionDone) continue;
        PairedOrder *o = &p->orders[i];
        const BattleBattler *b = &f->battlers[i];
        switch (byte(c, actions+i)) {
            case 0: {
              // A Palace attack is private until the game announces it.
              if (f->flags == BattlePalaceDouble)
                continue;
              int slot = byte(c, work + moveSlots + i);
              int move = c->half(chosenMoves + 2 * i);
              int target = byte(c, work + moveTargets + i);
              // Forced turns (e.g. Bide) don't always carry a fresh slot.
              if (!move || slot >= BattleMoves || b->mon.moves[slot].id != move)
                continue;
              if (!bit(target))
                return false;
              o->kind = PairedAttack;
              o->move = move;
              o->moveSlot = slot;
              o->target = target;
              o->aim =
                  footprint(p->alive, i, target, b->mon.moves[slot].target);
              break;
            }
            case 1: o->kind = PairedItem; break;
            case 2: {
                int slot = byte(c, work+switchSlots+i);
                const BattleParty *party = &f->parties[b->side];
                if (!battleOwnsSlot(f, i, slot) || !party->slots[slot].hp || slot == b->slot ||
                    ((p->alive & bit(i^2)) && slot == f->battlers[i^2].slot)) return false;
                o->kind = PairedSwitch;
                o->switchSlot = slot;
                break;
            }
            case 3: o->kind = PairedRun; break;
            default: break; // no ordinary order (e.g. recharge)
        }
    }
    return true;
}

static bool decode(const GameReadPort *c, PairedBattleFrame *p) {
    BattleFrame *f = &p->battle;
    if (!battleRead(f) || f->count != 4 ||
        !f->trainer || f->parties[0].count < 2 || f->parties[1].count < 2) return false;
    p->selectedTarget = p->source = p->target = -1;
    for (int i = 0; i < 4; ++i) {
        const BattleBattler *b = &f->battlers[i];
        p->orders[i] = (PairedOrder){.moveSlot = -1, .target = -1, .switchSlot = -1};
        if (battlePlayerControls(f, i)) p->controlled |= bit(i);
        if (b->absent) continue;
        if (b->mon.hp) p->alive |= bit(i);
        // One throw per trainer. Only a shared trainer launches both balls.
        if (b->command == BattleThrowMon)
            p->entering |= battleSplitSide(f->flags, b->side) ? bit(i) : 5u << b->side;
        if (b->command == BattleSwitchIn || b->command == BattleLoadMon) p->entering |= bit(i);
        if (b->command == BattleReturn || b->slot != b->partyIndex) p->recalling |= bit(i);
        if (b->command == BattleFaintAnimation) p->fainting |= bit(i);
        unsigned sprite = byte(c, spriteIDs+i);
        if (sprite < 64) {
            unsigned s = sprites+68*sprite;
            if ((byte(c, s+62) & 5) == 1 && c->word(s+28) != 0x080a6f99)
                p->sprites |= bit(i); // exclude departing trainers
        }
        bool announce = f->printerOwner == i && b->stringID == usedMove;
        if (announce || b->command == BattleAnimateMove) {
            int move = announce ? f->move : b->animation;
            if (move < 1 || move > 354 || f->attacker < 0 || f->target < 0 ||
                p->source != -1 || f->menu) return false;
            p->source = f->attacker;
            p->move = move;
            p->target = f->target;
        }
    }
    // BPEE returns from the first mandatory replacement to the same
    // fainted-mon script. The four slot records are valid but all sprites
    // stay hidden through the send-out message and start of the toss.
    p->vacantReturn = !p->alive && !p->sprites && !p->entering &&
                      f->outcome == BattleOngoing &&
                      f->mainFunction == 0x0803e019 &&
                      f->script == 0x082da81c && f->battlers[0].mon.hp == 0 &&
                      battlePlayerControls(f, 0);
    // Build coverage after all four positions have contributed to alive.
    if (p->source >= 0)
        p->aim = footprint(p->alive, p->source, p->target, byte(c, moveData+12*p->move+6));
    // Until each trainer throws, spriteIDs can still refer to trainers.
    switch (f->mainFunction) {
        case 0x0803af81: case 0x0803b121: case 0x0803b159:
        case 0x0803b181: case 0x0803b25d: case 0x0803b1dd:
            p->trainerIntro = true;
            p->sprites = 0;
            break;
        case 0x0803b315: case 0x0803b3cd: case 0x0803b4c9: case 0x0803b42d:
            p->trainerIntro = true;
            p->sprites &= 10; break;
        case 0x0803b629:
            p->trainerIntro = true;
            // Before the player's balls launch, the partner ID can still
            // alias a visible enemy sprite from earlier in the intro.
            if (f->battlers[0].controller == 0x08057459 ||
                f->battlers[0].controller == recordIdle)
              p->sprites &= 10;
            break;
    }
    if (f->menu == BattleYesNoCursor && f->script == 0x082dabf4)
      p->proposed = c->half(0x020244e2);
    // During defeat speeches Emerald reuses enemy sprite IDs for trainers.
    if (f->outcome == BattleWon &&
        (f->opponentB.partySize || f->mainFunction == 0x0803dcd9))
      p->sprites &= 5;
    if (f->flags & BattleRecorded)
      return f->menu == BattleNoCursor;
    return menu(p) && orders(c, p);
}

// Both transitions have an interval after the battle controllers retire
// and before the next live scene is usable. A previous formation, exact
// continuation and matching cartridge state are required on every tick.
unsigned pairedBattleTransfer(const PairedBattleFrame *previous) {
  if (!previous || !previous->battle.valid || !(previous->alive & 5))
    return 0;
  const BattleFrame *f = &previous->battle;
  if (!previous->proposed && f->mainFunction != 0x0803df71)
    return 0;
  const GameReadPort *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) ||
      c->word(battleType) != f->flags || c->word(0x02024068) ||
      c->word(0x03005d04) != f->mainFunction)
    return 0;
  unsigned ticks = c->frame - f->frame;
  unsigned cb = c->word(0x030022c4), script = c->word(0x02024214);
  if (f->mainFunction == 0x0803df71) {
    unsigned leave = f->flags == BattleStevenTeam ? 0x081639ad : 0x080b1919;
    if (ticks > 16 || f->outcome != BattleWon ||
        byte(c, 0x0202433a) != BattleWon || script != 0x082da96c ||
        (cb != 0x080861cd && cb != 0x080860f5) ||
        c->word(0x030022c0) != 0x08085e05 || c->word(0x030022c8) != leave ||
        !byte(c, 0x03000f2c) || byte(c, 0x030026f8) > 3)
      return 0;
    return ticks;
  }
  // The paired prompt belongs to the battle, so LearnMove doesn't
  // have an earlier panel to keep while Summary builds its fifth row.
  if (ticks > 48 || f->mainFunction != 0x0803e019 || f->script != 0x082dabf4 ||
      f->menu != BattleYesNoCursor || f->cursor != 0 || script != f->script ||
      c->half(0x020244e2) != (unsigned)previous->proposed)
    return 0;
  unsigned step = byte(c, 0x02024493);
  if (cb == 0x08038421 && step == 2 && c->half(0x02037fd8) >> 11 == 16)
    return ticks;
  if (cb != 0x081bfae5 || step != 3)
    return 0;
  unsigned p = c->word(0x0203cf1c);
  if (p < 0x02000000 || p > 0x0203be00 || (p & 3) || c->word(p) != 0x020244ec ||
      c->word(p + 4) != 0x080a92f9 || byte(c, p + 0x40bc) != 3 ||
      c->half(p + 0x40c4) != (unsigned)previous->proposed)
    return 0;
  return ticks;
}

bool pairedBattleRead(PairedBattleFrame *out) {
    if (!out) return false;
    *out = (PairedBattleFrame){0};
    const GameReadPort *c = gameReadFrame();
    if (!c || !c->advanced) return false;
    unsigned flags = c->word(battleType);
    if (!sharedPlayerParty(flags) && !battleSplitSide(flags, 0) &&
        flags != BattlePalaceDouble &&
        (!(flags & 1) || recordVenue(flags).row < 0))
      return false;
    if (decode(c, out)) return true;
    *out = (PairedBattleFrame){0};
    return false;
}

bool pairedReplacementRead(PairedReplacement *out) {
    if (!out) return false;
    *out = (PairedReplacement){0};
    const GameReadPort *c = gameReadFrame();
    enum {
        menuState = 0x0203cec4, actionCursor = 0x0203cd92, task = 0x03005e00,
        controller = 0x03005d60, bufferA = 0x02023064, execution = 0x02024068
    };
    // The Space Center uses a different, interleaved party screen (0x21).
    // Its row numbers aren't party indices. Leave the whole screen to Emerald.
    if (!c || !c->advanced || !sharedPlayerParty(c->word(battleType)) ||
        (c->word(battleType) == BattleHillPair &&
         !battleHillMenu(c, BattleHillPair)) ||
        (c->word(battleType) == PikePair && !pikePairRequest(c)) ||
        c->word(0x030022c4) != 0x081b01b1 || byte(c, 0x0202406c) != 4 ||
        c->word(menuState + 4) != 0x08059d41 ||
        byte(c, menuState + 12) != 0x11 || !byte(c, task + 4) ||
        c->word(task) != 0x081b3731 || (byte(c, 0x02037fdb) & 128))
      return false;
    uint32_t crc = c->crc32;
    if (!emeraldCrc32IsEN0(crc) || !emeraldHeaderIsBPEE0(c)) return false;
    unsigned flags = c->word(battleType);
    if (challengeDouble(flags)) {
      unsigned save = c->word(0x03005d8c);
      if (save < 0x02000000 || save > 0x02040000 - 6 || (save & 3) ||
          !challengeRoster(c, flags, c->half(save + 4), c->half(0x02038bca),
                           c->byte(0x020244e9)))
        return false;
    }
    unsigned mask = c->word(execution);
    if (mask != 1 && mask != 4) return false;
    int id = mask == 1 ? 0 : 2;
    unsigned packet = bufferA + 512*id;
    if (c->word(controller+4*id) != 0x08059829 ||
        byte(c, packet) != BattleChooseParty || byte(c, packet+1) != 1) return false;
    unsigned p = c->word(menuState);
    unsigned row = byte(c, menuState+13), count = byte(c, 0x020244e9);
    unsigned cursor = byte(c, actionCursor);
    if (p < 0x02000000 || p > 0x0203ffe8 || (p & 3) || row >= count || count > BattleSlots ||
        cursor >= 3 || byte(c, actionCursor+2) != 2 || byte(c, p+23) != 3 ||
        byte(c, p+15) != 11 || byte(c, p+16) != 0 || byte(c, p+17) != 2) return false;
    *out = (PairedReplacement){c->frame, id, row, cursor};
    return true;
}
