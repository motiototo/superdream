#include "BattleReader.h"
#include "EmeraldVersion.h"
#include "RecordedBattle.h"
#include "GameRead.h"
#include "SlateportTent.h"
#include <string.h>

typedef const GameReadPort Core;

// English Emerald revision 0. The GBA core caches its cartridge CRC at load.
// All addresses below are bus addresses, independent of savestate layout.
enum {
    callback2 = 0x030022c4, battleMain = 0x03005d04, controllers = 0x03005d60,
    selection = 0x03005d74, printer = 0x020201b0, displayed = 0x02022e2c,
    battleType = 0x02022fec, bufferA = 0x02023064, execution = 0x02024068,
    battlerCount = 0x0202406c, partyIndexes = 0x0202406e, positions = 0x02024076,
    battleMons = 0x02024084, currentMove = 0x020241ea, attacker = 0x0202420b,
    target = 0x0202420c, absent = 0x02024210, critical = 0x02024211,
    scriptPC = 0x02024214, moveResult = 0x0202427c, hitMarker = 0x02024280,
    sideStatuses = 0x0202428e, statuses3 = 0x020242ac, pauseCounter = 0x0202432c,
    communication = 0x02024332, outcome = 0x0202433a, levelStep = 0x02024492,
    learnStep = 0x02024493, pendingMove = 0x020244e2,
    battleStruct = 0x0202449c, battleResources = 0x020244a8,
    actions = 0x020244ac, moves = 0x020244b0, monForms = 0x020244e4, playerCount = 0x020244e9,
    playerParty = 0x020244ec, enemyParty = 0x02024744,
    trainerA = 0x02038bca, trainerB = 0x02038bcc, partnerID = 0x02038bce,
    frontierTrainers = 0x085d5acc, facilityPortraits = 0x0831f578, facilityClasses = 0x0831f5ca,
    femaleFacilities = 0x085dcefa,
    stevenParty = 0x085dd6d0, stevenTrainer = 804, stevenPartner = 3075,
    classNames = 0x0830fcd4, trainers = 0x08310030, speciesNames = 0x083185c8,
    moveNames = 0x0831977c, moveData = 0x0831c898, nationalDex = 0x0831dc82,
    usedMoveString = 4, moveDamage = 0x020241f0, spriteData = 0x020244d0
};
static unsigned byte(Core *c, unsigned a) { return c->byte(a); }
static unsigned half(Core *c, unsigned a) { return c->half(a); }
static unsigned word(Core *c, unsigned a) { return c->word(a); }
// Battle scripts and controller payloads are packed, unlike busRead16.
static int packed16(Core *c, unsigned a) { return byte(c, a) | (byte(c, a+1) << 8); }

static bool glyph(unsigned code, char *out, size_t capacity, size_t *used) {
    static const char *const symbols[256] = {
        [0]=" ", [0x1b]="É", [0x2d]="&", [0x2e]="+", [0x35]="=", [0x36]=";",
        [0x51]="¿", [0x52]="¡", [0x53]="PK", [0x54]="MN", [0x5b]="%",
        [0x5c]="(", [0x5d]=")", [0x68]="â", [0x6f]="í",
        [0x79]="↑", [0x7a]="↓", [0x7b]="←", [0x7c]="→",
        [0xab]="!", [0xac]="?", [0xad]=".", [0xae]="-", [0xaf]="·",
        [0xb0]="…", [0xb1]="“", [0xb2]="”", [0xb3]="‘", [0xb4]="’",
        [0xb5]="♂", [0xb6]="♀", [0xb7]="₽", [0xb8]=",", [0xb9]="×",
        [0xba]="/", [0xef]="▶", [0xf0]=":", [0xf1]="Ä", [0xf2]="Ö",
        [0xf3]="Ü", [0xf4]="ä", [0xf5]="ö", [0xf6]="ü", [0xfe]="\n"
    };
    char ascii[2] = {0};
    if (code >= 0xbb && code <= 0xd4) ascii[0] = 'A' + code - 0xbb;
    if (code >= 0xd5 && code <= 0xee) ascii[0] = 'a' + code - 0xd5;
    if (code >= 0xa1 && code <= 0xaa) ascii[0] = '0' + code - 0xa1;
    const char *s = ascii[0] ? ascii : symbols[code];
    if (!s) return false;
    size_t n = strlen(s);
    if (*used + n >= capacity) return false;
    memcpy(out + *used, s, n);
    *used += n;
    return true;
}

static bool label(Core *c, unsigned p, int length, char *out, size_t capacity) {
    size_t used = 0;
    for (int i = 0; i < length; ++i) {
        unsigned code = byte(c, p+i);
        if (code == 0xff) {
            out[used] = 0;
            return used != 0;
        }
        if (code == 0xfe && p != displayed) return false;
        if (!glyph(code, out, capacity, &used)) return false;
    }
    out[used] = 0;
    return length == 10; // full-length party nicknames omit the terminator
}

static bool species(Core *c, BattleMon *m) {
    int id = m->species;
    if (id < 1 || id > 411 || (id > 251 && id < 277)) return false;
    m->national = half(c, nationalDex + 2*(id-1));
    return m->national && m->national <= 386 &&
           label(c, speciesNames + 11*id, 11, m->name, sizeof(m->name));
}

static bool moveInfo(Core *c, BattleMove *move, int id, int pp, int ups) {
    if (!id) return pp == 0;
    if (id > 354) return false;
    unsigned p = moveData + 12*id;
    int base = byte(c, p+4);
    move->id = id;
    move->pp = pp;
    move->maxPP = base + base * (ups & 3) / 5;
    move->effect = byte(c, p);
    move->power = byte(c, p+1);
    move->type = byte(c, p+2);
    move->accuracy = byte(c, p+3);
    move->target = byte(c, p+6);
    return pp <= move->maxPP && label(c, moveNames + 13*id, 13, move->name, sizeof(move->name));
}

bool battleReadMove(int id, BattleMove *out) {
  if (!out)
    return false;
  *out = (BattleMove){0};
  Core *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) || id < 1 || id > 354 ||
      word(c, callback2) != 0x08038421)
    return false;
  BattleMove move = {0};
  if (!moveInfo(c, &move, id, 0, 0))
    return false;
  *out = move;
  return true;
}

static bool validMon(const BattleMon *m) {
    return m->level >= 1 && m->level <= 100 && m->maxHP && m->maxHP <= 714 &&
           m->hp <= m->maxHP && m->status < 0x1000 && m->moves[0].id;
}

static uint16_t recordSum(const uint32_t data[12]) {
    unsigned sum = 0;
    for (int i = 0; i < 12; ++i) sum += (data[i] & 0xffff) + (data[i] >> 16);
    return (uint16_t)sum;
}

// mGBA can stop on VBlank *inside* either of Emerald's in-place record
// loops. Only use a split record when the running instruction, base (r3),
// next word (r2) and checksum agree. r15 is ahead by one Thumb instruction.
static bool interruptedRecord(Core *c, unsigned p, uint32_t data[12], uint32_t key) {
    uint32_t pc, base, next;
    if (!c->reg("pc", &pc) ||
        !c->reg("r3", &base) || !c->reg("r2", &next) ||
        base != p || next < p+32 || next > p+80 || (next & 3)) return false;
    // At the IRQ vector r0...r3 are still the interrupted code's registers.
    // LR_irq is the next instruction + 4, versus Thumb r15's + 2.
    if (pc == 0x1c) {
      unsigned flags = word(c, battleType);
      if (flags != BattleArenaSingle && !battleSplitSide(flags, 0) &&
          !challengeDouble(flags) && flags != BattleDomeSingle &&
          flags != SlateportTentSingle && flags != BattleTowerSingle &&
          recordVenue(flags).row < 0 && flags != BattleTwoTrainers &&
          flags != PikePair && flags != PikeWild && !pyramidBattle(flags) &&
          !palaceBattle(flags))
        return false;
      uint32_t lr;
      if (!c->reg("lr", &lr))
        return false;
      pc = lr - 2;
    }
    bool packing = pc >= 0x0806a234 && pc <= 0x0806a246;
    if (!packing && !(pc >= 0x0806a258 && pc <= 0x0806a26a)) return false;
    unsigned split = (next - p - 32) / 4;
    for (unsigned i = 0; i < 12; ++i)
        if ((i < split) != packing) data[i] ^= key;
    // The two halves of the per-word update have separate stores.
    unsigned firstStore = packing ? 0x0806a238 : 0x0806a25c;
    if (split < 12 && pc >= firstStore+4 && pc <= firstStore+8)
        data[split] ^= packing ? word(c, p) : word(c, p+4);
    return recordSum(data) == half(c, p+28);
}

