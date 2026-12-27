//a recording with the shortcuts on it that were pressed meanwhile, from the prompt to the clipboard, and where they are set
//up: the preferences and the button on the overlay. everything from waytator_recording_toggle on is waytator's own but three
//things. the recorder is one that needs neither portal nor PipeWire: it writes a grey picture with the real writer, on the
//processor. the helper and pkexec are the ones of test-shortcut-listener.c. and wl-copy keeps what it is given, along with the
//file as it was at that moment
//kill
#define _DEFAULT_SOURCE

#include <glib/gstdio.h>
#include <libavutil/frame.h>
#include <signal.h>
#include <unistd.h>

#include "waytator-capture-overlay.h"
#include "waytator-config.h"
#include "waytator-record-writer.h"
#include "waytator-recorded-export.h"
#include "waytator-recorded-keys.h"
#include "waytator-recorded-objects.h"
#include "waytator-recorder.h"
#include "waytator-recording.h"
#include "waytator-stroke.h"
#include "waytator-video-editor.h"
#include "waytator-video-source.h"
#include "waytator-video-view.h"
#include "window-input.h"
#include "key-catcher-test.h"
#include "window-test.h"

#define WIDTH 640
#define HEIGHT 360
#define GREY 128
//long enough for a slow machine, and only ever waited out by a test that fails
#define WAIT_SECONDS 60

typedef gboolean (*Condition)(void);

static void
wait_until(Condition done)
{
  const gint64 end = g_get_monotonic_time() + WAIT_SECONDS * G_TIME_SPAN_SECOND;

  while (!done()) {
    g_assert_cmpint(g_get_monotonic_time(), <, end);
    if (!g_main_context_iteration(NULL, FALSE))
      g_usleep(1000);
  }
}

static void
run_for(guint milliseconds)
{
  const gint64 end = g_get_monotonic_time() + milliseconds * G_TIME_SPAN_MILLISECOND;

  while (g_get_monotonic_time() < end) {
    if (!g_main_context_iteration(NULL, FALSE))
      g_usleep(1000);
  }
}

//----- the keyboard, which has the few keys that are needed here

GSubprocess *__real_g_subprocess_launcher_spawnv(GSubprocessLauncher *launcher, const char *const *argv, GError **error);
GSubprocess *__wrap_g_subprocess_launcher_spawnv(GSubprocessLauncher *launcher, const char *const *argv, GError **error);
gboolean __wrap_gdk_display_map_keyval(GdkDisplay *display, guint keyval, GdkKeymapKey **keys, int *n_keys);
gboolean __wrap_gdk_display_map_keycode(GdkDisplay *display, guint keycode, GdkKeymapKey **keys, guint **keyvals, int *n_entries);

//the installed helper reads the keyboard of whoever runs this, so it is never what starts
GSubprocess *
__wrap_g_subprocess_launcher_spawnv(GSubprocessLauncher *launcher,
                                    const char *const   *argv,
                                    GError             **error)
{
  g_auto(GStrv) other = g_strdupv((char **) argv);

  for (guint i = 0; other[i] != NULL; i++) {
    if (g_str_equal(other[i], WAYTATOR_SHORTCUT_HELPER)) {
      g_free(other[i]);
      other[i] = g_strdup(TEST_SHORTCUT_HELPER);
    }
  }
  return __real_g_subprocess_launcher_spawnv(launcher, (const char *const *) other, error);
}

static const struct {
  guint code;
  guint keyval;
} keyboard[] = { { 125, GDK_KEY_Super_L }, { 42, GDK_KEY_Shift_L }, { 20, GDK_KEY_t },
  { 30, GDK_KEY_a }, { 48, GDK_KEY_b }, { 46, GDK_KEY_c }, { 32, GDK_KEY_d }, { 18, GDK_KEY_e }, { 33, GDK_KEY_f },
  { 34, GDK_KEY_g }, { 35, GDK_KEY_h } };

gboolean
__wrap_gdk_display_map_keyval(GdkDisplay    *display,
                              guint          keyval,
                              GdkKeymapKey **keys,
                              int           *n_keys)
{
  (void) display;

  for (guint i = 0; i < G_N_ELEMENTS(keyboard); i++) {
    if (keyboard[i].keyval != keyval)
      continue;
    *keys = g_new0(GdkKeymapKey, 1);
    (*keys)->keycode = keyboard[i].code + 8;
    *n_keys = 1;
    return TRUE;
  }
  return FALSE;
}

gboolean
__wrap_gdk_display_map_keycode(GdkDisplay    *display,
                               guint          keycode,
                               GdkKeymapKey **keys,
                               guint        **keyvals,
                               int           *n_entries)
{
  (void) display;

  for (guint i = 0; i < G_N_ELEMENTS(keyboard); i++) {
    if (keyboard[i].code + 8 != keycode)
      continue;
    *keys = g_new0(GdkKeymapKey, 1);
    (*keys)->keycode = keycode;
    *keyvals = g_memdup2(&keyboard[i].keyval, sizeof(guint));
    *n_entries = 1;
    return TRUE;
  }
  return FALSE;
}

//----- the recorder

struct _WaytatorRecorder {
  WaytatorRecordWriter *writer;
  char *folder;
  char *path;
  gint64 start_time;
  guint picture_id;
  GTask *stop_task;
};

//what the recorder did, whether the folder can't be written to any more once the recording is in it, and whether it is of a
//screen where nothing moves
static struct {
  guint opened;
  guint begun;
  gboolean lock_folder;
  gboolean still;
} recorder_did;

void __wrap_waytator_recorder_open_async(const WaytatorRecorderOptions *options, GCancellable *cancellable,
                                         GAsyncReadyCallback callback, gpointer user_data);
WaytatorRecorder *__wrap_waytator_recorder_open_finish(GAsyncResult *result, GError **error);
gboolean __wrap_waytator_recorder_begin(WaytatorRecorder *recorder, GError **error);
gint64 __wrap_waytator_recorder_get_start_time(WaytatorRecorder *recorder);
void __wrap_waytator_recorder_set_ended_func(WaytatorRecorder *recorder, WaytatorRecorderEndedFunc func, gpointer user_data);
void __wrap_waytator_recorder_set_keys(WaytatorRecorder *recorder, const GArray *keys);
void __wrap_waytator_recorder_stop_async(WaytatorRecorder *recorder, GAsyncReadyCallback callback, gpointer user_data);
GFile *__wrap_waytator_recorder_stop_finish(WaytatorRecorder *recorder, GAsyncResult *result, GError **error);
void __wrap_waytator_recorder_free(WaytatorRecorder *recorder);

void
__wrap_waytator_recorder_free(WaytatorRecorder *recorder)
{
  if (recorder == NULL)
    return;

  g_clear_handle_id(&recorder->picture_id, g_source_remove);
  g_clear_pointer(&recorder->writer, waytator_record_writer_free);
  g_free(recorder->folder);
  g_free(recorder->path);
  g_free(recorder);
}

void
__wrap_waytator_recorder_open_async(const WaytatorRecorderOptions *options,
                                    GCancellable                  *cancellable,
                                    GAsyncReadyCallback            callback,
                                    gpointer                       user_data)
{
  g_autoptr(GTask) task = g_task_new(NULL, cancellable, callback, user_data);
  WaytatorRecorder *recorder = g_new0(WaytatorRecorder, 1);

  recorder->folder = g_strdup(options->folder);
  recorder_did.opened++;
  g_task_return_pointer(task, recorder, (GDestroyNotify) __wrap_waytator_recorder_free);
}

WaytatorRecorder *
__wrap_waytator_recorder_open_finish(GAsyncResult *result,
                                     GError      **error)
{
  return g_task_propagate_pointer(G_TASK(result), error);
}

//how long the password prompt takes to fade off the screen once pkexec has let the helper start: its own animation of 300 ms
//and then the compositor's of a window closing. a polkit agent is told that it is over at the same moment as pkexec
#define PROMPT_FADES (400 * G_TIME_SPAN_MILLISECOND)

static gboolean
is_prompt_on_screen(void)
{
  g_autofree char *allowed = g_build_filename(g_getenv("WAYTATOR_TEST_FOLDER"), "allowed", NULL);
  GStatBuf info;

  return g_stat(allowed, &info) == 0
      && g_get_real_time() < info.st_mtim.tv_sec * G_USEC_PER_SEC + info.st_mtim.tv_nsec / 1000 + PROMPT_FADES;
}

//a screen that changes all the time. it always looks the same, which nothing here can tell, but for the password prompt
static gboolean
add_picture(gpointer user_data)
{
  WaytatorRecorder *recorder = user_data;
  AVFrame *frame = av_frame_alloc();

  frame->format = AV_PIX_FMT_BGR0;
  frame->width = WIDTH;
  frame->height = HEIGHT;
  g_assert_cmpint(av_frame_get_buffer(frame, 0), >=, 0);
  memset(frame->data[0], is_prompt_on_screen() ? 255 : GREY, (gsize) frame->linesize[0] * HEIGHT);
  waytator_record_writer_add_picture(recorder->writer, frame, g_get_monotonic_time());
  return G_SOURCE_CONTINUE;
}

gboolean
__wrap_waytator_recorder_begin(WaytatorRecorder *recorder,
                               GError          **error)
{
  g_autofree char *unfinished = g_build_filename(recorder->folder, "unfinished.mp4", NULL);
  WaytatorRecordWriterOptions options = {
    .quality = 88,
    .rate = 30,
    .encoder = WAYTATOR_VIDEO_ENCODER_SOFTWARE,
    .unfinished_path = unfinished,
  };

  recorder->path = g_build_filename(recorder->folder, "recording.mp4", NULL);
  //the real one looks for a free name too
  if (g_file_test(recorder->path, G_FILE_TEST_EXISTS)) {
    g_free(recorder->path);
    recorder->path = g_build_filename(recorder->folder, "recording 2.mp4", NULL);
  }
  options.path = recorder->path;
  g_assert_cmpint(g_mkdir_with_parents(recorder->folder, 0700), ==, 0);
  recorder->start_time = g_get_monotonic_time();
  recorder->writer = waytator_record_writer_new(&options, NULL, NULL, NULL, error);
  g_assert_nonnull(recorder->writer);
  add_picture(recorder);
  //a compositor only sends a picture when there is something new in it
  if (!recorder_did.still)
    recorder->picture_id = g_timeout_add(33, add_picture, recorder);
  recorder_did.begun++;
  return TRUE;
}

