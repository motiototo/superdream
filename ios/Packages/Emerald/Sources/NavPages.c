// English Emerald, BPEE rev 0. Read only. MatchCall owns power, the three
// main menu variants, the directory, options, and calls, including fades.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "NavPages.h"
#include "BagIcon.h"
#include "BagText.h"
#include "PartyName.h"
#include <stdio.h>

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
static bool ram(unsigned p, unsigned size) {
    return !(p & 3) && p >= 0x02000000 && p <= 0x02040000 - size;
}
static bool flag(const GameReadPort *c, unsigned save, unsigned id) {
    return id < 0x900 && (byte(c,save+0x1270+id/8) & (1u << (id%8)));
}
static bool label(const GameReadPort *c, unsigned p, char *text, size_t capacity) {
    return p >= 0x08000000 && p < 0x08ffffa0 && menuText(c,p,96,text,capacity);
}
#define LABEL(p, dst) label(c, (p), (dst), sizeof(dst))

enum {
    menuHandler = 0x081c941d, mapHandler = 0x081cc555, conditionHandler = 0x081cd071,
    searchHandler = 0x081cefdd, matchHandler = 0x081cab25, ribbonsHandler = 0x081cfa35,
    medalHandler = 0x081d04a1, mapGrid = 0x085a096c, sectionNames = 0x085a1480,
    sprites = 0x02020630
};

typedef struct {
    unsigned root, save, id, phase, data, callback;
} Owner;

// The root and the per-screen input function change on different frames.
// In particular 0x081c97bd is shared by every *departing* menu.
static bool owner(const GameReadPort *c, Owner *o) {
    if (!c || word(c,0x030022c4) != 0x081c7401 ||
        !emeraldHeaderIsBPEE0(c)) return false;
    unsigned root = word(c,0x0203cf40), save = word(c,0x03005d8c);
    if (!ram(root,92) || !ram(save,0x31b0) || !flag(c,save,0x862)) return false;
    unsigned task = 0x03005e00;
    for (; task < 0x03006080; task += 40)
        if (byte(c,task+4) == 1 && word(c,task) == 0x081c742d) break;
    if (task == 0x03006080) return false;
    unsigned phase = half(c,task+8), id = word(c,root+4);
    if (phase < 2 || phase > 4 || id > 14) return false;
    unsigned handler = word(c,root), data, fn;
    if (handler != word(c,0x0861f3f0+28*id)) return false;
    switch (handler) {
        case menuHandler: {
            data = word(c,root+20);
            if (!ram(data,16)) return false;
            unsigned menu = half(c,data);
            fn = word(c,data+12);
            if (menu == 2 && fn == 0x081c9601) {
                // The Ribbons tab was unlocked, but the last winner
                // left the collection. The main reader excludes this alert.
                if (!flag(c,save,0x89b) || word(c,root+12) || half(c,data+4) != 3) return false;
            } else if (menu == 3) {
                if (fn != 0x081c963d && fn != 0x081c9799 && fn != 0x081c97bd) return false;
            } else if (menu == 4) {
                if (fn != 0x081c96fd && fn != 0x081c97a5 && fn != 0x081c97bd) return false;
            } else return false;
            break;
        }
        case mapHandler:
            data = word(c,root+28);
            if (!ram(data,20) || !ram(word(c,root+32),0x1948) ||
                !ram(word(c,root+80),0x884) || word(c,root+80) != word(c,0x0203a144))
                return false;
            fn = word(c,data+16);
            if (fn != 0x081cc569 && fn != 0x081cc5dd) return false;
            break;
        case matchHandler:
            data = word(c,root+36);
            if (!ram(data,28) || (fn = word(c,data+24)) != 0x081cacb9) return false;
            break;
        case conditionHandler:
            data = word(c,root+60);
            if (!ram(data,0x678c) || !ram(word(c,root+64),0x1830)) return false;
            fn = word(c,data+0x6304);
            if (fn != 0x081cd08d && fn != 0x081cd111 && fn != 0x081cd19d) return false;
            break;
        case searchHandler:
            data = word(c,root+44);
            if (!ram(data,36)) return false;
            fn = word(c,data);
            if (fn != 0x081cf011 && fn != 0x081cf031 && fn != 0x081cf0b1 && fn != 0x081cf0b9)
                return false;
            break;
        case ribbonsHandler:
            data = word(c,root+52);
            if (!flag(c,save,0x89b) || !ram(data,32)) return false;
            fn = word(c,data);
            if (fn != 0x081cfa69 && fn != 0x081cfa89 && fn != 0x081cfb09 && fn != 0x081cfb11)
                return false;
            break;
        case medalHandler:
            data = word(c,root+68);
            if (!flag(c,save,0x89b) || !ram(data,0x9c)) return false;
            fn = word(c,data+0x98);
            if (fn != 0x081d04c5 && fn != 0x081d0549 && fn != 0x081d05d5) return false;
            break;
        default: return false;
    }
    *o = (Owner){root,save,id,phase,data,fn};
    return true;
}

