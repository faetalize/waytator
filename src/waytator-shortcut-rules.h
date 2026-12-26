#pragma once

//which shortcuts waytator may listen for, and which of them a key press is. waytator-shortcut-helper reads the keyboard with
//root's rights and waytator tells it what for, and both go by this one file, so what the preferences take is what the helper
//does. nothing in it but the C library and the kernel's names for keys, no memory of its own, and any thread can use it.
//
//what it is all for: nothing here gives away what somebody types, whatever it is asked to listen for and by whom. a key that
//types something, and any key not known to type nothing, is only ever reported while Ctrl, Alt or Super is held down with it,
//on the same keyboard. a program can plug in a made up keyboard of its own and hold Ctrl on that one for good, which would
//turn everything typed on the real one into a shortcut.
//Shift isn't enough, and neither is the right Alt key, which types characters on many layouts. Caps Lock is, for the many
//who have Ctrl there. what a key is goes by the kernel, which knows nothing of layouts: asking can get at a letter pressed
//while Caps Lock itself is still held down, and at the characters of a layout that puts them on the left Alt, on Ctrl, on
//Super, or on a key that types nothing on others. waytator itself never asks for a modifier that types on any of the user's
//layouts, but whatever else starts the helper can

#include <linux/input-event-codes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

//an order is one line of text, and these are all there are, in this sequence:
//
//  modifier ctrl|alt|shift|super <code>...     the keys that are this modifier, at most one line for each of the four
//  shortcut <index> <modifiers> <code>...      a key to be pressed with exactly these modifiers, which are the same words
//                                              joined by +, or - for none. any of the codes is that key
//  go                                          the last one, after at least one shortcut
//
//a code is the kernel's number of a key, see linux/input-event-codes.h, and an index any number of the sender's below
//WAYTATOR_SHORTCUT_MAX_SHORTCUTS. an index can come again, for a shortcut that is pressed in more than one way. words and
//numbers have one space between them, numbers are decimal, and there is nothing else on a line.
//the helper answers "ready" once it listens, and from then on with a line for each shortcut that is pressed:
//
//  <time> <index>                              microseconds of CLOCK_MONOTONIC, the clock of g_get_monotonic_time()

//how many lines for shortcuts there can be, and codes on any line
#define WAYTATOR_SHORTCUT_MAX_SHORTCUTS 256
#define WAYTATOR_SHORTCUT_MAX_CODES 16
//the longest line in bytes, with its newline
#define WAYTATOR_SHORTCUT_MAX_LINE 128
//how many keyboards are followed at once
#define WAYTATOR_SHORTCUT_MAX_KEYBOARDS 64

//what the helper exits with. pkexec has 126 and 127 for itself, and 1 is what anything can fail with
typedef enum {
  //it was told to stop, by the end of its input
  WAYTATOR_SHORTCUT_EXIT_DONE = 0,
  //an order wasn't allowed or made no sense. nothing was opened
  WAYTATOR_SHORTCUT_EXIT_REFUSED = 2,
  WAYTATOR_SHORTCUT_EXIT_NO_KEYBOARD = 3,
  //there are input devices it may not open, so it has to be started with more rights
  WAYTATOR_SHORTCUT_EXIT_NO_ACCESS = 4,
  //anything else, giving up root's rights among it
  WAYTATOR_SHORTCUT_EXIT_FAILED = 5,
} WaytatorShortcutExit;

typedef enum {
  WAYTATOR_SHORTCUT_CTRL = 1 << 0,
  WAYTATOR_SHORTCUT_ALT = 1 << 1,
  WAYTATOR_SHORTCUT_SHIFT = 1 << 2,
  WAYTATOR_SHORTCUT_SUPER = 1 << 3,
} WaytatorShortcutModifier;

//why an order isn't taken
typedef enum {
  WAYTATOR_SHORTCUT_ALLOWED,
  //not one of the lines above, or not at this point
  WAYTATOR_SHORTCUT_MALFORMED,
  WAYTATOR_SHORTCUT_TOO_MANY,
  //only the two keys each of Ctrl, Alt, Super and Shift and Caps Lock can be modifiers, Shift nothing but Shift, and none of
  //them two at once
  WAYTATOR_SHORTCUT_NOT_A_MODIFIER,
  //not the code of a key: a mouse button, one of the keys above other than Caps Lock, or Caps Lock when it is a modifier
  WAYTATOR_SHORTCUT_NOT_A_KEY,
  //one of its modifiers is on no key
  WAYTATOR_SHORTCUT_NO_SUCH_MODIFIER,
  //it could be typing: one of its codes needs Ctrl, Alt or Super, on a key other than the right Alt
  WAYTATOR_SHORTCUT_NEEDS_MODIFIER,
} WaytatorShortcutRefusal;

