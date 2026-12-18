#include "waytator-paste-key.h"

#include <gtk/gtk.h>

gboolean
waytator_paste_key_matches(guint           keyval,
                           GdkModifierType state)
{
  return gdk_keyval_to_lower(keyval) == GDK_KEY_v
      && (state & gtk_accelerator_get_default_mod_mask()) == GDK_CONTROL_MASK;
}

gboolean
waytator_paste_key_matches_event(GdkEvent       *event,
                                 guint           keyval,
                                 GdkModifierType state)
{
  if (waytator_paste_key_matches(keyval, state))
    return TRUE;

  return event != NULL
      && gdk_key_event_matches(event, GDK_KEY_v, GDK_CONTROL_MASK) != GDK_KEY_MATCH_NONE;
}

//a key held down repeats its press with no release between, each paste would open one more window
gboolean
waytator_paste_key_press(WaytatorPasteKey *key,
                         guint             keycode)
{
  const gboolean repeat = key->held;

  key->held = TRUE;
  if (!repeat)
    key->keycode = keycode;
  return !repeat;
}

//whatever is held along with it, Ctrl can go first. matching by keycode also lets go when a non-Latin layout reports a
//non-Latin keyval on release
void
waytator_paste_key_release(WaytatorPasteKey *key,
                           guint             keyval,
                           guint             keycode)
{
  if ((key->keycode != 0 && keycode == key->keycode)
      || gdk_keyval_to_lower(keyval) == GDK_KEY_v) {
    key->held = FALSE;
    key->keycode = 0;
  }
}

void
waytator_paste_key_reset(WaytatorPasteKey *key)
{
  key->held = FALSE;
  key->keycode = 0;
}
