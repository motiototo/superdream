#include "Tutorial.h"
#include "EmeraldVersion.h"
#include "GameRead.h"
#include <string.h>

typedef const GameReadPort Core;

// English Emerald rev 0. These are GBA bus addresses, never host pointers.
enum {
    callback2 = 0x030022c4, battleMain = 0x03005d04, controllers = 0x03005d60,
    tasks = 0x03005e00, printer = 0x020201b0, sprites = 0x02020630,
    stringVar4 = 0x02021fc4, windowY = 0x02022e16, displayed = 0x02022e2c,
    battleType = 0x02022fec, bufferA = 0x02023064, execution = 0x02024068,
    battlerCount = 0x0202406c, partyIndexes = 0x0202406e, positions = 0x02024076,
    battleMons = 0x02024084, currentMove = 0x020241ea, lastItem = 0x02024208,
    attacker = 0x0202420b, target = 0x0202420c, absent = 0x02024210,
    scriptPC = 0x02024214, resultFlags = 0x0202427c, hitMarker = 0x02024280,
    sideStatuses = 0x0202428e, statuses3 = 0x020242ac, pauseCounter = 0x0202432c,
    communication = 0x02024332, outcome = 0x0202433a, battleStruct = 0x0202449c,
    moveCursor = 0x020244b0, playerCount = 0x020244e9,
    playerParty = 0x020244ec, enemyParty = 0x02024744,
    fadeControl = 0x02037fd8, actionCursor = 0x0203cd92, bagMenu = 0x0203ce54,
    speciesNames = 0x083185c8, moveNames = 0x0831977c, moveData = 0x0831c898,
    nationalDex = 0x0831dc82, speciesInfo = 0x083203cc, items = 0x085839a0,
    sendOutText = 0x085cbc8e, wallyPrompt = 0x085cca15,
    wallyFlags = 0x204, zigzagoon = 288, ralts = 392, coachString = 333
};

static unsigned byte(Core *c, unsigned p) { return c->byte(p); }
static unsigned half(Core *c, unsigned p) { return c->half(p); }
static unsigned word(Core *c, unsigned p) { return c->word(p); }
static bool ram(unsigned p, unsigned size) {
    return p >= 0x02000000 && p <= 0x02040000 - size;
}

// Only the glyphs and printer controls used by this script, the two item
// descriptions and the battlers. Never consume a byte past a printer's pen.
static bool text(Core *c, unsigned p, unsigned end, char *out, size_t size, bool partial) {
    static const char *const symbols[256] = {
        [0]=" ", [0x1b]="é", [0xab]="!", [0xac]="?", [0xad]=".", [0xae]="-",
        [0xb0]="…", [0xb4]="’", [0xb8]=",", [0xf0]=":", [0xfe]="\n"
    };
    size_t used = 0;
    while (p < end) {
        unsigned ch = byte(c, p++);
        if (ch == 0xff) return !partial && used != 0;
        if (ch == 0xfc) {
            if (p >= end) return false;
            switch (byte(c, p++)) {
                case 8: p++; break; // timed pause
                case 10: break;     // wait for sound
                case 11: p += 2; break;
                default: return false;
            }
            if (p > end) return false;
            continue;
        }
        char single[2] = {0};
        if (ch >= 0xbb && ch <= 0xd4) single[0] = 'A' + ch - 0xbb;
        if (ch >= 0xd5 && ch <= 0xee) single[0] = 'a' + ch - 0xd5;
        if (ch >= 0xa1 && ch <= 0xaa) single[0] = '0' + ch - 0xa1;
        const char *s = single[0] ? single : symbols[ch];
        if (!s) return false;
        size_t n = strlen(s);
        if (used + n >= size) return false;
        memcpy(out + used, s, n);
        used += n;
        out[used] = 0;
    }
    return partial;
}

static bool label(Core *c, unsigned p, unsigned length, char *out, size_t size) {
    return text(c, p, p + length, out, size, false);
}

static bool move(Core *c, BattleMove *m, unsigned id, unsigned pp, unsigned ups) {
    // Emerald clears Zigzagoon's other move IDs without clearing their PP.
    if (!id) return true;
    if (id > 354) return false;
    unsigned p = moveData + 12*id;
    int base = byte(c, p+4);
    m->id = id;
    m->effect = byte(c, p);
    m->power = byte(c, p+1);
    m->type = byte(c, p+2);
    m->accuracy = byte(c, p+3);
    m->target = byte(c, p+6);
    m->maxPP = base + base * (ups & 3) / 5;
    m->pp = pp;
    return m->pp <= m->maxPP && label(c, moveNames + 13*id, 13, m->name, sizeof(m->name));
}

