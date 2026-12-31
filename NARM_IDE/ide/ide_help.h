/* ide_help.h: the help pages (F1).
 *
 * helpText is drawn as it is, one screen line per line, with three kinds of
 * line told apart by how they start:
 *   =Tab name|Title      a section; each gets a number key, 1 to 9 and 0
 *   not a space          a declaration, in the color of source code
 *   a space              text (14 or more: a declaration going on)
 * Lines are at most 79 characters. tests/ide/help_test.py checks that every
 * built-in of the compiler and every console.h function is here, with the right
 * number of arguments.
 */
char helpText[] =
    "=Keys|KEYS AND MOUSE\n"
    "\n"
    "  F1  help; on a function's name, that function\n"
    "  F2  save  (Ctrl+S)                  F7  build this file  (Ctrl+B)\n"
    "  F3  open a file or folder  (Ctrl+O) F5  build and run it  (Ctrl+R)\n"
    "  F4  file panel / back to the text   F8  go to the last build error\n"
    "  F6  choose the panel's folder       F10 quit  (Ctrl+Q)\n"
    "\n"
    "  Ctrl+N  new program                 Ctrl+E  show or hide the file panel\n"
    "  Ctrl+W  close this tab              Ctrl+Tab, Ctrl+PgUp, Ctrl+PgDn  other tab\n"
    "  Ctrl+F  find                        Ctrl+L  find again\n"
    "  Ctrl+G  go to line                  Ctrl+A  select all\n"
    "  Ctrl+C  copy     Ctrl+X  cut        Ctrl+V  paste  (Ctrl+U)\n"
    "  Ctrl+K  cut line (repeat: more)     Ctrl+D  duplicate line\n"
    "  Shift + arrows, Home, End, PgUp, PgDn  select          Esc  deselect\n"
    "\n"
    "  Click places the cursor, drag selects, Shift+click extends. Double-click\n"
    "  selects a word, triple-click a line; click the line numbers for lines.\n"
    "  Middle button (or Alt+drag) selects a block of columns. The wheel scrolls\n"
    "  (Shift+wheel: sideways). The labels at the bottom can be clicked.\n"
    "\n"
    "=Files|WORKING WITH SEVERAL FILES\n"
    "\n"
    "  The panel on the left shows a folder. Click a folder to open or close it,\n"
    "  a file to show it. F6 chooses another folder, on the card or in flash.\n"
    "\n"
    "  F7 and F5 always build the file you are looking at. All other files with\n"
    "  changes are saved first, so edits in a header count.\n"
    "\n"
    "  Each open file has a tab at the top; a * means unsaved changes. A file\n"
    "  opened with one click is a preview (gray): the next file takes its tab.\n"
    "  Editing or double-clicking it makes the tab stay. Click the x, or the tab\n"
    "  with the middle button, to close it.\n"
    "\n"
    "  In the panel (F4): arrows move, Right and Left open and close folders,\n"
    "  Enter opens a file, Space previews it, a letter jumps to the next name\n"
    "  that starts with it, Esc goes back to the text. Drag the panel's edge to\n"
    "  resize it.\n"
    "\n"
    "  Paths: /dir/file.c is on the IDE's drive; sd:/... and flash:/... choose one.\n"
    "  prog.c builds prog.narm next to it. #include \"x.h\" looks next to the file\n"
    "  that has it, then in the include folder next to the IDE.\n"
    "\n"
    "=System|TIME, PROCESSES AND PROGRAMS\n"
    "\n"
    "  All narm_ functions are built into the compiler: no #include is needed to\n"
    "  call them. #include \"narm.tch\" adds the names in CAPITALS and the structs\n"
    "  used below. Where errors are possible, they are negative: -1 unknown call,\n"
    "  -2 bad argument or pointer, -3 not available, -4 busy or not in focus,\n"
    "  -5 device failure.\n"
    "\n"
    "unsigned narm_millis(void)\n"
    "    Milliseconds since power-on. Subtract two values to time something.\n"
    "unsigned narm_micros(void)\n"
    "    The same in microseconds. It wraps to 0 after about 71 minutes.\n"
    "int narm_sleep_ms(unsigned milliseconds)\n"
    "    Waits. Other programs run meanwhile. Returns 0.\n"
    "int narm_yield(void)\n"
    "    Gives up the rest of this time slice. Returns 0.\n"
    "unsigned narm_random_u32(void)\n"
    "    A random 32-bit number.\n"
    "void narm_exit(int status)\n"
    "    Ends the program at once, like returning status from main.\n"
    "int narm_run_program(const char *path, unsigned storage)\n"
    "    Ends this program and starts another .narm. storage: 0 flash, 1 SD card.\n"
    "    Returns only on an error.\n"
    "int narm_spawn_program(const char *path, unsigned storage)\n"
    "    Starts a .narm with the screen and keyboard; this program stays loaded and\n"
    "    gets them back when it ends. Returns its process number, or an error.\n"
    "int narm_spawn_background(const char *path, unsigned storage)\n"
    "    Starts a .narm that runs without the screen and keyboard. Returns its\n"
    "    process number, or an error.\n"
    "int narm_get_program_path(char *out, unsigned capacity, unsigned *storage_out)\n"
    "    The path and drive this program was started from. Returns the length.\n"
    "unsigned narm_get_pid(void)\n"
    "    This program's process number.\n"
    "int narm_has_focus(void)\n"
    "    1 while this program has the screen and keyboard, else 0.\n"
    "int narm_poll_system_event(void)\n"
    "    The next system event: 0 none, 1 focus gained, 2 focus lost, 3 close\n"
    "    requested, 4 run mode changed, 5 redraw the screen.\n"
    "int narm_get_run_mode(void)\n"
    "    The chosen run mode: 0 automatic, 1 foreground only, 2 background.\n"
    "int narm_get_effective_run_mode(void)\n"
    "    The mode in use, with automatic resolved: 1 or 2.\n"
    "int narm_usb_storage_enable(void)\n"
    "    Shows the internal flash to a PC as a USB drive. Files in flash cannot be\n"
    "    used meanwhile.\n"
    "int narm_usb_storage_disable(void)\n"
    "    Takes the flash back. Eject the drive on the PC first.\n"
    "int narm_usb_storage_status(void)\n"
    "    0 off, 1 on, 2 in use by the PC, 3 ejected, 4 error.\n"
    "\n"
    "=Storage|FILES AND FOLDERS (SD CARD AND FLASH)\n"
    "\n"
    "  storage is 0 for flash (NARM_STORAGE_FLASH), 1 for the SD card\n"
    "  (NARM_STORAGE_SD). Paths start with / and have at most 255 characters.\n"
    "  Errors: -1 bad argument, -2 no card or drive, -3 not found, -4 cannot open\n"
    "  for writing, -5 bad position, -6 read or write error.\n"
    "\n"
    "int narm_storage_mount(unsigned storage)\n"
    "    1 if the drive is ready, else 0. Other calls do this by themselves.\n"
    "int narm_file_exists(const char *path, unsigned storage)\n"
    "    1 if the file or folder exists, else 0.\n"
    "int narm_file_create(const char *path, unsigned storage)\n"
    "    Creates an empty file, or empties an old one. 1 if done, else 0.\n"
    "int narm_file_delete(const char *path, unsigned storage)\n"
    "    Deletes a file. 1 if done, else 0.\n"
    "int narm_file_rename(const char *from, const char *to, unsigned storage)\n"
    "    Renames or moves a file or folder on the same drive. 1 if done, else 0.\n"
    "int narm_file_size(const char *path, unsigned storage, unsigned *size_out)\n"
    "    Stores the size in bytes in *size_out. Returns 0, or an error.\n"
    "int narm_file_read(const char *path, void *buffer, unsigned file_offset,\n"
    "                   unsigned byte_count, unsigned storage)\n"
    "    Reads up to byte_count bytes from position file_offset. Returns how many\n"
    "    were read (0 at the end), or an error.\n"
    "int narm_file_write(const char *path, const void *buffer, unsigned file_offset,\n"
    "                    unsigned byte_count, unsigned storage)\n"
    "    Writes at position file_offset, creating the file if needed; the rest of\n"
    "    the file stays. Returns how many bytes were written, or an error.\n"
    "\n"
    "  Those calls open and close the file each time, about 9 ms on the SD card.\n"
    "  For many small reads or writes, keep the file open. SD card only, at most\n"
    "  4 open files; they are closed when the program ends. While a file is open,\n"
    "  it cannot be deleted, renamed or written by the calls above.\n"
    "\n"
    "int narm_file_open(const char *path, unsigned flags, unsigned reserve_bytes)\n"
    "    flags: 1 read + 2 write + 4 create if missing + 8 empty it. Returns a\n"
    "    handle above 0, or an error. reserve_bytes: 0, or with flags 14 or 15 the\n"
    "    size to reserve in one piece (-7 if there is no such free piece).\n"
    "int narm_file_read_open(int handle, void *buffer, unsigned file_offset,\n"
    "                        unsigned byte_count)\n"
    "    As narm_file_read. -2 if the card was changed: open the file again.\n"
    "int narm_file_write_open(int handle, const void *buffer, unsigned file_offset,\n"
    "                         unsigned byte_count)\n"
    "    As narm_file_write.\n"
    "int narm_file_sync(int handle)\n"
    "    Puts everything written on the card, with the new size. 0, or an error.\n"
    "int narm_file_close(int handle)\n"
    "    The same, then closes the file. 0, or an error.\n"
    "int narm_dir_make(const char *path, unsigned storage)\n"
    "    Creates a folder. 1 if done, else 0.\n"
    "int narm_dir_delete(const char *path, unsigned storage)\n"
    "    Deletes an empty folder. 1 if done, else 0.\n"
    "int narm_dir_entry(const char *path, unsigned index, char *name_out,\n"
    "                   unsigned name_capacity, unsigned *name_length_out,\n"
    "                   unsigned *type_out, unsigned storage)\n"
    "    Entry number index (from 0) of a folder: its name and its type (0 file,\n"
    "    1 folder). Returns 1, 2 if the name was cut, 0 after the last entry, or\n"
    "    an error.\n"
    "\n"
    "=Input|KEYBOARD AND MOUSE\n"
    "\n"
    "  Keys are USB HID numbers: NARM_KEY_A is 4, ENTER 0x28, ESCAPE 0x29, F1 0x3A,\n"
    "  RIGHT 0x4F, LEFT 0x50, DOWN 0x51, UP 0x52. console.h has simpler calls.\n"
    "\n"
    "int narm_key_down(unsigned key)\n"
    "    1 while the key is held, else 0. For games and Shift, Ctrl, Alt.\n"
    "int narm_ps2_key_down(unsigned scan_code, unsigned extended)\n"
    "    The same with a PS/2 set 2 code; extended is 1 for E0 codes.\n"
    "int narm_next_key_event(unsigned *key, unsigned *action, unsigned *modifiers,\n"
    "                        unsigned *character)\n"
    "    Takes the next key event: 1 if there was one, else 0. action: 1 press,\n"
    "    2 release, 3 repeat. modifiers: 1 Shift + 2 Ctrl + 4 Alt. character: the\n"
    "    letter typed, or 0.\n"
    "int narm_mouse_get_state(struct NarmMouseState *state)\n"
    "    The pointer now: x, y (640x480 pixels), buttons (1 left, 2 right,\n"
    "    4 middle), flags (1 connected, 2 in focus, 4 relative, 8 visible).\n"
    "    Returns 0.\n"
    "int narm_mouse_poll_event(struct NarmMouseEvent *event)\n"
    "    Takes the next mouse event: 1 if there was one, else 0. Fields: type\n"
    "    (1 move, 2 press, 4 release, 8 wheel, 16 connected, 32 disconnected,\n"
    "    64 events were lost), x, y, dx, dy, wheel, buttons, changed_buttons,\n"
    "    timestamp_us.\n"
    "int narm_mouse_read_motion(struct NarmMouseMotion *motion)\n"
    "    The movement since the last call: dx, dy, wheel. Returns 0.\n"
    "int narm_mouse_set_cursor_visible(unsigned visible)\n"
    "    Asks for the pointer to be shown (1) or hidden (0). Returns 0.\n"
    "int narm_mouse_set_relative_mode(unsigned enabled)\n"
    "    1 freezes the pointer and only reports movement, for games. Returns 0.\n"
    "unsigned narm_mouse_dropped_events(void)\n"
    "    Mouse events lost because the program did not read them in time.\n"
    "\n"
    "=Math|MATH AND MEMORY\n"
    "\n"
    "float narm_sin(float value)\n"
    "    Sine; the angle is in radians. narm.tch also names it sin.\n"
    "float narm_cos(float value)\n"
    "    Cosine; the angle is in radians. narm.tch also names it cos.\n"
    "float sqrtf(float value)\n"
    "    Square root of a float: one machine instruction.\n"
    "float narm_sqrtf(float value)\n"
    "    The same as sqrtf.\n"
    "double sqrt(double value)\n"
    "    Square root of a double. Slower: the firmware computes it.\n"
    "double narm_sqrt(double value)\n"
    "    The same as sqrt.\n"
    "void narm_umul32(unsigned a, unsigned b, unsigned *lo, unsigned *hi)\n"
    "    The full 64-bit product of two unsigned numbers, in two halves.\n"
    "void narm_smul32(int a, int b, unsigned *lo, unsigned *hi)\n"
    "    The same for signed numbers.\n"
    "void narm_mul_u64(unsigned a_lo, unsigned a_hi, unsigned b_lo, unsigned b_hi,\n"
    "                  unsigned *lo, unsigned *hi)\n"
    "    The low 64 bits of a 64-bit product. With long long, just use *.\n"
    "unsigned narm_clz32(unsigned value)\n"
    "    The number of 0 bits above the highest 1. 32 for 0.\n"
    "unsigned narm_ctz32(unsigned value)\n"
    "    The number of 0 bits below the lowest 1. 32 for 0.\n"
    "unsigned narm_bswap32(unsigned value)\n"
    "    The four bytes in the opposite order.\n"
    "unsigned narm_rbit32(unsigned value)\n"
    "    The 32 bits in the opposite order.\n"
    "void *memcpy(void *dst, const void *src, unsigned bytes)\n"
    "    Copies bytes. The two areas must not overlap.\n"
    "void *memmove(void *dst, const void *src, unsigned bytes)\n"
    "    Copies bytes, also between areas that overlap.\n"
    "void *memset(void *dst, int value, unsigned bytes)\n"
    "    Fills memory with one byte value.\n"
    "unsigned vmByteAddress(void *pointer)\n"
    "    The pointer as a number. For programs from the old virtual machine.\n"
    "\n"
    "=Audio|AUDIO\n"
    "\n"
    "  A program owns an array of struct NarmAudioVoice; the firmware mixes them at\n"
    "  48 kHz. Fill in samples (16-bit), frames, channels (1 or 2), rate (source\n"
    "  frequency / 48000), gain_left and gain_right, then add 1 to start to play\n"
    "  and 1 to stop to stop. loop_start and loop_end repeat a part (loop_end 0:\n"
    "  play once). The array must be global, not a local variable.\n"
    "\n"
    "int narm_audio_ready(void)\n"
    "    1 if sound works, else 0.\n"
    "unsigned narm_audio_status(void)\n"
    "    The same in detail: 1 mixer running + 2 output running.\n"
    "int narm_audio_voices(struct NarmAudioVoice *table, unsigned count)\n"
    "    Gives the firmware the array (at most 64 voices); count 0 takes it back.\n"
    "    Returns 0, or an error.\n"
    "unsigned narm_audio_underruns(void)\n"
    "    How many times the sound was interrupted because the mixer was late.\n"
    "\n"
    "=GPU|GRAPHICS (NANO GPU, 640x480, RGB565)\n"
    "\n"
    "  A frame: get the back target, draw into it, present it. Images and records\n"
    "  live in GPU memory from NARM_GPU_USER_HEAP (0x280000) to 0x7FFFFF; upload\n"
    "  them once and reuse them. Text programs can use console.h. Calls return\n"
    "  0 when done and a negative error unless noted.\n"
    "\n"
    "int narm_gpu_back_target(void)\n"
    "    The frame buffer to draw into now: 0 or 1.\n"
    "int narm_gpu_present(unsigned target, unsigned token)\n"
    "    Shows the finished frame at the next screen refresh and waits for it.\n"
    "    token is any number.\n"
    "int narm_gpu_try_present(unsigned target, unsigned token)\n"
    "    The same without waiting: 1 if queued, 0 if the GPU is busy.\n"
    "int narm_gpu_frame_ready(void)\n"
    "    1 when all earlier work, and a queued present, are done; 0 while busy.\n"
    "int narm_gpu_write_heap(unsigned destination, const void *source,\n"
    "                        unsigned bytes)\n"
    "    Uploads 1 to 956 bytes to GPU memory, after the passes sent before.\n"
    "int narm_gpu_write_heap_during_pass(unsigned destination,\n"
    "                                    const void *source, unsigned bytes)\n"
    "    The same, but at once, even while a pass draws. Only for memory that\n"
    "    no unfinished pass reads.\n"
    "int narm_gpu_copy_rect(const struct NarmGpuCopy *copy)\n"
    "    Copies a rectangle from an image in GPU memory (source_kind 1; base,\n"
    "    image_width, image_height, pitch in bytes) or from a frame buffer\n"
    "    (source_kind 0; source_target) to target. Parts off the screen are cut.\n"
    "int narm_gpu_read_memory(unsigned address, unsigned bytes, void *out)\n"
    "    Reads 1 to 512 bytes back from GPU memory.\n"
    "int narm_gpu_fence(unsigned token)\n"
    "    Waits until the GPU has finished all earlier commands.\n"
    "int narm_gpu_submit_pass(unsigned descriptor)\n"
    "    Draws a pass: descriptor is the GPU address of its 32-byte record.\n"
    "int narm_gpu_encode_pass(void *out, unsigned target, unsigned flags,\n"
    "                         unsigned clear_color, unsigned clear_depth,\n"
    "                         unsigned table)\n"
    "    Makes that record in memory. flags: 1 clear color, 2 clear depth,\n"
    "    4 discard depth. table: GPU address of the 300 tile entries.\n"
    "int narm_gpu_encode_tile(void *out, unsigned list, unsigned count)\n"
    "    Makes one 8-byte tile entry: the GPU address of a list of records,\n"
    "    and how many. Each list word is NARM_GPU_REFERENCE(address, words).\n"
    "    0, 0 for an empty 32x32 tile. Records: see narm_gpu.tch.\n"
    "int narm_gpu_get_caps(void *out)\n"
    "    Writes 64 bytes describing the GPU (NARM_GPU_CAPS_... offsets).\n"
    "int narm_gpu_get_status(void *out)\n"
    "    Writes 64 bytes of GPU status (NARM_GPU_STATUS_... offsets).\n"
    "int narm_gpu_link_status(void *out)\n"
    "    Writes 64 bytes about the link; works even after a link error.\n"
    "int narm_gpu_abort(void)\n"
    "    Stops the current work after an error; the picture stays.\n"
    "int narm_gpu_reset(void)\n"
    "    Restarts the GPU. Everything uploaded is lost.\n"
    "int narm_gpu_submit(unsigned command, const unsigned *args, unsigned arg_words)\n"
    "    Any GPU command by number, with its arguments in an array.\n"
    "\n"
    "=console.h|CONSOLE.H: TEXT SCREEN, KEYS AND MOUSE\n"
    "\n"
    "  #include \"console.h\". 80 columns by 30 rows, 16 colors, drawn by the GPU.\n"
    "  Colors: CON_BLACK 0, BLUE 1, GREEN 2, CYAN 3, RED 4, MAGENTA 5, BROWN 6,\n"
    "  LIGHTGRAY 7, DARKGRAY 8, LIGHTBLUE 9, LIGHTGREEN 10, LIGHTCYAN 11,\n"
    "  LIGHTRED 12, LIGHTMAGENTA 13, YELLOW 14, WHITE 15.\n"
    "  attr is a color with its background: color + 16 * background.\n"
    "\n"
    "void con_init()\n"
    "    Starts the screen. Call it first.\n"
    "void con_puts(char *s)\n"
    "    Prints a string at the cursor.\n"
    "void con_putc(int c)\n"
    "    Prints one character. '\\n' starts a new line.\n"
    "void con_int(int v)\n"
    "    Prints a number.\n"
    "void con_uint(unsigned v)\n"
    "    Prints an unsigned number.\n"
    "void con_hex(unsigned v, int digits)\n"
    "    Prints a number in hexadecimal, with that many digits.\n"
    "void con_float(float f, int decimals)\n"
    "    Prints a float with 0 to 6 decimals.\n"
    "void con_clear()\n"
    "    Clears the screen in the current colors; the cursor goes to 0, 0.\n"
    "void con_color(int fg, int bg)\n"
    "    The colors of what is printed next.\n"
    "void con_goto(int col, int row)\n"
    "    Moves the cursor. Columns 0-79, rows 0-29.\n"
    "void con_newline()\n"
    "    Goes to the start of the next row, scrolling at the bottom.\n"
    "void con_show_cursor(int on)\n"
    "    Shows (1) or hides (0) the cursor.\n"
    "void con_set(int col, int row, int ch, int attr)\n"
    "    Puts one character on the screen. The cursor does not move.\n"
    "int con_write(int col, int row, char *s, int attr)\n"
    "    Puts a string on the screen; returns the column after it.\n"
    "void con_fill(int col, int row, int ch, int attr)\n"
    "    Fills a row with a character, from col to the end.\n"
    "void con_scroll()\n"
    "    Moves everything up one row.\n"
    "void con_present()\n"
    "    Shows what changed. The key functions and con_sleep do it for you.\n"
    "void con_sleep(int ms)\n"
    "    Shows the screen and waits.\n"
    "int con_getkey()\n"
    "    Waits for a key: a character, '\\n' for Enter, 8 Backspace, 9 Tab, 27 Esc,\n"
    "    1-26 for Ctrl+A to Ctrl+Z, or CON_KEY_UP, CON_KEY_F1 and so on.\n"
    "int con_getkey_timeout(int ms)\n"
    "    The same, but returns 0 if no key comes in that time.\n"
    "int con_poll_key()\n"
    "    A key if one is waiting, else 0. For loops that keep running.\n"
    "int con_key_mods()\n"
    "    The last key's modifiers: 1 Shift + 2 Ctrl + 4 Alt.\n"
    "int con_gets(char *buf, int cap)\n"
    "    Reads a line typed by the user into buf (cap bytes). Returns its length.\n"
    "int con_atoi(char *s)\n"
    "    The number at the start of a string.\n"
    "void con_mouse_enable(int on)\n"
    "    Shows a mouse pointer. The key functions then also return CON_KEY_MOUSE,\n"
    "    with conMouseX, conMouseY, conMouseType, conMouseButtons, conMouseChanged,\n"
    "    conMouseWheel and conMouseTime set.\n"
    "void con_mouse_sync()\n"
    "    Reads the pointer position again, after another program had the screen.\n"
    "void con_invalidate()\n"
    "    Draws everything again, after other GPU code used the same memory.\n"
    "void con_split(int col)\n"
    "    For a side panel: scrolling one side of col does not redraw the other.\n"
    "\n"
    "=C|THE C LANGUAGE HERE\n"
    "\n"
    "  Types: char, short, int, long (32 bits), long long (64 bits), unsigned,\n"
    "  float, double, pointers, arrays, struct, union, enum, typedef, function\n"
    "  pointers; also uint, int8, uint8, int16, uint16.\n"
    "\n"
    "  0.5 is a double and 0.5f a float. float is fast (the chip does it); double,\n"
    "  and long long / and %, are computed by the firmware and much slower.\n"
    "\n"
    "  C99: designated initializers, compound literals, variable-length\n"
    "  arrays, flexible array members, bit-fields, structs passed and returned\n"
    "  by value, functions with \"...\" (stdarg.h), __func__, // comments.\n"
    "  Headers: stddef.h stdint.h stdbool.h stdarg.h limits.h float.h iso646.h.\n"
    "  Not supported: _Complex.\n"
    "\n"
    "  There is no printf, malloc or stdio.h: use console.h to print, narm_file_\n"
    "  functions for files, and global arrays for memory. A program has a stack\n"
    "  of 16 KB: make big arrays global.\n";

