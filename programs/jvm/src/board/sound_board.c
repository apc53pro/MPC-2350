// Sound on the board: the firmware mixes the voices in this table, on its other processor (AUDIO_VOICE_TABLE_DESIGN.md).
#include "plat.h"
#include "plat_board.h"
#include <string.h>

const char *plat_sound_file;                // for the PC only
static Voice voices[RINGS];
static uint8_t rings[RINGS * RING_BYTES] __attribute__((aligned(8)));       // near the end of the program's data: see SoundDevice.before
extern char _got_start[];                   // where the program's data begins

bool plat_sound_open(SoundDevice *d) {
    const char *why = board_voices(voices, RINGS);
    if (why) {
        plat_out(2, "[sound] none: ", 14);
        plat_out(2, why, (uint32_t)strlen(why));
        plat_out(2, "\n", 1);
        return false;
    }
    *d = (SoundDevice){voices, rings, (uint32_t)rings, (uint32_t)((char *)rings - _got_start)};
    return true;
}
void plat_sound_close(void) { board_voices(NULL, 0); }
uint64_t plat_sound_time(void) { return plat_nanos(); }
