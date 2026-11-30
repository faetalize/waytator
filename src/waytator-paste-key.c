#include "waytator-paste-key.h"

#include <gtk/gtk.h>

gboolean
waytator_paste_key_matches(guint           keyval,
                           GdkModifierType state)
{
  return gdk_keyval_to_lower(keyval) == GDK_KEY_v
      && (state & gtk_accelerator_get_default_mod_mask()) == GDK_CONTROL_MASK;
}

//a key held down repeats its press with no release between, each paste would open one more window
gboolean
waytator_paste_key_press(WaytatorPasteKey *key)
{
  const gboolean repeat = key->held;

  key->held = TRUE;
  return !repeat;
}

//whatever is held along with it, Ctrl can go first
void
waytator_paste_key_release(WaytatorPasteKey *key,
                           guint             keyval)
{
  if (gdk_keyval_to_lower(keyval) == GDK_KEY_v)
    key->held = FALSE;
}

void
waytator_paste_key_reset(WaytatorPasteKey *key)
{
  key->held = FALSE;
}