#define HP_ROWS (CON_ROWS - 2)   /* text rows: 1..28 */

int hpTop;                       /* first line on screen, kept for the next F1 */
int hpMark = -1;                 /* highlighted line */
int hpLines;
int hpMissed;                    /* the last find found nothing: say so until the next key */
char hpFind[64];
int hpTabCol[10];                /* the section names on row 0 */
int hpTabLine[10];
int hpTabs;

/* offset of a line of helpText */
int help_pos(int line)
{
    int i = 0;
    while (line > 0 && helpText[i]) if (helpText[i++] == '\n') line--;
    return i;
}

/* Fills in the section table and the line count. */
void help_index()
{
    int i = 0;
    int line = 0;
    int col = 1;
    hpTabs = 0;
    while (helpText[i]) {
        if (helpText[i] == '=' && hpTabs < 10) {
            hpTabCol[hpTabs] = col;
            hpTabLine[hpTabs++] = line;
            while (helpText[i] != '|') { i++; col++; }
            col += 2;               /* (the '=' made room for the number) */
        }
        while (helpText[i] != '\n') i++;
        i++;
        line++;
    }
    hpLines = line;
}

/* The section line `line` is in. */
int help_section(int line)
{
    int s = 0;
    int i;
    for (i = 0; i < hpTabs; i++) if (hpTabLine[i] <= line) s = i;
    return s;
}

