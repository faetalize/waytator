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
#include "waytator-recorded-keys.h"
#include "waytator-recorder.h"
#include "waytator-recording.h"
#include "waytator-video-editor.h"
#include "waytator-video-source.h"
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

//----- the keyboard, which has the two keys of Super+T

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
} keyboard[] = { { 125, GDK_KEY_Super_L }, { 20, GDK_KEY_t } };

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

//what the recorder did, and whether the folder can't be written to any more once the recording is in it
static struct {
  guint opened;
  guint begun;
  gboolean lock_folder;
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

//a screen that changes all the time. it always looks the same, which nothing here can tell
static gboolean
add_picture(gpointer user_data)
{
  WaytatorRecorder *recorder = user_data;
  AVFrame *frame = av_frame_alloc();

  frame->format = AV_PIX_FMT_BGR0;
  frame->width = WIDTH;
  frame->height = HEIGHT;
  g_assert_cmpint(av_frame_get_buffer(frame, 0), >=, 0);
  memset(frame->data[0], GREY, (gsize) frame->linesize[0] * HEIGHT);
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
  options.path = recorder->path;
  g_assert_cmpint(g_mkdir_with_parents(recorder->folder, 0700), ==, 0);
  recorder->start_time = g_get_monotonic_time();
  recorder->writer = waytator_record_writer_new(&options, NULL, NULL, NULL, error);
  g_assert_nonnull(recorder->writer);
  add_picture(recorder);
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

//----- a recording from its start to its end

typedef struct {
  char *folder;
  //the recording, and what the clipboard has
  char *path;
  char *copied;
  char *pid;
  char *asked;
} Fixture;

//what the end of the recording led to
static struct {
  guint edits;
  gboolean copy;
  guint overs;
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
                                          "recording_open_editor=%s\nrecording_save_dir=%s\n",
                                          show ? "true" : "false", shortcuts, open_editor ? "true" : "false", folder);

  g_assert_cmpint(g_mkdir_with_parents(directory, 0700), ==, 0);
  g_assert_true(g_file_set_contents(path, text, -1, NULL));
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
  memset(&recorder_did, 0, sizeof recorder_did);
  memset(&ended, 0, sizeof ended);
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
  g_free(fixture->folder);
  g_free(fixture->path);
  g_free(fixture->copied);
  g_free(fixture->pid);
  g_free(fixture->asked);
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

static gboolean
is_over(void)
{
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
start(Fixture                  *fixture,
      WaytatorRecordingEditFunc func,
      guint                     delay)
{
  const WaytatorRecordingRequest request = { .mode = WAYTATOR_CAPTURE_SCREEN, .delay_seconds = delay };

  waytator_recording_toggle(G_APPLICATION(test_app), &request, func, fixture, over);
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
  g_assert_cmpfloat(then.high, ==, 0.0);
  if (caps)
    g_assert_cmpfloat(then.low, >, 0.02);
  else
    g_assert_cmpfloat(then.low, ==, 0.0);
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

//----- the button on the overlay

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
  run_for(50);
  assert_turned_down("t", "_Add", "Add Ctrl, Alt or Super. waytator never listens to plain typing");
  type("super + t", "Terminal & <more>; and: more");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Add"));
  assert_list("Super+T: Terminal & <more>; and: more");
  run_for(400);

  //one of the same keys can't be added, whatever it says it does
  g_signal_emit_by_name(find_in_windows(ADW_TYPE_BUTTON_ROW, "Add shortcut"), "activated");
  run_for(50);
  assert_turned_down("Super+T", "_Add", "in the list already");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Cancel"));
  run_for(400);
  assert_list("Super+T: Terminal & <more>; and: more");

  //but the one that is there can have another label, or none
  test_click(find_in_windows(GTK_TYPE_BUTTON, "Change"));
  run_for(50);
  type("Super+T", "");
  test_click(find_in_windows(GTK_TYPE_BUTTON, "_Save"));
  assert_list("Super+T");
  g_assert_nonnull(find_in_windows(ADW_TYPE_ACTION_ROW, "Super+T"));
  run_for(400);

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

static const char pkexec[] =
  "#!/bin/sh\n"
  "echo $$ > \"$WAYTATOR_TEST_PID\"\n"
  "echo > \"$WAYTATOR_TEST_FOLDER/asked\"\n"
  "case \"$WAYTATOR_TEST_PKEXEC\" in\n"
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
  ADD("export-fails", test_export_fails);
  ADD("overlay", test_overlay);
  ADD("preferences", test_preferences);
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
