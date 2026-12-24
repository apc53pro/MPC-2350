// Text drawn with image copies, on top of a finished pass.
#ifndef HL_TEXT_H
#define HL_TEXT_H
#include <stdint.h>
enum { TEXT_FONT = 0x7f4000, TEXT_COLUMNS = 40, TEXT_ROWS = 30 };   // 48,640 bytes, below 0x800000
int  text_upload(void);                                  // the font, once per GPU session
void text_draw(int target, int column, int row, const char *text);
// A message on an empty screen. Returns 0, or -1 if the GPU refused.
int  text_screen(const char *const *lines, int count);
char *text_put(char *to, const char *text);              // both return the new end and terminate it
char *text_number(char *to, int value);
#endif
