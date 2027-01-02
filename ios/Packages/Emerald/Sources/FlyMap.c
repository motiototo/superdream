#include "GameRead.h"
#include "EmeraldVersion.h"
#include "FlyMap.h"
#include "PartyRoster.h"
#include "BagIcon.h"
#include "BagText.h"

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
enum {
    callback=0x030022c4, field=0x08085e5d, map=0x081248d5,
    data=0x0203a148, sprites=0x02020630, tasks=0x03005e00,
    records=0x085a147c, grid=0x085a096c, warp=0x020322e4,
    mapIn=0x08124d15, mapIdle=0x08124d65, mapOut=0x08124e0d,
    liftTask=0x080b6a25, departTask=0x080b91d5,
    landTask=0x080b6b0d, dropTask=0x080b97d5
};

static unsigned task(const GameReadPort *c,unsigned fn) {
    for(unsigned p=tasks;p<tasks+16*40;p+=40)
        if(byte(c,p+4)==1 && word(c,p)==fn)return p;
    return 0;
}

static unsigned mapObject(const GameReadPort *c) {
    if (!c || word(c,callback)!=map) return 0;
    unsigned p=word(c,data);
    if ((p&3) || p<0x02000000 || p>0x02040000-0xa74 || word(c,data-4)!=p+8 ||
        word(c,p+36)!=sprites || word(c,p+40)!=sprites+68 ||
        word(c,sprites+28)!=0x08124089 || word(c,sprites+68+28)!=0x081244ed) return 0;
    return p;
}

bool flyChart(FlightPin pins[17],uint8_t sections[420]) {
    const GameReadPort *c=gameReadFrame();
    if (!pins || !sections || !c ||
        (!mapObject(c) && (word(c,callback)!=field ||
                           (!task(c,liftTask) && !task(c,landTask))))) return false;
    return regionChart(pins, sections);
}

bool regionChart(FlightPin pins[17], uint8_t sections[420]) {
  const GameReadPort *c = gameReadFrame();
  if (!pins || !sections || !c || !c->advanced || !emeraldCrcIsEN0(c))
    return false;
  for (unsigned i = 0; i < 420; i++)
    sections[i] = byte(c, grid + i);
  for (unsigned i = 0; i < 17; i++) {
    unsigned id = i == 16 ? 58 : i; // Battle Frontier
    unsigned p = records + 8 * id;
    unsigned x = byte(c, p), y = byte(c, p + 1), w = byte(c, p + 2),
             h = byte(c, p + 3);
    unsigned text = word(c, p + 4);
    if (!w || !h || x + w > 28 || y + h > 15 || text < 0x08000000 ||
        text > 0x08ffffe0 || sections[y * 28 + x] != id)
      return false;
    pins[i] =
        (FlightPin){.section = id, .x = x, .y = y, .width = w, .height = h};
    if (!menuText(c, text, 32, pins[i].name, sizeof(pins[i].name)))
      return false;
  }
  return true;
}

static bool readMap(const GameReadPort *c,FlightState *state) {
    unsigned p=mapObject(c);
    if(!p)return false;
    unsigned fn=word(c,p),move=word(c,p+32);
    if((fn!=mapIn && fn!=mapIdle && fn!=mapOut) ||
       (move!=0x081230c5 && move!=0x08123191))return false;
    *state=(FlightState){
        .tick=word(c,0x030022e0),
        .phase=fn!=mapOut ? FlyPicking : byte(c,p+0xa72) ? FlyAccept : FlyCancel,
        .section=half(c,p+8),.kind=byte(c,p+10),.part=byte(c,p+11),
        .moving=move==0x08123191,
        .ready=fn==mapIdle && !(byte(c,0x02037fdb)&128),
        .x=half(c,sprites+32),.y=half(c,sprites+34),
        .homeX=half(c,sprites+68+32),.homeY=half(c,sprites+68+34)
    };
    if(state->section>213 || state->kind>4 || state->x<12 || state->x>228 ||
       state->y<20 || state->y>132 || state->homeX>240 || state->homeY>160 ||
       !menuText(c,p+12,17,state->label,sizeof(state->label)))return false;

    // Disabled locations use the dummy callback. Ignore the visibility bit:
    // the selected town blinks while it is still a valid destination.
    for(unsigned i=2;i<20;i++) {
        unsigned obj=sprites+68*i;
        if(!(byte(c,obj+62)&1) || word(c,obj+28)!=0x08124cbd) continue;
        unsigned id=half(c,obj+46);
        if(id<16) state->destinations |= 1u<<id;
        else if(id==58) state->destinations |= 1u<<16;
    }
    return true;
}