gint64
__wrap_waytator_recorder_get_start_time(WaytatorRecorder *recorder)
{
  return recorder->start_time;
}

void
__wrap_waytator_recorder_set_ended_func(WaytatorRecorder         *recorder,
                                        WaytatorRecorderEndedFunc func,
                                        gpointer                  user_data)
{
  (void) recorder;
  (void) func;
  (void) user_data;
}

void
__wrap_waytator_recorder_set_keys(WaytatorRecorder *recorder,
                                  const GArray     *keys)
{
  waytator_record_writer_set_keys(recorder->writer, keys);
}

static void
writer_finished(GObject      *source_object,
                GAsyncResult *result,
                gpointer      user_data)
{
  WaytatorRecorder *recorder = user_data;
  g_autoptr(GTask) task = g_steal_pointer(&recorder->stop_task);
  g_autoptr(GError) error = NULL;

  (void) source_object;

  waytator_record_writer_finish_finish(recorder->writer, result, &error);
  g_assert_no_error(error);
  if (recorder_did.lock_folder)
    g_assert_cmpint(g_chmod(recorder->folder, 0500), ==, 0);
  g_task_return_pointer(task, g_file_new_for_path(recorder->path), g_object_unref);
}

void
__wrap_waytator_recorder_stop_async(WaytatorRecorder   *recorder,
                                    GAsyncReadyCallback callback,
                                    gpointer            user_data)
{
  g_clear_handle_id(&recorder->picture_id, g_source_remove);
  recorder->stop_task = g_task_new(NULL, NULL, callback, user_data);
  waytator_record_writer_finish_async(recorder->writer, g_get_monotonic_time() + 1, writer_finished, recorder);
}

GFile *
__wrap_waytator_recorder_stop_finish(WaytatorRecorder *recorder,
                                     GAsyncResult     *result,
                                     GError          **error)
{
  (void) recorder;

  return g_task_propagate_pointer(G_TASK(result), error);
}

//----- putting the caps on, which is the real thing, only that it can be made to take as long as a test needs

typedef struct {
  GFile *file;
  GCancellable *cancellable;
  WaytatorVideoExportProgress progress;
  gpointer progress_data;
  GAsyncReadyCallback callback;
  gpointer user_data;
} Held;

static struct {
  gboolean hold;
  Held *held;
} exports;

void __real_waytator_recorded_export_async(GFile *file, GCancellable *cancellable, WaytatorVideoExportProgress progress,
                                           gpointer progress_data, GAsyncReadyCallback callback, gpointer user_data);
void __wrap_waytator_recorded_export_async(GFile *file, GCancellable *cancellable, WaytatorVideoExportProgress progress,
                                           gpointer progress_data, GAsyncReadyCallback callback, gpointer user_data);

void
__wrap_waytator_recorded_export_async(GFile                      *file,
                                      GCancellable               *cancellable,
                                      WaytatorVideoExportProgress progress,
                                      gpointer                    progress_data,
                                      GAsyncReadyCallback         callback,
                                      gpointer                    user_data)
{
  const Held held = { file, cancellable, progress, progress_data, callback, user_data };

  if (!exports.hold) {
    __real_waytator_recorded_export_async(file, cancellable, progress, progress_data, callback, user_data);
    return;
  }

  g_assert_null(exports.held);
  exports.held = g_memdup2(&held, sizeof held);
  g_object_ref(file);
}

static gboolean
is_held(void)
{
  return exports.held != NULL;
}

static void
let_go(void)
{
  g_autofree Held *held = g_steal_pointer(&exports.held);

  exports.hold = FALSE;
  __real_waytator_recorded_export_async(held->file, held->cancellable, held->progress, held->progress_data,
                                        held->callback, held->user_data);
  g_object_unref(held->file);
}

//----- a recording from its start to its end

typedef struct {
  char *folder;
  //the recording, and what the clipboard has
  char *path;
  char *copied;
  char *pid;
  char *asked;
  char *allowed;
} Fixture;

//what the end of the recording led to
static struct {
  guint edits;
  gboolean copy;
  guint overs;
  int percent;
  WaytatorWindow *window;
} ended;

static GString *said;

static void
hear(const char *text)
{
  g_string_append(said, text);
}

static char *
in_folder(const char *name)
{
  return g_build_filename(g_getenv("WAYTATOR_TEST_FOLDER"), name, NULL);
}

static void
write_settings(gboolean    show,
               const char *shortcuts,
               gboolean    open_editor)
{
  g_autofree char *path = waytator_settings_path();
  g_autofree char *directory = g_path_get_dirname(path);
  g_autofree char *folder = in_folder("recordings");
  g_autofree char *text = g_strdup_printf("[preferences]\nrecording_show_shortcuts=%s\nrecording_shortcuts=%s\n"
                                          "recording_open_editor=%s\nrecording_save_dir=%s\nrecording_rate=30\n",
                                          show ? "true" : "false", shortcuts, open_editor ? "true" : "false", folder);

  g_assert_cmpint(g_mkdir_with_parents(directory, 0700), ==, 0);
  g_assert_true(g_file_set_contents(path, text, -1, NULL));
}

static void
write_copy_setting(gboolean copy)
{
  g_autofree char *path = waytator_settings_path();
  g_autofree char *text = NULL;
  g_autofree char *longer = NULL;

  g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
  longer = g_strconcat(text, "recording_copy=", copy ? "true" : "false", "\n", NULL);
  g_assert_true(g_file_set_contents(path, longer, -1, NULL));
}

static void
set_up(Fixture      *fixture,
       gconstpointer data)
{
  (void) data;

  fixture->folder = in_folder("recordings");
  fixture->path = g_build_filename(fixture->folder, "recording.mp4", NULL);
  fixture->copied = in_folder("copied.mp4");
  fixture->pid = in_folder("pid");
  fixture->asked = in_folder("asked");
  fixture->allowed = in_folder("allowed");
  memset(&recorder_did, 0, sizeof recorder_did);
  memset(&ended, 0, sizeof ended);
  memset(&exports, 0, sizeof exports);
  g_string_truncate(said, 0);
  g_setenv("WAYTATOR_TEST_HELPER", "waiting", TRUE);
  g_setenv("WAYTATOR_TEST_PKEXEC", "deny", TRUE);
  g_setenv("WAYTATOR_TEST_PRESSES", "125+20", TRUE);
}

static void
tear_down(Fixture      *fixture,
          gconstpointer data)
{
  (void) data;

  if (ended.window != NULL)
    gtk_window_destroy(GTK_WINDOW(ended.window));
  g_chmod(fixture->folder, 0700);
  test_remove_tree(fixture->folder);
  g_unlink(fixture->copied);
  g_unlink(fixture->pid);
  g_unlink(fixture->asked);
  g_unlink(fixture->allowed);
  g_free(fixture->folder);
  g_free(fixture->path);
  g_free(fixture->copied);
  g_free(fixture->pid);
  g_free(fixture->asked);
  g_free(fixture->allowed);
}

static void
edit(GFile   *file,
     gboolean copy,
     gpointer user_data)
{
  Fixture *fixture = user_data;
  g_autofree char *path = g_file_get_path(file);

  g_assert_cmpstr(path, ==, fixture->path);
  ended.edits++;
  ended.copy = copy;
}

static void
over(gpointer user_data)
{
  (void) user_data;

  ended.overs++;
}

//what the recording's bar says about how far saving it is, 0 for nothing
static int
get_percent(GtkWidget *widget)
{
  int percent = 0;

  if (GTK_IS_LABEL(widget) && sscanf(gtk_label_get_text(GTK_LABEL(widget)), "Saving %d%%", &percent) == 1)
    return percent;
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL && percent == 0;
       child = gtk_widget_get_next_sibling(child))
    percent = get_percent(child);
  return percent;
}

static gboolean
is_over(void)
{
  GListModel *toplevels = gtk_window_get_toplevels();

  for (guint i = 0; i < g_list_model_get_n_items(toplevels); i++) {
    g_autoptr(GtkWidget) toplevel = g_list_model_get_item(toplevels, i);

    ended.percent = MAX(ended.percent, get_percent(toplevel));
  }
  return ended.overs > 0;
}

static gboolean
is_recording(void)
{
  return waytator_recording_get_start_time() != 0;
}

static gboolean
is_copied(void)
{
  g_autofree char *copied = in_folder("copied.mp4");

  return g_file_test(copied, G_FILE_TEST_EXISTS);
}

static gboolean
has_window_exported(void)
{
  return is_copied() && !waytator_video_editor_is_exporting(WAYTATOR_VIDEO_EDITOR(ended.window->video_editor));
}

static void
start_with(Fixture                  *fixture,
           WaytatorRecordingEditFunc func,
           guint                     delay,
           gboolean                  notify)
{
  const WaytatorRecordingRequest request = {
    .mode = WAYTATOR_CAPTURE_SCREEN,
    .delay_seconds = delay,
    .notify = notify,
  };

  waytator_recording_toggle(G_APPLICATION(test_app), &request, func, fixture, over);
}

static void
start(Fixture                  *fixture,
      WaytatorRecordingEditFunc func,
      guint                     delay)
{
  start_with(fixture, func, delay, FALSE);
}