void draw_help()
{
    int r;
    int c;
    int i;
    int k;
    int cur = help_section(hpTop);
    con_fill(0, 0, ' ', A_BAR);
    for (k = 0; k < hpTabs; k++) {
        c = hpTabCol[k];
        con_set(c++, 0, '0' + (k + 1) % 10, A_BAR_KEY);
        i = help_pos(hpTabLine[k]) + 1;
        while (helpText[i] != '|') con_set(c++, 0, helpText[i++], k == cur ? A_TAB_CUR : A_BAR);
    }
    i = help_pos(hpTop);
    for (r = 0; r < HP_ROWS; r++) {
        int row = r + 1;
        int a = A_TEXT;
        con_fill(0, row, ' ', A_TEXT);
        if (!helpText[i]) continue;
        if (helpText[i] == '=') { a = A_KEYWORD; while (helpText[i] != '|') i++; i++; }
        else {
            /* a declaration, or its next line (indented under the arguments) */
            k = 0;
            while (helpText[i + k] == ' ') k++;
            if (helpText[i + k] != '\n' && (k == 0 || k >= 14)) a = A_PREPROC;
        }
        if (hpTop + r == hpMark) a = A_SEL;
        c = 1;
        while (helpText[i] != '\n') con_set(c++, row, helpText[i++], a);
        i++;
    }
    draw_bar(ROW_STATUS, " ~Esc~ Close   0-9 Sections   Arrows, PgUp, PgDn, wheel: scroll   Ctrl+F: find");
}