static bool menu(const GameReadPort *c, Owner o, NavPageState *s, NavPageEntry *rows) {
    unsigned type = half(c,o.data);
    if (type == 2) {
        s->kind = NPNoWinners;
        return LABEL(0x085ebd4a,s->detail);
    }
    s->kind = type == 3 ? NPCondition : NPCategories;
    s->count = s->rows = type == 3 ? 3 : 6;
    s->cursor = half(c,o.data+2);
    if (s->cursor >= s->count) return false;
    s->closing = o.callback != 0x081c963d && o.callback != 0x081c96fd;
    s->ready &= !s->closing;
    // These are image headings, indexed like the ROM help descriptors.
    static const char *const headings[] = {
        "Party Pokémon","Search","Cancel","Cool","Beauty","Cute","Smart","Tough","Cancel"
    };
    for (int i = 0; i < s->count; ++i) {
        unsigned id = byte(c,0x0861fc59+type*6+i);
        if (id < 5 || id > 13) return false;
        strcpy(rows[i].name,headings[id-5]);
        if (i == s->cursor && !LABEL(word(c,0x086202d4+4*id),s->detail)) return false;
    }
    return true;
}

static bool cell(int x, int y) { return x >= 0 && x < 28 && y >= 0 && y < 15; }

static bool landmarks(const GameReadPort *c, Owner o, unsigned part, NavPageState *s) {
    // City plans are already decompressed in this page's BG1 work buffer.
    // Two halves of one city can have different streets and buildings.
    if (s->areaType == 2) {
        for (unsigned i = 0; i < 22; ++i) {
            unsigned desc = 0x08623118 + i*8;
            if (half(c,desc) != (unsigned)s->section || half(c,desc+2) != part) continue;
            unsigned p = word(c,o.root+32) + 0x818 + 200*i;
            for (int j = 0; j < 100; ++j) {
                unsigned tile = half(c,p+2*j);
                if (tile < 0x3001 || tile > 0x301e) return false;
                s->streets[j] = tile & 255;
            }
            break;
        }
    } else if (s->areaType == 1 || s->areaType == 4) {
        for (unsigned i = 0; i < 46; ++i) {
            unsigned desc = 0x085b91b8+8*i;
            if (byte(c,desc) != (unsigned)s->section || byte(c,desc+1) != part) continue;
            unsigned list = word(c,desc+4);
            if (list < 0x085b8000 || list >= 0x085b91b8) return false;
            for (int j = 0; j < 8; ++j) {
                unsigned entry = word(c,list+4*j);
                if (!entry) break;
                if (entry < 0x085b8000 || entry >= 0x085b91b8) return false;
                unsigned gate = half(c,entry+4);
                if (gate != 0xffff && !flag(c,o.save,gate)) continue;
                char name[48];
                if (!LABEL(word(c,entry),name)) return false;
                size_t n = strlen(s->detail);
                if (n+strlen(name)+6 >= sizeof(s->detail)) return false;
                if (n) strcat(s->detail," • ");
                strcat(s->detail,name);
            }
            break;
        }
    }
    return true;
}

