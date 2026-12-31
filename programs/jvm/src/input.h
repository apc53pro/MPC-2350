// Keys and mouse as LWJGL's events.
#ifndef INPUT_H
#define INPUT_H
#include "plat.h"

enum { INPUT_KEYS = 256, INPUT_BUTTONS = 3 };
extern const char *const input_names[INPUT_KEYS];          // LWJGL's names, NULL where it has none
int input_key(const char *name);            // -1: unknown
uint16_t input_character(int key, bool shift);              // what the key types on an American keyboard, or 0
void input_poll(uint32_t frame);            // takes what happened since the last time
bool input_next_key(InputEvent *);          // false: no more
bool input_next_mouse(InputEvent *);
bool input_down(int key);
bool input_kept(int key);                    // -Xlatch holds it down, without a finger
bool input_button(int button);
int32_t input_mouse(int which);             // 0: x, 1: y from the bottom, 2, 3, 4: ways in x, y and of the wheel since they were asked for last
void input_clear(void);                     // a new window: nothing has happened yet, and nothing is down
void input_place(int32_t x, int32_t y);
bool input_held(void);
void input_hold(bool on);                   // the arrow is gone, only the ways count
void input_repeats(bool on);                // keys that stay down give events again and again
bool input_closing(void);
#endif