static bool validMon(const BattleMon *m) {
    return m->level > 0 && m->level <= 100 && m->hp > 0 && m->hp <= m->maxHP &&
           m->maxHP <= 714 && m->moves[0].id;
}

static unsigned recordSum(const uint32_t data[12]) {
    unsigned sum = 0;
    for (int i = 0; i < 12; ++i) sum += (data[i] & 0xffff) + (data[i] >> 16);
    return sum & 0xffff;
}

static bool readBlocks(Core *c, unsigned p, uint32_t data[12], uint32_t mask) {
    unsigned check = half(c, p+28);
    for (int i = 0; i < 12; ++i) data[i] = word(c, p+32+4*i) ^ mask;
    if (recordSum(data) == check) return true;
    for (int i = 0; i < 12; ++i) data[i] ^= mask;
    if (recordSum(data) == check) return true; // suspended inside GetMonData

    // As in BattleReader, VBlank can interrupt either in-place loop, even
    // between the two stores to one word. Only repair a local copy when the
    // instruction, record base, next word and resulting checksum all agree.
    uint32_t pc, base, next;
    if (!c->reg || !c->reg("pc", &pc) ||
        !c->reg("r3", &base) || !c->reg("r2", &next) ||
        base != p || next < p+32 || next > p+80 || (next & 3)) return false;
    bool packing = pc >= 0x0806a234 && pc <= 0x0806a246;
    if (!packing && (pc < 0x0806a258 || pc > 0x0806a26a)) return false;
    unsigned split = (next - p - 32) / 4;
    for (unsigned i = 0; i < 12; ++i)
        if ((i < split) == packing) data[i] ^= mask;
    unsigned firstStore = packing ? 0x0806a238 : 0x0806a25c;
    if (split < 12 && pc >= firstStore+4 && pc <= firstStore+8)
        data[split] ^= word(c, packing ? p : p+4);
    return recordSum(data) == check;
}

// The opening controller still has the previous battle's gBattleMons and
// outcome. The temporary party and wild record are already authoritative.
static bool party(Core *c, BattleParty *side, int id) {
    static const char order[24][5] = {
        "GAEM","GAME","GEAM","GEMA","GMAE","GMEA",
        "AGEM","AGME","AEGM","AEMG","AMGE","AMEG",
        "EGAM","EGMA","EAGM","EAMG","EMGA","EMAG",
        "MGAE","MGEA","MAGE","MAEG","MEGA","MEAG"
    };
    unsigned p = id ? enemyParty : playerParty;
    if ((byte(c, p+19) & 7) != 2) return false;
    side->count = 1;
    BattleMon *m = &side->slots[0];
    m->personality = word(c, p);
    m->trainerID = word(c, p+4);
    uint32_t data[12];
    if (!readBlocks(c, p, data, m->personality ^ m->trainerID)) return false;
    const char *blocks = order[m->personality % 24];
    const uint32_t *growth = data + 3*(strchr(blocks, 'G') - blocks);
    const uint32_t *moves = data + 3*(strchr(blocks, 'A') - blocks);
    m->species = growth[0] & 0xffff;
    if (m->species != (id ? ralts : zigzagoon)) return false;
    m->national = half(c, nationalDex + 2*(m->species-1));
    m->item = growth[0] >> 16;
    m->experience = growth[1];
    m->status = word(c, p+80);
    m->level = byte(c, p+84);
    m->hp = half(c, p+86);
    m->maxHP = half(c, p+88);
    for (int i = 0; i < BattleMoves; ++i) {
        unsigned number = moves[i/2] >> (16*(i%2)) & 0xffff;
        unsigned pp = moves[2] >> (8*i) & 0xff;
        if (!move(c, &m->moves[i], number, pp, growth[2] >> (2*i))) return false;
    }
    return validMon(m) && label(c, p+8, 10, m->nickname, sizeof(m->nickname)) &&
           label(c, speciesNames + 11*m->species, 11, m->name, sizeof(m->name));
}

