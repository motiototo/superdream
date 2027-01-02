#include "GameRead.h"
#include "EmeraldVersion.h"
#include "EmeraldAddrs.h"
#include "AirGate.h"
#include <string.h>

enum {
    gymLayout = 0x0842ae44, gymEvents = 0x08530d80,
    sprites = 0x02020630, gateCallback = 0x080fbae5,
    affineTable = 0x08591f78, affineStates = 0x03000b70
};

// At the first frame of a push BPEE has already committed the new byte.
// The sprite's affine animation retains the source, direction and cursor.
// The hardware OAM matrix would be one VBlank late. Sprites are recycled
// as the camera moves, so bind by data[0] every time, never by slot order.
static void readMotion(const GameReadPort *c, AirGateRotor *rotors) {
    for (unsigned s = sprites; s < sprites + 64 * 68; s += 68) {
        if (c->word(s + 28) != gateCallback || !(c->byte(s + 62) & 1) ||
            c->word(s + 16) != affineTable || !(c->byte(s + 1) & 1)) continue;
        unsigned index = c->half(s + 46);
        if (index >= AirGateCount) continue;
        unsigned matrix = (c->half(s + 2) >> 9) & 31;
        unsigned state = affineStates + 12 * matrix;
        unsigned anim = c->byte(state);
        if (anim < 4 || anim >= 20) continue; // 0..3 are stationary
        int source = anim & 3;
        int direction = (anim & 4) ? -1 : 1;
        if (((source + direction + 4) & 3) != rotors[index].orientation) continue;
        unsigned command = c->byte(state + 1);
        unsigned delay = c->byte(state + 2);
        if (command > 1 || delay >= (anim < 12 ? 16u : 8u)) continue;
        int left = command ? (int)delay * (anim < 12 ? 1 : 2) : 16;
        // A reused matrix must agree with the active command. GBA affine
        // rotations are inverse, in 256ths of a revolution.
        uint8_t angle = (uint8_t)(direction * left * 4 - rotors[index].orientation * 64);
        if (c->byte(state + 9) == angle)
            rotors[index].remaining = (int8_t)(direction * left);
    }
}

bool airGateRead(AirGateRotor out[AirGateCount]) {
    const GameReadPort *c = gameReadFrame();
    // The guard stays header-only (no CRC), as before. emeraldAddrs(c) would
    // also demand the CRC, so read the EN0 table directly instead.
    const EmeraldAddrs *A = &kEmeraldAddrsEN0;
    if (!out || !c || !emeraldHeaderIsBPEE0(c) || c->word(A->gMain_callback2) != A->CB2_Overworld)
        return false;
    unsigned save = c->word(A->gSaveBlock1Ptr);
    // TEMP is shared by unrelated maps. The saved location can lead the
    // installed layout during a warp. Require both before touching TEMP.
    if ((save & 3) || save < 0x02000000 || save > 0x02040000 - (0x139c + AirGateCount) ||
        c->half(save + 4) != AirGateMap || c->half(save + 0x32) != 100 ||
        c->word(A->gMapHeader) != gymLayout || c->word(A->gMapHeader_events) != gymEvents)
        return false;
    AirGateRotor sample[AirGateCount] = {0};
    for (unsigned i = 0; i < AirGateCount; ++i) {
        unsigned value = c->byte(save + 0x139c + i);
        if (value > 3) return false;
        sample[i].orientation = (uint8_t)value;
    }
    readMotion(c, sample);
    memcpy(out, sample, sizeof(sample));
    return true;
}