// VBlank can interrupt MonGainEVs after SetBoxMonData stores an EV but
// before it stores the new checksum. Verify the *old* sum using the
// caller's saved gain and stat. The changed byte isn't part of BattleMon.
static bool awardingEV(Core *c, unsigned p, unsigned evs, uint16_t sum) {
    uint32_t pc, sp;
    // A single-trainer battle can hit the same VBlank during the
    // experience script. Require its live script and controller as well.
    bool solo = word(c, battleType) == 0x0c &&
                word(c, battleMain) == 0x0803e019 &&
                word(c, scriptPC) == 0x082da7ca && word(c, execution) == 1 &&
                word(c, controllers) == 0x08057505;
    if (p >= enemyParty ||
        (!solo && !battleSplitSide(word(c, battleType), 1)) ||
        !c->reg("pc", &pc) || !c->reg("sp", &sp) || (sp & 3) ||
        sp < 0x03000000 || sp > 0x03008000 - 112)
      return false;
    // Locate GetBoxMonChecksum's frame, including its two nested helpers.
    if (pc >= 0x082e7bf0 && pc <= 0x082e7c94) sp += 20; // personality % 24
    else if (pc >= 0x0806a274 && pc <= 0x0806a514) sp += 16; // GetSubstruct
    else if (pc < 0x08068c80 || pc > 0x08068d02) return false;
    // Check saved r7 (record) and the returns through SetBoxMonData,
    // SetMonData, MonGainEVs and the experience script command.
    if (word(c, sp+16) != p || word(c, sp+20) != 0x0806b3e5 ||
        word(c, sp+52) != 0x0806ad97 || word(c, sp+56) != 0x0806dc6d ||
        word(c, sp+88) != 0x0804a825) return false;
    unsigned gain = word(c, sp+36), stat = word(c, sp+44); // saved r4, r6
    if (stat >= 6 || !gain || gain > 12 || word(c, sp+4) != sp+60+stat ||
        byte(c, evs+stat) != byte(c, sp+60+stat) || byte(c, evs+stat) < gain) return false;
    return (uint16_t)(sum - (gain << (8*(stat & 1)))) == half(c, p+28);
}

static bool partyMon(Core *c, unsigned p, BattleMon *m) {
    // The boxed record contains four shuffled 12-byte blocks. Unpack into
    // local words only. Check the entire record, including the unused blocks.
    static const char order[24][5] = {
        "GAEM","GAME","GEAM","GEMA","GMAE","GMEA",
        "AGEM","AGME","AEGM","AEMG","AMGE","AMEG",
        "EGAM","EGMA","EAGM","EAMG","EMGA","EMAG",
        "MGAE","MGEA","MAGE","MAEG","MEGA","MEAG"
    };
    m->personality = word(c, p);
    m->trainerID = word(c, p+4);
    const char *blocks = order[m->personality % 24];
    uint32_t data[12], key = m->personality ^ m->trainerID;
    for (int i = 0; i < 12; ++i) data[i] = word(c, p+32+4*i) ^ key;
    // VBlank can interrupt GetMonData with its record already unpacked.
    unsigned expected = half(c, p+28);
    if (recordSum(data) != expected) {
        for (int i = 0; i < 12; ++i) data[i] ^= key;
        uint16_t sum = recordSum(data);
        if (sum != expected && !awardingEV(c, p, p+32+12*(unsigned)(strchr(blocks, 'E')-blocks), sum)) {
            for (int i = 0; i < 12; ++i) data[i] ^= key;
            if (!interruptedRecord(c, p, data, key)) return false;
        }
    }
    const uint32_t *growth = data + 3*(strchr(blocks, 'G') - blocks);
    const uint32_t *attacks = data + 3*(strchr(blocks, 'A') - blocks);
    m->species = growth[0] & 0xffff;
    m->item = growth[0] >> 16;
    m->experience = growth[1];
    m->status = word(c, p+80);
    m->level = byte(c, p+84);
    m->hp = half(c, p+86);
    m->maxHP = half(c, p+88);
    for (int i = 0; i < BattleMoves; ++i) {
        int id = (attacks[i/2] >> (16*(i%2))) & 0xffff;
        int pp = (attacks[2] >> (8*i)) & 0xff;
        if (!moveInfo(c, &m->moves[i], id, pp, growth[2] >> (2*i))) return false;
    }
    return validMon(m) && species(c, m) && label(c, p+8, 10, m->nickname, sizeof(m->nickname));
}

bool slateportMemberSpecies(const GameReadPort *c, unsigned mon, unsigned *id) {
  BattleMon entry = {0};
  if ((byte(c, mon + 19) & 7) != 2 || !partyMon(c, mon, &entry))
    return false;
  *id = entry.species;
  return true;
}

static bool partySlot(Core *c, unsigned base, unsigned slot, BattleMon *out) {
  if (!out || !c || !emeraldCrcIsEN0(c) || slot >= BattleSlots)
    return false;
  unsigned p = base + 100 * slot;
  *out = (BattleMon){0};
  return (byte(c, p + 19) & 7) == 2 && partyMon(c, p, out);
}

// The route and the moving encounter are still colocated until the
// battle returns to the field. Its species is chosen by the live save.
unsigned roamingOpponent(const GameReadPort *c) {
  if (!c || !c->advanced || !emeraldCrcIsEN0(c))
    return 0;
  unsigned save = c->word(0x03005d8c);
  if (save < 0x02000000 || save > 0x02040000 - 0x31f0 || (save & 3))
    return 0;
  unsigned map = c->half(save + 4);
  if ((map & 255) || map < 0x1000 || map > 0x3100 ||
      c->half(0x0203bc86) != map || !c->byte(save + 0x31ef))
    return 0;
  unsigned id = c->half(save + 0x31e4);
  // The roster is populated before the pan, earlier than the live battler.
  // Require the actual opponent, including identity, to match the save.
  BattleMon opponent;
  if (!partySlot(c, enemyParty, 0, &opponent) || opponent.species != id ||
      opponent.personality != c->word(save + 0x31e0) ||
      opponent.level != c->byte(save + 0x31e8))
    return 0;
  return id;
}

// Before the battle callback is live, Steven's preview still reads the
// same party. VBlank can interrupt GetMonData partway through a record.
bool battleReadPartySlot(unsigned slot, BattleMon *out) {
  return partySlot(gameReadFrame(), playerParty, slot, out);
}

// The field pan can still have the previous opponent in memory. Only
// consult the party indices after the battle callback takes ownership.
// A hint for warming assets, never an input to presentation or battleRead.
bool battleLeadHint(unsigned side, BattleMon *out) {
  Core *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) || side >= 2 ||
      word(c, callback2) != 0x08038421 || byte(c, battlerCount) != 2)
    return false;
  unsigned slot = half(c, partyIndexes + 2 * side);
  return partySlot(c, side ? enemyParty : playerParty, slot, out) && out->hp > 0;
}

unsigned battleCaughtSpecies(Core *c) {
  if (!c || !emeraldCrcIsEN0(c) || byte(c, battlerCount) != 2)
    return 0;
  unsigned foe = battleMons + 88;
  if (!(word(c, foe + 80) & (1u << 21)))
    return half(c, foe);
  BattleMon wild = {0};
  if ((byte(c, enemyParty + 19) & 7) != 2 || !partyMon(c, enemyParty, &wild) ||
      wild.personality != word(c, foe + 72) ||
      wild.trainerID != word(c, foe + 84))
    return 0;
  return wild.species;
}

static bool trainer(Core *c, int id, BattleTrainer *t) {
    t->id = id;
    if (t->id <= 0 || t->id >= 855) return false;
    unsigned p = trainers + 40*t->id;
    t->trainerClass = byte(c, p+1);
    t->female = (byte(c, p+2) & 0x80) != 0;
    t->portrait = byte(c, p+3);
    t->partySize = byte(c, p+32);
    return t->trainerClass <= 65 && t->partySize >= 1 && t->partySize <= BattleSlots &&
           label(c, p+4, 12, t->name, sizeof(t->name)) &&
           label(c, classNames + 13*t->trainerClass, 13, t->className, sizeof(t->className));
}

// BPEE Frontier IDs index a separate array of 52-byte facility records.
// Each record points to a pool. Read the instantiated party below,
// checking empty slots separately for each trainer in a Pike pair.
static bool facilityTrainer(Core *c, unsigned table, unsigned id, int size,
                            BattleTrainer *t);

// BPEE uses the same sentinel for each Brain. Only the identity comes
// from the standard trainer table. Both symbol rounds use the live team.
static bool facilityLeader(Core *c, BattleFrame *f, unsigned record,
                           unsigned count) {
  if (!trainer(c, record, &f->opponent))
    return false;
  f->opponent.id = 1022;
  f->opponent.partySize = count;
  return true;
}