static bool battler(Core *c, BattleFrame *f, int id, bool setup) {
    BattleParty *side = &f->parties[id];
    BattleBattler *b = &f->battlers[id];
    if (!party(c, side, id)) return false;
    b->position = b->side = id;
    b->mon = side->slots[0];
    BattleMon *m = &b->mon;
    if (setup) {
        memset(b->stages, 6, sizeof(b->stages));
        b->type1 = byte(c, speciesInfo + 28*m->species + 6);
        b->type2 = byte(c, speciesInfo + 28*m->species + 7);
        return true;
    }
    b->position = byte(c, positions+id);
    b->partyIndex = half(c, partyIndexes+2*id);
    if (b->position != id || b->partyIndex != 0) return false;
    unsigned p = battleMons + 88*id;
    if (half(c, p) != (unsigned)m->species || word(c, p+72) != m->personality ||
        word(c, p+84) != m->trainerID) return false;
    side->conditions = half(c, sideStatuses+2*id);
    b->status2 = word(c, p+80);
    b->status3 = word(c, statuses3+4*id);
    b->ability = byte(c, p+32);
    b->type1 = byte(c, p+33);
    b->type2 = byte(c, p+34);
    for (int i = 0; i < 8; ++i) {
        b->stages[i] = byte(c, p+24+i);
        if (b->stages[i] > 12) return false;
    }
    m->status = word(c, p+76);
    m->experience = word(c, p+68);
    m->hp = half(c, p+40);
    m->level = byte(c, p+42);
    m->maxHP = half(c, p+44);
    m->item = half(c, p+46);
    for (int i = 0; i < BattleMoves; ++i) {
        BattleMove *a = &m->moves[i];
        if (half(c, p+12+2*i) != (unsigned)a->id) return false;
        if (!a->id) continue;
        a->pp = byte(c, p+36+i);
        if (a->pp > a->maxPP) return false;
    }
    return validMon(m);
}

static bool controller(Core *c, BattleFrame *f, int id) {
    BattleBattler *b = &f->battlers[id];
    b->controller = word(c, controllers + 4*id);
    b->command = BattleIdle;
    b->shownHP = -1; // The tutorial decoder has no moving health-bar sample.
    b->animation = b->stringID = -1;
    if (!(f->executing & (1u << id))) return true;
    unsigned p = bufferA + 512*id;
    b->command = byte(c, p);
    switch (b->command) {
        case BattlePrint:
        case BattlePrintSelection:
            b->stringID = half(c, p+2);
            if (b->controller == (id ? 0x0805fb7d : 0x081685a5)) f->printerOwner = id;
            break;
        case BattleAnimateMove:
            b->animation = byte(c, p+1) | (byte(c, p+2) << 8);
            b->argument = byte(c, p+3);
            break;
        case BattleAnimation:
            b->animation = byte(c, p+1);
            b->argument = half(c, p+2);
            break;
        case BattleThrowBall:
            b->animation = byte(c, p+1); // controller's ball animation case
            b->argument = half(c, lastItem);
            break;
        case BattleHealthBar:
            b->barDamage = (int16_t)half(c, p+2);
            break;
        case BattleChooseMove:
            if (id) break;
            for (int i = 0; i < BattleMoves; ++i) {
                BattleMove *m = &b->mon.moves[i];
                if (half(c, p+4+2*i) != (unsigned)m->id) return false;
                if (!m->id) continue;
                m->pp = byte(c, p+12+i);
                m->maxPP = byte(c, p+16+i);
                if (!m->maxPP || m->pp > m->maxPP || m->maxPP > 64) return false;
            }
            break;
    }
    return b->command <= 56;
}

static bool script(Core *c, BattleFrame *f) {
    f->attacker = byte(c, attacker);
    f->target = byte(c, target);
    if (f->attacker >= f->count) f->attacker = -1;
    if (f->target >= f->count) f->target = -1;
    f->move = half(c, currentMove);
    f->chosenMove = half(c, currentMove+2);
    f->resultFlags = byte(c, resultFlags);
    f->criticalMultiplier = byte(c, absent+1);
    f->hitMarker = word(c, hitMarker);
    if (f->mainFunction != 0x0803d819 && f->mainFunction != 0x0803dcd9 &&
        f->mainFunction != 0x0803e019) return true;
    unsigned p = f->script = word(c, scriptPC);
    if (!p) return true;
    if (p < 0x08000000 || p > 0x08fffffd) return false;
    f->opcode = byte(c, p);
    if ((f->opcode == 0x12 && byte(c, communication+7)) || f->opcode == 0x39) {
        f->waitElapsed = half(c, pauseCounter);
        f->waitDuration = byte(c, p+1) | (byte(c, p+2) << 8);
    }
    return true;
}

