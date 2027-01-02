#include "GameRead.h"
#include "EmeraldVersion.h"
#include "EmeraldAddrs.h"
#include "LilycoveLady.h"
#include "BagText.h"
#include "Game.h"
#include <stdlib.h>
#include <string.h>
static unsigned byte(unsigned a){return gameReadFrame()->byte(a);}
static int half(unsigned a){return (int16_t)gameReadFrame()->half(a);}
static unsigned word(unsigned a){return gameReadFrame()->word(a);}
static unsigned saveBlock(void){return word(0x03005d8c);}
static const unsigned map=0x02037318;
// Stage 6: gameLocked, townDoors and townActors read their addresses from
// emeraldFieldAddrs() (EN0 table = the old literals on every cartridge but a
// Japanese CRC). sLockFieldControls has the same address in both versions.
bool gameLocked(void){
    const EmeraldAddrs *A=emeraldFieldAddrs(gameReadFrame());
    return A&&byte(A->sLockFieldControls)!=0;
}
bool townActive(void){
    if(word(0x030022c4)!=0x08085e5d)return false;
    unsigned p=saveBlock(),layout=word(map);
    return p>=0x02000000&&p<0x02040000&&half(p+4)==0x0900&&
        layout>=0x08000000&&layout<0x09000000&&word(layout)==20&&word(layout+4)==20;
}
void townCells(uint16_t *out){
    for(int z=0;z<20;z++)for(int x=0;x<20;x++)
        *out++=half(0x02032318+2*((z+7)*35+x+7));
}
int townDoors(int32_t *out){
    const EmeraldAddrs *A=emeraldFieldAddrs(gameReadFrame());
    if(!A)return 0;
    unsigned events=word(A->gMapHeader_events),p=word(events+8);
    int n=byte(events+1);
    if(n>16)return 0;
    for(int i=0;i<n;i++,p+=8){*out++=half(p);*out++=half(p+2);}
    return n;
}
// BPEE VAR_OBJ_GFX_ID_0 ... _F live in SaveBlock1.vars[0x10 ... 0x1f].
// Spawned objects already carry their current graphic. Resolve only an
// actual reference, reading the current save pointer again after a restore.
// Keep an invalid reference unresolved so the profile can use native video.
static unsigned objectGraphic(unsigned graphic) {
    if (graphic < 240 || graphic > 255) return graphic;
    unsigned save = saveBlock();
    if ((save & 3) || save < 0x02000000 || save > 0x02040000 - (0x139c + 2 * 0x20))
        return graphic;
    unsigned value = (uint16_t)half(save + 0x139c + 2 * (0x10 + graphic - 240));
    return value < 239 ? value : graphic;
}
static unsigned activeTask(unsigned callback);
static bool apprenticeAvatar(unsigned index, unsigned slot, unsigned object);

// Start's fade after Bag can cull the player sprite for one or two
// VBlanks. Use the live object only under that specific menu, while
// stationary and still bound to the current player and sprite.
static bool returningFromBag(unsigned index, unsigned slot, unsigned object) {
  return word(0x030022c4) == 0x08085e5d && gameLocked() && !word(0x03000e48) &&
         word(0x03005df4) == 0x0809fc25 && byte(0x02037594) == index &&
         byte(0x02037595) == slot && word(object + 16) == word(object + 20) &&
         word(0x0600f828) == 0xe2140000 && word(0x0600f838) == 0xe216e215 &&
         activeTask(0x080af661);
}

