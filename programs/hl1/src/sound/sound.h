// The game's sounds and spoken sentences. Packed samples are unpacked into a ring for each voice; the firmware
// mixes the rings on the other processor. Files: tools/hlconv/soundconv.py.
#ifndef HL_SOUND_H
#define HL_SOUND_H
#include <stdint.h>

enum { SOUND_AUTO = 0, SOUND_VOICE = 2, SOUND_STREAM = 5, SOUND_STATIC = 6 };       // the game's channel numbers used here
enum { SOUND_STOP = 1 << 5, SOUND_VOLUME = 1 << 6, SOUND_PITCH = 1 << 7 };          // the game's flags
extern struct SoundStats { int playing, waiting, unknown; uint32_t us, reads; } sound_stats;       // waiting: for the card, in this frame

void sound_init(void);
void sound_quiet(void);                 // ends everything, for a new map
void sound_pause(void);                 // silent until the next sound_update; then each sound starts again
extern float sound_volume;              // of all but the music, 1 is normal
// Track 2 to 28, as on the game's CD, and 1, the sound of Valve's film: /hl/music/<track>.adp. Others end the music. It goes on where it was after sound_pause.
void music_play(int track, int again);  // again: from the start at its end
extern float music_volume;
// name: "doors/doormove1.wav", or "!NAME" or "!12" for a sentence. place: NULL if it moves with the entity.
// falloff: 0 is heard everywhere. pitch: 100 is normal.
void sound_play(int entity, int channel, const char *name, const float *place, float volume, float falloff, int flags, int pitch);
// Once a frame. listener: the entity whose own sounds are not placed. where: finds an entity; 0 if it is gone.
void sound_update(const float eye[3], const float right[3], int listener, int (*where)(int entity, float place[3]));
int  sound_mouth(int entity);           // how loud it speaks now, 0 to 64
#endif
