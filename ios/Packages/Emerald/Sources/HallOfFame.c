#include "GameRead.h"
#include "EmeraldVersion.h"
#include "HallOfFame.h"
#include "BagText.h"
#include "PartyName.h"

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned half(const GameReadPort *c, unsigned a) { return c->half(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }
static bool ram(unsigned p, unsigned n) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000-n;
}
enum {
    callback = 0x030022c4, tasks = 0x03005e00, script = 0x03000e48,
    sprites = 0x02020630, party = 0x020244ec, count = party-3, hallTeam = 0x0203bcd8,
    save1 = 0x03005d8c, save2 = 0x03005d90, palette = 0x02037fd8,
    overworld = 0x08085e5d, hallInit = 0x08173695, ceremony = 0x08173561
};

// The Champion script hides the walking player before issuing warp.
// During LoadMap the save-block pointers move. Read the warp and layout
// directly, and relinquish the stage when the field callback returns.
bool hallEntrance(HallGateSignal *out) {
  const GameReadPort *c = gameReadFrame();
  if (!out || !c || !emeraldCrcIsEN0(c))
    return false;
  unsigned cb = word(c, callback), pc = word(c, script);
  HallGateSignal s = {0};
  if (cb == overworld) {
    if ((pc != 0x08228bdd && pc != 0x08228be8 && pc != 0x08228be9) ||
        !byte(c, 0x03000f2c) || word(c, 0x02037318) != 0x0842dc80)
      return false;
    bool hidden = false;
    for (unsigned i = 0; i < 16; ++i) {
      unsigned o = 0x02037350 + 36 * i;
      if ((half(c, o) & 0x2001) == 0x2001 && byte(c, o + 8) == 255)
        hidden = true;
    }
    if (!hidden)
      return false;
    s.fade = (half(c, palette) >> 6) & 31;
    if (s.fade > 16)
      return false;
  } else {
    if ((cb != 0x08085fcd && cb != 0x08137201 && cb != 0x08085ffd) ||
        word(c, 0x02037318) != 0x084570a4)
      return false;
    s.fade = 16;
    s.loading = true;
    s.stage = byte(c, 0x030026f8);
  }
  if (pc != 0x08228bdd && half(c, 0x020322e4) != 0x0b10)
    return false;
  s.count = byte(c, count);
  if (s.count < 1 || s.count > 6)
    return false;
  for (int i = 0; i < s.count; ++i) {
    if ((byte(c, party + 100 * i + 19) & 7) != 2)
      return false;
    s.party[i] = word(c, party + 100 * i);
  }
  *out = s;
  return true;
}

// The PC viewer shares the ceremony callback but has its own tasks.
// Never cover Wallace's lines, a save error, or any part of the credits.
bool hallRead(HallSignal *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out || !c) return false;
    unsigned cb = word(c,callback);
    if (cb != overworld && cb != hallInit && cb != ceremony) return false;
    unsigned p = word(c,save1);
    if (!ram(p,6) || half(c,p+4) != 0x0b10 || half(c,p) != 7 || half(c,p+2) != 5)
        return false;
    unsigned trainer = word(c,save2);
    if (!ram(trainer,24) || byte(c,trainer+8)>1 || byte(c,trainer+16)>=60 ||
        !emeraldHeaderIsBPEE0(c)) return false;
    unsigned pc = word(c,script), n = byte(c,count);
    if (!n || n>6) return false;
    HallSignal s = {.frame = c->frame, .count = n, .hours = half(c,trainer+14),
                    .minutes = byte(c,trainer+16)};
    if (cb == overworld) {
        if (word(c,0x02037318) != 0x084570a4 || !byte(c,0x03000f2c)) return false;
        if (pc == 0x082298c4) {
            s.phase = HallRegister;
            // Each socket lights with its actual ball sprite.
            for (unsigned i=0; i<64; ++i) {
                unsigned o = sprites + 68*i;
                if ((byte(c,o+62)&1) && word(c,o+28)==0x080b6829) ++s.loaded;
            }
        } else if (pc == 0x082298c7 || pc == 0x082298ef || pc == 0x082298f2) {
            s.phase = HallGather;
            s.loaded = n;
            s.fade = (half(c,palette)>>6)&31;
        } else return false;
    } else {
        if (pc != 0x082298f3) return false;
        s.loaded = n;
        if (cb == hallInit) {
            s.phase = HallGather;
            s.fade = 16;
        } else {
            if (byte(c,tasks+4)!=1) return false;
            unsigned fn = word(c,tasks), slot = half(c,tasks+10), timer = half(c,tasks+14);
            if (fn != 0x0817371d && (half(c,tasks+12) != n || slot >= n)) return false;
            s.index = slot;
            switch (fn) {
            case 0x0817371d: case 0x081738bd:
                s.phase = HallGather; s.fade = 16; break;
            case 0x081739c5: case 0x08173a5d:
                s.phase = HallSaving; break;
            case 0x08173a8d: case 0x08173aa9: case 0x08173bc1:
                s.phase = HallSummon; break;
            case 0x08173c35:
                if (timer>120) return false;
                s.phase = HallMember; s.elapsed = 120-timer; break;
            case 0x08173d25: case 0x08173dc1:
                if (timer>400) return false;
                s.phase = HallTeam; s.elapsed = fn==0x08173d25 ? 0 : 400-timer; break;
            case 0x08173ea5: case 0x08173ee5:
                s.phase = HallTrainer; break;
            case 0x08173f85: {
                unsigned id = half(c,tasks+16);
                if (id>=64 || timer>120) return false;
                unsigned x = half(c,sprites + 68*id + 32);
                if (x<120 || x>192) return false;
                s.phase = HallTrainer; s.elapsed = 131-timer + (x-120); break;
            }
            case 0x08174029:
                s.phase = HallCongrats; s.ready = !half(c,0x030022ec); break;
            case 0x08174061: case 0x081740b1:
                s.phase = HallLeave;
                s.fade = fn==0x08174061 ? 0 : (half(c,palette)>>6)&31;
                break;
            default: return false;
            }
        }
    }
    *out = s;
    return true;
}