static bool facilityOpponent(Core *c, BattleFrame *f, unsigned count) {
  unsigned id = half(c, trainerA);
  unsigned table = frontierTrainers;
  if (f->flags == PyramidSingle) {
    if (!pyramidRoster(c, f->flags, f->origin, word(c, 0x03000e48)))
      return false;
    return id == PyramidKing ? facilityLeader(c, f, PyramidKingTrainer, count)
                             : facilityTrainer(c, table, id, 1, &f->opponent);
  }
  if (challengeDouble(f->flags) || f->flags == BattleTowerMulti ||
      f->flags == BattleDomeSingle ||
      (f->flags == BattleFactorySingle && f->origin == BattleFactoryRoom)) {
    if (!challengeRoster(c, f->flags, f->origin, id, count))
      return false;
    if (id == 1022)
      return facilityLeader(c, f, f->origin == BattleDomeRoom ? 806 : 809,
                            count);
    if (f->flags == BattleTowerMulti &&
        (!facilityTrainer(c, table, half(c, trainerB), 2, &f->opponentB) ||
         !facilityTrainer(c, table, half(c, partnerID), 2, &f->partner)))
      return false;
    return facilityTrainer(
        c, table, id, f->flags == BattleTowerMulti ? 2 : count, &f->opponent);
  } else if (f->flags == SlateportTentSingle) {
    if (!slateportBattle(c, f->flags, f->origin, id, count))
      return false;
    table = SlateportTentTrainers;
  } else if (f->flags == BattleArenaSingle) {
    if (!battleArenaRoster(f->flags, f->origin, id, count))
      return false;
    if (id == 1022)
      return facilityLeader(c, f, 808, count);
  } else if (palaceBattle(f->flags)) {
    if (!palaceRoster(f->flags, f->origin, id, count,
                      word(c, FacilityTrainerPool)))
      return false;
    if (id == PalaceMaven)
      return facilityLeader(c, f, PalaceMavenTrainer, count);
  } else if (f->origin == PikeRoom) {
    unsigned second = half(c, trainerB);
    if (!pikeRoster(c, f->flags, f->origin, word(c, 0x03000e48)))
      return false;
    if (id == PikeQueen)
      return facilityLeader(c, f, PikeQueenTrainer, count);
    if (f->flags == PikePair)
      return facilityTrainer(c, table, id, 1, &f->opponent) &&
             facilityTrainer(c, table, second, 1, &f->opponentB);
  } else {
    if (!battleTowerRoster(f->flags, f->origin, id, count))
      return false;
    if (id == 1022)
      return facilityLeader(c, f, 805, count);
  }
  if (f->origin == FallarborRing) {
    // The facility selector publishes both pointers. Never interpret a
    // stale Frontier opponent as a local challenger.
    table = word(c, 0x0203bc88);
    if (table != FallarborTrainers || word(c, 0x0203bc8c) != FallarborPool)
      return false;
  }
  if (f->origin == VerdanturfCourt)
    table = VerdanturfTrainers;
  return facilityTrainer(c, table, id, 3, &f->opponent);
}

static bool facilityTrainer(Core *c, unsigned table, unsigned id, int size,
                            BattleTrainer *t) {
  unsigned record = table + 52 * id;
  unsigned facility = byte(c, record);
  if (facility >= 82)
    return false;
  t->id = id;
  t->partySize = size;
  t->portrait = byte(c, facilityPortraits + facility);
  t->trainerClass = byte(c, facilityClasses + facility);
  for (int i = 0; i < 20; ++i)
    if (byte(c, femaleFacilities + i) == facility) {
      t->female = true;
      break;
    }
  return t->trainerClass <= 65 && t->portrait <= 92 &&
         label(c, record + 4, 8, t->name, sizeof(t->name)) &&
         label(c, classNames + 13 * t->trainerClass, 13, t->className,
               sizeof(t->className));
}

#include "TrainerHillBattle.h"

static bool parties(Core *c, BattleFrame *f) {
  int size = (f->flags & BattleRecorded) ? recordVenue(f->flags).size
                                         : byte(c, playerCount);
  if (!size || size > BattleSlots)
    return false;
  unsigned hill[2] = {0};
  bool multi = (f->flags & ~BattleRecorded) == BattleTowerMulti;
  if (f->flags & BattleRecorded) {
    unsigned id = half(c, trainerA);
    if (multi && (!facilityTrainer(c, frontierTrainers, half(c, trainerB), size,
                                   &f->opponentB) ||
                  !facilityTrainer(c, frontierTrainers, half(c, partnerID),
                                   size, &f->partner)))
      return false;
    if (id == 1022) {
      // The five facility Brains occupy consecutive ROM trainer records.
      if (!trainer(c, 805 + recordVenue(f->flags).row, &f->opponent))
        return false;
      f->opponent.id = id;
      f->opponent.partySize = size;
    } else if (!facilityTrainer(c, frontierTrainers, id, size, &f->opponent))
      return false;
  } else if (f->flags == BattleHillSingle || f->flags == BattleHillPair) {
    unsigned save = word(c, 0x03005d8c);
    if (!hillTrainer(c, save, half(c, trainerA), &f->opponent, hill))
      return false;
    if (f->flags == BattleHillPair &&
        (!hillTrainer(c, save, half(c, trainerB), &f->opponentB, hill + 1) ||
         f->opponent.id == f->opponentB.id))
      return false;
  } else if (f->flags == BattleTowerSingle || f->flags == BattleArenaSingle ||
             f->flags == BattleTowerMulti || f->flags == BattleDomeSingle ||
             challengeDouble(f->flags) || f->flags == SlateportTentSingle ||
             f->flags == PikePair || f->flags == PyramidSingle ||
             palaceBattle(f->flags)) {
    if (!facilityOpponent(c, f, size))
      return false;
  } else if (f->trainer && !trainer(c, half(c, trainerA), &f->opponent))
    return false;
  bool split = battleSplitSide(f->flags, 1);
  if (split && !hill[0] && f->flags != PikePair && !multi &&
      (!trainer(c, half(c, trainerB), &f->opponentB) ||
       f->opponent.id == f->opponentB.id ||
       f->opponent.partySize > BattleSlots / 2 ||
       f->opponentB.partySize > BattleSlots / 2))
    return false;
  if (f->flags == BattleStevenTeam) {
    // Space Center 2F. The special partner reuses Steven's trainer
    // identity, but has a separate three-member party in the ROM.
    if (f->origin != 0x0a0e || size != BattleSlots || f->opponent.id != 734 ||
        f->opponentB.id != 514 || half(c, partnerID) != stevenPartner ||
        !trainer(c, stevenTrainer, &f->partner))
      return false;
    f->partner.id = stevenPartner;
    f->partner.partySize = BattleSlots / 2;
  }
    // The cartridge reports only the local pair, or three after Summary
    // recounts the interleaved menu. Check all four actual records below.
    if (multi)
      size = 2 + f->partner.partySize;
    int foes = f->trainer ? f->opponent.partySize + f->opponentB.partySize : 1;
    for (int side = 0; side < BattleSides; ++side) {
        BattleParty *party = &f->parties[side];
        party->count = side == 0 ? size : foes;
        party->conditions = half(c, sideStatuses + 2*side);
        unsigned p = side == 0 ? playerParty : enemyParty;
        for (int i = 0; i < BattleSlots; ++i, p += 100) {
            const BattleTrainer *owner = NULL;
            int slot = i;
            if (side == 1 && split) {
                owner = i < BattleSlots/2 ? &f->opponent : &f->opponentB;
                slot %= BattleSlots/2;
            }
            // Tower partners start at slot 3. Both trainers field two,
            // leaving the third record of each half empty.
            int slots = owner ? owner->partySize : party->count;
            if (!side && multi) {
              slot %= BattleSlots / 2;
              slots = 2;
            }
            unsigned flags = byte(c, p+19) & 7;
            if (slot >= slots) {
              if (flags)
                return false;
              continue;
            }
            BattleMon *m = &party->slots[i];
            if (flags != 2 || !partyMon(c, p, m)) return false;
            if (!side && f->flags == BattleStevenTeam && i >= BattleSlots / 2) {
              unsigned entry = stevenParty + 20 * (i - BattleSlots / 2);
              if (half(c, entry) != (unsigned)m->species ||
                  byte(c, entry + 3) != (unsigned)m->level)
                return false;
            }
            if (side == 1 && hill[0]) {
              const BattleTrainer *t = owner ? owner : &f->opponent;
              if (!hillMember(c, hill[i / 3], t->id, slot, m->species))
                return false;
            } else if (owner && f->flags != PikePair && !multi) {
              // Match each half to its own ROM roster. Custom moves add
              // four halfwords after the common level/species fields.
              unsigned tr = trainers + 40 * owner->id;
              unsigned stride = (byte(c, tr) & 1) ? 16 : 8;
              unsigned entry = word(c, tr + 36) + stride * slot;
              if (half(c, entry + 2) != (unsigned)m->level ||
                  half(c, entry + 4) != (unsigned)m->species)
                return false;
            }
        }
    }
    return true;
}

static unsigned spriteRecord(Core *c, unsigned data, int id) {
  if (data < 0x02000000 || data > 0x0203fff0 || (data & 3))
    return 0;
  unsigned info = word(c, data);
  if (info < 0x02000000 || info > 0x0203fff0 || (info & 3))
    return 0;
  return info + 4 * id;
}