int townActors(FieldActor *out){
    int n=0;
    bool occupied[256]={0};
    const EmeraldAddrs *A=emeraldFieldAddrs(gameReadFrame());
    if(!A)return 0;
    // The exceptions below (Sootopolis layout pointer, the Bag return, the
    // apprentice, variable graphics and the distant SaveBlock1 templates)
    // use English-only addresses or offsets not confirmed for Japanese.
    const bool en=A==&kEmeraldAddrsEN0;
    for(unsigned i=0;i<16;i++){
        unsigned o=A->gObjectEvents+i*36,id=byte(o+8),slot=byte(o+4);
        if(!(byte(o)&1)||slot>=64)continue;
        unsigned s=A->gSprites+68*slot;
        occupied[id]=true;
        // Sootopolis runs object 127 as the camera. The locked hero
        // remains on the shore (or their mount) while the sprite is culled.
        // A deliberately hidden object is still excluded by bit 5.
        if (byte(o + 1) & 32)
          continue;
        if (byte(s + 62) & 4) {
          bool offscreen = byte(o + 1) & 64;
          if (!offscreen)
            continue;
          if (id == 255 && !(en && word(A->gMapHeader) == 0x08469200 && gameLocked()) &&
              !(en && returningFromBag(i, slot, o)) && !(en && apprenticeAvatar(i, slot, o)))
            continue;
        }
        if(id==255&&!(byte(o+2)&1))continue;
        int x=half(o+16)-7,z=half(o+18)-7,dx=x+7-half(o+20),dz=z+7-half(o+22);
        float t=1;
        if(abs(dx)+abs(dz)==1)t=(((half(s+32)-8)*dx+half(s+34)*dz)&15)/16.f;
        unsigned action=byte(o+28);
        // A boulder is centred eight pixels above the trainer baseline.
        // Its slow step advances one pixel every two ticks. Read the live
        // progress counter to avoid a half-tile wrap on vertical pushes.
        if (byte(o + 5) == 87 && action >= 4 && action <= 7 &&
            abs(dx) + abs(dz) == 1) {
          unsigned moved = half(s + 56);
          if (moved <= 16)
            t = moved / 16.f;
        }
        float px = x - dx * (1 - t), pz = z - dz * (1 - t);
        // JUMP_2 changes its tile twice. The sprite's data[6] counts
        // the whole vault and survives restoring on its second half.
        if(action>=12 && action<=15){
            unsigned frame=half(s+58);
            if(frame<=32)t=frame/32.f;
        }
        // Acro hops have their own timer. Retain the ordinary tile
        // interpolation above for X/Z even when the sprite is airborne.
        unsigned graphic=en?objectGraphic(byte(o+5)):byte(o+5);
        if((graphic==63 || graphic==91 || graphic==102 || graphic==107) &&
           ((action>=66 && action<=69) || (action>=112 && action<=123))){
            unsigned frame=half(s+58);
            if(frame<=16)t=frame/16.f;
        }
        out[n++]=(FieldActor){id,x,z,byte(o+24)&15,action,px,pz,t,false,graphic};
    }
    if(!en)return n;
    unsigned b=saveBlock(),count=byte(word(map+4));
    if (!count && hillTemplates(gameReadFrame(), b))
      count = 2;
    int limit=n+8; // Up to eight distant actors, independently of their local IDs.
    for(unsigned i=0;i<count&&i<64&&n<limit;i++){
        unsigned p=b+0xc70+24*i,id=byte(p),flag=(uint16_t)half(p+20);
        if(id<1||id>64||occupied[id])continue;
        // The sliding puzzle's last guardian is beyond the ordinary ID window.
        if(id>8 && (byte(p+1)!=OrbitGymStatue || half(b+4)!=0x091d))continue;
        int x=half(p+4),z=half(p+6),dx=x-half(b),dz=z-half(b);
        if(dx>=-9&&dx<=10&&dz>=-7&&dz<=9)continue;
        if(flag&&(flag>=0x900||(byte(b+0x1270+flag/8)&(1<<(flag%8)))))continue;
        int movement=byte(p+9);
        occupied[id]=true;
        out[n++]=(FieldActor){id,x,z,movement>=7&&movement<=10?movement-6:1,255,x,z,1,true,objectGraphic(byte(p+1))};
    }
    return n;
}

// English BPEE only. Restrict the enhanced route to the initial rescue.
bool routeActive(void) {
    unsigned p=saveBlock(),layout=word(map);
    return word(0x030022c4)==0x08085e5d && p>=0x02000000 && p<0x02040000 &&
        half(p+4)==0x1000 && layout>=0x08000000 && layout<0x09000000 &&
        word(layout)==20 && word(layout+4)==20 && byte(0x020244e9)==0;
}
bool rescueTransition(void){
    unsigned cb=word(0x030022c4);
    return cb==0x080b1159 || cb==0x080b11a9 || cb==0x08036761 || cb==0x08036fad;
}
bool starterReady(void){return word(0x03005e00)==0x0813425d;}
int rescueMode(void) {
    unsigned cb=word(0x030022c4);
    if(cb==0x081341e1 && byte(0x03005e08)<3){
        unsigned task=word(0x03005e00);
        if(task==0x0813425d || task==0x08134641 || task==0x08134669 ||
           task==0x08134341 || task==0x08134391 || task==0x081344ad || task==0x081341fd)return 1;
        if(task==0x08134401)return 2;
    }
    if(cb!=0x08038421 || word(0x02022fec)!=0x14 || half(0x020240dc)!=288)return 0;
    unsigned id=half(0x02024084);
    if(id!=277 && id!=280 && id!=283)return 0;
    unsigned ctrl=word(0x03005d60);
    return ctrl==0x08057589 ? 4 : ctrl==0x08057bfd ? 5 : 3;
}
bool emeraldSpeciesName(int id, char name[32]) {
  if (!name)
    return false;
  name[0] = 0;
  const GameReadPort *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldCrcIsEN0(c) || id <= 0 ||
      (id > 251 && id < 277) || id > 411)
    return false;
  return menuText(c, 0x083185c8 + 11 * id, 11, name, 32);
}
int starterIndex(void){return byte(0x03005e08);}
int rescueCursor(int mode){
    switch(mode){
        case 1:return starterIndex();
        case 2:return byte(0x0203cd92);
        case 4:return byte(0x020244ac);
        case 5:return byte(0x020244b0);
        default:return -1;
    }
}
Combatant rescueCombatant(int side) {
    unsigned a=side?0x020240dc:0x02024084;
    return (Combatant){half(a),byte(a+42),half(a+40),half(a+44),half(a+12),half(a+14),byte(a+36),byte(a+37)};
}
void rescueCaption(char *out){
    int n=0;
    for(int i=0;i<110;i++){
        int c=byte(0x02022e2c+i);
        if(c==255||c==251)break;
        if(c==252){i+=2;continue;}
        if(c>=187&&c<=212)c=c-187+'A';
        else if(c>=213&&c<=238)c=c-213+'a';
        else if(c>=161&&c<=170)c=c-161+'0';
        else switch(c){
            case 0:case 254:case 250:c=' ';break;
            case 171:c='!';break;case 172:c='?';break;case 173:c='.';break;
            case 180:c=39;break;case 184:c=',';break;case 174:c='-';break;
            default:continue;
        }
        out[n++]=c;
    }
    out[n]=0;
}