bool hallLabels(HallLabels *out) {
    HallSignal s;
    if (!out || !hallRead(&s)) return false;
    const GameReadPort *c = gameReadFrame();
    unsigned p = word(c,save2);
    *out = (HallLabels){.id=half(c,p+10), .female=byte(c,p+8)};
    return readPartyName(c,p,7,out->trainer) &&
        menuText(c,0x0859c6c6,20,out->title,32) && menuText(c,0x085e8b3e,32,out->welcome,64) &&
        menuTextUntil(c,0x085e8bba,16,out->saving,32,0xfe) &&
        menuText(c,0x085e8bc2,40,out->power,64) &&
        menuTextUntil(c,0x085e8c14,22,out->champion,32,0xfe) &&
        menuText(c,0x085e8c25,24,out->congrats,32) &&
        menuText(c,0x085e8c36,8,out->number,16) && menuText(c,0x085e8c3b,8,out->level,16) &&
        menuText(c,0x085e8c48,8,out->name,16) && menuText(c,0x085e84ce,8,out->time,16) &&
        menuText(c,0x085e8c4d,8,out->identifier,16);
}

// The inductees are the 20-byte records constructed by the game for
// flash. Compare to this party so stale or partial records never surface.
bool hallRecords(HallRecord out[6]) {
    HallSignal s;
    if (!out || !hallRead(&s) || s.phase < HallSaving) return false;
    const GameReadPort *c = gameReadFrame();
    unsigned data = word(c,hallTeam);
    if (!ram(data,120)) return false;
    bool national = byte(c,word(c,save2)+19)==0xda;
    for (int i=0; i<s.count; ++i) {
        unsigned p = data + 20*i, slot = party+100*i;
        unsigned value = half(c,p+8), id = value & 511, level = value >> 9;
        if (!id || id>411 || (id>251 && id<277) || !level || level>100 ||
            word(c,p) != word(c,slot+4) || word(c,p+4) != word(c,slot) ||
            level != byte(c,slot+84) || (byte(c,slot+19)&7)!=2) return false;
        unsigned gender = byte(c,0x083203cc+28*id+16);
        HallRecord r = {.trainer=word(c,p), .personality=word(c,p+4),
            .species=id, .level=level, .number=half(c,(national?0x0831dc82:0x0831d94c)+2*(id-1)),
            .gender=gender==255?0:gender==254 || byte(c,p+4)<gender?2:1};
        if (!national && r.number>202) r.number = 0;
        if (!readPartyName(c,p+10,10,r.nick) ||
            !menuText(c,0x083185c8+11*id,11,r.name,sizeof(r.name))) return false;
        out[i] = r;
    }
    return true;
}

// English Emerald. The game selects the creatures, runs the slide and
// bicycle actors and turns each page, including on a sped-up second run.
enum { credits = 0x081754dd, roll = 0x0203bce8, pageTable = 0x085e6af4 };

static const GameReadPort *creditPort(void) {
    const GameReadPort *c = gameReadFrame();
    return c && word(c,callback) == credits && emeraldHeaderIsBPEE0(c) ? c : NULL;
}

