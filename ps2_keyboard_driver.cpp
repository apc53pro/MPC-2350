#include "globals.h"
#include "ps2_keyboard_driver.h"
#include "native_runtime.h"
#include "keyboard_runtime.h"
#include "ps2_pio_transport.h"
#include "mouse_runtime.h"
#include "screenshot.h"
#include "pico/time.h"

static uint8_t key_bytes[10] = {0 , 0 , 0 , 0 , 0 , 0 , 0 , 0};
static uint8_t volatile key_byteCount = 0;
static uint8_t volatile make_break_size = 0;

// Set-2 scan code to character (or 20000+ special key) translation, rebuilt
// for the current Shift/NumLock state before each key event is published.
static uint16_t non_ext_make_LUT[256];

static volatile bool ext_key = false;
static volatile bool releasing = false;
static volatile bool is_printable = true;

static volatile bool shift = false;
static volatile bool caps = false;
static volatile bool numLock = true;

// System shortcuts are decoded directly from the PS/2 Set-2 stream.  They
// must not depend on the focused application's event queue or on a function
// key being classified as a fresh normalized PRESS (a lost break byte can
// otherwise turn the next make into REPEAT and make the shortcut disappear).
static uint8_t ps2_system_alt_mask = 0u;
static uint8_t ps2_system_shortcut_latch = 0;
static volatile uint32_t ps2_received_bytes = 0u;
static uint32_t ps2_clock_edges = 0u;
static uint32_t ps2_invalid_frames = 0u;
static uint32_t ps2_queue_overflows = 0u;
static uint32_t ps2_poll_count = 0u;
static uint32_t ps2_poll_stage = PS2_POLL_IDLE;
static uint32_t ps2_parsed_bytes = 0u;
static uint32_t ps2_recoveries = 0u;
static uint32_t ps2_last_transition = 0u;
static uint32_t ps2_shortcut_presses[5] = {};
static constexpr uint8_t PS2_SHORTCUT_F2 = 1u << 0;
static constexpr uint8_t PS2_SHORTCUT_F3 = 1u << 1;
static constexpr uint8_t PS2_SHORTCUT_F4 = 1u << 2;
static constexpr uint8_t PS2_SHORTCUT_F5 = 1u << 3;
static constexpr uint8_t PS2_SHORTCUT_F6 = 1u << 4;
static constexpr uint8_t PS2_SHORTCUT_PRINT_SCREEN = 1u << 5;

// The keyboard ISR and ps2_keyboard_poll() form a single-producer/single-consumer queue
// on Core 1.  Keeping complete bytes here prevents a new PS/2 frame from
// overwriting an older frame while the foreground code is busy.
static constexpr uint8_t PS2_RX_QUEUE_SIZE = 32;
static constexpr uint8_t PS2_RX_QUEUE_MASK = PS2_RX_QUEUE_SIZE - 1;
static_assert((PS2_RX_QUEUE_SIZE & PS2_RX_QUEUE_MASK) == 0,
              "PS/2 receive queue must have a power-of-two size");

static volatile uint8_t ps2_rx_queue[PS2_RX_QUEUE_SIZE];
static volatile uint8_t ps2_rx_head = 0;
static volatile uint8_t ps2_rx_tail = 0;
static volatile uint8_t ps2_resync_requested = 0;
static volatile uint32_t ps2_last_edge_us = 0;

void __not_in_flash_func(ps2_keyboard_receive_byte)(uint8_t byte, bool valid, bool)
{
  // PIO performs the edge sampling. Keep this callback small: the foreground
  // poll retains all Set-2 prefix, make/break, shortcut and text processing.
  __atomic_store_n(&ps2_last_edge_us, time_us_32(), __ATOMIC_RELAXED);
  if (!valid)
  {
    __atomic_fetch_add(&ps2_invalid_frames, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&ps2_resync_requested, 1u, __ATOMIC_RELEASE);
    return;
  }
  // Retain this diagnostic field for existing fault records. It now counts
  // the eleven sampled bits in each validated frame, rather than GPIO IRQs.
  __atomic_fetch_add(&ps2_clock_edges, 11u, __ATOMIC_RELAXED);
  __atomic_fetch_add(&ps2_received_bytes, 1u, __ATOMIC_RELAXED);
  const uint8_t head = __atomic_load_n(&ps2_rx_head, __ATOMIC_RELAXED);
  const uint8_t next = (uint8_t)((head + 1u) & PS2_RX_QUEUE_MASK);
  if (next != __atomic_load_n(&ps2_rx_tail, __ATOMIC_ACQUIRE))
  {
    ps2_rx_queue[head] = byte;
    __atomic_store_n(&ps2_rx_head, next, __ATOMIC_RELEASE);
  }
  else
  {
    __atomic_fetch_add(&ps2_queue_overflows, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&ps2_resync_requested, 1u, __ATOMIC_RELEASE);
  }
}