static bool presentation(Core *c, TutorialFrame *t) {
    BattleFrame *f = &t->battle;
    // The displayed BG page outlives the selecting controller. Wally draws
    // the Bag arrow directly at step 5 without changing gActionSelectionCursor.
    switch (half(c, windowY)) {
        case 160:
            f->menu = BattleActionCursor;
            f->owner = 0;
            f->cursor = t->actionStep == 5 ? 1 : 0;
            // During move layout, displayed already holds PP or TYPE.
            return label(c, wallyPrompt, 32, f->text, sizeof(f->text));
        case 320:
            f->menu = BattleMoveCursor;
            f->owner = 0;
            f->cursor = f->moveSlot = byte(c, moveCursor);
            return f->cursor < BattleMoves && f->battlers[0].mon.moves[f->cursor].id;
    }
    unsigned end = word(c, printer);
    bool owned = f->printerOwner >= 0;
    if (byte(c, printer+4) || byte(c, printer+5) != 1 ||
        end < displayed || end > displayed+300) return !owned;
    bool active = byte(c, printer+27) != 0;
    unsigned step = byte(c, printer+28);
    if (!owned && (active || end == displayed)) return true;
    if (step > 6) return false;
    f->printing = active;
    f->printerStep = step;
    f->textOffset = end - displayed;
    f->waiting = active && (step == 1 || step == 2 || step == 3);
    // The healthbox borrows displayed while the finished send-out line
    // remains on screen. Expand only this completed template and nickname.
    const char *name = f->battlers[0].mon.nickname;
    size_t length = strlen(name);
    if (!owned && f->mainFunction == 0x0803b629 && half(c, displayed) == 0x02fc &&
        end == displayed + 6 + length && half(c, sendOutText+4) == 0x05fd) {
        if (!text(c, sendOutText, sendOutText+4, f->text, sizeof(f->text), true)) return false;
        memcpy(f->text+4, name, length);
        return label(c, sendOutText+6, 2, f->text+4+length, sizeof(f->text)-4-length);
    }
    if (!active && (end == displayed || byte(c, end-1) != 0xff)) return !owned;
    if (!text(c, displayed, end, f->text, sizeof(f->text), active)) return false;
    // The printer command retires before the script's waitmessage ends.
    t->coaching = t->actionStep == 4 && byte(c, bufferA) == BattlePrint &&
                  half(c, bufferA+2) == coachString;
    return true;
}

static TutorialSprite sprite(Core *c, unsigned s) {
    return (TutorialSprite){
        .visible = !(byte(c, s+62) & 4),
        .x = (int16_t)half(c, s+32) + (int16_t)half(c, s+36),
        .y = (int16_t)half(c, s+34) + (int16_t)half(c, s+38),
        .animation = byte(c, s+42), .frame = byte(c, s+43)
    };
}

static void ballSprite(Core *c, TutorialBall *ball, unsigned s) {
    ball->sprite = sprite(c, s);
    unsigned state = half(c, s+52); // sprite data[3], high byte counts bounces or shakes
    switch (word(c, s+28)) {
        case 0x080761b5: case 0x08076205: ball->phase = TutorialSendOut; return;
        case 0x08075d15: case 0x08075fd5: ball->phase = TutorialRelease; return;
        case 0x08007429: case 0x08171105: ball->phase = TutorialWindup; break;
        case 0x08171135: ball->phase = TutorialFlight; break;
        case 0x081711e9: ball->phase = TutorialOpen; break;
        case 0x08171241: ball->phase = TutorialDrawIn; break;
        case 0x0817138d: ball->phase = TutorialClose; break;
        case 0x081713d1:
            ball->phase = TutorialBounce;
            ball->step = state >> 8;
            break;
        case 0x081714d5: ball->phase = TutorialSettle; break;
        case 0x08171521:
            ball->phase = TutorialShake;
            ball->step = state & 255;
            ball->shakes = state >> 8;
            break;
        case 0x081717d9: case 0x081717f9:
            ball->phase = TutorialLock;
            ball->shakes = 3;
            ball->step = (int16_t)half(c, s+54);
            if (ball->step < 0) ball->step = 0;
            break;
        case 0x081718d9: case 0x081719c1:
            ball->phase = TutorialFade;
            ball->shakes = 3;
            ball->step = half(c, s+50);
            break;
    }
    ball->item = half(c, lastItem);
}