// BPEE field dialogue. The script expands substitutions into gStringVar4.
// sTextPrinters[0] points just past the last emitted glyph or wait token.
// Inspect that cursor rather than reimplementing Emerald's text clock.
enum {
    stringVar4 = 0x02021fc4, printer = 0x020201b0,
    bg0 = 0x0600f800, frame = bg0 + 14 * 64,
    taskFieldMessage = 0x08098155, taskMovement = 0x080d3661,
    taskYesNo = 0x080e215d, taskMulti = 0x080e2059,
};
static unsigned activeTask(unsigned callback) {
    for (unsigned task = 0x03005e00; task < 0x03005e00 + 16 * 40; task += 40)
        if (byte(task + 4) == 1 && word(task) == callback) return task;
    return 0;
}

static bool fieldWindow(void) {
    return word(0x030022c4) == 0x08085e5d && gameLocked() &&
        ((unsigned)half(0x04000000) & 0x180) == 0x100 && half(0x04000008) == 0x1f08;
}

// Only claim a script menu when its script, active map and visible window
// agree. Other lists stay with the cartridge until their choices are decoded.
enum {
  menuFerry = 1,
  menuBicycle = 2,
  menuWallace = 3,
  menuChallenge,
  menuLevel,
  menuColour,
  menuContinue,
  menuDefaultNo,
  menuSlateport,
  menuLilycove,
  menuTopics,
  menuHillEntry,
  menuHillCourse,
  menuDome,
  menuVending,
  menuTidalScroll
};

#include "Vending.h"

typedef struct {
  unsigned pc, map, kind, list, left, top, width;
} ScriptChoice;