static void ps2_update_legacy_translation_lut()
{
  non_ext_make_LUT[0x1C] = 'a';
  non_ext_make_LUT[0x32] = 'b';
  non_ext_make_LUT[0x21] = 'c';
  non_ext_make_LUT[0x23] = 'd';
  non_ext_make_LUT[0x24] = 'e';
  non_ext_make_LUT[0x2b] = 'f';
  non_ext_make_LUT[0x34] = 'g';
  non_ext_make_LUT[0x33] = 'h';
  non_ext_make_LUT[0x43] = 'i';
  non_ext_make_LUT[0x3b] = 'j';
  non_ext_make_LUT[0x42] = 'k';
  non_ext_make_LUT[0x4b] = 'l';
  non_ext_make_LUT[0x3a] = 'm';
  non_ext_make_LUT[0x31] = 'n';
  non_ext_make_LUT[0x44] = 'o';
  non_ext_make_LUT[0x4d] = 'p';
  non_ext_make_LUT[0x15] = 'q';
  non_ext_make_LUT[0x2d] = 'r';
  non_ext_make_LUT[0x1b] = 's';
  non_ext_make_LUT[0x2c] = 't';
  non_ext_make_LUT[0x3c] = 'u';
  non_ext_make_LUT[0x2a] = 'v';
  non_ext_make_LUT[0x1d] = 'w';
  non_ext_make_LUT[0x22] = 'x';
  non_ext_make_LUT[0x35] = 'y';
  non_ext_make_LUT[0x1a] = 'z';

  non_ext_make_LUT[0x0D] = '\t'; // tab
  non_ext_make_LUT[0x29] = ' '; //space

  //CapsLock                                 NUMLOCK                                   SHIFT                                             ESC                       BACKSPACE                                     ALT
  non_ext_make_LUT[0x58] = 20000;       non_ext_make_LUT[0x77] = 20011;    non_ext_make_LUT[0x12] = 20012;        non_ext_make_LUT[0x76] = 20014;      non_ext_make_LUT[0x66] = 20013;         non_ext_make_LUT[0x11] = 20027; 

  non_ext_make_LUT[0x05] = 20015; //F1   
  non_ext_make_LUT[0x06] = 20016; //F2
  non_ext_make_LUT[0x04] = 20017; //F3
  non_ext_make_LUT[0x0c] = 20018; //F4
  non_ext_make_LUT[0x03] = 20019; //F5
  non_ext_make_LUT[0x0b] = 20020; //F6
  non_ext_make_LUT[0x83] = 20021; //F7
  non_ext_make_LUT[0x0a] = 20022; //F8
  non_ext_make_LUT[0x01] = 20023; //F9
  non_ext_make_LUT[0x09] = 20024; //F10
  non_ext_make_LUT[0x78] = 20025; //F11
  non_ext_make_LUT[0x07] = 20026; //F12

  if(shift == false)
  {
    non_ext_make_LUT[0x45] = '0';
    non_ext_make_LUT[0x16] = '1';
    non_ext_make_LUT[0x1e] = '2';
    non_ext_make_LUT[0x26] = '3';
    non_ext_make_LUT[0x25] = '4';
    non_ext_make_LUT[0x2e] = '5';
    non_ext_make_LUT[0x36] = '6';
    non_ext_make_LUT[0x3d] = '7';
    non_ext_make_LUT[0x3e] = '8';
    non_ext_make_LUT[0x46] = '9';

    non_ext_make_LUT[0x4E] = '-';
    non_ext_make_LUT[0x55] = '=';
    non_ext_make_LUT[0x0E] = '\'';
    non_ext_make_LUT[0x61] = '\\';
    non_ext_make_LUT[0x5B] = '[';
    non_ext_make_LUT[0x5D] = ']';
    non_ext_make_LUT[0x4A] = ';';
    non_ext_make_LUT[0x51] = '/';
    non_ext_make_LUT[0x41] = ',';
    non_ext_make_LUT[0x49] = '.';
    non_ext_make_LUT[0x52] = '~';
  }else
  {
    non_ext_make_LUT[0x45] = ')';
    non_ext_make_LUT[0x16] = '!';
    non_ext_make_LUT[0x1e] = '@';
    non_ext_make_LUT[0x26] = '#';
    non_ext_make_LUT[0x25] = '$';
    non_ext_make_LUT[0x2e] = '%';
    non_ext_make_LUT[0x36] = '^';
    non_ext_make_LUT[0x3d] = '&';
    non_ext_make_LUT[0x3e] = '*';
    non_ext_make_LUT[0x46] = '(';

    non_ext_make_LUT[0x4E] = '_';
    non_ext_make_LUT[0x55] = '+';
    non_ext_make_LUT[0x0E] = '"';
    non_ext_make_LUT[0x61] = '|';
    non_ext_make_LUT[0x5B] = '{';
    non_ext_make_LUT[0x5D] = '}';
    non_ext_make_LUT[0x4A] = ':';
    non_ext_make_LUT[0x51] = '?';
    non_ext_make_LUT[0x41] = '<';
    non_ext_make_LUT[0x49] = '>';
    non_ext_make_LUT[0x52] = '^';
  }

  if(numLock == false)
  {
    //U ARROW                            D ARROW                                L ARROW                             R ARROW           
    non_ext_make_LUT[0x75] = 20001;    non_ext_make_LUT[0x72] = 20002;    non_ext_make_LUT[0x6b] = 20003;   non_ext_make_LUT[0x74] = 20004; 

    //INSERT                //END                   //PG DN
    non_ext_make_LUT[0x70] = 20005;    non_ext_make_LUT[0x69] = 20006;    non_ext_make_LUT[0x7a] = 20007;  non_ext_make_LUT[0x73] = '5';  
    
    //HOME                       //PG UP                 
    non_ext_make_LUT[0x6c] = 20008;    non_ext_make_LUT[0x7d] = 20009;     non_ext_make_LUT[0x7c] = '*';   non_ext_make_LUT[0x7b] = '-';      
    //                                                                                 //ENTER
    non_ext_make_LUT[0x79] = '+';    non_ext_make_LUT[0x6d] = '.';   non_ext_make_LUT[0x5a] = 13;

    if(ext_key == true)
    {
      non_ext_make_LUT[0x4a] = '/';
    }else if(shift == false)
    {
      non_ext_make_LUT[0x4a] = ';';
    }else if(shift == true)
    {
      non_ext_make_LUT[0x4a] = ':';
    }

    //DEL
    non_ext_make_LUT[0x71] = 20010;
  }else
  {
    non_ext_make_LUT[0x70] = '0';    non_ext_make_LUT[0x69] = '1';    non_ext_make_LUT[0x72] = '2';   non_ext_make_LUT[0x7a] = '3';
    non_ext_make_LUT[0x6b] = '4';    non_ext_make_LUT[0x73] = '5';    non_ext_make_LUT[0x74] = '6';   non_ext_make_LUT[0x6c] = '7';
    non_ext_make_LUT[0x75] = '8';    non_ext_make_LUT[0x7d] = '9';    non_ext_make_LUT[0x7c] = '*';   non_ext_make_LUT[0x7b] = '-';    
    non_ext_make_LUT[0x79] = '+';    non_ext_make_LUT[0x6d] = '.';    non_ext_make_LUT[0x5a] = 13;    non_ext_make_LUT[0x71] = ',';

    if(ext_key == true)
    {
      non_ext_make_LUT[0x4a] = '/';
    }else if(shift == false)
    {
      non_ext_make_LUT[0x4a] = ';';
    }else if(shift == true)
    {
      non_ext_make_LUT[0x4a] = ':';
    }
  }
  
}

