#include "waytator-recorded-export.h"

#include "waytator-recorded-objects.h"
#include "waytator-recorder.h"
#include "waytator-video-edit.h"
#include "waytator-video-export.h"
#include "waytator-video-source.h"

typedef struct {
  GFile *file;
  WaytatorVideoSource *source;
  int rate;
  WaytatorVideoExportProgress progress;
  gpointer progress_data;
} WaytatorRecordedExport;

static void
waytator_recorded_export_free(gpointer data)
{
  WaytatorRecordedExport *export = data;

  g_object_unref(export->file);
  g_clear_pointer(&export->source, waytator_video_source_unref);
  g_free(export);
}

static void
waytator_recorded_export_exported(GObject      *source_object,
                                  GAsyncResult *result,
                                  gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  g_autoptr(GError) error = NULL;

  (void) source_object;

  if (waytator_video_export_finish(result, &error))
    g_task_return_boolean(task, TRUE);
  else
    g_task_return_error(task, g_steal_pointer(&error));
}

static void
waytator_recorded_export_measured(GObject      *source_object,
                                  GAsyncResult *result,
                                  gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  GCancellable *cancellable = g_task_get_cancellable(task);
  g_autoptr(GError) error = NULL;
  g_autoptr(GArray) objects = waytator_recorded_objects_new_finish(result, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  WaytatorRecordedExport *export = g_task_get_task_data(task);
  WaytatorVideoSource *source = export->source;
  //what a recording is made with, see waytator-record-writer.c. the name only shows in errors
  WaytatorVideoProfile profile = {
    .id = (char *) "recording",
    .name = (char *) "Recording",
    .codec = WAYTATOR_VIDEO_CODEC_H264,
    .encoder = WAYTATOR_VIDEO_ENCODER_AUTO,
    .quality = WAYTATOR_RECORDER_QUALITY,
    .sound = WAYTATOR_VIDEO_SOUND_AAC,
    .sound_bitrate = 192,
    //what the file says about it is a guess
    .max_rate = export->rate,
  };

  (void) source_object;

  if (objects == NULL) {
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }
  if (objects->len == 0) {
    g_task_return_boolean(task, TRUE);
    return;
  }

  edit = waytator_video_edit_new_with_objects(waytator_video_source_get_frames(source),
                                              waytator_video_source_get_width(source),
                                              waytator_video_source_get_height(source),
                                              waytator_video_source_has_audio(source),
                                              objects);
  state = waytator_video_edit_get_state(edit);
  waytator_video_export_async(source,
                              state,
                              &profile,
                              export->file,
                              NULL,
                              cancellable,
                              export->progress,
                              export->progress_data,
                              waytator_recorded_export_exported,
                              g_steal_pointer(&task));
}

static void
waytator_recorded_export_opened(GObject      *source_object,
                                GAsyncResult *result,
                                gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  g_autoptr(GError) error = NULL;
  WaytatorRecordedExport *export = g_task_get_task_data(task);
  GCancellable *cancellable = g_task_get_cancellable(task);

  (void) source_object;

  export->source = waytator_video_source_open_finish(result, &error);
  if (export->source == NULL) {
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }

  waytator_recorded_objects_new_async(waytator_video_source_get_recorded_keys(export->source),
                                      waytator_video_source_get_frames(export->source),
                                      waytator_video_source_get_width(export->source),
                                      waytator_video_source_get_height(export->source),
                                      cancellable,
                                      waytator_recorded_export_measured,
                                      g_steal_pointer(&task));
}

void
waytator_recorded_export_async(GFile                      *file,
                               int                         rate,
                               GCancellable               *cancellable,
                               WaytatorVideoExportProgress progress,
                               gpointer                    progress_data,
                               GAsyncReadyCallback         callback,
                               gpointer                    user_data)
{
  GTask *task = g_task_new(NULL, cancellable, callback, user_data);
  g_autofree char *path = g_file_get_path(file);
  WaytatorRecordedExport *export = g_new0(WaytatorRecordedExport, 1);

  export->file = g_object_ref(file);
  export->rate = rate;
  export->progress = progress;
  export->progress_data = progress_data;
  g_task_set_source_tag(task, waytator_recorded_export_async);
  g_task_set_task_data(task, export, waytator_recorded_export_free);
  waytator_video_source_open_async(path, cancellable, waytator_recorded_export_opened, task);
}

gboolean
waytator_recorded_export_finish(GAsyncResult *result,
                                GError      **error)
{
  g_return_val_if_fail(g_task_is_valid(result, NULL), FALSE);

  return g_task_propagate_boolean(G_TASK(result), error);
}