static void actors(Core *c, TutorialFrame *t) {
    // Sprite slots change on send-out, recall and Bag return. The template
    // survives those changes. The capture ball survives its command too.
    for (unsigned s = sprites; s < sprites + 64*68; s += 68) {
        if (!(byte(c, s+62) & 1)) continue;
        switch (word(c, s+20)) {
            case 0x0202499c:
                switch (half(c, s+50)) {
                    case zigzagoon: t->ally = sprite(c, s); break;
                    case ralts: t->foe = sprite(c, s); break;
                    case 0: t->wally = sprite(c, s); break;
                }
                break;
            case 0x0832c588: ballSprite(c, &t->ball, s); break;
        }
    }
}

// On confirmation the save's real inventory and old pocket come back before
// the fade. The list's printed quantity is still the tutorial quantity.
// The 4x9 numeral 1 occupies the last column in the top row (see Bag.c).
static bool printedOne(Core *c) {
    unsigned strokes = 0;
    for (unsigned y = 20; y < 29; ++y) {
        unsigned tile = half(c, 0x0600f800 + 64*(y/8) + 2*(226/8)) & 1023;
        unsigned row = word(c, 0x06000000 + 32*tile + 4*(y%8));
        strokes *= 10;
        for (int x = 2; x < 6; ++x) strokes += ((row >> (4*x)) & 15) == 1;
    }
    return strokes == 211111113;
}

static bool demonstration(Core *c, TutorialBagState *bag) {
    enum { wallyTask = 0x081add99, turnTask = 0x081ac10d, exitTask = 0x081ab931 };
    unsigned p = word(c, bagMenu), rows = word(c, bagMenu+32);
    if (!ram(p, 0x830) || !ram(rows, 16) || !byte(c, tasks+4)) return false;
    unsigned fn = word(c, tasks);
    if (fn != wallyTask && fn != turnTask && fn != exitTask) return false;
    bag->timer = half(c, tasks+24);
    bag->turn = half(c, tasks+32);
    bag->departing = fn == exitTask;
    bag->actionCursor = bag->cursor = -1;

    // Task 0 destroys the list before installing the turn callback. Conversely
    // the replacement list can exist before the turn has finished.
    unsigned id = half(c, tasks+8);
    if (id >= 16 || bag->turn > 16) return false;
    unsigned list = tasks + 40*id;
    bool live = byte(c, list+4) && word(c, list) == 0x081ae459;
    bag->changing = fn == turnTask || (!live && !bag->departing);
    if (!bag->changing) {
        // Once the exit task has destroyed the list the selected item stays
        // highlighted. The only other row (Close Bag) was never selected.
        if (live && (word(c, list+8) != rows || half(c, list+20) != 2 ||
                     half(c, list+22) != 2)) return false;
        bag->cursor = live ? half(c, list+32) + half(c, list+34) : 0;
        if (bag->cursor != 0) return false;
        bag->pointer = TutorialItemPointer;
    }
    unsigned name = word(c, rows), close = word(c, rows+8);
    if (!ram(name, 24) || !ram(close, 24) || word(c, rows+4) || word(c, rows+12) != 0xfffffffe ||
        !label(c, name, 24, bag->label, sizeof(bag->label)) ||
        !label(c, close, 24, bag->close, sizeof(bag->close))) return false;

    // The tutorial only publishes Potion or Poké Ball. Resolve from the
    // published row, even when the pocket byte has already been restored.
    bag->pocket = bag->departing ? 1 : byte(c, bagMenu+9);
    if (bag->pocket > 1) return false;
    bag->item = bag->pocket ? 4 : 13;
    unsigned item = items + 44*bag->item;
    char expected[32];
    if (!label(c, item, 14, expected, sizeof(expected)) || strcmp(expected, bag->label)) return false;
    unsigned detail = word(c, item+20);
    if (detail < 0x08000000 || detail > 0x08ffff80) return false;
    if (byte(c, p+0x828) == 2) {
        // gStringVar4 now holds the formatted selection message, replacing ×1.
        if (!printedOne(c)) return false;
        bag->quantity = 1;
        detail = stringVar4;
        if (!bag->departing) {
            unsigned options = word(c, p+0x820);
            if (options != 0x08614042) return false;
            bag->actions[0] = byte(c, options);
            bag->actions[1] = byte(c, options+1);
            bag->actionCount = 2;
            bag->actionCursor = byte(c, actionCursor);
            if (bag->actionCursor >= bag->actionCount) return false;
            bag->pointer = TutorialActionPointer;
        }
    } else {
        if (half(c, stringVar4) != 0x77b9 || byte(c, stringVar4+3) != 255) return false;
        bag->quantity = (int)byte(c, stringVar4+2) - 0xa1;
        if (bag->quantity < 1 || bag->quantity > 9) return false;
    }
    return label(c, detail, 128, bag->detail, sizeof(bag->detail));
}

