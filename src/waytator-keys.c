#include "waytator-keys.h"

static void
waytator_key_clear(gpointer data)
{
  WaytatorKey *key = data;

  g_clear_pointer(&key->name, g_free);
}

GArray *
waytator_keys_parse(const char *text)
{
  GArray *keys = g_array_new(FALSE, FALSE, sizeof(WaytatorKey));

  (void) text;

  g_array_set_clear_func(keys, waytator_key_clear);
  return keys;
}

char *
waytator_keys_print(const GArray *keys)
{
  (void) keys;

  return NULL;
}

const char *
waytator_key_get_label(const WaytatorKey *key)
{
  return key->name;
}

char *
waytator_keys_from_press(guint               keyval,
                         GdkModifierType     state,
                         int                 layout,
                         const GdkKeymapKey *keys,
                         const guint        *keyvals,
                         int                 n_entries)
{
  (void) keyval;
  (void) state;
  (void) layout;
  (void) keys;
  (void) keyvals;
  (void) n_entries;

  return NULL;
}