// Transform writes the new battle stats before its sprite swap. During
// that interval the original body still owns the move. After fainting the
// volatile flag clears first, but the valid transformed sprite remains.
static bool copiedBody(Core *c, const BattleFrame *f, int id,
                       unsigned ownerSpecies, BattleBattler *b) {
  unsigned data = word(c, spriteData);
  unsigned body = b->mon.species, graphic;
  if (!data && f->outcome && !f->executing &&
      (f->mainFunction == 0x0803de41 || f->mainFunction == 0x0803deb5 ||
       f->mainFunction == 0x0803df71)) {
    // During the exit fade the cartridge has freed the sprite table.
    // Still require the copied body to match a member of either roster.
    graphic = 0;
    for (int side = 0; side < BattleSides; ++side)
      for (int i = 0; i < BattleSlots; ++i)
        if (f->parties[side].slots[i].species == body)
          graphic = body;
    if (!graphic)
      return false;
  } else {
    unsigned record = spriteRecord(c, data, id);
    if (!record)
      return false;
    graphic = half(c, record + 2);
  }
  if (!body || body > 411 || (body > 251 && body < 277) ||
      (graphic && graphic != body))
    return false;
  if (!(b->status2 & (1u << 21)) &&
      (graphic != body || half(c, battleMons + 88 * id + 40)))
    return false;
  b->copiedSpecies = graphic;
  b->mon.species = ownerSpecies;
  return true;
}

static bool battler(Core *c, BattleFrame *f, int id) {
    BattleBattler *b = &f->battlers[id];
    b->position = byte(c, positions+id);
    if (b->position != id) return false; // link permutations aren't supported
    b->side = b->position & 1;
    b->absent = (byte(c, absent) & (1u << id)) != 0;
    b->partyIndex = half(c, partyIndexes+2*id);
    const BattleParty *party = &f->parties[b->side];
    if (!battleOwnsSlot(f, id, b->partyIndex)) return false;

    unsigned p = battleMons + 88*id;
    BattleMon *m = &b->mon;
    m->personality = word(c, p+72);
    m->trainerID = word(c, p+84);
    m->species = half(c, p);
    m->status = word(c, p+76);
    b->status2 = word(c, p+80);
    b->status3 = word(c, statuses3+4*id);
    // HP protection begins before the doll lands and outlasts its
    // breaking animation. The sprite also steps aside for the user's move.
    if (b->status2 & (1u << 24)) {
      unsigned record = spriteRecord(c, word(c, spriteData), id);
      b->substituteShown = record && (byte(c, record) & 0x0c) == 0x04;
    }
    // GetSwitchedMonData writes the index before SwitchInDataUpdate commits
    // the record. Resolve the old identity until that copy really changes.
    b->slot = -1;
    for (int i = 0; i < BattleSlots; ++i) {
        if (!battleOwnsSlot(f, id, i)) continue;
        const BattleMon *member = &party->slots[i];
        if (member->personality == m->personality && member->trainerID == m->trainerID) {
          if (b->slot != -1 || (member->species != m->species &&
                                !copiedBody(c, f, id, member->species, b)))
            return false;
          b->slot = i;
        }
    }
    if (b->slot < 0 || (b->slot != b->partyIndex && f->opcode != 0x4d)) return false;
    const BattleMon *member = &party->slots[b->slot];
    m->national = member->national;
    memcpy(m->name, member->name, sizeof(m->name));
    memcpy(m->nickname, member->nickname, sizeof(m->nickname));
    m->experience = word(c, p+68);
    m->level = byte(c, p+42);
    m->hp = half(c, p+40);
    m->maxHP = half(c, p+44);
    m->item = half(c, p+46);
    b->ability = byte(c, p+32);
    b->type1 = byte(c, p+33);
    b->type2 = byte(c, p+34);
    // Forecast updates both types before the transformation animation
    // swaps the sprite. Other weather setters and Cloud Nine can also
    // leave the battlefield weather different from the current form.
    if (m->national == 351) b->visualForm = byte(c, monForms + id);
    for (int i = 0; i < 8; ++i) {
        b->stages[i] = byte(c, p+24+i);
        if (b->stages[i] > 12) return false;
    }
    unsigned ups = byte(c, p+59);
    for (int i = 0; i < BattleMoves; ++i) {
        int move = half(c, p+12+2*i), pp = byte(c, p+36+i);
        if (!moveInfo(c, &m->moves[i], move, pp, ups >> (2*i))) return false;
    }
    return validMon(m) && b->ability <= 77 && b->type1 <= 17 && b->type2 <= 17;
}

// The bar runs ahead of the record: HP is only stored once it has stopped.
// Below 48 HP it moves in 1/256 steps, and the printed number rounds up.
static int shownHP(Core *c, int id) {
    unsigned data = word(c, spriteData);
    if (data < 0x02000000 || data > 0x0203fff0 || (data & 3)) return -1;
    unsigned bars = word(c, data+12);
    if (bars < 0x02000000 || bars > 0x0203ffb0 || (bars & 3)) return -1;
    bars += 20*id;
    int most = (int)word(c, bars+4), from = (int)word(c, bars+8), now = (int)word(c, bars+16);
    if (most < 1 || most > 714 || from < 0 || from > most) return -1;
    if (now == -32768) return from;
    if (now <= 0) return 0;
    if (most < 48) now = (int)(((unsigned)now + 255) >> 8);
    return now < 0 ? 0 : now > most ? most : now;
}

// healthBoxesData, 12 bytes per battler. Bit 7 of the first byte is set when
// the rare-colour check starts and bit 0 of the next when its stars are done.
// The controller clears both together. An ordinary battler sets both at once.
static bool sparkling(Core *c, int id) {
  unsigned data = word(c, spriteData);
  if (data < 0x02000000 || data > 0x0203fff0 || (data & 3))
    return false;
  unsigned boxes = word(c, data + 4);
  if (boxes < 0x02000000 || boxes > 0x0203ffd0 || (boxes & 3))
    return false;
  boxes += 12 * id;
  return (byte(c, boxes) & 0x80) && !(byte(c, boxes + 1) & 1);
}

static bool cursor(BattleFrame *f, int menu, int owner, int value, int count) {
    if (f->menu || value < 0 || value >= count) return false;
    f->menu = menu;
    f->owner = owner;
    f->cursor = value;
    return true;
}

static bool levelBox(Core *c, BattleLevelBox *box) {
    unsigned battle = word(c, battleStruct), resources = word(c, battleResources);
    if (battle < 0x02000000 || battle > 0x0203ffef || resources < 0x02000000 ||
        resources > 0x0203ffec || (resources & 3)) return false;
    unsigned old = word(c, resources+16);
    if (old < 0x02000000 || old > 0x0203fff4 || (old & 1)) return false;
    box->slot = byte(c, battle+16);
    box->step = byte(c, levelStep);
    if (box->slot >= (int)byte(c, playerCount) || box->slot >= BattleSlots || box->step > 10)
        return false;
    box->ready = box->step == 6 || box->step == 8;
    for (int i = 0; i < 6; ++i) {
        box->before[i] = half(c, old+2*i);
        box->after[i] = half(c, playerParty+100*box->slot+88+2*i);
    }
    return true;
}

enum { fieldWeather = 0x020243cc, rain = 5, sand = 0x18, sun = 0x60 };

// The same weather scripts run when a caught monster enters on our
// side. Follow the active ability, never a bench slot or the map name.
static bool setsWeather(Core *c, const BattleFrame *f, unsigned kind,
                        unsigned ability) {
  if (half(c, fieldWeather) != kind || f->executing > 1)
    return false;
  for (int id = 0; id < f->count; ++id)
    if (!(byte(c, absent) & (1u << id)) &&
        byte(c, battleMons + 88 * id + 32) == ability)
      return true;
  return false;
}