bool creditsPage(int page, CreditLine lines[CreditLines]) {
    const GameReadPort *c = creditPort();
    if (!c || !lines || page < 1 || page > CreditPages) return false;
    unsigned row = pageTable + (page-1)*CreditLines*4;
    for (int i=0; i<CreditLines; ++i) {
        unsigned entry = word(c,row+4*i);
        if ((entry&7) != 4 || entry < 0x085e65fc || entry > pageTable-8 || byte(c,entry+1)>1)
            return false;
        unsigned p = word(c,entry+4);
        if (p < 0x085e5bf7 || p >= 0x085e65fc) return false;
        lines[i] = (CreditLine){.heading=byte(c,entry+1)};
        if (byte(c,p)!=255 && !menuText(c,p,0x085e65fc-p,lines[i].text,sizeof(lines[i].text)))
            return false;
    }
    return true;
}

// Resolve the roll once when entering the credits or restoring a checkpoint.
// The list in work RAM uses national numbers, the mesh catalog uses species.
bool creditsRoll(int32_t species[CreditSlides]) {
    const GameReadPort *c = creditPort();
    if (!c || !species) return false;
    unsigned p = word(c,roll);
    if (!ram(p,150) || half(c,p+148) != CreditSlides) return false;
    unsigned lookup[387] = {0};
    for (unsigned id=1; id<=411; ++id) {
        if (id>251 && id<277) continue;
        unsigned num = half(c,0x0831dc82 + 2*(id-1));
        if (!num || num>386 || lookup[num]) return false;
        lookup[num] = id;
    }
    for (int i=0; i<CreditSlides; ++i) {
        unsigned num = half(c,p+2*i);
        if (num>386 || !lookup[num]) return false;
        species[i] = lookup[num];
    }
    return true;
}

// The first road is already known when the ceremony releases its task.
// Wait for the real sprite list and portrait table before adding the cast.
static bool firstRoad(const GameReadPort *c, CreditSignal *out) {
  if (!emeraldCrcIsEN0(c) || word(c, script) != 0x082298f3 || word(c, roll))
    return false;
  unsigned player = word(c, save2), stage = byte(c, 0x030026f8);
  if (!ram(player, 12) || byte(c, player + 8) > 1 || stage > 2)
    return false;
  unsigned display = half(c, 0x04000000);
  if (word(c, tasks) == 0x081740b1) {
    if (byte(c, tasks + 4) || stage || display != 0x1040 ||
        half(c, palette) != 0x8400)
      return false;
  } else if (word(c, tasks) != 0x08175745 || byte(c, tasks + 4) != 1 ||
             half(c, tasks + 34) != 1 || half(c, tasks + 22) ||
             half(c, palette) || display)
    return false;
  *out = (CreditSignal){.frame = c->frame,
                        .fade = 16,
                        .female = byte(c, player + 8),
                        .cycling = true,
                        .player = 272,
                        .rival = 272,
                        .loading = true};
  return true;
}