// English cartridge instruction immediately after the multichoice opcode.
// Different desks reuse the same challenge, level and Yes/No choices.
static const ScriptChoice choices[] = {
    {0x0826a075, 0x001d, menuTopics, 88, 0, 0, 8},
    {0x0826afaa, 0x011d, menuTopics, 88, 0, 0, 8},
    // Five Trick House quiz stations draw from three lists each.
    {0x0826cf52, 0x071d, menuTopics, 25, 0, 0, 8},
    {0x0826cf75, 0x071d, menuTopics, 26, 0, 0, 7},
    {0x0826cf98, 0x071d, menuTopics, 27, 0, 0, 7},
    {0x0826cfbb, 0x071d, menuTopics, 28, 0, 0, 8},
    {0x0826cfde, 0x071d, menuTopics, 29, 0, 0, 8},
    {0x0826d001, 0x071d, menuTopics, 30, 0, 0, 8},
    {0x0826d024, 0x071d, menuTopics, 31, 0, 0, 10},
    {0x0826d047, 0x071d, menuTopics, 32, 0, 0, 7},
    {0x0826d06a, 0x071d, menuTopics, 33, 0, 0, 14},
    {0x0826d08d, 0x071d, menuTopics, 34, 0, 0, 7},
    {0x0826d0b0, 0x071d, menuTopics, 35, 0, 0, 11},
    {0x0826d0d3, 0x071d, menuTopics, 36, 0, 0, 5},
    {0x0826d0f6, 0x071d, menuTopics, 37, 0, 0, 2},
    {0x0826d119, 0x071d, menuTopics, 38, 0, 0, 2},
    {0x0826d13c, 0x071d, menuTopics, 39, 0, 0, 2},
    // Route 124. Each nonempty subset of the four shards has its own script.
    {0x08270b94, 0x0021, menuTopics, 58, 0, 0, 8},
    {0x08270bba, 0x0021, menuTopics, 59, 0, 0, 10},
    {0x08270be0, 0x0021, menuTopics, 60, 0, 0, 10},
    {0x08270c11, 0x0021, menuTopics, 61, 0, 0, 9},
    {0x08270c37, 0x0021, menuTopics, 62, 0, 0, 9},
    {0x08270c68, 0x0021, menuTopics, 63, 0, 0, 10},
    {0x08270c99, 0x0021, menuTopics, 64, 0, 0, 10},
    {0x08270cd5, 0x0021, menuTopics, 65, 0, 0, 10},
    {0x08270cfb, 0x0021, menuTopics, 66, 0, 0, 10},
    {0x08270d2c, 0x0021, menuTopics, 67, 0, 0, 10},
    {0x08270d5d, 0x0021, menuTopics, 68, 0, 0, 10},
    {0x08270d99, 0x0021, menuTopics, 69, 0, 0, 10},
    {0x08270dca, 0x0021, menuTopics, 70, 0, 0, 10},
    {0x08270e06, 0x0021, menuTopics, 71, 0, 0, 10},
    {0x08270e42, 0x0021, menuTopics, 72, 0, 0, 10},
    {0x08208ab3, SlateportTentLobby, menuTopics, 111, 16, 0, 12},
    // Both handbooks repeat their four-item menu above the printed topic.
    {0x0820ed4b, 0x010a, menuTopics, 43, 0, 0, 10},
    {0x0820edbf, 0x010a, menuTopics, 44, 0, 0, 9},
    {0x082177ec, 0x050c, menuTopics, 54, 21, 8, 5},
    {0x08217809, 0x050c, menuTopics, 54, 21, 8, 5},
    {0x08217826, 0x050c, menuTopics, 54, 21, 8, 5},
    {0x0829155f, 0x0408, menuTopics, 20, 17, 6, 5},
    {0x08291610, 0x0408, menuTopics, 20, 17, 6, 5},
    // Old Rod follow-up, Scanner reward and fossil selection.
    {0x081e9635, 0x0b00, menuTopics, 50, 19, 8, 9},
    {0x0820cd49, 0x0909, menuTopics, 46, 0, 0, 11},
    {0x08211b8f, 0x010b, menuTopics, 93, 17, 6, 10},
    {0x082202ab, 0x150d, menuVending, 42, 14, 0, 14},
    {0x08218cd5, 0x020d, menuTopics, 16, 20, 8, 7},
    {0x082088d5, SlateportTentLobby, menuChallenge, 23, 17, 6, 8},
    {0x08208f35, SlateportTentCorridor, menuContinue, 104, 20, 6, 6},
    {0x08208f95, SlateportTentCorridor, menuDefaultNo, 94, 20, 8, 4},
    {0x0820189e, VerdanturfLobby, menuChallenge, 23, 17, 6, 8},
    {0x08202464, VerdanturfCourt, menuContinue, 104, 20, 6, 6},
    {0x082024c4, VerdanturfCourt, menuDefaultNo, 94, 20, 8, 4},
    {0x082508d3, PyramidLobby, menuChallenge, 23, 17, 6, 8},
    {0x0825090f, PyramidLobby, menuLevel, 24, 17, 6, 9},
    {0x0825b88a, PikeLobby, menuChallenge, 23, 17, 6, 8},
    {0x0825b8c6, PikeLobby, menuLevel, 24, 17, 6, 9},
    {0x0820002c, FallarborLobby, menuChallenge, 23, 17, 6, 8},
    {0x08200269, FallarborLobby, menuTopics, 112, 15, 0, 13},
    // Facility signs return to the same list after each explanation.
    // The Pyramid script requests x=15 but its wide list shifts left.
    {0x0823f4d8, 0x051a, menuTopics, 97, 17, 2, 10},
    {0x08249e4e, 0x121a, menuTopics, 98, 17, 4, 10},
    {0x0824dcc0, 0x161a, menuTopics, 100, 16, 0, 12},
    {0x08250eaf, 0x191a, menuTopics, 101, 14, 2, 14},
    {0x082560e4, 0x1c1a, menuTopics, 96, 17, 2, 10},
    {0x08258853, 0x1f1a, menuTopics, 99, 17, 0, 11},
    {0x0825bae0, 0x221a, menuTopics, 102, 16, 4, 12},
    {0x08266451, 0x321a, menuTopics, 95, 15, 0, 11},
    {0x0826650f, 0x321a, menuTopics, 11, 16, 4, 9},
    {0x08250af5, 0x191a, menuLevel, 24, 17, 6, 9},
    {0x08250e0e, 0x191a, menuTopics, 83, 17, 6, 9},
    // Post-run Tower reporter. This script sits outside the lobby script bank.
    {0x0828cbe3, 0x051a, menuTopics, 45, 18, 8, 10},
    {0x0823eef4, 0x051a, menuTopics, 109, 16, 4, 12},
    {0x08200a52, FallarborRing, menuContinue, 104, 20, 6, 6},
    {0x08200ab2, FallarborRing, menuDefaultNo, 94, 20, 8, 4},
    {0x08268288, 0x3c1a, menuHillEntry, 17, 15, 6, 5},
    {0x082682cd, 0x3c1a, menuHillCourse, 113, 13, 2, 14},
    {0x0823e953, 0x051a, menuChallenge, 23, 17, 6, 8},
    {0x0823e994, 0x051a, menuLevel, 24, 17, 6, 9},
    {0x0823eabc, 0x051a, menuChallenge, 23, 17, 6, 8},
    {0x0823eafd, 0x051a, menuLevel, 24, 17, 6, 9},
    {0x0823ec28, 0x051a, menuChallenge, 23, 17, 6, 8},
    {0x0823ec69, 0x051a, menuLevel, 24, 17, 6, 9},
    {0x08243e88, 0x0f1a, menuDefaultNo, 94, 20, 8, 4},
    {0x08243f71, 0x0f1a, menuDefaultNo, 94, 20, 8, 4},
    {0x08249a8e, 0x121a, menuChallenge, 23, 17, 6, 8},
    {0x08249aca, 0x121a, menuLevel, 24, 17, 6, 9},
    {0x0824b2c6, 0x141a, menuDome, 107, 16, 2, 11},
    {0x0824d9b5, 0x161a, menuChallenge, 23, 17, 6, 8},
    {0x0824d9f1, 0x161a, menuLevel, 24, 17, 6, 9},
    {0x08255e16, 0x1c1a, menuChallenge, 23, 17, 6, 8},
    {0x08255e52, 0x1c1a, menuLevel, 24, 17, 6, 9},
    {0x08258622, 0x1f1a, menuChallenge, 23, 17, 6, 8},
    {0x0825865e, 0x1f1a, menuLevel, 24, 17, 6, 9},
    {0x0820cb29, 0x0909, menuSlateport, 56, 17, 8, 11},
    {0x0821e0a8, 0x0a0d, menuLilycove, 8, 15, 6, 13},
    {0x08292c50, 0x0001, menuColour, 108, 22, 8, 5},
    // Post-match choices depend on the current room, whether a previous
    // battle can be recorded and whether the next match is a symbol round.
    // Tower
    {0x0823e88e, 0x051a, menuDefaultNo, 94, 20, 8, 4},
    {0x08241cce, 0x081a, menuContinue, 103, 19, 4, 6},
    {0x08241d0f, 0x081a, menuContinue, 104, 20, 6, 6},
    {0x08241d4c, 0x081a, menuDefaultNo, 94, 20, 8, 4},
    {0x08241db6, 0x081a, menuDefaultNo, 94, 20, 8, 4},
    {0x08241f3d, 0x081a, menuContinue, 103, 19, 4, 6},
    {0x08241f7e, 0x081a, menuContinue, 104, 20, 6, 6},
    // Tower Multi
    {0x08249175, 0x111a, menuContinue, 103, 19, 4, 6},
    {0x082491b6, 0x111a, menuContinue, 104, 20, 6, 6},
    {0x082491f3, 0x111a, menuDefaultNo, 94, 20, 8, 4},
    {0x0824925d, 0x111a, menuDefaultNo, 94, 20, 8, 4},
    // Dome
    {0x082499be, 0x121a, menuDefaultNo, 94, 20, 8, 4},
    {0x0824b26f, 0x141a, menuDome, 73, 16, 0, 11},
    {0x0824b319, 0x141a, menuDefaultNo, 94, 20, 8, 4},
    {0x0824b383, 0x141a, menuDefaultNo, 94, 20, 8, 4},
    // Palace
    {0x0824d8dc, 0x161a, menuDefaultNo, 94, 20, 8, 4},
    {0x0824fa06, 0x181a, menuContinue, 103, 19, 4, 6},
    {0x0824fa47, 0x181a, menuContinue, 104, 20, 6, 6},
    {0x0824fa84, 0x181a, menuDefaultNo, 94, 20, 8, 4},
    {0x0824faee, 0x181a, menuDefaultNo, 94, 20, 8, 4},
    {0x0824fb94, 0x181a, menuContinue, 103, 19, 4, 6},
    {0x0824fbd5, 0x181a, menuContinue, 104, 20, 6, 6},
    // Arena
    {0x08255d94, 0x1c1a, menuDefaultNo, 94, 20, 8, 4},
    {0x0825772c, 0x1e1a, menuContinue, 103, 19, 4, 6},
    {0x0825776d, 0x1e1a, menuContinue, 104, 20, 6, 6},
    {0x082577aa, 0x1e1a, menuDefaultNo, 94, 20, 8, 4},
    {0x08257814, 0x1e1a, menuDefaultNo, 94, 20, 8, 4},
    {0x082578ef, 0x1e1a, menuContinue, 103, 19, 4, 6},
    {0x08257930, 0x1e1a, menuContinue, 104, 20, 6, 6},
    // Factory
    {0x08258557, 0x1f1a, menuDefaultNo, 94, 20, 8, 4},
    {0x08259c8a, 0x201a, menuContinue, 103, 19, 4, 6},
    {0x08259ccb, 0x201a, menuContinue, 104, 20, 6, 6},
    {0x08259d08, 0x201a, menuDefaultNo, 94, 20, 8, 4},
    {0x08259d72, 0x201a, menuDefaultNo, 94, 20, 8, 4},
    {0x0825a0d4, 0x201a, menuContinue, 103, 19, 4, 6},
    {0x0825a115, 0x201a, menuContinue, 104, 20, 6, 6},
    // Pike
    {0x0825ca66, 0x231a, menuDefaultNo, 94, 20, 8, 4},
};

