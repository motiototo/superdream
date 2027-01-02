#include "GameRead.h"
#include "EmeraldVersion.h"
#include "WallyIntro.h"

// English Emerald revision 0, GBA bus addresses.
enum {
    callback2 = 0x030022c4, tasks = 0x03005e00, saveBlock = 0x03005d8c,
    mainFunction = 0x03005d04, printer = 0x020201b0, sprites = 0x02020630,
    battleType = 0x02022fec, spriteIDs = 0x020241e4, monTemplate = 0x0202499c,
    ballTemplate = 0x0832c588
};

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }

static unsigned task(const GameReadPort *c, unsigned fn) {
    for (unsigned p = tasks; p < tasks + 16*40; p += 40)
        if (byte(c, p+4) == 1 && word(c, p) == fn) return p;
    return 0;
}

bool wallyIntroPan(void) {
    const GameReadPort *c = gameReadFrame();
    if (!c || !c->advanced || word(c, callback2) != 0x08085e51 ||
        word(c, battleType) != 0x200 || !byte(c, 0x03000f2c)) return false;
    // Both the suspended field and the live battle task must agree on
    // Route 102. The old battle mons and outcome are stale here.
    unsigned save = word(c, saveBlock);
    if (save < 0x02000000 || save > 0x0203fffa || half(c, save+4) != 0x1100 ||
        word(c, 0x02037318) != 0x083ec454 || !task(c, 0x080b05f1)) return false;
    uint32_t crc = c->crc32;
    return emeraldCrc32IsEN0(crc);
}

// The cry routines replace sprite data[2] (normally species) with their
// animation step. Follow the battler's live slot through that interval.
static unsigned battler(const GameReadPort *c, int side) {
    unsigned id = byte(c, spriteIDs+side), s = sprites + 68*id;
    return id < 64 && (byte(c, s+62) & 1) && word(c, s+20) == monTemplate ? s : 0;
}

static bool report(WallyIntroFrame *out, int phase, int step) {
    *out = (WallyIntroFrame){phase, step};
    return true;
}

static bool flight(const GameReadPort *c, WallyIntroFrame *out) {
    enum { full = 1310, third = full/3, rise = 7, crest = 26, fall = 10 };
    for (unsigned s = sprites; s < sprites + 64*68; s += 68) {
        if ((byte(c, s+62) & 5) != 1 || word(c, s+20) != ballTemplate) continue;
        unsigned fn = word(c, s+28);
        if (fn == 0x080761b5) return report(out, WallyCast, 0);
        if (fn != 0x08076205 || half(c, s+58) != full) return false;
        // data[0] repeats for three ticks near the top. Invert the unsigned
        // arc accumulator instead. Seven full steps, 26 at one third speed
        // (integer division), then ten full steps down to the release.
        unsigned angle = half(c, s+60);
        if (angle <= rise*full)
            return angle % full == 0 && report(out, WallyCast, 1 + angle/full);
        angle -= rise*full;
        if (angle <= crest*third)
            return angle % third == 0 && report(out, WallyCast, 1 + rise + angle/third);
        angle -= crest*third;
        return angle <= fall*full && angle % full == 0 &&
               report(out, WallyCast, 1 + rise + crest + angle/full);
    }
    return false;
}

static bool sendOut(const GameReadPort *c, const TutorialFrame *t, WallyIntroFrame *out) {
    const BattleBattler *a = &t->battle.battlers[0];
    if (a->command != BattleThrowMon) return false;
    if (a->controller == 0x08057459) {
        unsigned windup = task(c, 0x0816ac05);
        if (!windup) return false;
        int n = half(c, windup+10);
        return n >= 1 && n <= 31 && report(out, WallyCast, n-33);
    }
    if (a->controller != 0x0816864d) return false;
    if (t->ball.phase == TutorialSendOut) return flight(c, out);
    unsigned s = battler(c, 0);
    if (!s) return false;
    switch (word(c, s+28)) {
        case 0x08007429:
            if (t->ball.phase == TutorialRelease) return report(out, WallyEmerge, 0);
            // One dispatch between the trainer task and ball creation.
            return (byte(c, s+62) & 4) && half(c, s+50) == 288 &&
                   report(out, WallyCast, -1);
        case 0x08039e45: {
            // The light task starts on the lid's first animation tick and
            // retires one tick before the battler starts its own animation.
            unsigned light = task(c, 0x08171e51);
            int n = light ? half(c, light+8) : 16;
            return n >= 1 && n <= 16 && report(out, WallyEmerge, n);
        }
        case 0x08183c4d: return report(out, WallyEmerge, 17);
        case 0x08183b4d: {
            // Two passes, each with three six-tick legs and a turnaround.
            int leg = half(c, s+52), n = half(c, s+50), left = half(c, s+58);
            if (left < 1 || left > 2 || leg > 3 || n > 6) return false;
            // The turnaround has already decremented the pass count.
            int within = leg == 3 ? 0 : leg*6 + n;
            return report(out, WallyEmerge, 17 + (2-left)*19 + within);
        }
        case 0x08184d89: return report(out, WallyEmerge, 55);
        default: return false;
    }
}

bool wallyIntroRead(const TutorialFrame *t, WallyIntroFrame *out) {
    if (!out) return false;
    *out = (WallyIntroFrame){0};
    if (!t || t->phase != TutorialBattle) return false;
    const BattleFrame *f = &t->battle;
    const GameReadPort *c = gameReadFrame();
    if (!f->valid || f->flags != 0x204 || f->count != 2 || f->menu || f->outcome ||
        f->battlers[0].mon.species != 288 || f->battlers[1].mon.species != 392 ||
        !c || !c->advanced || c->frame != f->frame ||
        word(c, callback2) != 0x08038421 || word(c, battleType) != f->flags ||
        word(c, mainFunction) != f->mainFunction) return false;

    switch (f->mainFunction) {
        case 0x0803af81: {
            if (f->battlers[0].command == BattleTrainerIntro) {
                int x = t->wally.x;
                return t->wally.visible && x >= 80 && x <= 320 &&
                       report(out, WallySlide, (320-x)/2);
            }
            unsigned s = battler(c, 1);
            if (!s) return false;
            switch (word(c, s+28)) {
                case 0x08039895: case 0x08182d25: return report(out, WallyCry, 0);
                case 0x08180715: {
                    int n = half(c, s+50);
                    return n <= 97 && report(out, WallyCry, n);
                }
                case 0x08184d89: case 0x08007429: return report(out, WallyCry, 97);
                default: return false;
            }
        }
        case 0x0803b159: return report(out, WallyWatch, 0);
        case 0x0803b3cd: {
            // The printer waits 127 ticks after the last glyph. Text speed
            // and held buttons can change when that wait begins.
            int left = f->printerStep == 6 ? byte(c, printer+30) : f->textOffset < 23 ? 127 : 0;
            return left <= 127 && report(out, WallyWatch, 127-left);
        }
        case 0x0803b4c9: return report(out, WallyCall, f->textOffset);
        case 0x0803b629: return sendOut(c, t, out);
        default: return false;
    }
}