//the keys that can be a modifier: left and right Ctrl, Alt, Super and Shift, and Caps Lock
#define WAYTATOR_SHORTCUT_N_MODIFIER_KEYS 9

typedef struct {
  //the sender's own number for it
  uint16_t index;
  //WaytatorShortcutModifier, all that apply
  uint8_t modifiers;
  uint8_t n_codes;
  uint16_t codes[WAYTATOR_SHORTCUT_MAX_CODES];
} WaytatorShortcutOrder;

//everything there is to listen for. read it freely and only change it with the functions below, which put nothing in it that
//isn't allowed
typedef struct {
  //which modifier each of those keys is, 0 for one that is none
  uint8_t modifier_keys[WAYTATOR_SHORTCUT_N_MODIFIER_KEYS];
  //the modifiers that had their line
  uint8_t modifiers;
  WaytatorShortcutOrder shortcuts[WAYTATOR_SHORTCUT_MAX_SHORTCUTS];
  size_t n_shortcuts;
  //"go" was read, and nothing more is taken
  bool complete;
} WaytatorShortcutOrders;

void waytator_shortcut_orders_init(WaytatorShortcutOrders *orders);
//both check what they are given and leave orders as they were when it is refused. modifiers all come before the first
//shortcut, as in the lines
WaytatorShortcutRefusal waytator_shortcut_orders_set_modifier(WaytatorShortcutOrders  *orders,
                                                              WaytatorShortcutModifier modifier,
                                                              const uint16_t          *codes,
                                                              size_t                   n_codes);
WaytatorShortcutRefusal waytator_shortcut_orders_add(WaytatorShortcutOrders *orders,
                                                     unsigned                index,
                                                     unsigned                modifiers,
                                                     const uint16_t         *codes,
                                                     size_t                  n_codes);
//the same from a line, without its newline. length is what was read, since the line can have anything in it, a 0 too
WaytatorShortcutRefusal waytator_shortcut_orders_read(WaytatorShortcutOrders *orders,
                                                      const char             *line,
                                                      size_t                  length);
//for the helper to say on stderr and for logs, not for people using waytator. static, never NULL
const char *waytator_shortcut_refusal_describe(WaytatorShortcutRefusal refusal);

//a bit for each key of a keyboard, in the kernel's order, as EVIOCGBIT and EVIOCGKEY fill it in
typedef struct {
  unsigned long bits[KEY_MAX / (8 * sizeof(unsigned long)) + 1];
} WaytatorShortcutKeys;

//whether a keyboard with these keys is worth reading: it has a modifier, or a key of one of the shortcuts
bool waytator_shortcut_orders_need(const WaytatorShortcutOrders *orders,
                                   const WaytatorShortcutKeys   *keys);

//whether a key needs Ctrl, Alt or Super before it is listened for: letters, digits, punctuation, Space, the keypad and
//everything that isn't on the list of keys that type nothing. for leaving a code out of a shortcut that has others
bool waytator_shortcut_code_types(unsigned code);
//whether a key is one of the nine that can be a modifier
bool waytator_shortcut_code_can_modify(unsigned code);

//the modifier keys that are down, for each keyboard by itself: one that is unplugged takes its own along and no others
typedef struct {
  uint16_t down[WAYTATOR_SHORTCUT_MAX_KEYBOARDS];
} WaytatorShortcutHeld;

//no key down on any keyboard
void waytator_shortcut_held_init(WaytatorShortcutHeld *held);
//what is down on a keyboard now. for when it is first opened, and after the kernel had to drop some of its events
void waytator_shortcut_held_sync(WaytatorShortcutHeld       *held,
                                 unsigned                    keyboard,
                                 const WaytatorShortcutKeys *keys);
//the keyboard went away
void waytator_shortcut_held_forget(WaytatorShortcutHeld *held,
                                   unsigned              keyboard);
//takes one EV_KEY event of a keyboard and gives the index of the shortcut it is the press of, or -1. that takes a press, not
//a key coming up or repeating, and the modifiers of the shortcut held on whichever keyboards, with none of the other nine
//keys down. of two shortcuts it could be, it is the one that was added first. for a key that types, Ctrl, Alt or Super has to
//be down on the same keyboard, whatever is in orders, so what this file promises doesn't rest on them having been checked
int waytator_shortcut_press(const WaytatorShortcutOrders *orders,
                            WaytatorShortcutHeld         *held,
                            unsigned                      keyboard,
                            unsigned                      code,
                            int                           value);
