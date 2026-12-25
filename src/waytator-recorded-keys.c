#include "waytator-recorded-keys.h"

#include <string.h>

#include "waytator-keys.h"

#define WAYTATOR_RECORDED_KEYS_VERSION "1"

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

//ones at the same time stay in the order they are in
static int
waytator_recorded_key_compare(gconstpointer first,
                              gconstpointer second)
{
  const gint64 a = ((const WaytatorRecordedKey *) first)->time;
  const gint64 b = ((const WaytatorRecordedKey *) second)->time;

  return (a > b) - (a < b);
}

//the one way to write a shortcut a file can have, or NULL for a text that isn't one
static char *
waytator_recorded_keys_write_text(const char *text,
                                  gsize       length)
{
  g_autofree char *whole = NULL;
  g_autofree char *label = NULL;
  g_autofree char *written = NULL;
  g_autoptr(GArray) keys = NULL;

  if (!g_utf8_validate_len(text, length, NULL))
    return NULL;

  whole = g_strndup(text, length);
  for (const char *p = whole; *p != '\0'; p = g_utf8_next_char(p)) {
    if (g_unichar_iscntrl(g_utf8_get_char(p)))
      return NULL;
  }

  keys = waytator_keys_parse_with_label(whole, &label);
  written = waytator_keys_print_with_label(keys, label);
  //a key's name can be longer than the sign that was there for it
  if (written == NULL || strlen(written) > WAYTATOR_RECORDED_KEYS_MAX_TEXT)
    return NULL;

  return g_steal_pointer(&written);
}

//the texts that were looked at and what each is written as, NULL for one that isn't a shortcut
static GHashTable *
waytator_recorded_texts_new(void)
{
  return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

//what a text is written as, which belongs to texts, or NULL when it isn't a shortcut or one too many. a file has the same few
//over and over, and each is only read once. length is in bytes
static const char *
waytator_recorded_texts_check(GHashTable *texts,
                              const char *text,
                              gsize       length)
{
  g_autofree char *key = NULL;
  gpointer written = NULL;

  if (length > WAYTATOR_RECORDED_KEYS_MAX_TEXT)
    return NULL;

  key = g_strndup(text, length);
  if (g_hash_table_lookup_extended(texts, key, NULL, &written))
    return written;
  if (g_hash_table_size(texts) >= WAYTATOR_RECORDED_KEYS_MAX_TEXTS)
    return NULL;

  written = waytator_recorded_keys_write_text(text, length);
  g_hash_table_insert(texts, g_steal_pointer(&key), written);
  return written;
}

char *
waytator_recorded_keys_print(const GArray *keys)
{
  g_autoptr(GHashTable) texts = waytator_recorded_texts_new();
  g_autoptr(GArray) sorted = waytator_recorded_keys_new();
  GString *text;
  guint n_written = 0;

  for (guint i = 0; keys != NULL && i < keys->len; i++) {
    const WaytatorRecordedKey *key = waytator_recorded_keys_get(keys, i);

    if (key->text != NULL && key->time >= 0)
      waytator_recorded_keys_add(sorted, key->time, key->text);
  }

  g_array_sort(sorted, waytator_recorded_key_compare);
  text = g_string_new(WAYTATOR_RECORDED_KEYS_VERSION);
  for (guint i = 0; i < sorted->len && n_written < WAYTATOR_RECORDED_KEYS_MAX; i++) {
    const WaytatorRecordedKey *key = waytator_recorded_keys_get(sorted, i);
    const char *written = waytator_recorded_texts_check(texts, key->text, strlen(key->text));

    if (written == NULL)
      continue;
    g_string_append_printf(text, "\n%" G_GINT64_FORMAT " %s", key->time, written);
    n_written++;
  }

  if (n_written > 0)
    return g_string_free_and_steal(text);
  g_string_free(text, TRUE);
  return NULL;
}

//one line of a tag, passed over when it says nothing that can be used
static void
waytator_recorded_keys_parse_line(GArray     *keys,
                                  GHashTable *texts,
                                  const char *line,
                                  gsize       length,
                                  gint64      duration)
{
  const char *space = memchr(line, ' ', length);
  g_autofree char *number = NULL;
  const char *text;
  guint64 time;

  if (space == NULL || duration <= 0)
    return;

  number = g_strndup(line, space - line);
  if (!g_ascii_string_to_unsigned(number, 10, 0, duration - 1, &time, NULL))
    return;

  text = waytator_recorded_texts_check(texts, space + 1, line + length - (space + 1));
  if (text != NULL)
    waytator_recorded_keys_add(keys, time, text);
}

GArray *
waytator_recorded_keys_parse(const char *text,
                             gint64      duration)
{
  g_autoptr(GHashTable) texts = waytator_recorded_texts_new();
  GArray *keys = waytator_recorded_keys_new();
  const char *end;

  if (text == NULL || strlen(text) > WAYTATOR_RECORDED_KEYS_MAX_SIZE)
    return keys;

  end = text + strcspn(text, "\n");
  if (end - text != strlen(WAYTATOR_RECORDED_KEYS_VERSION)
      || !g_str_has_prefix(text, WAYTATOR_RECORDED_KEYS_VERSION))
    return keys;

  while (*end != '\0' && keys->len < WAYTATOR_RECORDED_KEYS_MAX) {
    const char *line = end + 1;

    end = line + strcspn(line, "\n");
    waytator_recorded_keys_parse_line(keys, texts, line, end - line, duration);
  }

  g_array_sort(keys, waytator_recorded_key_compare);
  return keys;
}