//has the helper press its shortcut
static void
press(Fixture *fixture)
{
  g_autofree char *text = NULL;

  g_assert_true(g_file_get_contents(fixture->pid, &text, NULL, NULL));
  g_assert_cmpint(kill((GPid) atoi(text), SIGUSR1), ==, 0);
}

static void
record(Fixture                  *fixture,
       WaytatorRecordingEditFunc func,
       gboolean                  with_press)
{
  start(fixture, func, 0);
  wait_until(is_recording);
  run_for(300);
  if (with_press)
    press(fixture);
  run_for(700);
  waytator_recording_end();
  wait_until(is_over);
}

typedef struct {
  guint n_keys;
  //how much of the middle of the lower third isn't the grey of the picture, and of the upper two, from 0 to 1
  double low;
  double high;
} Look;

//what is in a file, and what shows at time
static Look
look_at(const char *path,
        gint64      time)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(path, NULL, &error);
  g_autoptr(WaytatorVideoDecoder) decoder = NULL;
  g_autoptr(WaytatorVideoFrame) frame = NULL;
  const AVFrame *picture;
  Look look = { 0, 0.0, 0.0 };
  guint low = 0;
  guint high = 0;

  g_assert_no_error(error);
  look.n_keys = waytator_video_source_get_recorded_keys(source)->len;
  g_assert_cmpint(waytator_video_source_get_width(source), ==, WIDTH);
  g_assert_cmpint(waytator_video_source_get_height(source), ==, HEIGHT);
  decoder = waytator_video_decoder_new(source, WAYTATOR_VIDEO_DECODER_MEMORY, &error);
  g_assert_no_error(error);
  frame = waytator_video_decoder_get(decoder,
                                     waytator_video_frames_find(waytator_video_source_get_frames(source), time),
                                     NULL,
                                     &error);
  g_assert_no_error(error);
  picture = waytator_video_frame_get_av_frame(frame);
  for (int y = 0; y < HEIGHT; y++) {
    for (int x = WIDTH / 4; x < WIDTH * 3 / 4; x++) {
      const int luma = picture->data[0][y * picture->linesize[0] + x];

      //the grey is 126 in the range videos have
      if (ABS(luma - 126) < 24)
        continue;
      if (y < HEIGHT * 2 / 3)
        high++;
      else
        low++;
    }
  }
  look.low = low / (WIDTH / 2.0 * HEIGHT / 3.0);
  look.high = high / (WIDTH / 2.0 * HEIGHT * 2.0 / 3.0);
  g_test_message("%s: %u keys, %.3f low, %.3f high", path, look.n_keys, look.low, look.high);
  return look;
}

#define AT_THE_PRESS (600 * G_TIME_SPAN_MILLISECOND)

static void
assert_caps(const char *path,
            gboolean    caps)
{
  const Look before = look_at(path, 0);
  const Look then = look_at(path, AT_THE_PRESS);

  g_assert_cmpfloat(before.low, ==, 0.0);
  g_assert_cmpfloat(before.high, ==, 0.0);
  g_assert_cmpfloat(then.high, ==, 0.0);
  if (caps)
    g_assert_cmpfloat(then.low, >, 0.02);
  else
    g_assert_cmpfloat(then.low, ==, 0.0);
}

//----- from the press to the picture, every way a recording can go

#define SHORTCUT "Super+T: Open terminal"
//as far as a press and what shows of it may be apart: a frame, and what the helper and this take to tell each other
#define APART (80 * G_TIME_SPAN_MILLISECOND)

//the box the caps of a shortcut have on a picture of this size
static graphene_rect_t
get_caps_box(const char                *text,
             const WaytatorVideoFrames *frames)
{
  g_autoptr(GArray) keys = waytator_recorded_keys_new();
  g_autoptr(GArray) objects = NULL;
  double left;
  double top;
  double right;
  double bottom;

  waytator_recorded_keys_add(keys, 0, text);
  objects = waytator_recorded_objects_new(keys, frames, WIDTH, HEIGHT, NULL);
  g_assert_cmpuint(objects->len, ==, 1);
  g_assert_true(waytator_stroke_get_bounds(waytator_video_object_get_stroke(waytator_video_objects_get(objects, 0)->object),
                                           &left, &top, &right, &bottom));
  return GRAPHENE_RECT_INIT((float) left, (float) top, (float) (right - left), (float) (bottom - top));
}

//what isn't the grey of the recording, as a box in its pixels, and how much of the right end of that is the white of letters
typedef struct {
  int left;
  int top;
  int right;
  int bottom;
  double white;
} Caps;

//levels has one byte for each pixel, step bytes apart. scale is how many of them one pixel of the recording takes
static Caps
find_caps(const guint8 *levels,
          int           step,
          int           stride,
          int           grey,
          double        x,
          double        y,
          double        scale)
{
  Caps caps = { WIDTH, HEIGHT, 0, 0, 0.0 };
  guint white = 0;

#define LEVEL(column, row) \
  levels[(int) (y + ((row) + 0.5) * scale) * stride + (int) (x + ((column) + 0.5) * scale) * step]
  for (int row = 0; row < HEIGHT; row++) {
    for (int column = 0; column < WIDTH; column++) {
      if (ABS(LEVEL(column, row) - grey) < 24)
        continue;
      caps.left = MIN(caps.left, column);
      caps.top = MIN(caps.top, row);
      caps.right = MAX(caps.right, column + 1);
      caps.bottom = MAX(caps.bottom, row + 1);
    }
  }

  //a third of it is all label
  for (int row = caps.top; row < caps.bottom; row++) {
    for (int column = caps.right - (caps.right - caps.left) / 3; column < caps.right; column++)
      white += LEVEL(column, row) > 200;
  }
#undef LEVEL
  if (caps.right > caps.left)
    caps.white = white / ((caps.right - caps.left) / 3.0 * (caps.bottom - caps.top));
  g_test_message("%d to %d across, %d to %d down, %.3f white", caps.left, caps.right, caps.top, caps.bottom, caps.white);
  return caps;
}

//the caps are where the Keys tool puts them, as wide as with the label and with letters in its place
static void
assert_labelled(const Caps                *caps,
                const WaytatorVideoFrames *frames)
{
  const graphene_rect_t box = get_caps_box(SHORTCUT, frames);
  const graphene_rect_t bare = get_caps_box("Super+T", frames);

  g_assert_cmpfloat(box.size.width, >, bare.size.width * 1.5);
  g_assert_cmpfloat_with_epsilon(caps->left, box.origin.x, 2.0);
  g_assert_cmpfloat_with_epsilon(caps->right, box.origin.x + box.size.width, 2.0);
  g_assert_cmpfloat_with_epsilon(caps->top, box.origin.y, 2.0);
  g_assert_cmpfloat_with_epsilon(caps->bottom, box.origin.y + box.size.height, 2.0);
  //a build sandbox without a font has the outlines of boxes there, which is less than letters are
  g_assert_cmpfloat(caps->white, >, 0.02);
}

//every frame of a finished file: nothing before the press, the labelled caps from then on. it lasts for less than they do
static void
assert_file_shows(const char *path,
                  gint64      pressed)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(path, NULL, &error);
  g_autoptr(WaytatorVideoDecoder) decoder = NULL;
  const WaytatorVideoFrames *frames;
  gint64 shows = -1;

  g_assert_no_error(error);
  frames = waytator_video_source_get_frames(source);
  //or the caps would be on it twice
  g_assert_cmpuint(waytator_video_source_get_recorded_keys(source)->len, ==, 0);
  g_assert_cmpint(waytator_video_source_get_width(source), ==, WIDTH);
  g_assert_cmpint(waytator_video_source_get_height(source), ==, HEIGHT);
  //no more pictures a second than the recording was made with
  g_assert_cmpint(frames->n_frames, <=, frames->duration * 30 / G_USEC_PER_SEC + 2);
  decoder = waytator_video_decoder_new(source, WAYTATOR_VIDEO_DECODER_MEMORY, &error);
  g_assert_no_error(error);
  for (guint i = 0; i < frames->n_frames; i++) {
    g_autoptr(WaytatorVideoFrame) frame = waytator_video_decoder_get(decoder, i, NULL, &error);
    const AVFrame *picture;
    Caps caps;

    g_assert_no_error(error);
    picture = waytator_video_frame_get_av_frame(frame);
    caps = find_caps(picture->data[0], 1, picture->linesize[0], 126, 0, 0, 1);
    if (caps.right == 0) {
      g_assert_cmpint(shows, ==, -1);
      continue;
    }
    if (shows < 0)
      shows = frames->pts[i];
    assert_labelled(&caps, frames);
  }
  g_test_message("%s: pressed at %.3f, shows at %.3f", path, pressed / 1e6, shows / 1e6);
  g_assert_cmpint(shows, >=, 0);
  g_assert_cmpint(ABS(shows - pressed), <=, APART);
}

//what the editor has on its screen. without a picture all of it is wrong
static Caps
look_at_view(WaytatorVideoView *view)
{
  const int width = gtk_widget_get_width(GTK_WIDGET(view));
  const int height = gtk_widget_get_height(GTK_WIDGET(view));
  GtkSnapshot *snapshot = gtk_snapshot_new();
  g_autoptr(GskRenderNode) node = NULL;
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GdkTexture) texture = NULL;
  g_autofree guint8 *pixels = g_malloc0((gsize) width * height * 4);
  WaytatorVideoPlace place;
  double x = 0;
  double y = 0;

  GTK_WIDGET_GET_CLASS(view)->snapshot(GTK_WIDGET(view), snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  if (node == NULL)
    return (Caps) { 0, 0, WIDTH, HEIGHT, 0.0 };
  g_assert_true(gsk_renderer_realize_for_display(renderer, gdk_display_get_default(), NULL));
  texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, width, height));
  gdk_texture_download(texture, pixels, (gsize) width * 4);
  gsk_renderer_unrealize(renderer);
  g_assert_true(waytator_video_view_get_place(view, &place));
  waytator_video_place_point_to_target(&place, &x, &y);
  return find_caps(pixels + 1, 4, width * 4, GREY, x, y, waytator_video_place_get_scale(&place));
}

