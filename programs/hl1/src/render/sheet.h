// The game's own pictures and letters in front of the scene. Both come packed in the program (tools/hlconv/hudconv.py and
// fontconv.py) with 16 levels of brightness, and go to graphics memory in their colors when they are first shown.
#ifndef HL_SHEET_H
#define HL_SHEET_H
#include <stdint.h>
#define RGB(r, g, b) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16)
enum { FONT_MENU, FONT_HINT, FONT_DIALOG, FONT_BOLD, FONT_MESSAGE, FONTS };     // as in fontconv.py
enum { INKS = 32, INK_MESSAGE = 0, INK_MENU = 10 };                 // colors of text; who uses which

void sheet_begin(void);                 // before the first picture of a frame
int  sheet_flush(void);                 // sends what is new while the GPU is idle; negative on failure
void sheet_forget(void);                // graphics memory was lost
void sheet_large(int large);            // while no map is shown: room for the main menu in place of lit surfaces
// All return the width, 0 if there is no such picture. It must lie inside the screen.
int  picture_draw(const char *name, int x, int y);
int  picture_part(const char *name, int x, int y, float part);      // the lower part, 0 to 1
int  picture_red(const char *name, int x, int y);
// The GPU cannot blend, so the edges of letters are mixed with what is usually behind them. May change with every frame.
void ink_set(int ink, uint32_t color, uint32_t behind);
int  type_draw(int font, int ink, int x, int y, const char *text);  // up to the end of the line; returns the x after it
int  type_width(int font, const char *text);
int  type_height(int font);
int  loading_picture(void);             // fills the frame begun before; uploads at once, in place of lit surfaces
#endif
