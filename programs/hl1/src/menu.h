// The menus: main, pause, chapters, saved games, options.
#ifndef HL_MENU_H
#define HL_MENU_H
typedef enum { MENU_NOTHING, MENU_RESUME, MENU_NEW, MENU_CHAPTER, MENU_LOAD, MENU_SAVE, MENU_LEAVE, MENU_QUIT } MenuAction;
typedef struct { unsigned magic; int mouse, volume, music, invert, speed; } Options;       // mouse, volume and music: 0 to 10; speed: show it
extern Options options;
extern struct Menu {
    int open, in_game;          // in_game: there is a game to go back to, shown behind the menu
    int slot;                   // for MENU_LOAD and MENU_SAVE
    const char *map;            // for MENU_NEW and MENU_CHAPTER
    const char *note;           // a line below the title, until the next key
} menu;
void options_load(void);
void menu_open(int in_game);
void menu_close(void);
MenuAction menu_step(void);     // reads the keys, once a frame
void menu_draw(void);
int  key_pressed(unsigned key);         // once per press
void keys_forget(void);         // keys held now are not presses
void map_title(const char *map, char *to, int size);    // the chapter's name
#endif
