// The mouse's arrow. The firmware draws none for programs, so it lies on the pictures themselves.
#ifndef POINTER_H
#define POINTER_H
#include <stdbool.h>
#include <stdint.h>
void pointer_undo(uint32_t picture);        // the program is about to draw on it: what is under the arrow comes back
void pointer_draw(uint32_t picture);        // it is about to be shown
bool pointer_moved(uint32_t shown);         // the arrow on the picture shown is not where the mouse is
void pointer_move(uint32_t shown, uint32_t hidden);         // the hidden picture becomes the one shown, with the arrow at its new place
void pointer_lost(void);                    // the pictures were another program's
#endif