static bool ps2_handle_system_shortcut(uint8_t scan_code,
                                       bool extended,
                                       bool released)
{
  // Both left Alt (11) and right Alt (E0 11) qualify as the system modifier.
  if (scan_code == 0x11u)
  {
    const uint8_t side = extended ? 2u : 1u;
    if (released) ps2_system_alt_mask &= (uint8_t)~side;
    else ps2_system_alt_mask |= side;
    return false;
  }

  // Print Screen belongs to the firmware: it saves a screenshot and never
  // reaches a program. Its make is E0 12 E0 7C (just E0 7C with Shift or
  // Ctrl held; E0 12 alone decodes to no key); with Alt held the keyboard
  // sends SysRq, 84, instead. One screenshot per press, not per repeat.
  if ((extended && scan_code == 0x7cu) || (!extended && scan_code == 0x84u))
  {
    if (released)
      ps2_system_shortcut_latch &= (uint8_t)~PS2_SHORTCUT_PRINT_SCREEN;
    else if ((ps2_system_shortcut_latch & PS2_SHORTCUT_PRINT_SCREEN) == 0u)
    {
      ps2_system_shortcut_latch |= PS2_SHORTCUT_PRINT_SCREEN;
      screenshot_request();
    }
    return true;
  }

  // Set-2 F2..F6 make codes. They are normally non-extended, but accepting
  // an extended prefix as well costs nothing and tolerates keyboard adapters
  // which incorrectly add E0 to function keys.
  uint8_t latch = 0u;
  uint32_t index = 0u;
  if (scan_code == 0x06u) { latch = PS2_SHORTCUT_F2; index = 0u; }
  else if (scan_code == 0x04u) { latch = PS2_SHORTCUT_F3; index = 1u; }
  else if (scan_code == 0x0cu) { latch = PS2_SHORTCUT_F4; index = 2u; }
  else if (scan_code == 0x03u) { latch = PS2_SHORTCUT_F5; index = 3u; }
  else if (scan_code == 0x0bu) { latch = PS2_SHORTCUT_F6; index = 4u; }
  else return false;

  if (released)
  {
    const bool consumed = (ps2_system_shortcut_latch & latch) != 0u;
    ps2_system_shortcut_latch &= (uint8_t)~latch;
    return consumed;
  }

  if (ps2_system_alt_mask == 0u) return false;
  // Volume keys honour typematic repeat, so holding Alt+F5/F6 keeps stepping.
  // Focus, mode and close fire once per press.
  const bool volume = latch == PS2_SHORTCUT_F5 || latch == PS2_SHORTCUT_F6;
  if (!volume && (ps2_system_shortcut_latch & latch) != 0u) return true;
  ps2_system_shortcut_latch |= latch;

  __atomic_fetch_add(&ps2_shortcut_presses[index], 1u, __ATOMIC_RELAXED);
  if (latch == PS2_SHORTCUT_F2) native_request_focus_next();
  else if (latch == PS2_SHORTCUT_F3) native_request_toggle_mode();
  else if (latch == PS2_SHORTCUT_F4) native_request_stop();
  else native_request_volume_step(latch == PS2_SHORTCUT_F6 ? 1 : -1);
  return true;
}