static WaytatorVideoView *
get_view(void)
{
  return WAYTATOR_VIDEO_VIEW(gtk_widget_get_template_child(ended.window->video_editor, WAYTATOR_TYPE_VIDEO_EDITOR, "view"));
}

//both come from threads of their own, the picture and what is drawn on it
static gboolean
view_shows_picture(void)
{
  g_usleep(20000);
  return look_at_view(get_view()).right == 0;
}

static gboolean
view_shows_caps(void)
{
  Caps caps;

  g_usleep(20000);
  caps = look_at_view(get_view());
  return caps.right > 0 && caps.right < WIDTH;
}

static gboolean
has_window_opened(void)
{
  return waytator_video_editor_get_edit(WAYTATOR_VIDEO_EDITOR(ended.window->video_editor)) != NULL
      && gtk_widget_get_width(GTK_WIDGET(get_view())) > 0;
}

//the recording in its editor: one annotation of the Keys tool from the press on, drawn with its label, that was always there
static void
assert_editor_shows(gint64 pressed)
{
  WaytatorVideoEditor *editor = WAYTATOR_VIDEO_EDITOR(ended.window->video_editor);
  WaytatorVideoEdit *video_edit = waytator_video_editor_get_edit(editor);
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(video_edit);
  const GArray *objects = waytator_video_state_get_objects(state);
  const WaytatorVideoPlacedObject *placed;
  const WaytatorStroke *stroke;
  Caps caps;

  g_assert_cmpuint(objects->len, ==, 1);
  placed = waytator_video_objects_get(objects, 0);
  stroke = waytator_video_object_get_stroke(placed->object);
  g_assert_cmpint(stroke->tool, ==, WAYTATOR_TOOL_KEYS);
  g_assert_cmpstr(stroke->text, ==, SHORTCUT);
  g_test_message("pressed at %.3f, from %.3f to %.3f", pressed / 1e6, placed->start / 1e6, placed->end / 1e6);
  g_assert_cmpint(ABS(placed->start - pressed), <=, APART);
  g_assert_cmpint(placed->end, ==, waytator_video_state_get_duration(state));
  g_assert_false(waytator_video_edit_can_undo(video_edit));
  g_assert_false(waytator_video_editor_has_unsaved_changes(editor));

  wait_until(view_shows_picture);
  g_assert_true(waytator_video_editor_handle_key(editor, GDK_KEY_End, 0));
  wait_until(view_shows_caps);
  caps = look_at_view(get_view());
  assert_labelled(&caps, waytator_video_state_get_frames(state));
}

typedef struct {
  const char *name;
  gboolean editor;
  gboolean notify;
  gboolean copy;
  gboolean still;
} Way;

static const Way ways[] = {
  { "editor", .editor = TRUE, .copy = TRUE },
  { "editor-without-copy", .editor = TRUE },
  { "no-editor", .copy = TRUE },
  { "no-editor-without-copy", .copy = FALSE },
  { "notify", .notify = TRUE, .copy = TRUE },
  { "notify-without-copy", .notify = TRUE },
  //the press is where it was made and not at the closest picture, of which there are only two
  { "editor-still", .editor = TRUE, .copy = TRUE, .still = TRUE },
  { "no-editor-still", .copy = TRUE, .still = TRUE },
};

static void
test_whole_way(Fixture      *fixture,
               gconstpointer data)
{
  const Way *way = data;
  g_autoptr(GFile) file = g_file_new_for_path(fixture->path);
  g_autoptr(GError) error = NULL;
  gint64 pressed;

  //whether an editor opens is asked of --notify first
  write_settings(TRUE, SHORTCUT ";", way->editor || way->notify);
  write_copy_setting(way->copy);
  recorder_did.still = way->still;
  start_with(fixture, way->editor || way->notify ? edit : NULL, 0, way->notify);
  wait_until(is_recording);
  run_for(450);
  pressed = g_get_monotonic_time() - waytator_recording_get_start_time();
  press(fixture);
  run_for(650);
  waytator_recording_end();
  wait_until(is_over);

  //the editor says that itself
  if (way->editor)
    g_assert_cmpint(ended.percent, ==, 0);
  else
    g_assert_cmpint(ended.percent, >, 0);
  if (!way->editor) {
    g_assert_cmpuint(ended.edits, ==, 0);
    assert_file_shows(fixture->path, pressed);
    g_assert_cmpint(is_copied(), ==, way->copy);
    if (way->copy)
      assert_file_shows(fixture->copied, pressed);
    //where it went, and nothing about shortcuts that are missing. whoever asked for neither is told nothing
    if (way->notify)
      g_assert_nonnull(strstr(said->str, way->copy ? "/recordings and copied to the clipboard.\n" : "/recordings.\n"));
    else
      g_assert_cmpstr(said->str, ==, "");
    g_assert_null(strstr(said->str, "shortcuts"));
    return;
  }

  g_assert_cmpuint(ended.edits, ==, 1);
  g_assert_cmpint(ended.copy, ==, way->copy);
  g_assert_false(is_copied());
  ended.window = waytator_window_new(test_app);
  g_assert_true(waytator_window_open_file(ended.window, file, &error));
  if (ended.copy)
    waytator_window_copy_video_once_open(ended.window);
  gtk_window_present(GTK_WINDOW(ended.window));
  wait_until(has_window_opened);
  if (way->copy)
    wait_until(has_window_exported);
  assert_editor_shows(pressed);

  //without that Copy is there for it, and the recording itself stays as it was either way
  if (!way->copy) {
    run_for(500);
    g_assert_false(is_copied());
    waytator_window_video_save(ended.window, WAYTATOR_VIDEO_COPY);
    wait_until(has_window_exported);
  }
  assert_file_shows(fixture->copied, pressed);
  g_assert_cmpuint(look_at(fixture->path, 0).n_keys, ==, 1);
  assert_caps(fixture->path, FALSE);
}

//with the editor switched off the caps are on the picture before anybody gets the file, and aren't kept in it a second time
static void
test_no_editor(Fixture      *fixture,
               gconstpointer data)
{
  (void) data;

  write_settings(TRUE, "Super+T: Open terminal;", FALSE);
  record(fixture, NULL, TRUE);
  assert_caps(fixture->path, TRUE);
  g_assert_cmpuint(look_at(fixture->path, 0).n_keys, ==, 0);
  assert_caps(fixture->copied, TRUE);
  g_assert_cmpstr(said->str, ==, "");
}

//the same from a window, which says that it was saved
static void
test_no_editor_window(Fixture      *fixture,
                      gconstpointer data)
{
  (void) data;

  write_settings(TRUE, "Super+T: Open terminal;", FALSE);
  record(fixture, edit, TRUE);
  g_assert_cmpuint(ended.edits, ==, 1);
  g_assert_false(ended.copy);
  assert_caps(fixture->path, TRUE);
}

//what the editor is left to do: nothing is copied before it has the caps on the picture
static void
test_editor(Fixture      *fixture,
            gconstpointer data)
{
  g_autoptr(GFile) file = g_file_new_for_path(fixture->path);
  g_autoptr(GError) error = NULL;
  Look look;

  (void) data;

  write_settings(TRUE, "Super+T: Open terminal;", TRUE);
  record(fixture, edit, TRUE);
  g_assert_cmpuint(ended.edits, ==, 1);
  g_assert_true(ended.copy);
  g_assert_false(is_copied());
  assert_caps(fixture->path, FALSE);
  look = look_at(fixture->path, 0);
  g_assert_cmpuint(look.n_keys, ==, 1);

  ended.window = waytator_window_new(test_app);
  g_assert_true(waytator_window_open_file(ended.window, file, &error));
  waytator_window_copy_video_once_open(ended.window);
  gtk_window_present(GTK_WINDOW(ended.window));
  wait_until(has_window_exported);
  assert_caps(fixture->copied, TRUE);
  g_assert_cmpuint(look_at(fixture->copied, 0).n_keys, ==, 0);
  g_assert_false(waytator_video_editor_has_unsaved_changes(WAYTATOR_VIDEO_EDITOR(ended.window->video_editor)));

  //only that once: opened again it stays off the clipboard
  g_assert_cmpint(g_unlink(fixture->copied), ==, 0);
  g_assert_true(waytator_window_open_file(ended.window, file, &error));
  run_for(1000);
  g_assert_nonnull(waytator_video_editor_get_edit(WAYTATOR_VIDEO_EDITOR(ended.window->video_editor)));
  g_assert_false(is_copied());
  g_assert_false(waytator_video_editor_is_exporting(WAYTATOR_VIDEO_EDITOR(ended.window->video_editor)));
}

//nothing pressed is a recording like any other: copied as it is, whoever opens it
static void
test_not_pressed(Fixture      *fixture,
                 gconstpointer data)
{
  (void) data;

  write_settings(TRUE, "Super+T: Open terminal;", TRUE);
  record(fixture, edit, FALSE);
  g_assert_cmpuint(ended.edits, ==, 1);
  g_assert_false(ended.copy);
  g_assert_cmpuint(look_at(fixture->copied, 0).n_keys, ==, 0);
  assert_caps(fixture->copied, FALSE);
}

//a press while the countdown still runs isn't one on the recording
static void
test_early(Fixture      *fixture,
           gconstpointer data)
{
  (void) data;

  g_setenv("WAYTATOR_TEST_HELPER", "", TRUE);
  write_settings(TRUE, "Super+T: Open terminal;", TRUE);
  start(fixture, edit, 1);
  wait_until(is_recording);
  run_for(300);
  waytator_recording_end();
  wait_until(is_over);
  g_assert_cmpuint(ended.edits, ==, 1);
  g_assert_false(ended.copy);
  g_assert_true(is_copied());
  g_assert_cmpuint(look_at(fixture->path, 0).n_keys, ==, 0);
}