bool creditsRead(CreditSignal *out) {
  const GameReadPort *c = gameReadFrame();
  if (out && c && word(c, callback) == 0x08175621)
    return firstRoad(c, out);
  c = creditPort();
  if (!out || !c || byte(c, tasks + 4) != 1)
    return false;
  unsigned fn = word(c, tasks), mode = half(c, tasks + 34),
           pageID = half(c, tasks + 38);
  unsigned player = word(c, save2);
  if (pageID >= 16 || (mode != 1 && mode != 2) || !ram(player, 12) ||
      byte(c, player + 8) > 1)
    return false;
  unsigned page = tasks + 40 * pageID, state = half(c, page + 8),
           number = half(c, page + 12);
  unsigned fade = (half(c, palette) >> 6) & 31;
  CreditSignal s = {.frame = c->frame,
                    .scene = half(c, tasks + 22),
                    .female = byte(c, player + 8),
                    .cycling = mode == 1,
                    .player = 272,
                    .rival = 272};
  if (s.scene > 4 || number > CreditPages || fade > 16)
    return false;
  switch (fn) {
  case 0x08175745:
  case 0x08175775:
    break; // fade in and active scene
  case 0x08175809:
    s.cycling = false;
    break; // still fading the portraits
  case 0x081758a5:
    s.cycling = true;
    break; // still fading the riders
  case 0x08175849:
  case 0x081758e5:
    s.fade = 16;
    break; // reconstructing sprites
  case 0x08175a9d:
  case 0x08175ae5:
    break; // last ride home
  default:
    return false; // unaltered copyright card and end artwork
  }
    bool leaving = half(c,tasks+16)==1;
    if (leaving) {
        if (number!=CreditPages || s.scene!=4 || mode!=1) return false;
        s.shown=CreditSlides;
    } else {
        if (word(c,page)!=0x08175da1 || byte(c,page+4)!=1 || half(c,page+10)!=0 ||
            (state>5 && state!=10)) return false;
        if (state>=3 && state<=5) {
            if (!number) return false;
            s.page=number;
            s.ink=state==4 ? 16 : 16-fade;
        }
        unsigned data = word(c,roll);
        if (!ram(data,150) || half(c,data+148)!=CreditSlides) return false;
        s.shown=half(c,data+142);
        if (s.shown>CreditSlides) return false;
    }
    if (word(c,palette-4)==0xffffffff) s.fade=fade;
    if (s.fade<16 && s.cycling) {
        unsigned a = half(c,tasks+18), b = half(c,tasks+20);
        if (a>=64 || b>=64) return false;
        unsigned first = sprites + a*68, second = sprites + b*68;
        if (word(c,first+28)!=0x08176ee9 || word(c,second+28)!=0x08176f91) return false;
        s.player=(int16_t)half(c,first+32);
        s.rival=(int16_t)half(c,second+32);
    } else if (s.fade<16) {
        for (unsigned i=0; i<64; ++i) {
            unsigned o=sprites+68*i;
            if ((byte(c,o+62)&5)!=1 || word(c,o+28)!=0x08177051) continue;
            unsigned slot=half(c,o+48), zoom=half(c,o+50), phase=half(c,o+46);
            if (slot<1 || slot>3 || slot>(unsigned)s.shown || zoom>256 ||
                phase<1 || phase>3 || half(c,o+58)!=i) return false;
            unsigned opacity=phase==3 ? half(c,o+52) : 16;
            if (opacity>16) return false;
            // Each new portrait occupies the next of three slots. A previous
            // portrait can still be fading while the next one is growing.
            int slide=s.shown-1-(s.shown-slot)%3;
            s.portraits[slot-1]=(CreditPortrait){slide,(int16_t)half(c,o+32),zoom,opacity};
        }
    }
    *out = s;
    return true;
}

// After the riders leave, BPEE fades an empty stage in and out, then
// constructs the wordmark and waits for newKeys or its own timeout.
bool hallEnding(HallEnding *out) {
  const GameReadPort *c = creditPort();
  if (!out || !c || byte(c, tasks + 4) != 1)
    return false;
  HallEnding s = {.frame = c->frame};
  switch (word(c, tasks)) {
  case 0x08175b1d: {
    // The road fades out, then BG0 is reset. The party already defines
    // the vista. Do not decode letter tiles until BG0 belongs to the finale.
    if (!emeraldCrcIsEN0(c) || word(c, roll) || half(c, tasks + 16) != 1 ||
        half(c, tasks + 22) != 4 || half(c, tasks + 34) != 1 ||
        half(c, tasks + 8))
      return false;
    unsigned display = half(c, 0x04000000);
    if (display == 0x1f40 && half(c, palette) == 0x8400)
      s.loading = 1;
    else if (!display && !half(c, palette))
      s.loading = 2;
    else
      return false;
    break;
  }
  case 0x08175b91:
  case 0x08175bd9:
    break;
  case 0x08175c35:
    s.title = true;
    s.ready = !(byte(c, palette + 3) & 0x80) && half(c, tasks + 8) != 0;
    break;
  case 0x08175cc9:
    s.title = s.leaving = true;
    break;
  default:
    return false;
  }
  s.fade = (half(c, palette) >> 6) & 31;
  s.count = byte(c, count);
  if (s.fade > 16 || s.count < 1 || s.count > 6)
    return false;
  for (int i = 0; i < s.count; ++i) {
    if ((byte(c, party + 100 * i + 19) & 7) != 2)
      return false;
    s.party[i] = word(c, party + 100 * i);
  }
  if (s.loading) {
    *out = s;
    return true;
  }
  // BG0 screen block 7, columns 3...26. Decode only the letter pieces,
  // including their orientation. Never sample a composed video frame.
  int pieces = 0;
  for (int i = 0; i < 120; ++i) {
    unsigned tile = half(c, 0x06003800 + 2 * ((7 + i / 24) * 32 + 3 + i % 24));
    if (tile == 1)
      continue;
    if (!s.title || (tile & 0xf000) || (tile & 1023) < 80 || (tile & 1023) > 89)
      return false;
    s.letters[i] = tile;
    ++pieces;
  }
  if (s.title) {
    if (!pieces)
      return false;
    for (int i = 0; i < 80; ++i)
      s.strokes[i] = word(c, 0x06000000 + 80 * 32 + i * 4);
  }
  *out = s;
  return true;
}