static bool script(Core *c, BattleFrame *f) {
    f->mainFunction = word(c, battleMain);
    f->opcode = -1;
    f->levelBox.slot = -1;
    // The instruction pointer survives the script. Only these main loops
    // run battle scripts. In particular it is stale during action selection.
    switch (f->mainFunction) {
        case 0x0803e08d:
          if (recordMessage(f->flags, word(c, scriptPC)) ||
              fallarborNested(f->flags, f->origin, word(c, scriptPC)))
            break;
          // Forecast, Intimidate and Clear Body use the same script
          // entry points in single, double and partner battles. Match
          // the script itself. Other nested ability/item paths still
          // fall through to cartridge video.
          switch (word(c, scriptPC)) {
          case 0x082db430: // Drizzle: pause, print, wait, animation, end.
          case 0x082db433:
          case 0x082db436:
          case 0x082db437:
          case 0x082db43e:
          case 0x082db443:
            if (!setsWeather(c, f, rain, 2))
              return false;
            break;
          case 0x082db52a: // Drought, same structure.
          case 0x082db52d:
          case 0x082db530:
          case 0x082db531:
          case 0x082db538:
          case 0x082db53d:
            if (!setsWeather(c, f, sun, 70))
              return false;
            break;
          case 0x082db470: // Sand Stream
          case 0x082db473:
          case 0x082db476:
          case 0x082db477:
          case 0x082db47e:
          case 0x082db483:
            if (!setsWeather(c, f, sand, 45))
              return false;
            break;
          case 0x082db48d: // Check each slot for Forecast before returning.
          case 0x082db493:
          case 0x082db494:
          case 0x082db49a:
          case 0x082db4a8:
            if (f->executing ||
                (!setsWeather(c, f, rain, 2) && !setsWeather(c, f, sun, 70) &&
                 !setsWeather(c, f, sand, 45)))
              return false;
            break;
          case 0x082dace7:
          case 0x082dacec:
          case 0x082dacef:
          case 0x082dacf9: {
            // Routes apply their weather to wild and trainer battles.
            unsigned kind = half(c, fieldWeather);
            if ((kind != rain && kind != sand && kind != sun) ||
                f->executing > 1)
              return false;
            break;
          }
          case 0x082db444: // Speed Boost
          case 0x082db44b:
          case 0x082db44e:
          case 0x082db451:
          case 0x082db452: // Trace
          case 0x082db455:
          case 0x082db458:
          case 0x082db45b:
          case 0x082db45c: // Rain Dish
          case 0x082db45f:
          case 0x082db462:
          case 0x082db46b:
          case 0x082db46d:
          case 0x082db46f:
          case 0x082db484: // Shed Skin
          case 0x082db487:
          case 0x082db48a:
          case 0x082db48c:
            break;
          case 0x082db4a9:
          case 0x082db4ae:
          case 0x082db4af:
          case 0x082db4b0:
          case 0x082db4b1:
          case 0x082db4b4:
          case 0x082db4b7:
            break;
          case 0x082db4b8:
          case 0x082db4bd:
          case 0x082db4be:
          case 0x082db4c1:
          case 0x082db4c7:
          case 0x082db4cd:
          case 0x082db4d2:
          case 0x082db4dc:
          case 0x082db4e3:
          case 0x082db4ea:
          case 0x082db4f1:
          case 0x082db4f7:
          case 0x082db502:
          case 0x082db503:
          case 0x082db50a:
          case 0x082db50d:
          case 0x082db510:
          case 0x082db516:
          case 0x082db51b:
          case 0x082db51c:
          case 0x082db51f:
          case 0x082db522:
          case 0x082db525:
            break;
          default:
            return false;
          }
            break;
        case 0x0803dc85:
          return (f->flags == BattleSafari || f->flags == BattleRoamerWild) &&
                 f->outcome == BattleFoeFled;
        case 0x0803b1dd: return battleSplitSide(f->flags, 1); // second opponent's throw
        case 0x0803b42d:
          return battleSplitSide(f->flags, 0); // separate partner throw
        case 0x0803d819: case 0x0803dcd9: case 0x0803e019: break;
        case 0x0803af81: case 0x0803b121: case 0x0803b159: case 0x0803b181:
        case 0x0803b25d: case 0x0803b315: case 0x0803b3cd: case 0x0803b4c9:
        case 0x0803b629: case 0x0803b905: case 0x0803b9bd: case 0x0803be75:
        case 0x0803d2e9: case 0x0803d6f1: case 0x0803d8c1: case 0x0803dac1:
        case 0x0803dba1: case 0x0803de41: case 0x0803deb5: case 0x0803df71:
            return true; // intro, selection, turn dispatch, exit
        default: return false; // includes pre-init with stale battle mons
    }
    f->script = word(c, scriptPC);
    if (!f->script) return true; // dispatching the first turn
    if (f->script < 0x08000000 || f->script > 0x08fffffd) return false;
    f->opcode = byte(c, f->script);
    switch (f->opcode) {
        case 0x12: // waitmessage
            if (!byte(c, communication+7)) break;
            // fall through
        case 0x39: // pause
            f->waitElapsed = half(c, pauseCounter);
            f->waitDuration = packed16(c, f->script+1);
            break;
        case 0xf3: // nickname question (defer the naming screen itself)
            if (byte(c, communication) == 4) return true;
            // After Yes the cursor is gone. The battle callback still owns
            // the fade and the single return frame around the keyboard.
            if ((battleWildSingle(f->flags) || f->flags == BattleSafari) &&
                f->script == 0x082dbdaf &&
                (byte(c, communication) == 2 || byte(c, communication) == 3))
              return true;
            // fall through
        case 0x67: // script yes/no uses gBattleCommunication, not a battler's selection
            if (byte(c, communication) == 1 && !f->executing)
                return cursor(f, BattleYesNoCursor, -1, byte(c, communication+1), 2);
            return byte(c, communication) == 0;
        case 0x6c: return levelBox(c, &f->levelBox);
        case 0x5a: case 0x5b: {
            // The two in-battle questions use the learn step, not the
            // regular yes/no state. Leave the actual move picker to LearnMove.
            if (!battleSplitSide(f->flags, 1) || f->mainFunction != 0x0803e019 ||
                (f->script != 0x082dabf4 && f->script != 0x082dac03) || f->executing)
                return false;
            unsigned step = byte(c, learnStep), move = half(c, pendingMove);
            if (!move || move > 354) return false;
            if (step == 1)
                return cursor(f, BattleYesNoCursor, -1, byte(c, communication+1), 2);
            return step == 0 || step == 5;
        }
        case 0xf2: // Registration takes over at phase 2.
          return (battleWildSingle(f->flags) || f->flags == BattleSafari) &&
                 f->script == 0x082dbda4 && byte(c, communication) < 2;
        }
    return f->opcode <= 0xf8;
}

