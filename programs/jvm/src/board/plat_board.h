// What the board's own files share.
#ifndef PLAT_BOARD_H
#define PLAT_BOARD_H
#include <stdbool.h>
#include <stdint.h>
int32_t board_read_start(const char *path, void *to, uint32_t most);    // bytes read from the start of a small file; negative if it cannot be read
enum { BOARD_NOT_THERE = -3 };
typedef struct { uint16_t key; uint8_t action, modifiers; uint32_t character; uint16_t physical, reserved; } BoardKey;     // the firmware's; key: USB's numbers
enum { BOARD_KEY_RELEASED = 2, BOARD_KEY_REPEATS = 3 };
typedef struct { uint32_t type; int32_t x, y, dx, dy, wheel; uint32_t buttons, changed, time; } BoardMouse;     // y: downward; wheel: toward the user; buttons: 1 left, 2 right, 4 middle
bool board_mouse(BoardMouse *);                                         // the next thing that happened to it; false if there is none
bool board_mouse_there(void);
void board_pointer(uint32_t milliseconds);                              // the arrow follows the mouse while the program draws nothing
void board_lost(void);                                                  // another program had the screen
void board_input_clear(void);                                           // forgets what happened so far
void board_let_go(void);                                                // the mouse's buttons count as released
void board_events(void);                                                // takes the firmware's events
void board_attend(void);                                                // the firmware's events and the log, if it is time again
void board_log_now(void);                                               // what was printed goes to the card
void board_repaint(void);                                               // something of the firmware's was over the picture
void board_wait(void);                                                  // until the program has the screen
void board_window(void);                                                // a new one
bool board_key_held(unsigned key);
uint8_t board_key_code(uint16_t key);                                   // LWJGL's number for USB's; 0: it has none
bool board_key(BoardKey *);                                             // the next key pressed or released; false if there is none
int board_gpu(unsigned command, const uint32_t *args, unsigned words);  // negative if it failed
const char *board_voices(void *table, uint32_t count);                  // for the firmware's mixer; 0 takes it back. NULL, or why there is no sound
bool board_focused(void);                                               // the program has the screen and the keyboard
#endif
