// What is in front of the scene: the game's own pictures and letters, and what covers the screen. Pictures and letters
// come packed in the program (tools/hlconv/hudconv.py and fontconv.py) with 16 levels of brightness, and go to graphics
// memory when they are first shown. Colors are 0xBBGGRR.
#ifndef HL_SHEET_H
#define HL_SHEET_H
#include <stdint.h>
#define RGB(r, g, b) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16)
enum { FONT_MENU, FONT_HINT, FONT_DIALOG, FONT_BOLD, FONT_MESSAGE, FONTS };     // as in fontconv.py
enum { INKS = 6 };         // colors for type_draw

void sheet_begin(void);                 // before the first picture of a frame
int  sheet_flush(void);                 // sends what is new while the GPU is idle; negative on failure
void sheet_forget(void);                // graphics memory was lost
void sheet_large(int large);            // while no map is shown: room for the main menu in place of lit surfaces
static inline uint32_t dimmed(uint32_t rgb, int amount) {           // amount: 0 to 255
    return RGB((rgb & 255) * (uint32_t)amount / 255, (rgb >> 8 & 255) * (uint32_t)amount / 255, (rgb >> 16 & 255) * (uint32_t)amount / 255);
}

// Light added to the scene: a picture's brightness times a color. All return the width, 0 if there is no such picture.
// It must lie inside the screen.
int  picture_draw(const char *name, int x, int y, uint32_t rgb);
int  picture_cut(const char *name, int x, int y, uint32_t rgb, int left, int top);      // without so many columns and rows
int  picture_turned(const char *name, int x, int y, uint32_t rgb);      // for one that is kept with rows for columns
int  picture_solid(const char *name, int x, int y, uint32_t rgb);       // it covers the scene, except where it is black
void light_box(int x, int y, int width, int height, uint32_t rgb);

// Text up to the end of the line. Returns the x after it.
int  type_light(int font, int x, int y, const char *text, uint32_t rgb);        // adds light
int  type_over(int font, int x, int y, const char *text, uint32_t rgb);         // covers the scene; two records a letter
// The same for long text on one color, with a record a letter: the edges are mixed with that color beforehand.
void ink_set(int ink, uint32_t color, uint32_t behind);
int  type_draw(int font, int ink, int x, int y, const char *text);
int  type_width(int font, const char *text);
int  type_height(int font);
// All of the screen so far, amount 0 to 255: a color over it, or it times a color.
void cover_screen(uint32_t rgb, int amount);
void shade_screen(uint32_t rgb, int amount);
int  loading_picture(void);             // fills the frame begun before; uploads at once, in place of lit surfaces
#endif
