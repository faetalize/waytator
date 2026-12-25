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
//spelling: capitals, spaces around a +, "control", "esc". a + with no key before it to join is the key itself, so "Ctrl++"
//is Ctrl and Plus, while "Ctrl+" is Ctrl alone, with the next key still to be typed. empty when there are no keys in it,
//and never NULL, so half a shortcut can be shown while it is typed
GArray *waytator_keys_parse(const char *text);
//the one way to write those keys, which parses back to the same. NULL when there are none
char *waytator_keys_print(const GArray *keys);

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

G_END_DECLS
