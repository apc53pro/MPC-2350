// The text on the board's screen: 80 x 30 letters.
#ifndef CONSOLE_H
#define CONSOLE_H
#include <stdbool.h>
#include <stdint.h>
void console_write(int stream, const char *text, uint32_t bytes);   // 1: gray, 2: red. Kept until the next console_poll
void console_poll(uint32_t milliseconds);   // now; draws what changed, at most ten times a second
void console_lost(void);                    // another program had the screen: everything must be loaded again
enum { LINE_MOST = 500, CONSOLE_WAIT = -1, CONSOLE_END = -2 };
int32_t console_line(char to[LINE_MOST]);   // what was typed, shown while it is; its length after Enter, CONSOLE_WAIT before, CONSOLE_END for Ctrl+D on an empty line
bool console_end(int status);               // draws a last line; false if there is no screen to read it on
#endif