/* does helpText have s at i? (any case) */
int help_match(int i, char *s)
{
    int k = 0;
    while (s[k] && lower(helpText[i + k]) == lower(s[k])) k++;
    return !s[k];
}

/* Scrolls to a line and highlights it. */
void help_show_line(int line)
{
    hpMark = line;
    hpTop = line - 4;
}

/* Goes to the next line with hpFind in it. */
int help_find_next()
{
    int i = 0;
    int line = 0;
    int first = -1;
    int from = hpMark >= 0 ? hpMark : hpTop - 1;
    int hit = 0;
    if (!hpFind[0]) return 0;
    while (helpText[i]) {
        if (!hit && help_match(i, hpFind)) {
            hit = 1;
            if (first < 0) first = line;
            if (line > from) { help_show_line(line); return 1; }
        }
        if (helpText[i++] == '\n') { line++; hit = 0; }
    }
    if (first < 0) return 0;
    help_show_line(first);
    return 1;
}

/* Finds the declaration of a function; returns its line or -1. */
int help_function(char *name)
{
    int n = str_len(name);
    int i = 0;
    int line = 0;
    while (helpText[i]) {
        if (helpText[i] != ' ' && helpText[i] != '=') {
            while (helpText[i] != '\n' && helpText[i] != '(') {
                int k = 0;
                while (k < n && helpText[i + k] == name[k]) k++;
                if (k == n && helpText[i + n] == '(' && !is_word_char(helpText[i - 1])) return line;
                i++;
            }
        }
        while (helpText[i] != '\n') i++;
        i++;
        line++;
    }
    return -1;
}

