// Sounds for OpenAL. Their data is in the VM's memory. What is heard next lies in rings, small pieces of fixed memory that the mixer reads.
#ifndef SOUND_H
#define SOUND_H
#include "vm.h"

enum { SOURCES = 64, SOUND_BUFFERS = 4096, SOUND_NODES = 8192 };
enum { SOURCE_FREE, SOURCE_INITIAL, SOURCE_PLAYING, SOURCE_PAUSED, SOURCE_STOPPED };
typedef struct {
    uint8_t state;
    bool loop, leaving;                     // leaving: its voice has been told to stop, and says where it did
    bool stream;                            // buffers were queued; otherwise there is at most one
    int8_t ring;                            // -1: none; then it runs on without being heard
    uint8_t channels, bytes;                // of a frame, of a sample
    uint32_t hz;
    float pitch, left, right;               // left, right: how loud
    uint32_t first, last, queued, processed;        // the queue: numbers of nodes; 0 is none
    uint32_t node, length;                  // the buffer being heard, and its frames
    uint64_t begin, played;                 // where it begins in the sound, and what has been heard, in frames
    uint64_t looked;                        // when that was so
    uint32_t rest;                          // millionths of a frame
    uint32_t next, next_at;                 // what goes to the ring next: a node, and a frame of its buffer
} Source;
extern Source sources[SOURCES];             // 1.. are in use by their number less one

typedef struct { uint32_t data, frames, hz; uint8_t channels, bytes, used, spare; uint32_t users, next; } SoundBuffer;    // in the VM's memory

bool sound_start(void);                     // false: no sound device
void sound_stop(void);
bool sound_running(void);
void sound_feed(void);                      // called often, from where memory may be swapped
bool sound_busy(void);                      // something is playing
void sound_look(Source *);                  // brings state, processed and played up to now
uint32_t sound_processed(const Source *);   // buffers that can be taken back; none of a loop
uint32_t sound_offset(const Source *);      // frames heard since the start of the first buffer in the queue
void sound_loop(Source *, bool);

uint32_t sound_buffer_new(void);            // 0: too many
bool sound_buffer(uint32_t number, SoundBuffer *);
void sound_buffer_free(uint32_t number);
bool sound_buffer_fill(uint32_t number, Ref from, uint32_t bytes, uint32_t channels, uint32_t sample_bytes, uint32_t hz);     // false: no memory

Source *sound_source_new(void);             // NULL: too many
void sound_source_free(Source *);
bool sound_queue(Source *, uint32_t buffer);        // false: too many
uint32_t sound_unqueue(Source *);           // the oldest buffer
Ref sound_node(uint32_t node);              // where the number of its buffer is
void sound_detach(Source *);                // empties the queue of a source that is not playing
void sound_play(Source *);
void sound_halt(Source *);
void sound_pause(Source *);
void sound_rewind(Source *);
#endif