// The handbooks and quizzes anchor their windows to the top of the
// field. The final row can sit well above the bottom dialogue frame.
static unsigned choiceCount(const ScriptChoice *row) {
  // Each ticket window extends to the same border. The scrolling list shows six
  // of seven.
  if (row->kind == menuLilycove || row->kind == menuTidalScroll)
    return (12 - row->top) / 2;
  return word(0x0858b764 + row->list * 8);
}

#include "Tidal.h"

static const ScriptChoice *choiceWindow(void) {
  unsigned pc = word(0x03000e48);
  const ScriptChoice *tidal = tidalWindow(pc);
  if (tidal)
    return tidal;
  for (size_t i = 0; i < sizeof choices / sizeof choices[0]; ++i) {
    const ScriptChoice *row = &choices[i];
    if (row->pc != pc || row->map != (unsigned short)half(saveBlock() + 4))
      continue;
    // Slateport uses multichoicedefault. Lilycove waits on special
    // 0x1f4, which builds its own route index vector and passes list ID 8.
    bool script;
    if (row->kind == menuDefaultNo)
      script = byte(pc - 6) == 0x70 && byte(pc - 3) == row->list &&
               byte(pc - 2) == 1; // Default No
    else if (row->kind == menuSlateport)
      script = byte(pc - 6) == 0x70 && byte(pc - 3) == row->list;
    else if (row->kind == menuLilycove)
      script = word(pc - 4) == 0x2701f425 && byte(0x03001127) == 0xff;
    else
      script = byte(pc - 5) == 0x6f && byte(pc - 2) == row->list;
    unsigned count = choiceCount(row);
    if (!script || count < 2 || count > (12 - row->top) / 2 ||
        (unsigned short)half(bg0 + 64 * row->top + 2 * row->left) != 0xe214 ||
        (unsigned short)half(bg0 + 64 * (row->top + 2 * count + 1) +
                             2 * (row->left + row->width + 1)) != 0xe21c)
      return NULL;
    return row;
  }
  return NULL;
}