static bool map(const GameReadPort *c, Owner o, NavPageState *s) {
    unsigned p = word(c,o.root+80), fn = word(c,p+24), scale = half(c,p+0x2c);
    if (fn != 0x081230c5 && fn != 0x08123191 && fn != 0x08123255 && fn != 0x08123335)
        return false;
    if (scale < 128 || scale > 256 || byte(c,p+0x78) > 1) return false;
    s->kind = NPMap;
    s->closing = o.callback == 0x081cc5dd;
    s->ready &= !s->closing && (fn == 0x081230c5 || fn == 0x08123255);
    s->enlarged = byte(c,p+0x78);
    s->zoom = 256-scale;
    s->section = half(c,p);
    s->areaType = byte(c,p+2);
    unsigned cursor = p + (s->enlarged ? 0x64 : 0x54);
    s->x = (int)half(c,cursor)-1;
    s->y = (int)half(c,cursor+2)-2;
    s->playerX = (int)half(c,p+0x74)-1;
    s->playerY = (int)half(c,p+0x76)-2;
    if (!cell(s->x,s->y) || !cell(s->playerX,s->playerY) || s->areaType > 4 ||
        s->section > 0xd5 || half(c,0x0400000c) != 0xa68a) return false;

    // Cursor sprite moves two pixels per tick. In zoom mode it stays put
    // while the scroll origin moves by one. During scaling the origin is
    // interpolated already, so use the selected cell as the fixed pivot.
    s->focusX = 12 + s->x*8;
    s->focusY = 20 + s->y*8;
    if (fn == 0x08123191) {
        unsigned remaining = byte(c,p+0x7a);
        if (remaining > 4) return false;
        int elapsed = 4-remaining;
        s->focusX += (int8_t)byte(c,p+0x7b)*elapsed*2;
        s->focusY += (int8_t)byte(c,p+0x7c)*elapsed*2;
    } else if (fn == 0x08123335) {
        s->focusX = 56 + (int16_t)half(c,p+0x5c);
        s->focusY = 72 + (int16_t)half(c,p+0x5e);
    }
    if (s->focusX < 12 || s->focusX > 228 || s->focusY < 20 || s->focusY > 132) return false;
    for (unsigned i = 0; i < 16; ++i)
        if (flag(c,o.save,0x86f+i)) s->visited |= 1u << i;
    if (!s->areaType) return true;
    if (!menuText(c,p+4,20,s->title,sizeof(s->title))) return false;
    size_t n = strlen(s->title);
    while (n && s->title[n-1] == ' ') s->title[--n] = 0;
    return !s->zoom || landmarks(c,o,byte(c,p+3),s);
}

bool navPagesAtlas(uint8_t terrain[NPTerrain], uint8_t sections[NPCells]) {
    const GameReadPort *c = gameReadFrame();
    Owner o;
    if (!terrain || !sections || !owner(c,&o) || o.id != 6 || o.phase == 4 ||
        half(c,0x0400000c) != 0xa68a) return false;
    // BG2 is an affine 64-tile-wide map. Preserve material indices even
    // during a palette fade. No screenshot, palettes or UI tiles are baked.
    for (unsigned y = 0; y < 160; ++y) {
        for (unsigned x = 0; x < NPChartWidth; x += 8) {
            unsigned tile = byte(c,0x06003000+(y/8)*64+x/8);
            unsigned src = 0x06008000+tile*64+(y%8)*8;
            uint8_t *dst = terrain+y*NPChartWidth+x;
            for (unsigned i = 0; i < 8; ++i) {
                unsigned tone = byte(c,src+i);
                if (tone < 113 || tone > 140) return false;
                dst[i] = tone;
            }
        }
    }
    for (unsigned i = 0; i < NPCells; ++i) sections[i] = byte(c,mapGrid+i);
    return true;
}