// A pending command may still be in the dispatcher or drawing a window.
// Only the input-handling callback for this command owns a cursor. The AI
// also receives ChooseAction and ChooseMove, sometimes on the same frame.
static bool controller(Core *c, BattleFrame *f, int id) {
    BattleBattler *b = &f->battlers[id];
    unsigned fn = b->controller = word(c, controllers+4*id);
    bool partner = id == 2 && battleSplitSide(f->flags, 0);
    bool recorded = (f->flags & BattleRecorded) && !b->side && !partner;
    unsigned dispatch = partner ? 0x081bae11 : b->side ? 0x0805f181 : 0x08057505;
    unsigned noop = partner ? 0x081badf1 : b->side ? 0x0805f161 : 0x08057459;
    if (recorded) {
      dispatch = recordDispatch;
      noop = recordIdle;
    }
    b->command = BattleIdle;
    b->stringID = b->animation = -1;
    if (!(f->executing & (1u << id))) return fn == dispatch || fn == noop;

    unsigned p = bufferA + 512*id;
    int cmd = b->command = byte(c, p);
    // Once one trainer runs out of reserves their battler stays absent.
    // Its controller still brings that trainer back for the victory dialogue.
    // One trainer can own *both* slots, too. The return command goes to
    // position 1 even when its monster fainted before the other position.
    bool trainerSpeech =
        b->side && f->outcome == BattleWon && f->mainFunction == 0x0803dcd9 &&
        ((battleSplitSide(f->flags, 1) &&
          (cmd == BattleTrainerIn || cmd == BattleTrainerOut)) ||
         (f->flags == BattleTrainerDouble && id == 1 &&
          f->script == 0x082da948 && cmd == BattleTrainerIn));
    // The local four-trainer loop can still dispatch standby to an
    // exhausted AI position while the player's action cursor is live.
    if (b->absent && battleSplitSide(f->flags, 0) && id != 0 &&
        cmd == BattleStandby)
      return fn == dispatch && f->mainFunction == 0x0803be75 &&
             byte(c, communication + id) == 5;
    if (cmd > 56 || (b->absent && !trainerSpeech && !recordSpeech(f, id, cmd)))
      return false;
    if (battlePlayerControls(f, id) && (cmd == BattleChooseItem || cmd == BattleChooseParty)) {
        // Keep the formation during the fades on either side of the team
        // list. The list itself has a different callback and owns all input.
        return battleSplitSide(f->flags, 0) && cmd == BattleChooseParty &&
               (fn == 0x080597cd || fn == 0x08059829) && byte(c, p + 1) <= 1;
    }
    switch (cmd) {
        case BattlePrint: case BattlePrintSelection:
            b->stringID = half(c, p+2);
            if (fn == dispatch) break;
            if (fn != (recorded  ? recordPrint
                       : partner ? 0x081bb899
                       : b->side ? 0x0805fb7d
                                 : 0x080597b5) ||
                f->printerOwner >= 0)
              return false;
            f->printerOwner = id;
            break;
        case BattleThrowBall:
            b->argument = byte(c, p+1);
            break;
        case BattleAnimateMove:
            b->animation = packed16(c, p+1);
            b->argument = byte(c, p+3);
            if (b->animation < 1 || b->animation > 354) return false;
            break;
        case BattleAnimation:
            b->animation = byte(c, p+1);
            b->argument = half(c, p+2);
            if (b->animation > 22) return false;
            if (b->animation == 0 && b->mon.national == 351) {
                // The same task that exchanges the palette and image
                // runs two ramps in increments of three game frames.
                // A restore or a dropped display frame needs no replay.
                for (unsigned i = 0; i < 16; i++) {
                    unsigned task = 0x03005e00 + 40*i;
                    if (!byte(c, task+4) || word(c, task) != 0x0815b7d1) continue;
                    unsigned step = half(c, task+8), ramp = half(c, task+10), sub = half(c, task+12);
                    if (step == 1 && ramp < 15 && sub < 3) b->forecastTick = 3*ramp + sub;
                    if (step == 2) b->forecastTick = 45;
                    if (step == 3 && ramp > 0 && ramp <= 15 && sub < 3)
                        b->forecastTick = 91 - 3*ramp + sub;
                    break;
                }
            }
            break;
        case BattleHealthBar:
            b->barDamage = (int16_t)half(c, p+2);
            break;
    }
    if (fn == dispatch) return true;
    if (recorded)
      return recordCommand(fn, cmd);
    // The in-game partner has its own dispatcher. It receives the same
    // selection packets as the player but never owns a button or cursor.
    if (partner) {
      if (fn == 0x081bae61)
        return cmd == BattleTrainerIntro;
      switch (fn) {
      case 0x081badf1:
      case 0x081bb02d:
      case 0x081baf49:
      case 0x081baf01:
        return cmd == BattleThrowMon;
      case 0x081bb899:
        return f->printerOwner == id;
      case 0x081bd8c9:
        return cmd == BattleAnimateMove;
      case 0x081bb215:
        return cmd == BattleHealthBar;
      case 0x081bb285:
        return cmd == BattleExpBar;
      case 0x081bb78d:
        return cmd == BattleFaintAnimation;
      case 0x081bb8b1:
        return cmd == BattleHitAnimation;
      case 0x081bbae9:
      case 0x081bb9f5:
      case 0x081bb92d:
      case 0x081bb9a1:
        return cmd == BattleSwitchIn;
      case 0x081bbc05:
        return cmd == BattleStatusIcon || cmd == BattleStatusAnimation;
      case 0x081bbc35:
        return cmd == BattleAnimation;
      default:
        return false;
      }
    }
    if (b->side) {
        switch (fn) {
            case 0x0805f161: case 0x0805f2a9: case 0x0805f2f1:
            case 0x0805f561: return cmd == BattleThrowMon;
            case 0x0805f1d1: return cmd == BattleTrainerIntro;
            case 0x0805f209: return cmd == BattleTrainerIn;
            case 0x0805f241: return cmd == BattleTrainerOut;
            case 0x0805f995: return cmd == BattleLoadMon;
            case 0x0805fa71: return cmd == BattleHealthBar;
            case 0x0805fac5: return cmd == BattleFaintAnimation;
            case 0x08061605: case 0x0805fb09: return cmd == BattleReturn;
            case 0x0805fb7d: return f->printerOwner == id;
            case 0x0805fb95: return cmd == BattleHitAnimation;
            case 0x0805fc11: case 0x0805fc81: case 0x0805fd01:
            case 0x0805fdf1: return cmd == BattleSwitchIn;
            case 0x0805feb9: return cmd == BattleStatusIcon || cmd == BattleStatusAnimation;
            case 0x0805fee9: return cmd == BattleAnimation;
            case 0x08061db1: return cmd == BattleAnimateMove;
            case 0x08062a2d: return cmd == BattlePartySummary;
            default: return false;
        }
    }
    if (palaceBattle(f->flags) && cmd == BattleChooseMove) {
      // Fight defers to the Palace AI. No move cursor or target window.
      return palaceDecision(fn, f->mainFunction, byte(c, communication + id));
    }
    switch (fn) {
        case 0x08057589:
            return cmd == BattleChooseAction && cursor(f, BattleActionCursor, id, byte(c, actions+id), 4);
        case 0x08057bfd:
        case 0x08058139:
        case 0x08057825: {
          if (cmd != BattleChooseMove)
            return false;
          unsigned slot = byte(c, moves + id);
          if (slot >= 4 || !b->mon.moves[slot].id)
            return false;
          f->moveSlot = slot;
          // The controller's offer is the authority on selectable moves and PP.
          for (int i = 0; i < 4; ++i) {
            BattleMove *m = &b->mon.moves[i];
            if (m->id != (int)half(c, p + 4 + 2 * i))
              return false;
            m->pp = byte(c, p + 12 + i);
            m->maxPP = byte(c, p + 16 + i);
            if (m->pp > m->maxPP || m->maxPP > 64)
              return false;
          }
          if (fn == 0x08057bfd)
            return cursor(f, BattleMoveCursor, id, slot, 4);
          unsigned to = byte(c, selection);
          if (fn == 0x08058139) {
            // The Select callback keeps the original move index while
            // the shared target byte becomes a second move cursor.
            if (to >= BattleMoves || !b->mon.moves[to].id ||
                !cursor(f, BattleMoveCursor, id, to, BattleMoves))
              return false;
            BattleReorder *old = &f->reorder;
            old->active = true;
            old->frame = f->frame;
            old->flags = f->flags;
            old->owner = id;
            old->from = slot;
            old->to = to;
            for (int i = 0; i < BattleMoves; ++i)
              old->moves[i] = b->mon.moves[i].id;
            return true;
          }
          return f->count == 4 && to < 4 && !(byte(c, absent) & (1u << to)) &&
                 cursor(f, BattleTargetCursor, id, to, f->count);
        }
        case 0x080599d5:
            return cmd == BattleChooseYesNo && cursor(f, BattleYesNoCursor, id, byte(c, selection), 2);
        case 0x0805c005: return cmd == BattleChooseAction; // waiting on DMA
        case 0x0805c115: return cmd == BattleChooseMove;
        case 0x08057459: return cmd == BattleThrowMon || cmd == BattleExpBar;
        case 0x08057555: return cmd == BattleLoadMon;
        case 0x080586f9: case 0x080587b1: return cmd == 55; // end battle
        case 0x08058845: return cmd == BattleTrainerIntro;
        case 0x0805887d: return cmd == BattleTrainerIn;
        case 0x080588b5: return cmd == BattleTrainerOut;
        case 0x08058925: case 0x0805896d: case 0x08058b41: return cmd == BattleThrowMon;
        case 0x08058edd: case 0x08058fc1: case 0x0805902d: return cmd == BattleSwitchIn;
        case 0x08059131: return cmd == BattleHealthBar;
        case 0x080591a1: return cmd == BattleExpBar;
        case 0x080596a9: return cmd == BattleFaintAnimation;
        case 0x0805b465: case 0x08059745: return cmd == BattleReturn;
        case 0x080597b5: return f->printerOwner == id;
        case 0x0805991d: return cmd == 12 || cmd == BattleThrowBall;
        case 0x08059959: return cmd == BattleHitAnimation;
        case 0x08059d61: return cmd == BattleStatusIcon || cmd == BattleStatusAnimation;
        case 0x08059d91: return cmd == BattleAnimation;
        case 0x0805bdfd: return cmd == BattleAnimateMove;
        case 0x0805ce39: return cmd == BattlePartySummary;
        default:
          return false; // including submenu handoffs
        }
}

// The Select handler redraws its new offer, copies it to the battler,
// then writes the party record. These two VBlanks can interrupt the last
// two operations. Keep the last verified menu only while its exact pair
// has traded places in the controller packet. Never use a partial roster.
uint32_t battleReorderWrite(const BattleReorder *old) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !old || !old->active || !emeraldCrcIsEN0(c) ||
      word(c, callback2) != 0x08038421 || word(c, battleMain) != 0x0803be75 ||
      word(c, battleType) != old->flags || c->frame - old->frame > 2)
    return 0;
  int id = old->owner, from = old->from, to = old->to;
  if ((id != 0 && id != 2) || from == to || (unsigned)from >= BattleMoves ||
      (unsigned)to >= BattleMoves ||
      word(c, controllers + 4 * id) != 0x08058139 ||
      !(word(c, execution) & (1u << id)) || byte(c, moves + id) != from ||
      byte(c, selection) != to)
    return 0;
  unsigned packet = bufferA + 512 * id;
  if (byte(c, packet) != BattleChooseMove)
    return 0;
  for (int i = 0; i < BattleMoves; ++i) {
    int index = i == from ? to : (i == to ? from : i);
    if (half(c, packet + 4 + 2 * i) != old->moves[index])
      return 0;
  }
  return c->frame - old->frame;
}

#include "SafariBattle.h"
#include "CaptureReturn.h"