// While a Windows key is held the keyboard is a virtual mouse, for when the
// PS/2 mouse does not work: the arrows move the pointer, Delete is the left
// button, Page Down the right button, Home scrolls up and End down (one step
// per press and per key repeat). The mouse runtime publishes all of it as
// mouse input. A key pressed while Windows is held belongs to the virtual
// mouse until it is released: neither its press, repeats nor release reach
// programs. A key already held for a program stays the program's. The Windows
// keys themselves still reach programs.
static const uint8_t PS2_POINTER_LEFT_BUTTON = 0x10u;   // Delete, E0 71
static const uint8_t PS2_POINTER_RIGHT_BUTTON = 0x20u;  // Page Down, E0 7A
static const uint8_t PS2_POINTER_WHEEL_UP = 0x40u;      // Home, E0 6C
static const uint8_t PS2_POINTER_WHEEL_DOWN = 0x80u;    // End, E0 69
static uint8_t ps2_gui_mask = 0u;         // 1 left (E0 1F), 2 right (E0 27)
static uint8_t ps2_pointer_keys = 0u;     // keys owned by the virtual mouse
static uint8_t ps2_program_keys = 0u;     // the same keys passed to programs

static uint8_t ps2_pointer_key(uint8_t scan_code)
{
  switch (scan_code)
  {
    case 0x75u: return MOUSE_KEY_UP;
    case 0x72u: return MOUSE_KEY_DOWN;
    case 0x6bu: return MOUSE_KEY_LEFT;
    case 0x74u: return MOUSE_KEY_RIGHT;
    case 0x71u: return PS2_POINTER_LEFT_BUTTON;
    case 0x7au: return PS2_POINTER_RIGHT_BUTTON;
    case 0x6cu: return PS2_POINTER_WHEEL_UP;
    case 0x69u: return PS2_POINTER_WHEEL_DOWN;
    default: return 0u;
  }
}