// The CHECK view scrolls independently of the eight visible directory
// rows. The list's ordinary cursor is parked while scrolling the profile.
static bool profile(const GameReadPort *c, Owner o, NavPageState *s) {
    unsigned list = word(c,o.root+84), count = half(c,o.data+10);
    if (!count || count > 99 || !ram(o.data,28+4*count) || !ram(list,0x89c) ||
        half(c,list+0x88a) != count || word(c,list+0x898) != o.data+28) return false;
    s->count = count;
    if (o.phase == 2) return true; // The old portrait still owns the OBJ.
    unsigned index = half(c,list+0x888);
    if (index >= count) return false;
    unsigned row = o.data+28+index*4, id = half(c,row+2), area = byte(c,row+1);
    unsigned role = 0, name = 0, text = 0, rematch = id;
    if (byte(c,row) == 1) {
        if (id >= 21) return false;
        unsigned p = word(c,0x086252a8+4*id);
        if (p < 0x08624d7c || p >= 0x086252a8) return false;
        if (id == 2 || id == 3 || id == 7) {
            role = word(c,p+4);
            name = word(c,p+8);
            // Steven's introduction changes after the postgame battle.
            unsigned variant = id == 7 ? flag(c,o.save,0x4f6) : id;
            text = 0x08625390+variant*24;
        } else if (byte(c,p) == 5 || byte(c,p) == 2) {
            role = word(c,p+8);
            if (byte(c,p) == 5) name = word(c,p+12);
            rematch = half(c,p+4);
        } else return false;
    } else if (byte(c,row)) return false;
    if (!text) {
        if (rematch >= 78) return false;
        unsigned trainer = half(c,0x085500a4+16*rematch);
        if (!trainer || trainer >= 855) return false;
        unsigned p = 0x08310030+40*trainer;
        if (!name) name = p+4;
        if (!role) {
            unsigned cls = byte(c,p+1);
            if (cls > 65) return false;
            role = 0x0830fcd4+13*cls;
        }
        text = 0x08622028+16*rematch;
    }
    char line1[72], line2[72], job[48], place[48];
    if (area > 0xd5 || !LABEL(area == 0xd5 ? 0x085ec00f : word(c,sectionNames+8*area),place) ||
        !LABEL(name,s->title) || !LABEL(role,job) || !LABEL(word(c,text),s->strategy) ||
        !LABEL(word(c,text+4),s->partners) || !LABEL(word(c,text+8),line1) ||
        !LABEL(word(c,text+12),line2)) return false;
    snprintf(s->detail,sizeof(s->detail),"%s  /  %s",job,place);
    snprintf(s->intro,sizeof(s->intro),"%s %s",line1,line2);
    s->kind = NPCheck;
    s->cursor = index;
    return true;
}

// The cartridge's sorted records are (box, slot, rank), with box 14
// denoting the party. Use that order, including ties and skipped eggs.
// As in BattleReader, unpack only a local copy and check all four blocks.
static bool member(const GameReadPort *c, unsigned slot, NavPageEntry *row, NavPageState *stats) {
    unsigned box = byte(c,slot), index = byte(c,slot+1), p;
    if (box == 14) {
        if (index >= 6 || index >= byte(c,0x020244e9)) return false;
        p = 0x020244ec+100*index;
        strcpy(row->place,"In party");
    } else {
        unsigned pc = word(c,0x03005d94);
        if (box >= 14 || index >= 30 || !ram(pc,0x83d0) ||
            !readPartyName(c,pc+0x8344+box*9,8,row->place)) return false;
        p = pc+4+80*(box*30+index);
    }
    if ((byte(c,p+19)&7) != 2 || !readPartyName(c,p+8,10,row->name)) return false;
    unsigned pid = word(c,p), mask = pid ^ word(c,p+4), sum = 0;
    static const char order[24][5] = {
        "GAEM","GAME","GEAM","GEMA","GMAE","GMEA","AGEM","AGME","AEGM","AEMG","AMGE","AMEG",
        "EGAM","EGMA","EAGM","EAMG","EMGA","EMAG","MGAE","MGEA","MAGE","MAEG","MEGA","MEAG"
    };
    const char *blocks = order[pid%24];
    uint32_t data[12];
    for (int i = 0; i < 12; ++i) {
        data[i] = word(c,p+32+4*i) ^ mask;
        sum += (data[i]>>16) + (data[i]&65535);
    }
    if ((uint16_t)sum != half(c,p+28)) return false;
    const uint32_t *growth = data+3*(strchr(blocks,'G')-blocks);
    unsigned species = growth[0]&65535;
    if (!species || species > 411 || (species > 251 && species < 277)) return false;
    unsigned info = 0x083203cc+28*species, ratio = byte(c,info+16);
    row->gender = ratio == 255 ? 0 : ratio == 254 || (pid&255) < ratio ? 2 : 1;
    row->species = species;
    row->rank = half(c,slot+2);
    if (box == 14) row->level = byte(c,p+84);
    else {
        unsigned curve = byte(c,info+19);
        if (curve > 5) return false;
        int level = 1;
        while (level < 100 && growth[1] >= word(c,0x0831f72c+4*(curve*101+level+1))) ++level;
        row->level = level;
    }
    if (stats) {
        const uint8_t *values = (const uint8_t *)(data+3*(strchr(blocks,'E')-blocks))+6;
        memcpy(stats->traits,values,5);
        stats->sheen = values[5];
        stats->marks = byte(c,p+27)&15;
    }
    return row->level >= 1 && row->level <= 100;
}