//nothing asks for a password or listens unless there is something to show
static void
test_off(Fixture      *fixture,
         gconstpointer data)
{
  static const struct {
    gboolean show;
    const char *shortcuts;
  } off[] = { { FALSE, "Super+T;" }, { TRUE, "" } };

  (void) data;

  for (guint i = 0; i < G_N_ELEMENTS(off); i++) {
    ended.overs = 0;
    test_remove_tree(fixture->folder);
    write_settings(off[i].show, off[i].shortcuts, TRUE);
    record(fixture, edit, FALSE);
    g_assert_false(g_file_test(fixture->pid, G_FILE_TEST_EXISTS));
    g_assert_cmpuint(ended.edits, ==, i + 1);
    g_assert_false(ended.copy);
    g_assert_true(is_copied());
  }
}

//dismissing the prompt calls the recording off, without a word
static void
test_dismissed(Fixture      *fixture,
               gconstpointer data)
{
  (void) data;

  g_setenv("WAYTATOR_TEST_HELPER", "locked", TRUE);
  g_setenv("WAYTATOR_TEST_PKEXEC", "dismiss", TRUE);
  write_settings(TRUE, "Super+T;", TRUE);
  start(fixture, edit, 0);
  wait_until(is_over);
  g_assert_true(g_file_test(fixture->asked, G_FILE_TEST_EXISTS));
  g_assert_cmpuint(recorder_did.opened, ==, 1);
  g_assert_cmpuint(recorder_did.begun, ==, 0);
  g_assert_cmpuint(ended.edits, ==, 0);
  g_assert_cmpstr(said->str, ==, "");
  g_assert_false(waytator_recording_is_active());
}

//anything else that keeps it from listening is said, with what to do about it
static void
test_denied(Fixture      *fixture,
            gconstpointer data)
{
  (void) data;

  g_setenv("WAYTATOR_TEST_HELPER", "locked", TRUE);
  write_settings(TRUE, "Super+T;", TRUE);
  start(fixture, edit, 0);
  wait_until(is_over);
  g_assert_cmpuint(recorder_did.begun, ==, 0);
  g_assert_nonnull(strstr(said->str, "password was wrong"));
  g_assert_nonnull(strstr(said->str, "turn off Show shortcuts in the preferences"));
}

static gboolean
is_asked(void)
{
  g_autofree char *asked = in_folder("asked");

  return g_file_test(asked, G_FILE_TEST_EXISTS);
}

//the record key again while the password is asked for calls it off, as it does while the portal is
static void
test_called_off(Fixture      *fixture,
                gconstpointer data)
{
  (void) data;

  g_setenv("WAYTATOR_TEST_HELPER", "locked", TRUE);
  g_setenv("WAYTATOR_TEST_PKEXEC", "wait", TRUE);
  write_settings(TRUE, "Super+T;", TRUE);
  start(fixture, edit, 0);
  wait_until(is_asked);
  g_assert_true(waytator_recording_is_starting());
  g_assert_cmpuint(ended.overs, ==, 0);
  waytator_recording_end();
  wait_until(is_over);
  g_assert_cmpuint(recorder_did.begun, ==, 0);
  g_assert_cmpstr(said->str, ==, "");
}

static gboolean
is_allowed(void)
{
  g_autofree char *allowed = in_folder("allowed");

  return g_file_test(allowed, G_FILE_TEST_EXISTS);
}

//the prompt is still on its way off the screen when the helper listens, and without a countdown nothing else gives it the time
static void
test_prompt_stays_out(Fixture      *fixture,
                      gconstpointer data)
{
  (void) data;

  g_setenv("WAYTATOR_TEST_HELPER", "locked", TRUE);
  g_setenv("WAYTATOR_TEST_PKEXEC", "allow", TRUE);
  g_setenv("WAYTATOR_TEST_PRESSES", "", TRUE);
  write_settings(TRUE, "Super+T;", TRUE);
  record(fixture, edit, FALSE);
  g_assert_true(is_allowed());
  assert_caps(fixture->path, FALSE);
}

//the record key again just after the password calls it off too
static void
test_called_off_late(Fixture      *fixture,
                     gconstpointer data)
{
  (void) data;

  g_setenv("WAYTATOR_TEST_HELPER", "locked", TRUE);
  g_setenv("WAYTATOR_TEST_PKEXEC", "allow", TRUE);
  write_settings(TRUE, "Super+T;", TRUE);
  start(fixture, edit, 0);
  wait_until(is_allowed);
  run_for(100);
  g_assert_true(waytator_recording_is_starting());
  waytator_recording_end();
  wait_until(is_over);
  g_assert_cmpuint(recorder_did.begun, ==, 0);
  g_assert_cmpuint(ended.edits, ==, 0);
  g_assert_cmpstr(said->str, ==, "");
}

//a recording is never lost over them: it is saved and copied as it was, with the shortcuts in it, and that is said
static void
test_export_fails(Fixture      *fixture,
                  gconstpointer data)
{
  (void) data;

  if (geteuid() == 0) {
    g_test_skip("root can write to any folder");
    return;
  }

  recorder_did.lock_folder = TRUE;
  write_settings(TRUE, "Super+T: Open terminal;", FALSE);
  record(fixture, NULL, TRUE);
  g_assert_cmpuint(look_at(fixture->path, 0).n_keys, ==, 1);
  assert_caps(fixture->path, FALSE);
  g_assert_cmpuint(look_at(fixture->copied, 0).n_keys, ==, 1);
  g_assert_nonnull(strstr(said->str, "The shortcuts you pressed could not be put on it"));
  g_assert_nonnull(strstr(said->str, "They show when you open it in waytator."));
}

static GtkWidget *
find_widget(GtkWidget *widget,
            GType      type,
            const char *text)
{
  if (G_TYPE_CHECK_INSTANCE_TYPE(widget, type)
      && (text == NULL
          || g_strcmp0(gtk_widget_get_tooltip_text(widget), text) == 0
          || (GTK_IS_BUTTON(widget) && g_strcmp0(gtk_button_get_label(GTK_BUTTON(widget)), text) == 0)
          || (ADW_IS_PREFERENCES_ROW(widget)
              && g_strcmp0(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(widget)), text) == 0)))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    GtkWidget *found = find_widget(child, type, text);

    if (found != NULL)
      return found;
  }
  return NULL;
}

//a helper that goes away in the middle doesn't take the recording along, nor what was pressed until then. that the rest is
//missing is said, since nothing on the video tells
static void
test_helper_dies(Fixture      *fixture,
                 gconstpointer data)
{
  static const char gone[] = "What listens for your shortcuts stopped before the recording did, so the last ones may be missing.";
  const gboolean notify = GPOINTER_TO_INT(data);
  g_autofree char *text = NULL;

  write_settings(TRUE, "Super+T: Open terminal;", TRUE);
  start_with(fixture, edit, 0, notify);
  wait_until(is_recording);
  run_for(300);
  press(fixture);
  run_for(100);
  g_assert_true(g_file_get_contents(fixture->pid, &text, NULL, NULL));
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*helper stopped*");
  g_assert_cmpint(kill((GPid) atoi(text), SIGKILL), ==, 0);
  run_for(600);
  g_test_assert_expected_messages();
  waytator_recording_end();
  wait_until(is_over);
  g_assert_cmpuint(ended.edits, ==, notify ? 0 : 1);
  if (notify)
    assert_caps(fixture->path, TRUE);
  else
    g_assert_cmpuint(look_at(fixture->path, 0).n_keys, ==, 1);
  g_test_message("%s", said->str);
  g_assert_nonnull(strstr(said->str, gone));
}

//the window that has a video, NULL for none
static WaytatorWindow *
find_video_window(void)
{
  for (GList *link = gtk_application_get_windows(GTK_APPLICATION(test_app)); link != NULL; link = link->next) {
    if (WAYTATOR_IS_WINDOW(link->data) && WAYTATOR_WINDOW(link->data)->video_editor != NULL
        && waytator_video_editor_get_edit(WAYTATOR_VIDEO_EDITOR(WAYTATOR_WINDOW(link->data)->video_editor)) != NULL)
      return link->data;
  }
  return NULL;
}

static gboolean
has_video_window(void)
{
  ended.window = find_video_window();
  return ended.window != NULL;
}

//all of it from the button of a window, which opens the recording itself and has it copied once the shortcuts are on it. only
//when recordings are copied at all
static void
test_from_a_window(Fixture      *fixture,
                   gconstpointer data)
{
  const gboolean copy = GPOINTER_TO_INT(data);
  WaytatorWindow *window;

  write_settings(TRUE, "Super+T: Open terminal;", TRUE);
  write_copy_setting(copy);
  window = waytator_window_new(test_app);
  gtk_window_present(GTK_WINDOW(window));
  gtk_widget_activate_action(GTK_WIDGET(window), "win.record-area", NULL);
  wait_until(is_recording);
  run_for(300);
  press(fixture);
  run_for(700);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.record-area", NULL);
  wait_until(has_video_window);
  if (copy) {
    wait_until(has_window_exported);
    assert_caps(fixture->copied, TRUE);
  } else {
    run_for(1000);
    g_assert_false(is_copied());
    g_assert_false(waytator_video_editor_is_exporting(WAYTATOR_VIDEO_EDITOR(ended.window->video_editor)));
  }
  g_assert_cmpstr(said->str, ==, "");
  if (ended.window != window)
    gtk_window_destroy(GTK_WINDOW(window));
}

static gboolean
are_both_over(void)
{
  return ended.overs == 2;
}