// Motion and buttons follow the owned keys only while Windows is held.
static void ps2_pointer_update()
{
  const uint8_t active = ps2_gui_mask ? ps2_pointer_keys : 0u;
  mouse_runtime_set_key_motion((uint8_t)(active & 0x0fu));
  mouse_runtime_set_key_buttons(((active & PS2_POINTER_LEFT_BUTTON) ? MOUSE_BUTTON_LEFT : 0u) |
                                ((active & PS2_POINTER_RIGHT_BUTTON) ? MOUSE_BUTTON_RIGHT : 0u));
}

static void ps2_pointer_wheel(uint8_t bit)
{
  if (bit == PS2_POINTER_WHEEL_UP) mouse_runtime_key_wheel(-1);
  else if (bit == PS2_POINTER_WHEEL_DOWN) mouse_runtime_key_wheel(1);
}

static bool ps2_keyboard_pointer(uint8_t scan_code, bool extended, bool released)
{
  if (!extended) return false;
  if (scan_code == 0x1fu || scan_code == 0x27u)
  {
    const uint8_t side = scan_code == 0x1fu ? 1u : 2u;
    if (released) ps2_gui_mask &= (uint8_t)~side;
    else ps2_gui_mask |= side;
    ps2_pointer_update();
    return false;
  }
  const uint8_t bit = ps2_pointer_key(scan_code);
  if (!bit) return false;
  if (released)
  {
    if (!(ps2_pointer_keys & bit))
    {
      ps2_program_keys &= (uint8_t)~bit;
      return false;
    }
    ps2_pointer_keys &= (uint8_t)~bit;
    ps2_pointer_update();
    return true;
  }
  if (!(ps2_pointer_keys & bit))
  {
    if ((ps2_program_keys & bit) || !ps2_gui_mask)
    {
      ps2_program_keys |= bit;
      return false;
    }
    ps2_pointer_keys |= bit;
    ps2_pointer_update();
  }
  // The first press and each key repeat scroll one step.
  if (ps2_gui_mask) ps2_pointer_wheel(bit);
  return true;
}

static void ps2_publish_decoded_event()
{

  uint8_t keybyte;
  if(ext_key == true && releasing == true)
  { 
    keybyte = 2;
    is_printable = false;
  }else if(ext_key == true)
  {
    keybyte = 1;
    is_printable = false;
  }else if(releasing == true)
  {
    keybyte = 1;
  }else
  {
    keybyte = 0;
  }

  const uint8_t scan_code = key_bytes[keybyte];
  __atomic_store_n(&ps2_last_transition,
                   (uint32_t)scan_code | (ext_key ? 0x100u : 0u) |
                   (releasing ? 0x200u : 0u), __ATOMIC_RELEASE);
  if (ps2_keyboard_pointer(scan_code, ext_key, releasing))
  {
    is_printable = true;
    return;
  }
  const KeyboardTransition transition = keyboard_update_ps2_state(scan_code,
                                                                   ext_key,
                                                                   releasing);
  const bool system_shortcut = ps2_handle_system_shortcut(scan_code,
                                                          ext_key,
                                                          releasing);
  const uint8_t modifiers = transition.modifiers;
  shift = (modifiers & KEYBOARD_MOD_SHIFT) != 0;
  caps = (modifiers & KEYBOARD_MOD_CAPS_LOCK) != 0;
  numLock = (modifiers & KEYBOARD_MOD_NUM_LOCK) != 0;
  ps2_update_legacy_translation_lut();

  
  if(key_bytes[keybyte] == 0x66 || key_bytes[keybyte] == 0x58 || key_bytes[keybyte] == 0x12 || key_bytes[keybyte] == 0x14 || key_bytes[keybyte] == 0x11 || key_bytes[keybyte] == 0x59 ||
     key_bytes[keybyte] == 0x5a || key_bytes[keybyte] == 0x76 || key_bytes[keybyte] == 0x7e || key_bytes[keybyte] == 0x77 || key_bytes[keybyte] == 0x05 || key_bytes[keybyte] == 0x06 ||
     key_bytes[keybyte] == 0x04 || key_bytes[keybyte] == 0x0c || key_bytes[keybyte] == 0x03 || key_bytes[keybyte] == 0x0b || key_bytes[keybyte] == 0x83 || key_bytes[keybyte] == 0x0a ||
     key_bytes[keybyte] == 0x01 || key_bytes[keybyte] == 0x09 || key_bytes[keybyte] == 0x78 || key_bytes[keybyte] == 0x07)
     {
      is_printable = false;
     }

  uint32_t character;
  if(isAlpha((char)non_ext_make_LUT[scan_code]))
  {
    if(shift != caps)
    {
      character = (uint8_t)toupper(non_ext_make_LUT[scan_code]);

    }else
    {
      character = non_ext_make_LUT[scan_code];
    }

  }else
  {
    character = non_ext_make_LUT[scan_code];
  }

  if (!system_shortcut)
  {
    keyboard_publish_event(transition, character, is_printable);
  }
  
  is_printable = true;
}