static int scriptedWindow(void) {
    switch (word(0x03000e48)) {
    case 0x082357f5: // Wallace, Cave of Origin
        if (half(saveBlock()+4) == 0x2a18 && word(bg0) == 0xe215e214 &&
            (unsigned short)half(bg0 + 9*64 + 24) == 0xe21c) return menuWallace;
        break;
    case 0x081e9528: // Briney, Dewford
        if (half(saveBlock()+4) == 0x0b00 && word(bg0 + 6*64 + 40) == 0xe215e214 &&
            word(bg0 + 13*64 + 56) == 0xe21ce21b) return menuFerry;
        break;
    case 0x0820ec21: // Rydel, Mauville
        if (half(saveBlock()+4) == 0x010a && word(bg0 + 8*64 + 40) == 0xe2140000 &&
            word(bg0 + 13*64 + 52) == 0xe21ce21b) return menuBicycle;
        break;
    }
    const ScriptChoice *row = choiceWindow();
    return row ? row->kind : 0;
}

#include "Apprentice.h"

int fieldScriptMenu(void) {
  if (!fieldWindow())
    return 0;
  if (apprenticeMenu())
    return FieldApprenticeMenu;
  if (!activeTask(taskMulti)) {
    const ScriptChoice *row = tidalWindow(word(0x03000e48));
    return row && row->kind == menuTidalScroll && tidalCursor() >= 0
               ? menuTidalScroll
               : 0;
  }
  int kind = scriptedWindow();
  if (kind >= menuChallenge) {
    const ScriptChoice *row = choiceWindow();
    unsigned task = activeTask(taskMulti);
    // The rooftop machine has a wallet in window 1 and its list in 2.
    int id = kind == menuVending ? 2 : 1;
    if (!row || kind == menuTidalScroll || half(task + 22) != (int)row->list ||
        half(task + 20) != id || (kind == menuVending && vendingBalance() < 0))
      return 0;
    unsigned window = 0x02020004 + 12 * id;
    unsigned count = choiceCount(row);
    unsigned shape =
        (row->width << 24) | ((row->top + 1) << 16) | ((row->left + 1) << 8);
    if (word(window) != shape || word(window + 4) != 0x00640f00 + 2 * count ||
        byte(0x0203cd94) != count - 1 || byte(0x0203cd92) >= count)
      return 0;
    return kind;
  }
    if (kind == menuWallace) {
        if (word(0x02020010) != 0x0b010100 || word(0x02020014) != 0x00640f08 ||
            byte(0x0203cd94) != 3 || byte(0x0203cd92) > 3) return 0;
        return kind;
    }
    bool ferry = kind == menuFerry;
    if (!kind || word(0x02020010) != (ferry ? 0x08071500 : 0x05091600) ||
        word(0x02020014) != (ferry ? 0x00640f06 : 0x00640f04) ||
        byte(0x0203cd94) != (ferry ? 2 : 1) || byte(0x0203cd92) > byte(0x0203cd94)) return 0;
    return kind;
}

// A stale printer survives closing the window. Check the *visible* BG0 tile
// references. Don't obscure choice lists, shops, the Start menu or other UI.
static bool simpleOverlay(bool yesNo, unsigned rows, int menu, bool wallet) {
  const ScriptChoice *row = menu >= menuChallenge ? choiceWindow() : NULL;
  unsigned bottom = row ? row->top + 2 * choiceCount(row) + 1 : 0;
  for (unsigned y = 0; y < rows; ++y)
    for (unsigned x = 0; x < 30; x += 2) {
      if (wallet && y < 4 && x < 12)
        continue;
      if (row && y >= row->top && y <= bottom && x + 1 >= row->left &&
          x <= row->left + row->width + 1) {
        if (x < row->left && (half(bg0 + 64 * y + 2 * x) & 0x3ff))
          return false;
        if (x + 1 > row->left + row->width + 1 &&
            (half(bg0 + 64 * y + 2 * x + 2) & 0x3ff))
          return false;
        continue;
      }
      if (yesNo && y >= 8 && x >= 20 && x <= 26)
        continue;
      if (menu == menuFerry && y >= 6 && x >= 20)
        continue;
      if (menu == menuWallace && y < 10 && x <= 12) {
        if (x == 12 && (half(bg0 + 64 * y + 26) & 0x3ff))
          return false;
        continue;
      }
      if (word(bg0 + 64 * y + 2 * x) & 0x03ff03ff)
        return false;
    }
    return true;
}