static bool windowCaption(Core *c, BattleFrame *f, unsigned window) {
  if (f->menu == BattleActionCursor)
    return label(c, displayed, 64, f->text, sizeof(f->text));
  if (f->menu == BattleMoveCursor || f->menu == BattleTargetCursor)
    return true;

  // A Multi send-out can replace the string before the previous
  // printer cursor is reset. Wait for the new print controller.
  if ((f->flags & BattleRecorded) && f->printerOwner < 0) {
    for (int i = 0; i < f->count; ++i)
      if (f->battlers[i].command == BattlePrint)
        return true;
  }
  unsigned base = printer + 36 * window;
  unsigned end = word(c, base);
  bool owned = window == 22 || f->printerOwner >= 0;
  // While returning to the move selector after a zero-PP warning, the
  // label renderer reuses the message buffer for the move type. Its old
  // write cursor can coincide exactly with the new terminator. Only the
  // live printer owns dialogue during this controller handoff.
  if (!owned && f->mainFunction == 0x0803be75) {
    for (int id = 0; id < f->count; id += 2) {
      unsigned cmd = byte(c, bufferA + 512 * id);
      if (battlePlayerControls(f, id) &&
          (cmd == BattleChooseMove || cmd == BattleChooseAction))
        return true;
    }
  }
  // After the second ally confirms its target, the order callbacks
  // retire before their TYPE label does. Only ignore that exact fixed
  // label (including its font control) outside a live text command.
  if (!owned && word(c, displayed) == 0xbfcad3ce &&
      word(c, displayed + 4) == 0x0106fcba)
    return true;
  // Window zero is also used for fixed labels. Its old printer can point
  // past a string that has since been replaced with healthbox scratch data.
  // Expanded defeat text can exceed 300 bytes (the final badge speech
  // reaches 360). Only the player's active victory printer may traverse
  // the longer text. Never cross into the battle flags or accept an
  // unterminated string, even when its first page parses successfully.
  bool speech = window == 0 && f->trainer && f->outcome == BattleWon &&
                f->mainFunction == 0x0803dcd9 && f->script == 0x082da94c &&
                f->printerOwner == 0 && f->battlers[0].command == BattlePrint &&
                f->battlers[0].stringID == 12;
  const int limit = speech ? battleType - displayed : 300;
  if (end < displayed || end > displayed + limit ||
      byte(c, base + 4) != window || byte(c, base + 5) != 1)
    return !owned;
  bool active = byte(c, base + 27) == 1;
  unsigned step = byte(c, base + 28);
  if (!owned && (active || end == displayed || byte(c, end - 1) != 0xff ||
                 half(c, displayed) == 0x02fc))
    return true;
  if (step > 6 || byte(c, base + 27) > 1)
    return false;
  size_t used = 0;
  bool ended = false;
  for (unsigned p = displayed; p < end;) {
    unsigned ch = byte(c, p++);
    if (ch == 0xff) {
      if (p != end) {
        f->text[0] = 0;
        return !owned;
      }
      ended = true;
      break;
    }
    if (ch == 0xfb) {
      if (p < end || step != 2)
        used = 0;
      continue;
    }
    if (ch == 0xfa) {
      if (p == end && (step == 3 || step == 4))
        continue;
      char *line = memchr(f->text, '\n', used);
      if (!line)
        return false;
      size_t drop = (size_t)(line - f->text) + 1;
      used -= drop;
      memmove(f->text, f->text + drop, used);
      ch = 0xfe;
    }
    if (ch == 0xfc) {
      if (p == end)
        return false;
      unsigned skip;
      switch (byte(c, p++)) {
      case 1:
      case 2:
      case 3:
      case 5:
      case 8:
        skip = 1;
        break;
      case 4:
        skip = 3;
        break;
      case 9:
      case 10:
      case 23:
      case 24:
        skip = 0;
        break;
      case 11:
      case 16:
        skip = 2;
        break;
      default:
        return false;
      }
      if (p + skip > end)
        return false;
      p += skip;
      continue;
    }
    if (f->flags == BattleSafari && ch >= 0x55 && ch <= 0x59) {
      // Wait for the complete stylized word before decoding it.
      if (ch == 0x59 && !safariBlock(c, p, f, &used))
        return false;
      continue;
    }
    if (!glyph(ch, f->text, sizeof(f->text), &used))
      return false;
  }
  if (ended == active)
    return false;
  f->text[used] = 0;
  f->textOffset = end - displayed;
  while (f->textLength < limit && byte(c, displayed + f->textLength) != 0xff)
    ++f->textLength;
  if (speech && f->textLength == limit)
    return false;
  f->printerStep = step;
  f->printing = active;
  f->waiting = active && (step == 1 || step == 2 || step == 3);
  return true;
}

#include "ArenaJudgment.h"

// Verify the effect on its actual fighter. Trace has already replaced
// its ability by the time the controller prints the copied ability.
static bool abilityMessage(Core *c, const BattleFrame *f) {
  if (f->script >= 0x082db452 && f->script <= 0x082db45b) {
    if (!f->executing)
      return true;
    int actor = byte(c, bufferA + 11);
    if (f->executing != 1 || f->script != 0x082db458 ||
        f->battlers[0].command != BattlePrint ||
        f->battlers[0].stringID != 208 || actor >= f->count ||
        f->battlers[actor].absent)
      return false;
    int skill = f->battlers[actor].ability;
    if (!skill || skill != byte(c, bufferA + 16 + actor))
      return false;
    for (int i = 1 - (actor & 1); i < f->count; i += 2)
      if (!f->battlers[i].absent && f->battlers[i].ability == skill)
        return true;
    return false;
  }
  int id = byte(c, attacker);
  if (id >= f->count || f->battlers[id].absent)
    return false;
  const BattleBattler *actor = &f->battlers[id];
  if (f->script <= 0x082db451) {
    if (actor->ability != 3)
      return false;
  } else if (f->script <= 0x082db46f) {
    if (actor->ability != 44 || !(half(c, fieldWeather) & 7))
      return false;
  } else if (actor->ability != 61 || actor->mon.status) {
    // Shed Skin has cleared status1 before announcing the cure.
    return false;
  }
  if (!f->executing)
    return true;
  if (f->executing != 1u << id)
    return false;
  switch (f->script) {
  case 0x082db44b:
    return actor->command == BattleAnimation && actor->animation == 1 &&
           actor->argument == 17;
  case 0x082db44e:
    return actor->command == BattlePrint && actor->stringID == 194;
  case 0x082db45f:
    return actor->command == BattlePrint && actor->stringID == 307;
  case 0x082db46d:
    return actor->command == BattleHealthBar && actor->barDamage < 0;
  case 0x082db487:
    return actor->command == BattlePrint && actor->stringID == 312;
  case 0x082db48c:
    return actor->command == BattleStatusIcon;
  default:
    return false;
  }
}

static bool openingWeather(Core *c, BattleFrame *f) {
  if (!f->executing)
    return true;
  BattleBattler *lead = &f->battlers[0];
  unsigned kind = half(c, fieldWeather);
  if (f->script == 0x082dacec) {
    int labelID = kind == sand ? 273 : kind == sun ? 241 : 272;
    return lead->command == BattlePrint && lead->stringID == labelID;
  }
  if (f->script == 0x082db436 || f->script == 0x082db530 ||
      f->script == 0x082db476) {
    int labelID = kind == sand ? 308 : kind == sun ? 331 : 193;
    return lead->command == BattlePrint && lead->stringID == labelID;
  }
  int animation = kind == sand ? 12 : kind == sun ? 11 : 10;
  if ((f->script != 0x082dacf9 && f->script != 0x082db43e &&
       f->script != 0x082db538 && f->script != 0x082db47e) ||
      lead->command != BattleAnimation || lead->animation != animation ||
      lead->argument != 0xc002)
    return false;
  lead->fieldAnimation = true;
  if (kind == sand) {
    // The cartridge ramps the overlay once per four ticks, holds it for
    // 101 ticks, then releases it. Ignore the trailing cleanup states.
    for (unsigned i = 0; i < 16; ++i) {
      unsigned task = 0x03005e00 + 40 * i;
      if (!byte(c, task + 4) || word(c, task) != 0x08110cb1)
        continue;
      unsigned step = half(c, task + 32), count = half(c, task + 30);
      unsigned sub = half(c, task + 28);
      if (!step && count < 7 && sub < 4)
        f->sandTick = 1 + 4 * count + sub;
      else if (step == 1 && count <= 100 && !sub)
        f->sandTick = 29 + count;
      else if (step == 2 && count >= 1 && count <= 7 && sub < 4)
        f->sandTick = 130 + 4 * (7 - count) + sub;
      else if (step != 3 && step != 4)
        return false;
      break;
    }
    return true;
  }
  if (kind == sun) {
    // The sun layer scrolls by one pixel each tick from -64 to 63.
    // Treat setup and teardown outside this task as a quiet stage.
    for (unsigned i = 0; i < 16; ++i) {
      unsigned task = 0x03005e00 + 40 * i;
      if (!byte(c, task + 4) || word(c, task) != 0x080a5479)
        continue;
      int x = (int16_t)half(c, task + 16);
      if (half(c, task + 8) != 0xffc0 || half(c, task + 10) != 63 ||
          half(c, task + 12) != 1 || x < -64 || x > 63)
        return false;
      f->sunTick = x + 65;
      break;
    }
    return true;
  }
  // Both rain emitters share an elapsed-frame counter. Neither is
  // running during the lead-in and fade. Read it even on a mid-effect
  // restore instead of advancing a renderer-local clock.
  for (unsigned i = 0; i < 16; ++i) {
    unsigned task = 0x03005e00 + 40 * i;
    if (!byte(c, task + 4) || word(c, task) != 0x08107189)
      continue;
    unsigned elapsed = half(c, task + 8);
    if (elapsed >= 60 || half(c, task + 14) != 60)
      return false;
    f->rainTick = elapsed;
    break;
  }
  return true;
}