//the text of the time or of how far saving is, on the only bar there is. NULL without one
static const char *
get_bar_text(void)
{
  GListModel *toplevels = gtk_window_get_toplevels();
  GtkWidget *label = NULL;

  for (guint i = 0; i < g_list_model_get_n_items(toplevels); i++) {
    g_autoptr(GtkWindow) toplevel = g_list_model_get_item(toplevels, i);

    if (g_strcmp0(gtk_window_get_title(toplevel), "Recording") != 0 || !gtk_widget_get_visible(GTK_WIDGET(toplevel)))
      continue;
    g_assert_null(label);
    label = find_widget(GTK_WIDGET(toplevel), GTK_TYPE_LABEL, NULL);
    g_assert_nonnull(label);
  }
  return label != NULL ? gtk_label_get_text(GTK_LABEL(label)) : NULL;
}

//a recording with a press that is saved and has its caps yet to be put on, and a second one without any that has started since
static void
start_two(Fixture *fixture)
{
  write_settings(TRUE, "Super+T: Open terminal;", TRUE);
  exports.hold = TRUE;
  start_with(fixture, edit, 0, TRUE);
  wait_until(is_recording);
  run_for(300);
  press(fixture);
  run_for(700);
  waytator_recording_end();
  wait_until(is_held);
  g_assert_false(waytator_recording_is_active());
  g_assert_cmpuint(ended.overs, ==, 0);
  g_assert_cmpstr(get_bar_text(), ==, "Saving…");

  start_with(fixture, edit, 0, TRUE);
  wait_until(is_recording);
  g_assert_cmpuint(recorder_did.begun, ==, 2);
  //the bar of the first would be in its picture, and in the way of its own
  run_for(300);
  g_assert_cmpstr(get_bar_text(), ==, "0:00");
}

//putting the caps on takes about as long as the recording did, and the next one doesn't have to wait for that. the first is
//done while the second still records, which goes on as if nothing were
static void
test_next_meanwhile(Fixture      *fixture,
                    gconstpointer data)
{
  g_autofree char *second = g_build_filename(fixture->folder, "recording 2.mp4", NULL);
  gint64 started;

  (void) data;

  start_two(fixture);
  started = waytator_recording_get_start_time();
  let_go();
  wait_until(is_over);
  assert_caps(fixture->path, TRUE);
  assert_caps(fixture->copied, TRUE);
  g_assert_nonnull(strstr(said->str, "/recordings and copied to the clipboard."));
  g_string_truncate(said, 0);

  g_assert_cmpint(waytator_recording_get_start_time(), ==, started);
  g_assert_nonnull(get_bar_text());
  run_for(700);
  waytator_recording_end();
  wait_until(are_both_over);
  assert_caps(second, FALSE);
  assert_caps(fixture->copied, FALSE);
  g_assert_nonnull(strstr(said->str, "/recordings and copied to the clipboard."));
  assert_caps(fixture->path, TRUE);
  g_assert_cmpuint(ended.edits, ==, 0);
}

//the other way round the clipboard keeps the newer one, and nothing says that the older is on it
static void
test_next_is_first(Fixture      *fixture,
                   gconstpointer data)
{
  g_autofree char *second = g_build_filename(fixture->folder, "recording 2.mp4", NULL);

  (void) data;

  start_two(fixture);
  run_for(700);
  waytator_recording_end();
  wait_until(is_over);
  assert_caps(second, FALSE);
  assert_caps(fixture->copied, FALSE);
  g_assert_nonnull(strstr(said->str, "/recordings and copied to the clipboard."));
  g_string_truncate(said, 0);
  g_assert_false(waytator_recording_is_active());

  let_go();
  wait_until(are_both_over);
  assert_caps(fixture->path, TRUE);
  assert_caps(fixture->copied, FALSE);
  g_assert_nonnull(strstr(said->str, "/recordings.\n"));
}

//----- the button on the overlay

static WaytatorRecordChoice *chosen;

static void
overlay_done(WaytatorRecordChoice *choice,
             gpointer              user_data)
{
  (void) user_data;

  g_clear_pointer(&chosen, waytator_record_choice_free);
  chosen = choice;
}

static GtkWidget *
find_in_windows(GType       type,
                const char *text)
{
  GListModel *toplevels = gtk_window_get_toplevels();

  for (guint i = 0; i < g_list_model_get_n_items(toplevels); i++) {
    g_autoptr(GtkWidget) toplevel = g_list_model_get_item(toplevels, i);
    GtkWidget *found = find_widget(toplevel, type, text);

    if (found != NULL)
      return found;
  }
  return NULL;
}

static void
show_overlay(void)
{
  GListModel *monitors = gdk_display_get_monitors(gdk_display_get_default());
  g_autoptr(GdkMonitor) monitor = g_list_model_get_item(monitors, 0);
  GPtrArray *outputs = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_capture_output_free);
  WaytatorCaptureOutput *output = g_new0(WaytatorCaptureOutput, 1);
  GdkRectangle geometry;

  gdk_monitor_get_geometry(monitor, &geometry);
  *output = (WaytatorCaptureOutput) {
    .surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, geometry.width, geometry.height),
    .x = geometry.x,
    .y = geometry.y,
    .width = geometry.width,
    .height = geometry.height,
  };
  g_ptr_array_add(outputs, output);
  g_assert_true(waytator_capture_overlay_show_record(outputs, WAYTATOR_CAPTURE_SCREEN, 0, FALSE, FALSE,
                                                     NULL, overlay_done, NULL));
}

//picking a window is a choice made at once, which takes the overlay down under the button that was clicked. nothing may
//touch what is gone, and GTK noticing that it was is a failure here
static gboolean
choose(void)
{
  GtkWidget *window_button = find_in_windows(GTK_TYPE_TOGGLE_BUTTON, "Window");
  GLogLevelFlags fatal;
  gboolean show;

  g_assert_nonnull(window_button);
  fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
  test_click(window_button);
  g_log_set_always_fatal(fatal);
  g_assert_nonnull(chosen);
  show = chosen->show_shortcuts;
  g_clear_pointer(&chosen, waytator_record_choice_free);
  run_for(50);
  return show;
}

static void
test_overlay(Fixture      *fixture,
             gconstpointer data)
{
  WaytatorSettings settings;
  GtkWidget *button;

  (void) fixture;
  (void) data;

  //nothing to show, so there is nothing to switch either
  write_settings(TRUE, "", TRUE);
  show_overlay();
  g_assert_nonnull(find_in_windows(GTK_TYPE_TOGGLE_BUTTON, "Microphone"));
  g_assert_null(find_in_windows(GTK_TYPE_TOGGLE_BUTTON, "Show shortcuts"));
  g_assert_false(choose());

  write_settings(TRUE, "Super+T;", TRUE);
  show_overlay();
  button = find_in_windows(GTK_TYPE_TOGGLE_BUTTON, "Show shortcuts");
  g_assert_nonnull(button);
  g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(button)));
  g_assert_true(choose());

  //switched off it stays off, and the sound next to it is left alone
  show_overlay();
  button = find_in_windows(GTK_TYPE_TOGGLE_BUTTON, "Show shortcuts");
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), FALSE);
  g_assert_false(choose());
  waytator_settings_load(&settings);
  g_assert_false(settings.recording_show_shortcuts);
  g_assert_true(settings.record_system_sound);
  g_assert_false(settings.record_microphone);
  g_assert_cmpuint(g_strv_length(settings.recording_shortcuts), ==, 1);
  waytator_settings_clear(&settings);
}

//----- the preferences

static void
assert_list(const char *expected)
{
  WaytatorSettings settings;
  g_autofree char *list = NULL;

  waytator_settings_load(&settings);
  list = g_strjoinv(";", settings.recording_shortcuts);
  g_assert_cmpstr(list, ==, expected);
  waytator_settings_clear(&settings);
}

//the dialog with a field for the keys, which takes a moment to come and to go
static gboolean
is_dialog_open(void)
{
  return find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut") != NULL;
}

static gboolean
is_dialog_gone(void)
{
  return !is_dialog_open();
}

//what is being typed, in the only dialog there is with a field for it
static void
type(const char *keys,
     const char *label)
{
  GtkWidget *keys_row = find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut");
  GtkWidget *label_row = find_in_windows(ADW_TYPE_ENTRY_ROW, "Label (optional)");

  g_assert_nonnull(keys_row);
  g_assert_nonnull(label_row);
  gtk_editable_set_text(GTK_EDITABLE(keys_row), keys);
  gtk_editable_set_text(GTK_EDITABLE(label_row), label);
}

//whether a label anywhere in widget has these words
static gboolean
says(GtkWidget  *widget,
     const char *words)
{
  if (GTK_IS_LABEL(widget) && strstr(gtk_label_get_text(GTK_LABEL(widget)), words) != NULL)
    return TRUE;

  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    if (says(child, words))
      return TRUE;
  }
  return FALSE;
}

//turned down, with the reason in the dialog
static void
assert_turned_down(const char *keys,
                   const char *accept,
                   const char *reason)
{
  GtkWidget *row = find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut");
  GtkWidget *dialog = gtk_widget_get_ancestor(row, ADW_TYPE_DIALOG);

  type(keys, "Something");
  g_assert_false(gtk_widget_get_sensitive(find_in_windows(GTK_TYPE_BUTTON, accept)));
  run_for(800);
  g_assert_true(says(dialog, reason));
}