const char *fieldGlyph(unsigned c, char ascii[2]) {
  if (c >= 187 && c <= 212)
    ascii[0] = 'A' + c - 187;
  else if (c >= 213 && c <= 238)
    ascii[0] = 'a' + c - 213;
  else if (c >= 161 && c <= 170)
    ascii[0] = '0' + c - 161;
  else
    switch (c) {
    case 0:
      return " ";
    case 0x06:
      return "É";
    case 0x1b:
      return "é";
    case 0x2d:
      return "&";
    case 0x2e:
      return "+";
    case 0x35:
      return "=";
    case 0x36:
      return ";";
    case 0x51:
      return "¿";
    case 0x52:
      return "¡";
    case 0x53:
      return "PK";
    case 0x54:
      return "MN";
    case 0x5b:
      return "%";
    case 0x5c:
      return "(";
    case 0x5d:
      return ")";
    case 0x68:
      return "â";
    case 0x6f:
      return "í";
    case 0x79:
      return "↑";
    case 0x7a:
      return "↓";
    case 0x7b:
      return "←";
    case 0x7c:
      return "→";
    case 0xab:
      return "!";
    case 0xac:
      return "?";
    case 0xad:
      return ".";
    case 0xae:
      return "-";
    case 0xaf:
      return "·";
    case 0xb0:
      return "…";
    case 0xb1:
      return "“";
    case 0xb2:
      return "”";
    case 0xb3:
      return "‘";
    case 0xb4:
      return "’";
    case 0xb5:
      return "♂";
    case 0xb6:
      return "♀";
    case 0xb7:
      return "₽";
    case 0xb8:
      return ",";
    case 0xb9:
      return "×";
    case 0xba:
      return "/";
    case 0xef:
      return "▶";
    case 0xf0:
      return ":";
    case 0xf1:
      return "Ä";
    case 0xf2:
      return "Ö";
    case 0xf3:
      return "Ü";
    case 0xf4:
      return "ä";
    case 0xf5:
      return "ö";
    case 0xf6:
      return "ü";
    case 0xfe:
      return "\n";
    default:
      return NULL;
    }
  return ascii;
}

// The labels belong to the cartridge. Only plain, fully decoded rows can
// take over input. Format controls or truncated text stay on original video.
bool fieldScriptLabels(char *labels, size_t capacity) {
  if (!labels || !capacity)
    return false;
  int menu = fieldScriptMenu();
  if (menu == FieldApprenticeMenu)
    return apprenticeLabels(labels, capacity);
  if (menu < menuChallenge)
    return false;
  const ScriptChoice *row = choiceWindow();
  if (!row)
    return false;
  unsigned entry = 0x0858b760 + row->list * 8;
  bool routes = row->kind == menuLilycove || menu == menuTidalScroll;
  unsigned actions = routes ? 0x0858bb80 : word(entry);
  unsigned count = menu == menuTidalScroll ? 7 : choiceCount(row);
  if ((menu != menuTidalScroll && count != byte(0x0203cd94) + 1u) ||
      actions < 0x08000000 || actions > 0x09000000 - 8 * count)
    return false;
  size_t used = 0;
  for (unsigned i = 0; i < count; ++i) {
    unsigned label;
    if (routes) {
      unsigned id = byte(0x03001124 + i);
      if (id > 6 || (i == count - 1) != (id == 6) ||
          (i && id <= byte(0x03001124 + i - 1)))
        return false;
      label = word(actions + 4 * id);
    } else {
      label = word(actions + 8 * i);
    }
    if (label < 0x08000000 || label > 0x09000000 - 32 || byte(label) == 255)
      return false;
    if (i)
      labels[used++] = '\n';
    for (unsigned j = 0; j < 32; ++j) {
      unsigned letter = byte(label + j);
      // The cartridge aligns the price on the right with CLEAR_TO.
      if (menu == menuVending && letter == 0xfc && j + 3 < 32 &&
          byte(label + j + 1) == 0x13 && byte(label + j + 2) == 72 &&
          byte(label + j + 3) == 0xb7) {
        letter = 0;
        j += 2;
      }
      if (letter == 255)
        break;
      char ascii[2] = {0};
      const char *glyph = fieldGlyph(letter, ascii);
      if (!glyph || letter == 0xfe || j == 31 ||
          used + strlen(glyph) + 1 >= capacity)
        return false;
      memcpy(labels + used, glyph, strlen(glyph));
      used += strlen(glyph);
    }
  }
  labels[used] = 0;
  return true;
}

