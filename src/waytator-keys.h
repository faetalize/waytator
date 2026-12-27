#pragma once

//keyboard shortcuts as the Keys tool writes them down: "Ctrl+Shift+P", or "Ctrl+K Ctrl+S" for one pressed after the
//other. a + or a space that is a key itself is written Plus and Space. only text and tables, no display is needed

#include <gdk/gdk.h>

G_BEGIN_DECLS

//one key, a modifier or any other
typedef struct {
  //as it is written, "Ctrl" or "Plus". any word goes, so "Ctrl+Click" can be written too
  char *name;
  //pressed together with the one before it, rather than after it or first
  gboolean joined;
} WaytatorKey;

//the keys in what someone typed or a stroke says, as an array of WaytatorKey that frees its names with itself. takes any
//spelling: capitals, spaces around a +, "control", "esc", and the names compositors have for keys in their settings, "Mod4",
//"Page_Down", "bracketleft" and "XF86AudioRaiseVolume". a + with no key before it to join is the key itself, so "Ctrl++"
//is Ctrl and Plus, while "Ctrl+" is Ctrl alone, with the next key still to be typed. empty when there are no keys in it,
//and never NULL, so half a shortcut can be shown while it is typed
GArray *waytator_keys_parse(const char *text);
//the one way to write those keys, which parses back to the same. NULL when there are none
char *waytator_keys_print(const GArray *keys);

//a shortcut with what it does beside it, "Super+T: Open terminal", which is how the Keys tool, the preferences and the files
//of recordings all write one. the first colon that comes right after a whole key and has a space or the end after it ends the
//shortcut, and the rest is the label, without the space around it. so "Ctrl+:" is still the colon key, and "Ctrl+:: Zoom" is
//that key with a label

//the keys as waytator_keys_parse gives them. *label is the caller's to free, or NULL when there is none
GArray *waytator_keys_parse_with_label(const char *text,
                                       char      **label);
//the one way to write the two, on one line whatever is in the label, which parses back to the same. label can be NULL, and
//one with nothing in it is as good as none. NULL when there are no keys, whatever the label
char *waytator_keys_print_with_label(const GArray *keys,
                                     const char   *label);

//both in one, for somewhere the keys and the label have a place each: the keys as waytator_keys_print writes them, or NULL
char *waytator_keys_split(const char *text,
                          char      **label);

//what goes on the cap of a key: its name, or the character or arrow people know it by. belongs to the key or is static
const char *waytator_key_get_label(const WaytatorKey *key);

//the shortcut a key press makes, written as above, or NULL while only modifiers are down. keyval, state and layout are
//the event's own, and keys, keyvals and n_entries what gdk_display_map_keycode gives for its keycode: everything the key
//types on every layout. a key is named after the letter or digit it has, so Shift and 1 is "Shift+1" rather than an
//exclamation mark, and on a layout without Latin letters after the Latin one it shares the key with
char *waytator_keys_from_press(guint               keyval,
                               GdkModifierType     state,
                               int                 layout,
                               const GdkKeymapKey *keys,
                               const guint        *keyvals,
                               int                 n_entries);

//the modifier a key press is, one of the four that waytator_key_get_modifier gives, or 0 for any other key
GdkModifierType waytator_keyval_get_modifier(guint keyval);
//those of the four that are held, each with a + after it, "Super+Ctrl+", as they begin a shortcut
char *waytator_keys_from_modifiers(GdkModifierType state);

//the other way round, for looking up which keys to press for what was written down

//the modifier a key is, one of GDK_CONTROL_MASK, GDK_SHIFT_MASK, GDK_ALT_MASK and GDK_SUPER_MASK, which Win, Logo and Meta
//are too. 0 for every other key, AltGr too, which only chooses what a key types
GdkModifierType waytator_key_get_modifier(const WaytatorKey *key);
//the key symbols waytator_keys_from_press calls by the name of this key, as an array of guint the caller's to free: the
//keypad's own among them, small letters rather than capitals, and those of both keys for a modifier. never NULL, empty for what is on no keyboard, like a click
GArray *waytator_key_get_keyvals(const WaytatorKey *key);

G_END_DECLS