static void
test_preferences(Fixture      *fixture,
                 gconstpointer data)
{
  WaytatorWindow *window;
  GtkWidget *row;

  (void) fixture;
  (void) data;

  write_settings(FALSE, "", TRUE);
  window = waytator_window_new(test_app);
  gtk_window_present(GTK_WINDOW(window));
  gtk_widget_activate_action(GTK_WIDGET(window), "win.preferences", NULL);
  run_for(100);

  row = find_in_windows(ADW_TYPE_SWITCH_ROW, "Show shortcuts");
  g_assert_nonnull(row);
  g_assert_false(adw_switch_row_get_active(ADW_SWITCH_ROW(row)));
  adw_switch_row_set_active(ADW_SWITCH_ROW(row), TRUE);

  g_signal_emit_by_name(find_in_windows(ADW_TYPE_BUTTON_ROW, "Add shortcut"), "activated");
  wait_until(is_dialog_open);
  assert_turned_down("t", "_Add", "Add Ctrl, Alt or Super. waytator never listens to plain typing");
  type("super + t", "Terminal & <more>; and: more");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Add"));
  assert_list("Super+T: Terminal & <more>; and: more");
  wait_until(is_dialog_gone);

  //one of the same keys can't be added, whatever it says it does
  g_signal_emit_by_name(find_in_windows(ADW_TYPE_BUTTON_ROW, "Add shortcut"), "activated");
  wait_until(is_dialog_open);
  assert_turned_down("Super+T", "_Add", "in the list already");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Cancel"));
  wait_until(is_dialog_gone);
  assert_list("Super+T: Terminal & <more>; and: more");

  //but the one that is there can have another label, or none
  test_click(find_in_windows(GTK_TYPE_BUTTON, "Change"));
  wait_until(is_dialog_open);
  type("Super+T", "");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Save"));
  assert_list("Super+T");
  g_assert_nonnull(find_in_windows(ADW_TYPE_ACTION_ROW, "Super+T"));
  wait_until(is_dialog_gone);

  test_click(find_widget(find_in_windows(ADW_TYPE_ACTION_ROW, "Super+T"), GTK_TYPE_BUTTON, "Remove"));
  assert_list("");
  g_assert_null(find_in_windows(ADW_TYPE_ACTION_ROW, "Super+T"));
  {
    WaytatorSettings settings;

    waytator_settings_load(&settings);
    g_assert_true(settings.recording_show_shortcuts);
    waytator_settings_clear(&settings);
  }
  gtk_window_destroy(GTK_WINDOW(window));
}

//the preferences of a window of their own, at the dialog that adds a shortcut
static WaytatorWindow *
open_add_dialog(const char *shortcuts)
{
  WaytatorWindow *window;
  GtkWidget *row;

  write_settings(TRUE, shortcuts, TRUE);
  window = waytator_window_new(test_app);
  gtk_window_present(GTK_WINDOW(window));
  gtk_widget_activate_action(GTK_WIDGET(window), "win.preferences", NULL);
  row = find_in_windows(ADW_TYPE_BUTTON_ROW, "Add shortcut");
  adw_preferences_dialog_set_visible_page(ADW_PREFERENCES_DIALOG(gtk_widget_get_ancestor(row, ADW_TYPE_PREFERENCES_DIALOG)),
                                          ADW_PREFERENCES_PAGE(gtk_widget_get_ancestor(row, ADW_TYPE_PREFERENCES_PAGE)));
  run_for(400);
  //by the keyboard, which gets to it first
  gtk_widget_grab_focus(row);
  run_for(100);
  gtk_widget_activate(row);
  wait_until(is_dialog_open);
  return window;
}

static gboolean
has_focus(GtkWidget *widget)
{
  GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(widget));

  return focus != NULL && (focus == widget || gtk_widget_is_ancestor(focus, widget));
}