bool fieldDialogueRead(FieldDialogue *state, char *text, size_t capacity) {
    if (!state || !text || !capacity || !fieldWindow()) return false;
    if (word(frame) != 0xf203f201 || word(frame + 68) != 0xf195f194 ||
        word(frame + 5*64) != 0xfa03fa01) return false;
    unsigned cursor = word(printer);
    if (cursor < stringVar4 || cursor > stringVar4 + 1000 ||
        byte(printer + 4) != 0 || byte(printer + 5) != 1) return false;
    unsigned step = byte(printer + 28);
    bool active = byte(printer + 27) == 1;
    if (step > 6 ||
        (active && !activeTask(taskFieldMessage) && !apprenticePrinting()))
      return false;
    unsigned task = activeTask(taskYesNo);
    bool advice = apprenticeMenu();
    int menu = advice ? FieldApprenticeMenu : scriptedWindow();
    int balance = vendingBalance();
    if (!advice &&
        !simpleOverlay(task != 0 || menu == menuBicycle, 14, menu,
                       balance >= 0) &&
        !apprenticeDismissed())
      return false;
    int choice = -1;
    if (menu == menuTidalScroll) {
      choice = tidalCursor();
      // The closed list leaves its border for one VBlank.
      if (choice < 0 && byte(0x02020010) != 0xff)
        return false;
    } else if (menu && (advice || fieldScriptMenu())) {
      choice = byte(0x0203cd92);
    }
    if (menu && (active || task || (choice < 0 && activeTask(taskMulti)))) return false;
    if (task) {
        choice = byte(0x0203cd92);
        if (active || choice > 1 || byte(0x0203cd91) != 1) return false;
    }

    if (menu == menuVending ? !vendingPrompt(text, capacity, balance)
                            : !emeraldPrinterText(text, capacity))
      return false;
    *state = (FieldDialogue){
        choice, choice < 0 && (!active || step == 1 || step == 2 || step == 3),
        menu ? choice >= 0 : task && half(task + 12) >= 5};
    char labels[128];
    if (advice)
      return apprenticeLabels(labels, sizeof labels);
    return menu < menuChallenge || choice < 0 ||
           fieldScriptLabels(labels, sizeof labels);
}

// Specialized panels validate their own window and task before sharing
// the field printer's glyph, scroll and page boundaries.
bool emeraldPrinterText(char *text, size_t capacity) {
  unsigned cursor = word(printer), step = byte(printer + 28);
  bool active = byte(printer + 27) == 1;
  if (!text || !capacity || cursor < stringVar4 || cursor > stringVar4 + 1000 ||
      half(printer + 4) != 0x0100 || step > 6)
    return false;
  // Preserve the awaiting page until the printer acknowledges a clear
  // (state 2) or completes its scroll (states 3 and 4).
  size_t used = 0;
  bool ended = false;
  for (unsigned p = stringVar4; p < cursor;) {
    unsigned c = byte(p++);
    if (c == 0xff) {
      if (p != cursor)
        return false;
      ended = true;
      break;
    }
    if (c == 0xfb) {
      if (p < cursor || step != 2)
        used = 0;
      continue;
    }
    if (c == 0xfa) {
      if (p == cursor && (step == 3 || step == 4))
        continue;
      char *newline = memchr(text, '\n', used);
      if (!newline)
        return false;
      size_t drop = (size_t)(newline - text) + 1;
      used -= drop;
      memmove(text, text + drop, used);
      c = 0xfe;
    }
    if (c == 0xfc) {
      if (p == cursor)
        return false;
      unsigned skip;
      switch (byte(p++)) {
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
        return false; // unknown layout/font or special glyph
      }
      if (p + skip > cursor)
        return false;
      p += skip;
      continue;
    }
    if (c == 0xfe && memchr(text, '\n', used))
      return false;
    char ascii[2] = {0};
    const char *glyph = fieldGlyph(c, ascii);
    // The Blender and Contest Lady print one composite Bag glyph
    // over five printer steps. Keep the live yes/no window throughout.
    if (c == 0x55 && (half(saveBlock() + 4) == 0x040d ||
                      talkingToLilycoveLady(gameReadFrame()))) {
      for (unsigned part = 1; part < 5; part++) {
        if (p == cursor)
          break;
        if (byte(p++) != 0x55 + part)
          return false;
      }
      if (byte(p - 1) != 0x59)
        continue;
      glyph = "POKéBLOCK";
    }
    if (!glyph)
      return false;
    size_t count = strlen(glyph);
    if (used + count >= capacity)
      return false;
    memcpy(text + used, glyph, count);
    used += count;
  }
  if (!active && !ended)
    return false;
  text[used] = 0;
  return true;
}

bool fieldDialogueVisible(void) {
    if (!fieldWindow()) return false;
    // A script locks the player a couple of frames before starting the
    // movement and text tasks. Stay in the scene while only those or the
    // four standard field tasks are active and the overlay is still blank.
    // A resolved yes/no task also leaves its border in VRAM for one frame.
    // Never infer interactive choices from tile shape alone.
    bool residual = word(bg0 + 8 * 64 + 40) == 0xe215e214 &&
                    word(bg0 + 13 * 64 + 40) == 0xe21be21a &&
                    !activeTask(taskYesNo) && !activeTask(taskMulti) &&
                    !activeTask(apprenticePick);
    if ((!(word(frame) & 0x03ff03ff) && simpleOverlay(false, 20, 0, false)) ||
        (residual && simpleOverlay(true, 14, 0, false))) {
      for (unsigned task = 0x03005e00; task < 0x03005e00 + 16 * 40;
           task += 40) {
        if (!byte(task + 4))
          continue;
        switch (word(task)) {
        case 0x080ab1b1:
        case 0x0809d88d:
        case 0x0809e639:
        case 0x0809d909:
        case taskMovement:
        case taskFieldMessage:
          break;
        case apprenticePrint:
          if (!apprenticePrinting())
            return false;
          break;
        default:
          if (residual || !apprenticeReturn(word(task)))
            return false;
        }
      }
      return true;
    }
    FieldDialogue state;
    char text[512];
    return fieldDialogueRead(&state, text, sizeof(text));
}