static bool snapshot(Core *c, BattleFrame *f) {
    f->flags = word(c, battleType);
    switch (f->flags) {
        case 0x04: case 0x14: case 0x0c: case BattleTrainerDouble: case BattleTwoTrainers:
        case BattleHillSingle:
        case BattleHillPair:
        case BattleSafari:
        case BattleStevenTeam:
        case PikePair:
        case PikeWild:
        case BattleGolemWild:
        case BattleStormWild:
        case BattleDroughtWild:
        case BattleRoamerWild:
        case IslandWild:
        case PyramidWild:
        case PyramidSingle:
        case BattleSummitWild:
        case BattleArenaSingle:
        case SlateportTentSingle:
        case BattleTowerSingle:
        case BattleTowerDouble:
        case BattleFactoryDouble:
        case BattleDomeDouble:
        case BattleDomeSingle:
        case BattleTowerMulti:
        case BattlePalaceSingle:
        case BattlePalaceDouble:
          break;
        default:
          if (recordVenue(f->flags).row < 0 || !recordPlaying(c))
            return false;
          // 08038452 checks 08186450 before it honors a new B press.
          f->canStopRecord = !byte(c, 0x0203ccd0);
          break;
        }
    f->trainer = (f->flags & 8) != 0;
    f->rescue = (f->flags & 16) != 0;
    f->count = byte(c, battlerCount);
    if (f->count != ((f->flags & 1) ? 4 : 2)) return false;
    f->executing = word(c, execution);
    if ((f->executing | byte(c, absent)) >> f->count) return false;
    f->frame = c->frame;
    f->terrain = byte(c, battleType+4);
    f->item = half(c, 0x02024208);
    // The field callback and collision grid are no longer live in a fight.
    unsigned save = word(c, 0x03005d8c);
    f->origin = save >= 0x02000000 && save <= 0x0203fffa && !(save & 3)
              ? (int)half(c, save+4) : -1;
    if (f->flags == PyramidWild &&
        !pyramidRoster(c, f->flags, f->origin, word(c, 0x03000e48)))
      return false;
    if (f->flags & BattleRecorded)
      f->origin = recordVenue(f->flags).court;
    if (f->flags == PikeWild &&
        !pikeRoster(c, f->flags, f->origin, word(c, 0x03000e48)))
      return false;
    f->outcome = byte(c, outcome);
    if (f->outcome > BattleFoeTeleported) return false;
    f->owner = f->cursor = f->moveSlot = f->printerOwner = -1;
    if (!script(c, f) || !parties(c, f)) return false;
    for (int i = 0; i < f->count; ++i) {
      if (i == 0 && f->flags == BattleSafari) {
        if (!safariPlayer(c, f))
          return false;
        continue;
      }
        if (!battler(c, f, i) || !controller(c, f, i)) return false;
        f->battlers[i].sparkling = sparkling(c, i);
        f->battlers[i].shownHP = f->battlers[i].command == BattleHealthBar ? shownHP(c, i) : -1;
        if (i >= 2 && !f->battlers[i].absent && !f->battlers[i-2].absent &&
            f->battlers[i].slot == f->battlers[i-2].slot) return false;
    }
    if (f->mainFunction == 0x0803e08d &&
        ((f->script >= 0x082db444 && f->script <= 0x082db46f) ||
         (f->script >= 0x082db484 && f->script <= 0x082db48c)) &&
        !abilityMessage(c, f))
      return false;
    if (f->mainFunction == 0x0803e08d &&
        ((f->script >= 0x082dace7 && f->script <= 0x082dacf9) ||
         (f->script >= 0x082db430 && f->script <= 0x082db443) ||
         (f->script >= 0x082db470 && f->script <= 0x082db483) ||
         (f->script >= 0x082db52a && f->script <= 0x082db53d)) &&
        !openingWeather(c, f))
      return false;
    if (f->flags == BattleGolemWild || f->flags == BattleStormWild ||
        f->flags == BattleDroughtWild) {
      unsigned species = caveOpponent(c, f->flags);
      if (!species || f->battlers[1].mon.species != species)
        return false;
    }
    if (f->flags == BattleRoamerWild) {
      unsigned species = roamingOpponent(c);
      if (!species || f->battlers[1].mon.species != species)
        return false;
    }
    if (f->flags == IslandWild) {
      unsigned species = islandOpponent(c);
      if (!species || f->battlers[1].mon.species != species)
        return false;
    }
    if (f->flags == BattleSummitWild &&
        (f->origin != 0x5518 || f->battlers[1].mon.species != 406)) return false;
    f->attacker = byte(c, attacker);
    f->target = byte(c, target);
    f->move = half(c, currentMove);
    f->chosenMove = half(c, currentMove+2);
    f->resultFlags = byte(c, moveResult);
    f->criticalMultiplier = byte(c, critical);
    f->hitMarker = word(c, hitMarker);
    f->damage = (int)word(c, moveDamage);
    if (f->attacker >= f->count) f->attacker = -1;
    if (f->target >= f->count) f->target = -1;
    if (f->printerOwner >= 0 && f->battlers[f->printerOwner].stringID == usedMoveString &&
        (f->move < 1 || f->move > 354 || f->attacker < 0)) return false;
    if (f->flags == BattleSafari) {
      if (f->menu == BattleActionCursor && !safariMenu(c, f))
        return false;
      // The previous printer survives menu construction and case fades.
      if (f->mainFunction == 0x0803be75 && !f->menu && f->printerOwner < 0)
        return true;
    }
    if ((f->flags & ~BattleRecorded) == BattleArenaSingle &&
        f->mainFunction == 0x0803e019)
      return arenaCaption(c, f);
    f->captureReturn = captureReturn(c, f);
    if (f->captureReturn)
      f->battlers[1].copiedSpecies = 0;
    return windowCaption(c, f, 0);
}

bool rescueResultActive(void) {
    GameReadPort p;
    return gameReadPort(&p) && p.advanced && emeraldCrcIsEN0(&p) &&
           word(&p, callback2) == 0x08038421 && word(&p, battleType) == 20;
}

bool battleRead(BattleFrame *out) {
    if (!out) return false;
    *out = (BattleFrame){0};
    GameReadPort port;
    Core *c = &port;
    if (!gameReadPort(&port) || !c->advanced || word(c, callback2) != 0x08038421) return false;
    if (!emeraldIsEN0(c)) return false;
    if (!snapshot(c, out)) {
        *out = (BattleFrame){0};
        return false;
    }
    out->valid = true;
    return true;
}

int battleEvents(const BattleFrame *before, const BattleFrame *now,
                 BattleEvent out[BattleMaxEvents]) {
    if (!out || !before || !now || !before->valid || !now->valid ||
        now->frame != before->frame + 1u || now->flags != before->flags ||
        now->opponent.id != before->opponent.id || now->opponentB.id != before->opponentB.id ||
        now->partner.id != before->partner.id || now->count != before->count ||
        now->count < 2 || now->count > BattleMaxBattlers) return 0;

    int n = 0;
    for (int i = 0; i < now->count; ++i) {
        const BattleBattler *a = &before->battlers[i], *b = &now->battlers[i];
        const BattleMon *old = &a->mon, *m = &b->mon;
        if (b->command != BattleIdle && (a->command != b->command || a->stringID != b->stringID ||
            a->animation != b->animation || a->argument != b->argument || a->barDamage != b->barDamage))
            out[n++] = (BattleEvent){BattleEventCommand, i, -1, b->command, a->command};
        // STRINGID_USEDMOVE is emitted even when an attack misses or battle
        // animations are off. A print controller needn't be the attacker.
        if (now->printerOwner == i && b->stringID == usedMoveString &&
            (before->printerOwner != i || a->stringID != usedMoveString || now->textOffset < before->textOffset))
            out[n++] = (BattleEvent){BattleEventMove, now->attacker, now->target, now->move, 0};
        if (a->slot != b->slot || m->personality != old->personality || m->trainerID != old->trainerID) {
            out[n++] = (BattleEvent){BattleEventSwitch, i, -1, b->slot, a->slot};
            continue;
        }
        if (old->hp != m->hp) {
            out[n++] = (BattleEvent){BattleEventHP, i, -1, m->hp, old->hp};
            if (!m->hp) out[n++] = (BattleEvent){BattleEventFaint, i, -1, 0, old->hp};
        }
        if (old->status != m->status || a->status2 != b->status2 || a->status3 != b->status3)
            out[n++] = (BattleEvent){BattleEventStatus, i, -1, (int)m->status, (int)old->status};
        if (memcmp(a->stages, b->stages, sizeof(b->stages)))
            out[n++] = (BattleEvent){BattleEventStages, i, -1, 0, 0};
        for (int j = 0; j < BattleMoves; ++j) {
            if (old->moves[j].id != m->moves[j].id || old->moves[j].pp != m->moves[j].pp) {
                out[n++] = (BattleEvent){BattleEventMoves, i, -1, 0, 0};
                break;
            }
        }
        if (old->level != m->level)
            out[n++] = (BattleEvent){BattleEventLevel, i, -1, m->level, old->level};
    }
    if (now->menu != before->menu || now->owner != before->owner)
        out[n++] = (BattleEvent){BattleEventMenu, now->owner, -1, now->menu, before->menu};
    else if (now->cursor != before->cursor)
        out[n++] = (BattleEvent){BattleEventCursor, now->owner, -1, now->cursor, before->cursor};
    if (now->waiting && !before->waiting)
        out[n++] = (BattleEvent){BattleEventWait, now->printerOwner, -1, now->printerStep, 0};
    if (now->outcome && now->outcome != before->outcome)
        out[n++] = (BattleEvent){BattleEventOutcome, -1, -1, now->outcome, before->outcome};
    return n;
}