void show_help()
{
    con_split(0);
    con_show_cursor(0);
    help_index();
    for (;;) {
        /* the last page, or the last section from its title if it is shorter */
        int max = hpLines - HP_ROWS;
        if (max < hpTabLine[hpTabs - 1]) max = hpTabLine[hpTabs - 1];
        if (hpTop > max) hpTop = max;
        if (hpTop < 0) hpTop = 0;
        draw_help();
        if (hpMissed) con_write(1, ROW_MSG, "Not found.", A_MSG_ERR);
        hpMissed = 0;
        con_show_cursor(0);
        int k = con_getkey();
        if (k == CON_KEY_MOUSE) {
            int col = conMouseX / 8;
            int row = conMouseY / 16;
            int i;
            k = 0;
            if (conMouseType & CON_MOUSE_WHEEL) hpTop += conMouseWheel * 3;
            if ((conMouseType & CON_MOUSE_PRESS) && (conMouseChanged & CON_MOUSE_LEFT)) {
                if (row == ROW_STATUS && col < 12) k = 27;
                if (row == 0)
                    for (i = 0; i < hpTabs; i++) if (col >= hpTabCol[i]) { hpTop = hpTabLine[i]; hpMark = -1; }
            }
            if (!k) continue;
        }
        if (k == 27 || k == CON_KEY_F1 || k == CON_KEY_F10) break;
        if (k == CON_KEY_UP) hpTop--;
        else if (k == CON_KEY_DOWN) hpTop++;
        else if (k == CON_KEY_PAGEUP) hpTop -= HP_ROWS - 1;
        else if (k == CON_KEY_PAGEDOWN || k == ' ') hpTop += HP_ROWS - 1;
        else if (k == CON_KEY_HOME) hpTop = 0;
        else if (k == CON_KEY_END) hpTop = hpLines;
        else if (k >= '0' && k <= '9') {
            int s = (k - '0' + 9) % 10;
            if (s < hpTabs) { hpTop = hpTabLine[s]; hpMark = -1; }
        }
        else if (k == CON_KEY_LEFT || k == CON_KEY_RIGHT) {
            int s = help_section(hpTop) + (k == CON_KEY_RIGHT ? 1 : -1);
            if (s >= 0 && s < hpTabs) { hpTop = hpTabLine[s]; hpMark = -1; }
        }
        else if (k == 6 || k == '/' || k == 12 || k == '\n') {
            /* find; Ctrl+L or Enter: again */
            if ((k == 6 || k == '/' || !hpFind[0]) && !prompt("Find in the help: ", hpFind, 64)) continue;
            hpMissed = !help_find_next();
        }
    }
    con_split(edX);
}

/* F1: the function under the cursor, or where the help was last. */
void help_at_cursor()
{
    char w[40];
    int a = edCur;
    int n = 0;
    while (a > 0 && is_word_char(ed_at(a - 1))) a--;
    while (n < 39 && a + n < ed_len() && is_word_char(ed_at(a + n))) { w[n] = (char)ed_at(a + n); n++; }
    w[n] = 0;
    hpMark = -1;
    if (n > 0 && !pnFocus) {
        int line = help_function(w);
        if (line >= 0) help_show_line(line);
    }
    show_help();
}
