#include "waytator-recorded-objects.h"

#include "waytator-annotate.h"
#include "waytator-recorded-keys.h"
#include "waytator-stroke.h"
#include "waytator-video-edit.h"
#include "waytator-video-object.h"

//where the Keys tool puts one that nothing says a place for, at the size it starts with
static WaytatorVideoObject *
waytator_recorded_object_new(const char *text,
                             int         width,
                             int         height)
{
  const GdkRGBA white = { 1.0, 1.0, 1.0, 1.0 };
  const double size = WAYTATOR_ANNOTATE_VIDEO_WORDS_SIZE * waytator_annotate_get_size_scale(width, height);
  const double widest = width * (1.0 - 2.0 * WAYTATOR_ANNOTATE_VIDEO_LOW_MARGIN);
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_KEYS, size, &white, NULL, 0);
  double left;
  double top;
  double right;
  double bottom;

  stroke->text = g_strdup(text);
  waytator_stroke_add_point(stroke, width / 2.0, height * WAYTATOR_ANNOTATE_VIDEO_LOW);
  if (!waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom)) {
    waytator_stroke_free(stroke);
    return NULL;
  }

  //everything about it grows with its letters
  if (right - left > widest)
    stroke->width *= widest / (right - left);
  return waytator_video_object_new(stroke);
}

//the one object of a shortcut, however often it was pressed. measuring its letters takes longer than all the rest
static WaytatorVideoObject *
waytator_recorded_objects_find(GHashTable *made,
                               const char *text,
                               int         width,
                               int         height)
{
  WaytatorVideoObject *object = g_hash_table_lookup(made, text);

  if (object == NULL) {
    object = waytator_recorded_object_new(text, width, height);
    if (object != NULL)
      g_hash_table_insert(made, g_strdup(text), object);
  }

  return object;
}

static GArray *
waytator_recorded_objects_make(const GArray              *keys,
                               const WaytatorVideoFrames *frames,
                               int                        width,
                               int                        height,
                               GCancellable              *cancellable)
{
  GArray *objects = waytator_video_objects_new();
  g_autoptr(GHashTable) made = g_hash_table_new_full(g_str_hash,
                                                     g_str_equal,
                                                     g_free,
                                                     (GDestroyNotify) waytator_video_object_unref);
  const gint64 step = waytator_video_frames_grid_time(frames, 1);
  //the last frame there is time to show something on for as long as a frame lasts
  const gint64 last = waytator_video_frames_grid_time(frames,
                                                      waytator_video_frames_grid_step(frames,
                                                                                      MAX(frames->duration - step, 0)));

  for (guint i = 0; i < keys->len && !g_cancellable_is_cancelled(cancellable); i++) {
    const WaytatorRecordedKey *key = waytator_recorded_keys_get(keys, i);
    WaytatorVideoObject *object = waytator_recorded_objects_find(made, key->text, width, height);
    const gint64 step_time = waytator_video_frames_grid_time(frames, waytator_video_frames_grid_step(frames, key->time));
    const gint64 start = MIN(step_time, last);
    const gint64 end = MIN(start + WAYTATOR_VIDEO_KEYS_LENGTH, frames->duration);

    if (object == NULL)
      continue;

    //one that this one takes the place of on its very first frame was never there
    if (objects->len > 0 && waytator_video_objects_get(objects, objects->len - 1)->start >= start)
      g_array_set_size(objects, objects->len - 1);

    if (objects->len > 0) {
      WaytatorVideoPlacedObject *before = &g_array_index(objects, WaytatorVideoPlacedObject, objects->len - 1);

      if (before->object == object && before->end >= start) {
        before->end = end;
        continue;
      }
      before->end = MIN(before->end, start);
    }

    waytator_video_objects_add(objects, i + 1, start, end, object);
  }

  return objects;
}

GArray *
waytator_recorded_objects_new(const GArray              *keys,
                              const WaytatorVideoFrames *frames,
                              int                        width,
                              int                        height)
{
  return waytator_recorded_objects_make(keys, frames, width, height, NULL);
}

typedef struct {
  GArray *keys;
  WaytatorVideoFrames *frames;
  int width;
  int height;
} WaytatorRecordedObjectsJob;

static void
waytator_recorded_objects_job_free(gpointer data)
{
  WaytatorRecordedObjectsJob *job = data;

  g_array_unref(job->keys);
  waytator_video_frames_unref(job->frames);
  g_free(job);
}

static void
waytator_recorded_objects_thread(GTask        *task,
                                 gpointer      source_object,
                                 gpointer      task_data,
                                 GCancellable *cancellable)
{
  const WaytatorRecordedObjectsJob *job = task_data;

  (void) source_object;

  g_task_return_pointer(task,
                        waytator_recorded_objects_make(job->keys, job->frames, job->width, job->height, cancellable),
                        (GDestroyNotify) g_array_unref);
}

void
waytator_recorded_objects_new_async(const GArray              *keys,
                                    const WaytatorVideoFrames *frames,
                                    int                        width,
                                    int                        height,
                                    GCancellable              *cancellable,
                                    GAsyncReadyCallback        callback,
                                    gpointer                   user_data)
{
  g_autoptr(GTask) task = g_task_new(NULL, cancellable, callback, user_data);
  WaytatorRecordedObjectsJob *job = g_new0(WaytatorRecordedObjectsJob, 1);

  job->keys = g_array_ref((GArray *) keys);
  job->frames = waytator_video_frames_ref((WaytatorVideoFrames *) frames);
  job->width = width;
  job->height = height;
  g_task_set_source_tag(task, waytator_recorded_objects_new_async);
  g_task_set_task_data(task, job, waytator_recorded_objects_job_free);
  g_task_run_in_thread(task, waytator_recorded_objects_thread);
}

GArray *
waytator_recorded_objects_new_finish(GAsyncResult *result,
                                     GError      **error)
{
  g_return_val_if_fail(g_task_is_valid(result, NULL), NULL);

  return g_task_propagate_pointer(G_TASK(result), error);
}
