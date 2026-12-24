// Files that are part of the program and stay in flash, never copied to RAM as a whole, and those that came with the
// map: models that few maps use.
#ifndef HL_ASSETS_H
#define HL_ASSETS_H
#include <stdint.h>
extern const uint8_t *asset_pack;       // set by the loader; NULL if the program was built without one
const void *asset_find(const char *name, uint32_t *bytes);      // any case. NULL if there is none; bytes may be NULL
int  assets_of_map(const char *path);   // loads them from the card, for as long as the map stays. 0 if there is no room
void assets_forget_map(void);
#endif