// gPartyMenu.slotId survives the chart and the map load. Resolve that
// exact party record, including on restore. The effect argument changes
// from slot to species during the call, then gets reused by the warp.
static void readCarrier(const GameReadPort *c, FlightState *state) {
  unsigned slot = byte(c, 0x0203cec4 + 13), count = byte(c, 0x020244e9);
  unsigned save = word(c, 0x03005d90);
  if (!c->advanced || !emeraldCrcIsEN0(c) || count > 6 || slot >= count ||
      save < 0x02000000 || save > 0x0203fff4 || byte(c, save + 8) > 1)
    return;
  unsigned mon = 0x020244ec + 100 * slot, id;
  if (growthData(c, mon, &id) < 0 || !id || id > 411)
    return;
  if (state->phase == FlyLift) {
    unsigned arg = half(c, 0x02038c08);
    if (state->stage == 1 && arg != slot)
      return;
    if (state->stage == 2 && (arg != id || half(c, 0x0203ccee) != id))
      return;
  }
  unsigned value = word(c, mon) ^ word(c, mon + 4);
  state->shiny = ((value >> 16) ^ (value & 65535)) < 8;
  state->carrier = id;
  state->girl = byte(c, save + 8);
}

bool flyRead(FlightState *state) {
    const GameReadPort *c=gameReadFrame();
    if(!c || !state) return false;
    unsigned cb=word(c,callback);
    if (cb == map) {
      if (!readMap(c, state))
        return false;
      if (state->phase != FlyCancel)
        readCarrier(c, state);
      return true;
    }
    *state=(FlightState){.section=-1};
    // Both loaders are shared. The Swift session can retain them only
    // between a positive selection and the corresponding Fly task.
    if(cb==0x080860c9 || cb==0x080860f5) state->phase=FlyReturn;
    else if(cb==0x08085fcd || cb==0x08137201 || cb==0x08085ffd) state->phase=FlyCross;
    else if(cb==field && task(c,liftTask)) {
        unsigned depart=task(c,departTask);
        state->phase=FlyLift;
        state->stage=depart ? half(c,depart+8):0;
    } else if(cb==field && task(c,landTask)) {
        unsigned drop=task(c,dropTask);
        state->phase=FlyLand;
        state->stage=drop ? half(c,drop+8):0;
        // The first half counts down 17..0, the second counts back up
        // to 18. Report the same continuous descent after a restore.
        if(state->stage==1)state->descent=18+half(c,drop+12);
        if(state->stage==2)state->descent=18-half(c,drop+12);
    } else return false;
    state->tick=word(c,0x030022e0);
    // A checkpoint can resume partway through the flight without ever
    // visiting the menu. Use the installed warp for the destination pin.
    if(!byte(c,warp) && byte(c,warp+1)<16)
        state->section=(byte(c,warp+1)+7)%16;
    if (state->phase==FlyLift || state->phase==FlyLand) {
      readCarrier(c, state);
      // During a cold in-flight resume the original map sprites are
      // gone. Town visit flags 0x86f...0x87e are still in SaveBlock1.
      // Do not use this to authorize Fly input. Only the live map can.
      unsigned block = word(c, 0x03005d8c);
      if (block >= 0x02000000 && block < 0x0203e000) {
        for (unsigned i = 0; i < 16; i++) {
          unsigned flag = 0x86f + i;
          if (byte(c, block + 0x1270 + flag / 8) & (1u << (flag % 8)))
            state->destinations |= 1u << i;
        }
      }
        unsigned record=records+8*byte(c,0x0203732c);
        state->homeX=12+8*byte(c,record);
        state->homeY=20+8*byte(c,record+1);
    }
    return true;
}

bool flyPortrait(uint32_t pixels[4096]) {
    const GameReadPort *c=gameReadFrame();
    if(!c || !pixels || word(c,callback)!=field || !task(c,liftTask))return false;
    for(unsigned p=sprites;p<sprites+64*68;p+=68) {
        if((byte(c,p+62)&5)==1 && word(c,p+28)==0x080b8d05)
            return menuPortrait(c,p,3,pixels);
    }
    return false;
}
