#include "waytator-video-object.h"

#include <math.h>

#define WAYTATOR_VIDEO_BLUR_MIN_LEVEL 4
#define WAYTATOR_VIDEO_BLUR_MAX_LEVEL 7

struct _WaytatorVideoObject {
  WaytatorStroke *stroke;
};

static void
waytator_video_object_clear(gpointer data)
{
  WaytatorVideoObject *object = data;

  g_clear_pointer(&object->stroke, waytator_stroke_free);
}

WaytatorVideoObject *
waytator_video_object_new(WaytatorStroke *stroke)
{
  WaytatorVideoObject *object;

  g_return_val_if_fail(stroke != NULL, NULL);

  object = g_atomic_rc_box_new0(WaytatorVideoObject);
  object->stroke = stroke;
  return object;
}

WaytatorVideoObject *
waytator_video_object_ref(WaytatorVideoObject *object)
{
  return g_atomic_rc_box_acquire(object);
}

void
waytator_video_object_unref(WaytatorVideoObject *object)
{
  if (object != NULL)
    g_atomic_rc_box_release_full(object, waytator_video_object_clear);
}

const WaytatorStroke *
waytator_video_object_get_stroke(const WaytatorVideoObject *object)
{
  return object->stroke;
}

gboolean
waytator_video_object_equal(const WaytatorVideoObject *first,
                            const WaytatorVideoObject *second)
{
  return first == second || waytator_stroke_equal(first->stroke, second->stroke);
}

gboolean
waytator_video_object_is_blur(const WaytatorVideoObject *object)
{
  return object->stroke->tool == WAYTATOR_TOOL_BLUR;
}

static void
waytator_video_placed_object_clear(gpointer data)
{
  WaytatorVideoPlacedObject *placed = data;

  g_clear_pointer(&placed->object, waytator_video_object_unref);
}

GArray *
waytator_video_objects_new(void)
{
  GArray *objects = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoPlacedObject));

  g_array_set_clear_func(objects, waytator_video_placed_object_clear);
  return objects;
}

void
waytator_video_objects_add(GArray              *objects,
                           guint                id,
                           gint64               start,
                           gint64               end,
                           WaytatorVideoObject *object)
{
  const WaytatorVideoPlacedObject placed = { id, start, end, waytator_video_object_ref(object) };

  g_array_append_val(objects, placed);
}

GArray *
waytator_video_objects_copy(const GArray *objects)
{
  GArray *copy = waytator_video_objects_new();

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    waytator_video_objects_add(copy, placed->id, placed->start, placed->end, placed->object);
  }

  return copy;
}

const WaytatorVideoPlacedObject *
waytator_video_objects_get(const GArray *objects,
                           guint         index)
{
  g_return_val_if_fail(index < objects->len, NULL);

  return &g_array_index(objects, WaytatorVideoPlacedObject, index);
}

const WaytatorVideoPlacedObject *
waytator_video_objects_find(const GArray *objects,
                            guint         id)
{
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    if (placed->id == id)
      return placed;
  }

  return NULL;
}

gboolean
waytator_video_objects_same(const GArray *first,
                            const GArray *second)
{
  const guint n_first = first != NULL ? first->len : 0;
  const guint n_second = second != NULL ? second->len : 0;

  if (n_first != n_second)
    return FALSE;

  for (guint i = 0; i < n_first; i++) {
    if (waytator_video_objects_get(first, i)->object != waytator_video_objects_get(second, i)->object)
      return FALSE;
  }

  return TRUE;
}

guint
waytator_video_blur_get_level(const WaytatorStroke *stroke)
{
  return (guint) CLAMP(lround(log2(MAX(stroke->width, 1.0))),
                       WAYTATOR_VIDEO_BLUR_MIN_LEVEL,
                       WAYTATOR_VIDEO_BLUR_MAX_LEVEL);
}

void
waytator_video_blur_get_cells(guint level,
                              int   width,
                              int   height,
                              int  *columns,
                              int  *rows)
{
  *columns = MAX(1, width >> level);
  *rows = MAX(1, height >> level);
}