//the way the Keys tool and the README write one, all in the field for the keys
static void
test_label_in_the_keys(Fixture      *fixture,
                       gconstpointer data)
{
  static const char typed[] = "Super+T: Term & more: x";
  WaytatorWindow *window = open_add_dialog("");
  GtkEditable *keys = GTK_EDITABLE(find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut"));
  GtkEditable *label = GTK_EDITABLE(find_in_windows(ADW_TYPE_ENTRY_ROW, "Label (optional)"));

  (void) fixture;
  (void) data;

  //pasted
  gtk_editable_set_text(keys, "Mod4+Shift+q: Close window");
  g_assert_cmpstr(gtk_editable_get_text(keys), ==, "Super+Shift+Q");
  g_assert_cmpstr(gtk_editable_get_text(label), ==, "Close window");
  g_assert_false(says(gtk_widget_get_ancestor(GTK_WIDGET(keys), ADW_TYPE_DIALOG), "can't"));

  //the colon is a key here
  gtk_editable_set_text(label, "");
  gtk_editable_set_text(keys, "Ctrl+: ");
  g_assert_cmpstr(gtk_editable_get_text(keys), ==, "Ctrl+: ");

  //letter by letter, each where the cursor is
  gtk_editable_set_text(keys, "");
  gtk_widget_grab_focus(GTK_WIDGET(keys));
  for (guint i = 0; typed[i] != '\0'; i++) {
    GtkEditable *into = has_focus(GTK_WIDGET(label)) ? label : keys;
    int position = gtk_editable_get_position(into);

    gtk_editable_delete_selection(into);
    gtk_editable_insert_text(into, &typed[i], 1, &position);
    //as GTK does with what is typed, unless the text was changed meanwhile
    if (has_focus(GTK_WIDGET(into)))
      gtk_editable_set_position(into, position);
    run_for(5);
  }
  g_assert_cmpstr(gtk_editable_get_text(keys), ==, "Super+T");
  g_assert_cmpstr(gtk_editable_get_text(label), ==, "Term & more: x");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Add"));
  assert_list("Super+T: Term & more: x");
  gtk_window_destroy(GTK_WINDOW(window));
}

//as many as the helper takes, the next one is turned down rather than left out of every recording. one of them can still be
//changed
static void
test_full_list(Fixture      *fixture,
               gconstpointer data)
{
  g_autoptr(GString) shortcuts = g_string_new(NULL);
  WaytatorWindow *window;

  (void) fixture;
  (void) data;

  for (guint i = 0; i < 256; i++)
    g_string_append_printf(shortcuts, "Super+T: %u;", i);
  window = open_add_dialog(shortcuts->str);
  assert_turned_down("Super+Shift+T", "_Add", "There are 256 shortcuts in the list, and no more can be listened for");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Cancel"));
  wait_until(is_dialog_gone);

  test_click(find_in_windows(GTK_TYPE_BUTTON, "Change"));
  wait_until(is_dialog_open);
  type("Super+Shift+T", "");
  g_assert_true(gtk_widget_get_sensitive(find_in_windows(GTK_TYPE_BUTTON, "_Save")));
  gtk_window_destroy(GTK_WINDOW(window));
}

static GdkRGBA
get_color(GtkWidget *widget)
{
  GdkRGBA color;

  gtk_widget_get_color(widget, &color);
  return color;
}

//the field is what is wrong, and Record is a way out of it
static void
test_record_stays_calm(Fixture      *fixture,
                       gconstpointer data)
{
  WaytatorWindow *window = open_add_dialog("");
  GtkWidget *row = find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut");
  GtkWidget *record = find_widget(row, GTK_TYPE_TOGGLE_BUTTON, "Record");
  const GdkRGBA row_before = get_color(row);
  const GdkRGBA before = get_color(record);
  GdkRGBA after;

  (void) fixture;
  (void) data;

  assert_turned_down("t", "_Add", "Add Ctrl, Alt or Super");
  after = get_color(row);
  g_assert_false(gdk_rgba_equal(&after, &row_before));
  after = get_color(record);
  g_test_message("%s, then %s", gdk_rgba_to_string(&before), gdk_rgba_to_string(&after));
  g_assert_true(gdk_rgba_equal(&after, &before));
  gtk_window_destroy(GTK_WINDOW(window));
}

//what Record listens for may be a shortcut of the desktop, which leaves them to the window until it stops, however it does
static void
test_record_borrows(Fixture      *fixture,
                    gconstpointer data)
{
  GtkWindow *window = GTK_WINDOW(open_add_dialog(""));
  GtkWidget *row = find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut");
  GtkWidget *dialog = gtk_widget_get_ancestor(row, ADW_TYPE_DIALOG);
  GtkWidget *record = find_widget(row, GTK_TYPE_TOGGLE_BUTTON, "Record");

  (void) fixture;

  //GNOME has to be asked as well here, unlike in the popover of the Keys tool
  g_setenv("XDG_CURRENT_DESKTOP", data, TRUE);
  g_assert_false(test_has_system_shortcuts(window));

  //a whole one, until all of it is let go of
  test_click(record);
  g_assert_true(test_has_system_shortcuts(window));
  test_listen_key(dialog, "key-pressed", GDK_KEY_F5, 0);
  g_assert_true(test_has_system_shortcuts(window));
  test_listen_key(dialog, "key-released", GDK_KEY_F5, 0);
  g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(record)));
  g_assert_false(test_has_system_shortcuts(window));

  //Record again
  test_click(record);
  g_assert_true(test_has_system_shortcuts(window));
  test_click(record);
  g_assert_false(test_has_system_shortcuts(window));

  //typing instead
  test_click(record);
  g_assert_true(test_has_system_shortcuts(window));
  gtk_widget_grab_focus(row);
  g_assert_false(test_has_system_shortcuts(window));

  //Cancel
  test_click(record);
  g_assert_true(test_has_system_shortcuts(window));
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Cancel"));
  wait_until(is_dialog_gone);
  g_assert_false(test_has_system_shortcuts(window));

  //the whole window
  g_signal_emit_by_name(find_in_windows(ADW_TYPE_BUTTON_ROW, "Add shortcut"), "activated");
  wait_until(is_dialog_open);
  test_click(find_widget(find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut"), GTK_TYPE_TOGGLE_BUTTON, "Record"));
  g_assert_true(test_has_system_shortcuts(window));
  gtk_window_destroy(window);
  g_assert_false(test_has_system_shortcuts(NULL));
  g_unsetenv("XDG_CURRENT_DESKTOP");
}

//what a screen reader has to go by: the reason belongs to the field that has the keyboard, and every button says which
//shortcut it is for
static void
test_spoken(Fixture      *fixture,
            gconstpointer data)
{
  WaytatorWindow *window = open_add_dialog("Super+T: Open terminal;Super+Shift+T;");
  GtkAccessible *field = GTK_ACCESSIBLE(gtk_editable_get_delegate(GTK_EDITABLE(find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut"))));
  GtkWidget *row;

  (void) fixture;
  (void) data;

  g_assert_true(gtk_test_accessible_has_relation(field, GTK_ACCESSIBLE_RELATION_DESCRIBED_BY));
  g_assert_false(gtk_test_accessible_has_relation(field, GTK_ACCESSIBLE_RELATION_ERROR_MESSAGE));
  assert_turned_down("t", "_Add", "Add Ctrl, Alt or Super");
  gtk_test_accessible_assert_state(field, GTK_ACCESSIBLE_STATE_INVALID, GTK_ACCESSIBLE_INVALID_TRUE);
  g_assert_true(gtk_test_accessible_has_relation(field, GTK_ACCESSIBLE_RELATION_ERROR_MESSAGE));
  gtk_editable_set_text(GTK_EDITABLE(find_in_windows(ADW_TYPE_ENTRY_ROW, "Shortcut")), "");
  run_for(800);
  gtk_test_accessible_assert_state(field, GTK_ACCESSIBLE_STATE_INVALID, GTK_ACCESSIBLE_INVALID_FALSE);
  g_assert_false(gtk_test_accessible_has_relation(field, GTK_ACCESSIBLE_RELATION_ERROR_MESSAGE));
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Cancel"));
  wait_until(is_dialog_gone);

  row = find_in_windows(ADW_TYPE_ACTION_ROW, "Open terminal");
  gtk_test_accessible_assert_property(GTK_ACCESSIBLE(find_widget(row, GTK_TYPE_BUTTON, "Change")),
                                      GTK_ACCESSIBLE_PROPERTY_LABEL, "Change Open terminal");
  gtk_test_accessible_assert_property(GTK_ACCESSIBLE(find_widget(row, GTK_TYPE_BUTTON, "Remove")),
                                      GTK_ACCESSIBLE_PROPERTY_LABEL, "Remove Open terminal");
  row = find_in_windows(ADW_TYPE_ACTION_ROW, "Super+Shift+T");
  gtk_test_accessible_assert_property(GTK_ACCESSIBLE(find_widget(row, GTK_TYPE_BUTTON, "Remove")),
                                      GTK_ACCESSIBLE_PROPERTY_LABEL, "Remove Super+Shift+T");

  //a changed one is called what it is now
  test_click(find_widget(row, GTK_TYPE_BUTTON, "Change"));
  wait_until(is_dialog_open);
  type("Super+Shift+T", "Tile");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Save"));
  wait_until(is_dialog_gone);
  gtk_test_accessible_assert_property(GTK_ACCESSIBLE(find_widget(row, GTK_TYPE_BUTTON, "Change")),
                                      GTK_ACCESSIBLE_PROPERTY_LABEL, "Change Tile");
  gtk_window_destroy(GTK_WINDOW(window));
}

static gboolean
is_in_view(GtkWidget *widget)
{
  GtkWidget *scroller = gtk_widget_get_ancestor(widget, GTK_TYPE_SCROLLED_WINDOW);
  graphene_rect_t box;

  g_assert_nonnull(scroller);
  g_assert_true(gtk_widget_compute_bounds(widget, scroller, &box));
  g_test_message("from %.0f to %.0f of %d", box.origin.y, box.origin.y + box.size.height, gtk_widget_get_height(scroller));
  return box.origin.y >= 0 && box.origin.y + box.size.height <= gtk_widget_get_height(scroller);
}

static gint64 add_row_since;

//in view for a while. right after one was added it still is where it was, then the list grows, and then the page scrolls
static gboolean
is_add_row_settled(void)
{
  GtkWidget *row = find_in_windows(ADW_TYPE_BUTTON_ROW, "Add shortcut");
  const gint64 now = g_get_monotonic_time();

  if (row == NULL || !has_focus(row) || !is_in_view(row))
    add_row_since = now;
  return now - add_row_since > 400 * G_TIME_SPAN_MILLISECOND;
}

//every one that is added pushes the row that adds the next one further down, and that stays where it can be clicked and seen
//to have the keyboard
static void
test_adds_on_and_on(Fixture      *fixture,
                    gconstpointer data)
{
  WaytatorWindow *window;

  (void) fixture;
  (void) data;

  //a window only goes on drawing for somebody who looks
  test_wire_open();
  window = open_add_dialog("");
  for (char key = 'A'; key <= 'H'; key++) {
    g_autofree char *shortcut = g_strdup_printf("Super+%c", key);
    GtkWidget *row;

    type(shortcut, "Something");
    test_click(find_in_windows(GTK_TYPE_BUTTON, "_Add"));
    wait_until(is_dialog_gone);
    add_row_since = g_get_monotonic_time();
    wait_until(is_add_row_settled);
    row = find_in_windows(ADW_TYPE_BUTTON_ROW, "Add shortcut");
    gtk_widget_activate(row);
    wait_until(is_dialog_open);
  }
  gtk_window_destroy(GTK_WINDOW(window));
}

static const char pkexec[] =
  "#!/bin/sh\n"
  "echo $$ > \"$WAYTATOR_TEST_PID\"\n"
  "echo > \"$WAYTATOR_TEST_FOLDER/asked\"\n"
  "case \"$WAYTATOR_TEST_PKEXEC\" in\n"
  "  allow) shift; echo > \"$WAYTATOR_TEST_FOLDER/allowed\"; WAYTATOR_TEST_ROOT=1 exec \"$@\";;\n"
  "  dismiss) exit 126;;\n"
  "  wait) exec sleep 60;;\n"
  "  *) exit 127;;\n"
  "esac\n";
static const char wl_copy[] =
  "#!/bin/sh\n"
  "read -r uri\n"
  "path=$(printf %s \"$uri\" | tr -d '\\r' | sed -e 's|^file://||' -e 's/%20/ /g')\n"
  "cp \"$path\" \"$WAYTATOR_TEST_FOLDER/copying\" && mv \"$WAYTATOR_TEST_FOLDER/copying\" \"$WAYTATOR_TEST_FOLDER/copied.mp4\"\n";

static void
add_program(const char *name,
            const char *script)
{
  g_autofree char *path = in_folder(name);
  g_autofree char *found = NULL;

  g_assert_true(g_file_set_contents(path, script, -1, NULL));
  g_assert_cmpint(g_chmod(path, 0700), ==, 0);
  //never the real one
  found = g_find_program_in_path(name);
  g_assert_cmpstr(found, ==, path);
}

static void
add_tests(void)
{
  g_autofree char *pid = in_folder("pid");

  g_setenv("WAYTATOR_TEST_PID", pid, TRUE);
  add_program("pkexec", pkexec);
  add_program("wl-copy", wl_copy);
  said = g_string_new(NULL);
  g_set_printerr_handler(hear);

  for (guint i = 0; i < G_N_ELEMENTS(ways); i++) {
    g_autofree char *name = g_strconcat("/recording-shortcuts/whole-way/", ways[i].name, NULL);

    g_test_add(name, Fixture, &ways[i], set_up, test_whole_way, tear_down);
  }

#define ADD(name, func) g_test_add("/recording-shortcuts/" name, Fixture, NULL, set_up, func, tear_down)
  ADD("no-editor", test_no_editor);
  ADD("no-editor-window", test_no_editor_window);
  ADD("editor", test_editor);
  ADD("not-pressed", test_not_pressed);
  ADD("early", test_early);
  ADD("off", test_off);
  ADD("dismissed", test_dismissed);
  ADD("denied", test_denied);
  ADD("called-off", test_called_off);
  ADD("called-off-late", test_called_off_late);
  ADD("prompt-stays-out", test_prompt_stays_out);
  ADD("next-meanwhile", test_next_meanwhile);
  ADD("next-is-first", test_next_is_first);
  g_test_add("/recording-shortcuts/helper-dies/editor", Fixture, GINT_TO_POINTER(FALSE), set_up, test_helper_dies, tear_down);
  g_test_add("/recording-shortcuts/helper-dies/notify", Fixture, GINT_TO_POINTER(TRUE), set_up, test_helper_dies, tear_down);
  g_test_add("/recording-shortcuts/from-a-window", Fixture, GINT_TO_POINTER(TRUE), set_up, test_from_a_window, tear_down);
  g_test_add("/recording-shortcuts/from-a-window-without-copy", Fixture, GINT_TO_POINTER(FALSE), set_up, test_from_a_window,
             tear_down);
  ADD("export-fails", test_export_fails);
  ADD("overlay", test_overlay);
  ADD("preferences", test_preferences);
  ADD("label-in-the-keys", test_label_in_the_keys);
  ADD("full-list", test_full_list);
  ADD("record-stays-calm", test_record_stays_calm);
  g_test_add("/recording-shortcuts/record-borrows/niri", Fixture, "niri", set_up, test_record_borrows, tear_down);
  g_test_add("/recording-shortcuts/record-borrows/gnome", Fixture, "GNOME", set_up, test_record_borrows, tear_down);
  ADD("spoken", test_spoken);
  ADD("adds-on-and-on", test_adds_on_and_on);
}

int
main(int    argc,
     char **argv)
{
  g_autofree char *folder = g_dir_make_tmp("waytator-recording-XXXXXX", NULL);
  g_autofree char *path = g_strconcat(folder, ":", g_getenv("PATH"), NULL);
  int result;

  g_assert_nonnull(folder);
  g_setenv("WAYTATOR_TEST_FOLDER", folder, TRUE);
  g_setenv("PATH", path, TRUE);
  result = window_test_main(argc, argv, add_tests);
  test_remove_tree(folder);
  return result;
}
