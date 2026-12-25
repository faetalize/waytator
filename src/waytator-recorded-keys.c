#include "waytator-recorded-keys.h"

static void
waytator_recorded_key_clear(gpointer data)
{
  WaytatorRecordedKey *key = data;

  g_clear_pointer(&key->text, g_free);
}

GArray *
waytator_recorded_keys_new(void)
{
  GArray *keys = g_array_new(FALSE, FALSE, sizeof(WaytatorRecordedKey));

  g_array_set_clear_func(keys, waytator_recorded_key_clear);
  return keys;
}

void
waytator_recorded_keys_add(GArray     *keys,
                           gint64      time,
                           const char *text)
{
  const WaytatorRecordedKey key = { time, g_strdup(text) };

  g_array_append_val(keys, key);
}

const WaytatorRecordedKey *
waytator_recorded_keys_get(const GArray *keys,
                           guint         index)
{
  g_return_val_if_fail(index < keys->len, NULL);

  return &g_array_index(keys, WaytatorRecordedKey, index);
}

//nothing is kept in files yet
char *
waytator_recorded_keys_print(const GArray *keys)
{
  (void) keys;

  return NULL;
}

GArray *
waytator_recorded_keys_parse(const char *text,
                             gint64      duration)
{
  (void) text;
  (void) duration;

  return waytator_recorded_keys_new();
}