static uint8_t ps2_ignore_bytes = 0;

static void ps2_reset_make_break_state(bool clear_pressed_keys)
{
  key_byteCount = 0;
  make_break_size = 0;
  ext_key = false;
  releasing = false;
  is_printable = true;
  ps2_ignore_bytes = 0;
  for (uint8_t i = 0; i < sizeof(key_bytes); i++)
  {
    key_bytes[i] = 0;
  }

  if (clear_pressed_keys)
  {
    // A lost break byte must not leave Shift/Alt or a key latched.
    keyboard_release_all_keys();
    const uint8_t modifiers = keyboard_modifiers();
    shift = false;
    caps = (modifiers & KEYBOARD_MOD_CAPS_LOCK) != 0;
    numLock = (modifiers & KEYBOARD_MOD_NUM_LOCK) != 0;
    ps2_system_alt_mask = 0u;
    ps2_system_shortcut_latch = 0u;
    ps2_gui_mask = ps2_pointer_keys = ps2_program_keys = 0u;
    ps2_pointer_update();
  }
}

static void make_break_assembler(uint8_t scan_byte)
{
  // Pause/Break is the only Set 2 sequence beginning with E1.  This firmware
  // does not expose it, but consuming the whole sequence prevents its bytes
  // from being mistaken for Ctrl, NumLock, and break prefixes.
  if (ps2_ignore_bytes != 0)
  {
    ps2_ignore_bytes--;
    return;
  }
  if (scan_byte == 0xE1)
  {
    ps2_reset_make_break_state(false);
    ps2_ignore_bytes = 7;
    return;
  }

  if(key_byteCount == 0)
  {
    if(scan_byte == 0xF0)
    {
      releasing = true;
      make_break_size = 2;
    }else if(scan_byte == 0xE0)
    {
      ext_key = true;
    }else
    {
      make_break_size = 1;
    }
  }

  if(ext_key == true && key_byteCount == 1)
  {
    if(scan_byte == 0xF0)
    {
      releasing = true;
      make_break_size = 3;
    }else
    {
      make_break_size = 2;
    }
  }

  if (key_byteCount >= sizeof(key_bytes))
  {
    ps2_reset_make_break_state(true);
    return;
  }
  key_bytes[key_byteCount] = scan_byte;

  key_byteCount++;

  if(key_byteCount == make_break_size)
  {
    ps2_publish_decoded_event();
    make_break_size = 0;
    key_byteCount = 0;

    ext_key = false;
    releasing = false;
  }
}