static bool ranking(const GameReadPort *c, Owner o, unsigned team, NavPageState *s, NavPageEntry *rows) {
    bool awards = o.id == 12 || o.id == 14;
    unsigned list = word(c,o.root+84);
    if (!ram(list,0x89c) || word(c,o.data+(awards ? 28 : 32)) != team ||
        half(c,list+0x88a) != (unsigned)s->count || word(c,list+0x898) != team+4) return false;
    s->kind = awards ? NPRibbons : NPRanking;
    // +88c is the *limit* on the scroll offset. On short lists both
    // it and the live top row at +888 are zero.
    s->first = half(c,list+0x888);
    s->cursor = s->first + half(c,list+0x88e);
    s->closing = o.callback != (awards ? 0x081cfa89 : 0x081cf031);
    s->ready &= !s->closing;
    if ((unsigned)s->first > half(c,list+0x88c) || s->cursor >= s->count ||
        s->cursor-s->first >= NPWindow) return false;
    s->rows = s->count-s->first;
    if (s->rows > NPWindow) s->rows = NPWindow;
    for (int i = 0; i < s->rows; ++i)
        if (!member(c,team+4+4*(s->first+i),rows+i,NULL)) return false;
    return true;
}

static bool medals(const GameReadPort *c, Owner o, unsigned team, NavPageState *s) {
    unsigned p = o.data;
    if (word(c,p+8) != team) return false;
    s->kind = o.callback == 0x081d0549 ? NPInspect : NPCollection;
    s->closing = o.callback == 0x081d05d5;
    s->ready &= !s->closing;
    s->regular = half(c,p+16);
    s->gift = half(c,p+18);
    if (s->regular > 25 || s->gift > 7 || !(s->regular+s->gift)) return false;
    // Storage reserves 25 words for normal ribbons regardless of how
    // many are present. The following seven words are the gift array.
    for (int i = 0; i < s->regular+s->gift; ++i) {
        unsigned slot = i < s->regular ? i : 25+i-s->regular;
        unsigned id = word(c,p+20+4*slot);
        if (id > 31 || (id >= 25) != (i >= s->regular)) return false;
        s->medals[i] = id;
    }
    if (s->kind != NPInspect) return true;
    // The special ribbon shelf starts at cell 27 even if rows above
    // it are partly empty. Its captions use the save's event ribbon IDs.
    int cell = half(c,p+12);
    if (cell < s->regular) s->cursor = cell;
    else if (cell >= 27 && cell < 27+s->gift) s->cursor = s->regular+cell-27;
    else return false;
    unsigned id = s->medals[s->cursor], text;
    if (id < 25) text = 0x086239ac+8*id;
    else {
        unsigned event = byte(c,o.save+0x31a8+(id-25));
        if (!event || event > 64) return false;
        text = 0x08623df8+8*(event-1);
    }
    // Gift descriptions 55–62 share an intentionally empty second line.
    unsigned second = word(c,text+4);
    return LABEL(word(c,text),s->title) && (second == 0x08623d11 || LABEL(second,s->detail));
}

static bool roster(const GameReadPort *c, Owner o, NavPageState *s, NavPageEntry *rows) {
    unsigned team = word(c,o.root+88);
    if (!ram(team,4)) return false;
    s->count = half(c,team);
    if (!s->count || s->count > 426 || !ram(team,4+4*s->count)) return false;
    if (o.id >= 8 && o.id <= 10) {
        s->category = half(c,o.root+10);
        if (s->category > 4) return false;
    }
    if (o.id != 7 && o.id != 9 && o.id != 13) return ranking(c,o,team,s,rows);
    s->member = half(c,team+2);
    if (s->member >= s->count) return false;
    if (o.id == 13) {
        s->rows = 1;
        return member(c,team+4+s->member*4,rows,NULL) && medals(c,o,team,s);
    }
    bool party = o.id == 7;
    if (byte(c,o.data+0x6300) != !party) return false;
    s->kind = party ? NPParty : NPStats;
    s->closing = o.callback == 0x081cd19d;
    s->ready &= !s->closing;
    s->cursor = s->member;
    s->first = party ? 0 : s->member;
    s->rows = party ? s->count : 1;
    if (party && (s->count < 2 || s->count > 7)) return false;
    for (int i = 0; i < s->rows; ++i) {
        int index = s->first+i;
        if (party && index == s->count-1) strcpy(rows[i].name,"Cancel");
        else if (!member(c,team+4+4*index,rows+i,index == s->member ? s : NULL)) return false;
    }
    if (o.callback == 0x081cd111) {
        unsigned mark = word(c,0x0203a124);
        if (party || !ram(mark,12) || mark != word(c,o.root+64)+0x1824) return false;
        s->kind = NPMarks;
        s->cursor = byte(c,mark+5);
        s->marks = 0;
        for (int i = 0; i < 4; ++i) {
            unsigned on = byte(c,mark+6+i);
            if (on > 1) return false;
            s->marks |= on << i;
        }
        if (s->cursor > 5) return false;
    }
    return true;
}