static bool snapshot(Core *c, TutorialFrame *t) {
    BattleFrame *f = &t->battle;
    f->flags = word(c, battleType);
    if (f->flags != 0x200 && f->flags != wallyFlags) return false;
    switch (word(c, callback2)) {
        case 0x08036761: case 0x08036fad: t->phase = TutorialSetup; break;
        case 0x08038421: t->phase = TutorialBattle; break;
        case 0x081aad8d: t->phase = TutorialBagSetup; break;
        case 0x081aad5d: t->phase = TutorialBag; break;
        case 0x08059d51: case 0x080a92f9: case 0x080a933d: t->phase = TutorialBagReturn; break;
        default: return false; // flags and both battle mons persist back on the field
    }
    if (!emeraldIsEN0(c) ||
        byte(c, playerCount) != 1) return false;

    f->frame = c->frame;
    f->count = 2;
    f->mainFunction = word(c, battleMain);
    f->attacker = f->target = f->opcode = f->levelBox.slot = -1;
    f->owner = f->cursor = f->moveSlot = f->printerOwner = -1;
    if (t->phase != TutorialSetup) {
        if (f->flags != wallyFlags || byte(c, battlerCount) != 2 || byte(c, absent)) return false;
        f->executing = word(c, execution);
        if (f->executing > 3) return false;
        if (f->mainFunction == 0x08039ecd || f->mainFunction == 0x0803abc1 ||
            f->mainFunction == 0x0803ac35 || f->mainFunction == 0x0803ac85) t->phase = TutorialSetup;
    }
    bool setup = t->phase == TutorialSetup;
    for (int i = 0; i < 2; ++i) {
        if (!battler(c, f, i, setup) || !controller(c, f, i)) return false;
    }
    if (setup) return true;
    // Wally has his own controller table. The send-out temporarily installs
    // the common no-op while its task drives the throw.
    const BattleBattler *player = &f->battlers[0];
    unsigned fn = player->controller;
    if (!(fn & 1) || ((fn < 0x081683b9 || fn > 0x0816a431) &&
        !(fn == 0x08057459 && player->command == BattleThrowMon))) return false;
    f->terrain = byte(c, battleType+4);
    f->outcome = byte(c, outcome);
    if (f->outcome != BattleOngoing && f->outcome != BattleCaught) return false;
    if (!script(c, f)) return false;

    // Released during the final fade, before the battle callback gives up VRAM.
    unsigned p = word(c, battleStruct);
    if (p) {
        if (!ram(p, 0x98)) return false;
        t->actionStep = byte(c, p+0x94);
        t->moveStep = byte(c, p+0x95);
        t->actionTimer = byte(c, p+0x96);
        t->moveTimer = byte(c, p+0x97);
        if (t->actionStep > 5 || t->moveStep > 2) return false;
    } else if (f->outcome != BattleCaught) return false;
    if (player->command == BattleChooseItem) {
        // The palette controller resets during each black-screen rebuild.
        t->bagFade = t->phase == TutorialBagSetup || t->phase == TutorialBagReturn
            ? 16 : (half(c, fadeControl) >> 6) & 31;
    }
    if (t->phase != TutorialBattle) {
        if (player->command != BattleChooseItem || fn != 0x08168611 ||
            word(c, bagMenu+4) != 0x08059d51 || byte(c, bagMenu+8) != 10) return false;
        return t->phase != TutorialBag || demonstration(c, &t->bag);
    }
    actors(c, t);
    return presentation(c, t);
}

bool tutorialRead(TutorialFrame *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    GameReadPort reader;
    if (!gameReadPort(&reader) || !reader.advanced) return false;
    if (!snapshot(&reader, out)) {
        memset(out, 0, sizeof(*out));
        return false;
    }
    out->battle.valid = true;
    return true;
}