// Runs on every pass of loop1(): kept in SRAM (see loop1()).
void __not_in_flash_func(ps2_keyboard_poll)()
{
  __atomic_fetch_add(&ps2_poll_count, 1u, __ATOMIC_RELAXED);
  __atomic_store_n(&ps2_poll_stage, PS2_POLL_TRANSPORT, __ATOMIC_RELAXED);
  ps2_pio_poll();
  __atomic_store_n(&ps2_poll_stage, PS2_POLL_MOUSE, __ATOMIC_RELAXED);
  mouse_runtime_poll();
  // An invalid frame, timeout, or full receive queue means a prefix or break
  // byte may have been lost.  Flush queued bytes and release all latched keys
  // instead of allowing a permanent shifted stream or phantom keypresses.
  __atomic_store_n(&ps2_poll_stage, PS2_POLL_RESYNC, __ATOMIC_RELAXED);
  if (__atomic_exchange_n(&ps2_resync_requested, 0u, __ATOMIC_ACQ_REL))
  {
    // Only this consumer writes tail, and only the IRQ producer writes head.
    // Release/acquire publication needs no Arduino IRQ-stack bookkeeping.
    const uint8_t head = __atomic_load_n(&ps2_rx_head, __ATOMIC_ACQUIRE);
    __atomic_store_n(&ps2_rx_tail, head, __ATOMIC_RELEASE);
    __atomic_fetch_add(&ps2_recoveries, 1u, __ATOMIC_RELAXED);
    ps2_reset_make_break_state(true);
  }

  // Bound work even when new IRQ bytes arrive while this batch is decoded.
  // Return to audio, rendering and the flash park boundary between batches.
  for (uint8_t budget = 0; budget < PS2_RX_QUEUE_MASK; ++budget)
  {
    __atomic_store_n(&ps2_poll_stage, PS2_POLL_QUEUE, __ATOMIC_RELAXED);
    const uint8_t tail = __atomic_load_n(&ps2_rx_tail, __ATOMIC_RELAXED);
    if (tail == __atomic_load_n(&ps2_rx_head, __ATOMIC_ACQUIRE)) break;
    const uint8_t scan_byte = ps2_rx_queue[tail];
    const uint8_t next = (uint8_t)((tail + 1u) & PS2_RX_QUEUE_MASK);
    __atomic_store_n(&ps2_rx_tail, next, __ATOMIC_RELEASE);
    __atomic_fetch_add(&ps2_parsed_bytes, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&ps2_poll_stage, PS2_POLL_DECODE, __ATOMIC_RELAXED);

    // Device responses and error bytes are not keyboard scan codes.
    if (scan_byte == 0x00 || scan_byte == 0xAA || scan_byte == 0xEE ||
        scan_byte == 0xFA || scan_byte == 0xFC || scan_byte == 0xFE ||
        scan_byte == 0xFF)
    {
      ps2_reset_make_break_state(true);
      continue;
    }

    // Frame reception remains active throughout decoding/publication.
    make_break_assembler(scan_byte);
  }
  __atomic_store_n(&ps2_poll_stage, PS2_POLL_IDLE, __ATOMIC_RELAXED);
}

void ps2_keyboard_get_diagnostics(Ps2KeyboardDiagnostics &diagnostics)
{
  diagnostics.clock_edges = __atomic_load_n(&ps2_clock_edges, __ATOMIC_RELAXED);
  diagnostics.invalid_frames = __atomic_load_n(&ps2_invalid_frames, __ATOMIC_RELAXED);
  diagnostics.queue_overflows = __atomic_load_n(&ps2_queue_overflows, __ATOMIC_RELAXED);
  diagnostics.polls = __atomic_load_n(&ps2_poll_count, __ATOMIC_RELAXED);
  diagnostics.queue_pending = (uint8_t)(__atomic_load_n(&ps2_rx_head, __ATOMIC_ACQUIRE) -
      __atomic_load_n(&ps2_rx_tail, __ATOMIC_ACQUIRE)) & PS2_RX_QUEUE_MASK;
  diagnostics.poll_stage = __atomic_load_n(&ps2_poll_stage, __ATOMIC_RELAXED);
  diagnostics.parsed_bytes = __atomic_load_n(&ps2_parsed_bytes, __ATOMIC_RELAXED);
  diagnostics.last_edge_us = __atomic_load_n(&ps2_last_edge_us, __ATOMIC_RELAXED);
  diagnostics.received_bytes = __atomic_load_n(&ps2_received_bytes, __ATOMIC_ACQUIRE);
  diagnostics.recoveries = __atomic_load_n(&ps2_recoveries, __ATOMIC_ACQUIRE);
  diagnostics.last_transition = __atomic_load_n(&ps2_last_transition, __ATOMIC_ACQUIRE);
  for (uint32_t i = 0; i < 5u; ++i)
    diagnostics.shortcut_presses[i] =
        __atomic_load_n(&ps2_shortcut_presses[i], __ATOMIC_ACQUIRE);
}

