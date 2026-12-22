#include "waytator-palm-rejection.h"

#include "waytator-types.h"

void
waytator_palm_rejection_init(WaytatorPalmRejection *palm)
{
  palm->enabled = TRUE;
  palm->delay_ms = WAYTATOR_PALM_REJECTION_DELAY_DEFAULT_MS;
  palm->pen_in_range = FALSE;
  palm->pen_has_left = FALSE;
  palm->pen_left_at = 0;
  palm->ignored = g_hash_table_new(NULL, NULL);
  palm->let_through = g_hash_table_new(NULL, NULL);
}

void
waytator_palm_rejection_clear(WaytatorPalmRejection *palm)
{
  g_clear_pointer(&palm->ignored, g_hash_table_unref);
  g_clear_pointer(&palm->let_through, g_hash_table_unref);
}

void
waytator_palm_rejection_read(WaytatorPalmRejection *palm,
                             GKeyFile              *key_file)
{
  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection", NULL))
    palm->enabled = g_key_file_get_boolean(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection", NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection_delay", NULL)) {
    const int delay = g_key_file_get_integer(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection_delay", NULL);

    if (delay >= 0 && delay <= WAYTATOR_PALM_REJECTION_DELAY_MAX_MS)
      palm->delay_ms = delay;
  }
}

void
waytator_palm_rejection_write(const WaytatorPalmRejection *palm,
                              GKeyFile                    *key_file)
{
  g_key_file_set_boolean(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection", palm->enabled);
  g_key_file_set_integer(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection_delay", palm->delay_ms);
}

gboolean
waytator_palm_rejection_pen_in(WaytatorPalmRejection *palm,
                               gint64                 now)
{
  const gboolean arrived = !palm->pen_in_range;

  (void) now;

  palm->pen_in_range = TRUE;
  return arrived && palm->enabled;
}

void
waytator_palm_rejection_pen_out(WaytatorPalmRejection *palm,
                                gint64                 now)
{
  palm->pen_in_range = FALSE;
  palm->pen_has_left = TRUE;
  palm->pen_left_at = now;
}

static gboolean
waytator_palm_rejection_pen_near(const WaytatorPalmRejection *palm,
                                 gint64                       now)
{
  if (palm->pen_in_range)
    return TRUE;

  return palm->pen_has_left && now - palm->pen_left_at < palm->delay_ms * G_TIME_SPAN_MILLISECOND;
}

gboolean
waytator_palm_rejection_touch_begin(WaytatorPalmRejection *palm,
                                    gconstpointer          sequence,
                                    gint64                 now)
{
  if (!palm->enabled || !waytator_palm_rejection_pen_near(palm, now)) {
    //an id is used again once its touch has ended
    g_hash_table_remove(palm->ignored, sequence);
    g_hash_table_add(palm->let_through, (gpointer) sequence);
    return FALSE;
  }

  g_hash_table_remove(palm->let_through, sequence);
  g_hash_table_add(palm->ignored, (gpointer) sequence);
  return TRUE;
}

gboolean
waytator_palm_rejection_touch_event(WaytatorPalmRejection *palm,
                                    gconstpointer          sequence,
                                    gboolean               ends)
{
  if (ends)
    g_hash_table_remove(palm->let_through, sequence);

  if (!g_hash_table_contains(palm->ignored, sequence))
    return FALSE;

  if (ends)
    g_hash_table_remove(palm->ignored, sequence);
  return TRUE;
}

guint
waytator_palm_rejection_touches_down(const WaytatorPalmRejection *palm)
{
  return g_hash_table_size(palm->let_through);
}