bool navPagesRead(NavPageState *s, NavPageEntry rows[NPWindow]) {
    const GameReadPort *c = gameReadFrame();
    Owner o;
    if (!s || !rows || !owner(c,&o)) return false;
    *s = (NavPageState){.ready=o.phase == 3};
    memset(rows,0,NPWindow*sizeof(*rows));
    if (o.id <= 5) return menu(c,o,s,rows);
    // The allocation exists during state 4 but the looped init task
    // hasn't finished building the map, rank order or sprite bindings.
    if (o.phase == 4 || o.callback == 0x081cf011 || o.callback == 0x081cfa69) {
        s->ready = false;
        return true;
    }
    if (o.id == 6) return map(c,o,s);
    if (o.id == 11) return profile(c,o,s);
    return roster(c,o,s,rows);
}

bool navPagesVisible(void) {
    NavPageState s;
    NavPageEntry rows[NPWindow];
    return navPagesRead(&s,rows);
}

bool navPagesPortrait(uint32_t pixels[4096]) {
    const GameReadPort *c = gameReadFrame();
    Owner o;
    if (!pixels || !owner(c,&o) || o.phase != 3) return false;
    if (o.id != 7 && o.id != 9 && o.id != 11 && o.id != 13) return false;
    unsigned check = word(c,o.root+40), display = word(c,o.root+72);
    if (o.id == 11 && !ram(check,36)) return false;
    if (o.id == 13 && !ram(display,20)) return false;
    for (unsigned p = sprites; p < sprites+64*68; p += 68) {
        if ((byte(c,p+62)&5) != 1 || half(c,p+2)>>14 != 3) continue;
        if (o.id == 11 ? word(c,check+32) != p :
            o.id == 13 ? half(c,display+16) != (p-sprites)/68 : word(c,p+28) != 0x081ced11) continue;
        return menuPortrait(c,p,3,pixels);
    }
    return false;
}

// Unpack the inspection sprites once when the collection opens. The single
// OBJ used by the game only has the selected shape/palette at any one time.
bool navPagesRibbonSheet(uint32_t pixels[32 * 1024]) {
    const GameReadPort *c = gameReadFrame();
    Owner o;
    if (!pixels || !owner(c,&o) || o.id != 13 || o.phase == 4) return false;
    unsigned src = word(c,0x08624c78);
    if (src != 0x08624280 || word(c,src) != 0x00180010) return false;
    src += 4;
    uint8_t tiles[0x1800];
    for (unsigned n = 0; n < sizeof(tiles);) {
        unsigned flags = byte(c,src++);
        for (unsigned bit = 128; bit && n < sizeof(tiles); bit >>= 1) {
            if (src >= 0x08624bb7) return false;
            unsigned v = byte(c,src++);
            if (!(bit & flags)) {
                tiles[n++] = v;
                continue;
            }
            unsigned distance = 1 + (v&15)*256 + byte(c,src++);
            if (distance > n) return false;
            for (unsigned j = 0; j < (v>>4)+3 && n < sizeof(tiles); ++j, ++n)
                tiles[n] = tiles[n-distance];
        }
    }
    for (unsigned i = 0; i < 32; ++i) {
        unsigned desc = 0x08624bf8+4*i, shape = half(c,desc), color = half(c,desc+2);
        if (shape >= 12 || color >= 5) return false;
        uint32_t palette[16] = {0};
        for (int k = 1; k < 16; ++k) {
            unsigned v = half(c,0x08623ff8+32*color+2*k);
            palette[k] = 0xff000000u | (v&31)*255/31 |
                         (((v>>5&31)*255/31)<<8) | (((v>>10&31)*255/31)<<16);
        }
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                unsigned pos = shape*512+(y/8*4+x/8)*32+(y%8)*4+x%8/2;
                pixels[1024*i+32*y+x] = palette[(tiles[pos]>>(4*(x%2)))&15];
            }
        }
    }
    return true;
}
