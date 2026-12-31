// Valve's film before the menu.
#ifndef HL_INTRO_H
#define HL_INTRO_H
// show: puts the frame begun with rec_begin on the screen. Returns when the film is over or a key ends it.
// 0: another program had the screen, so graphics memory is lost.
int intro_play(int (*show)(void));
#endif
