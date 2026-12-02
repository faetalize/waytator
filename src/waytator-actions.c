//_DEFAULT_SOURCE is for setsid() under -std=c11
#define _DEFAULT_SOURCE
#include "waytator-actions.h"
#include "waytator-types.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gdk/gdk.h>
#include <glib/gstdio.h>
#include <string.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#endif

char *
waytator_actions_file_path(void)
{
  return g_build_filename(g_get_user_config_dir(), WAYTATOR_ACTIONS_FILE, NULL);
}

static void
waytator_action_sink_clear(WaytatorActionSink *sink)
{
  g_clear_pointer(&sink->path, g_free);
  g_clear_pointer(&sink->argv, g_strfreev);
  sink->kind = WAYTATOR_ACTION_SINK_NULL;
}

static void
waytator_action_sink_copy(WaytatorActionSink       *to,
                          const WaytatorActionSink *from)
{
  to->kind = from->kind;
  to->path = g_strdup(from->path);
  to->argv = g_strdupv(from->argv);
}

void
waytator_action_free(WaytatorAction *action)
{
  if (action == NULL)
    return;
  g_free(action->name);
  g_free(action->label);
  g_strfreev(action->argv);
  g_free(action->icon_path);
  g_free(action->keybind);
  waytator_action_sink_clear(&action->out);
  waytator_action_sink_clear(&action->err);
  g_free(action);
}

WaytatorAction *
waytator_action_copy(const WaytatorAction *action)
{
  WaytatorAction *copy = g_new0(WaytatorAction, 1);

  copy->name = g_strdup(action->name);
  copy->label = g_strdup(action->label);
  copy->argv = g_strdupv(action->argv);
  copy->icon_path = g_strdup(action->icon_path);
  copy->keybind = g_strdup(action->keybind);
  copy->timeout = action->timeout;
  copy->close = action->close;
  copy->detach = action->detach;
  waytator_action_sink_copy(&copy->out, &action->out);
  waytator_action_sink_copy(&copy->err, &action->err);
  return copy;
}

static char *
waytator_actions_config_path(const char *relative)
{
  return g_build_filename(g_get_user_config_dir(), "waytator", relative, NULL);
}

//./ and ../ mean the waytator config folder
static gboolean
waytator_actions_is_config_relative(const char *path)
{
  return g_str_has_prefix(path, "./") || g_str_has_prefix(path, "../");
}

static char **
waytator_actions_parse_command(const char *line,
                               const char *group,
                               const char *key)
{
  g_autoptr(GError) error = NULL;
  char **argv = NULL;

  //this only splits the line (quotes work), nothing runs through a shell
  if (!g_shell_parse_argv(line, NULL, &argv, &error)) {
    g_warning("actions.ini [%s] %s: %s", group, key, error->message);
    return NULL;
  }
  for (guint i = 0; argv[i] != NULL; i++) {
    if (waytator_actions_is_config_relative(argv[i])) {
      char *resolved = waytator_actions_config_path(argv[i]);

      g_free(argv[i]);
      argv[i] = resolved;
    }
  }
  return argv;
}

static char *
waytator_actions_resolve_path(const char *path)
{
  if (g_path_is_absolute(path))
    return g_strdup(path);
  if (g_str_has_prefix(path, "~/"))
    return g_build_filename(g_get_home_dir(), path + 2, NULL);
  return waytator_actions_config_path(path);
}

//null (or nothing), clipboard, file:PATH or command:COMMAND
static void
waytator_actions_parse_sink(GKeyFile           *key_file,
                            const char         *group,
                            const char         *key,
                            WaytatorActionSink *sink)
{
  g_autofree char *value = g_key_file_get_string(key_file, group, key, NULL);

  if (value == NULL || *g_strstrip(value) == '\0' || g_strcmp0(value, "null") == 0) {
    return;
  } else if (g_strcmp0(value, "clipboard") == 0) {
    sink->kind = WAYTATOR_ACTION_SINK_CLIPBOARD;
  } else if (g_str_has_prefix(value, "file:") && *g_strstrip(value + 5) != '\0') {
    sink->kind = WAYTATOR_ACTION_SINK_FILE;
    sink->path = waytator_actions_resolve_path(g_strstrip(value + 5));
  } else if (g_str_has_prefix(value, "command:")) {
    sink->argv = waytator_actions_parse_command(g_strstrip(value + 8), group, key);
    if (sink->argv != NULL && sink->argv[0] != NULL)
      sink->kind = WAYTATOR_ACTION_SINK_COMMAND;
    else
      g_clear_pointer(&sink->argv, g_strfreev);
  } else {
    g_warning("actions.ini [%s] %s: expected null, clipboard, file:PATH or command:COMMAND", group, key);
  }
}

static char *
waytator_actions_icon_path(const char *icon,
                           const char *group)
{
  g_autofree char *path = NULL;
  int width = 0;
  int height = 0;

  if (icon == NULL || *icon == '\0')
    return NULL;

  if (g_path_is_absolute(icon) || strstr(icon, "..") != NULL || !g_str_has_suffix(icon, ".svg")) {
    g_warning("actions.ini [%s]: icon must be a .svg path relative to the icons folder", group);
    return NULL;
  }

  path = g_build_filename(g_get_user_config_dir(), "waytator", "icons", icon, NULL);
  if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
    g_warning("actions.ini [%s]: icon %s does not exist", group, path);
    return NULL;
  }

  //a size that cannot be read is let through, a size that is read has to be 16x16
  if (gdk_pixbuf_get_file_info(path, &width, &height) != NULL && (width != 16 || height != 16)) {
    g_warning("actions.ini [%s]: icon %s is %dx%d, it has to be 16x16", group, path, width, height);
    return NULL;
  }

  return g_steal_pointer(&path);
}

GPtrArray *
waytator_actions_load(void)
{
  GPtrArray *actions = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_action_free);
  g_autoptr(GKeyFile) key_file = g_key_file_new();
  g_autoptr(GError) error = NULL;
  g_autofree char *path = waytator_actions_file_path();
  g_auto(GStrv) groups = NULL;

  if (!g_key_file_load_from_file(key_file, path, G_KEY_FILE_NONE, &error)) {
    if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
      g_warning("Could not read %s: %s", path, error->message);
    return actions;
  }

  groups = g_key_file_get_groups(key_file, NULL);
  for (guint i = 0; groups[i] != NULL; i++) {
    g_autofree char *command = g_key_file_get_string(key_file, groups[i], "command", NULL);
    g_autofree char *label = g_key_file_get_string(key_file, groups[i], "label", NULL);
    g_autofree char *icon = g_key_file_get_string(key_file, groups[i], "icon", NULL);
    g_autofree char *keybind = g_key_file_get_string(key_file, groups[i], "keybind", NULL);
    g_auto(GStrv) argv = NULL;
    WaytatorAction *action;
    int timeout = WAYTATOR_ACTION_DEFAULT_TIMEOUT;

    if (actions->len >= WAYTATOR_ACTIONS_MAX) {
      g_warning("actions.ini: at most %d actions are used, the rest are ignored", WAYTATOR_ACTIONS_MAX);
      break;
    }
    if (command != NULL)
      argv = waytator_actions_parse_command(g_strstrip(command), groups[i], "command");
    if (argv == NULL || argv[0] == NULL) {
      g_warning("actions.ini [%s]: no usable command, skipped", groups[i]);
      continue;
    }
    if (g_key_file_has_key(key_file, groups[i], "timeout", NULL))
      timeout = g_key_file_get_integer(key_file, groups[i], "timeout", NULL);

    action = g_new0(WaytatorAction, 1);
    action->name = g_strdup(groups[i]);
    action->label = label != NULL && *g_strstrip(label) != '\0' ? g_strdup(label) : g_strdup(groups[i]);
    action->argv = g_steal_pointer(&argv);
    action->icon_path = waytator_actions_icon_path(icon, groups[i]);
    action->keybind = keybind != NULL && *g_strstrip(keybind) != '\0' ? g_strdup(keybind) : NULL;
    action->timeout = (guint) CLAMP(timeout, 1, WAYTATOR_ACTION_MAX_TIMEOUT);
    action->close = g_key_file_get_boolean(key_file, groups[i], "close", NULL);
    action->detach = g_key_file_get_boolean(key_file, groups[i], "detach", NULL);
    //don't keep output of detached commands
    if (!action->detach) {
      waytator_actions_parse_sink(key_file, groups[i], "stdout", &action->out);
      waytator_actions_parse_sink(key_file, groups[i], "stderr", &action->err);
    }
    g_ptr_array_add(actions, action);
  }

  return actions;
}

typedef struct {
  WaytatorAction *action;
  GApplication *app;
  GSubprocess *process;
  GCancellable *cancellable;
  guint timeout_id;
  gboolean timed_out;
  int pending; //the main command and every output command still running
  char *reason;
  WaytatorActionDone done;
  gpointer done_data;
} WaytatorActionRun;

static void
waytator_action_run_free(WaytatorActionRun *run)
{
  g_clear_handle_id(&run->timeout_id, g_source_remove);
  waytator_action_free(run->action);
  g_clear_object(&run->app);
  g_clear_object(&run->process);
  g_clear_object(&run->cancellable);
  g_free(run->reason);
  g_free(run);
}

static void
waytator_action_notify(GApplication *app,
                       const char   *id,
                       const char   *title,
                       const char   *body)
{
  g_autoptr(GNotification) notification = g_notification_new(title);

  g_notification_set_body(notification, body);
  g_application_send_notification(app, id, notification);
}

static void
waytator_action_settle(WaytatorActionRun *run)
{
  g_autofree char *id = NULL;

  if (--run->pending > 0)
    return;

  id = g_strdup_printf("waytator-action-%s", run->action->name);
  if (run->reason == NULL) {
    waytator_action_notify(run->app, id, "Waytator", run->action->label);
  } else {
    g_autofree char *body = g_strdup_printf("%s: %s", run->action->label, run->reason);

    waytator_action_notify(run->app, id, "Action failed", body);
  }
  if (run->done != NULL)
    run->done(run->reason == NULL, run->done_data);
  waytator_action_run_free(run);
}

static void
waytator_action_fail(WaytatorActionRun *run,
                     char              *reason)
{
  if (run->reason == NULL)
    run->reason = reason;
  else
    g_free(reason);
}

static gboolean
waytator_action_timed_out(gpointer user_data)
{
  WaytatorActionRun *run = user_data;

  run->timeout_id = 0;
  run->timed_out = TRUE;
  g_subprocess_force_exit(run->process);
  //something the command started may still hold its output open
  g_cancellable_cancel(run->cancellable);
  return G_SOURCE_REMOVE;
}

static void
waytator_action_sink_finished(GObject      *source_object,
                              GAsyncResult *result,
                              gpointer      user_data)
{
  WaytatorActionRun *run = user_data;
  g_autoptr(GError) error = NULL;

  if (!g_subprocess_communicate_finish(G_SUBPROCESS(source_object), result, NULL, NULL, &error))
    waytator_action_fail(run, g_strdup(error->message));
  else if (!g_subprocess_get_successful(G_SUBPROCESS(source_object)))
    waytator_action_fail(run, g_strdup("an output command failed"));
  waytator_action_settle(run);
}

static void
waytator_action_deliver(WaytatorActionRun        *run,
                        const WaytatorActionSink *sink,
                        GBytes                   *data)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GSubprocess) process = NULL;
  g_autofree char *text = NULL;
  const char *plain_argv[] = { "wl-copy", "--type", "text/plain", NULL };
  const char *raw_argv[] = { "wl-copy", NULL };
  const char * const *argv;
  gboolean is_text;

  if (g_bytes_get_size(data) == 0)
    return;

  text = g_strndup(g_bytes_get_data(data, NULL), g_bytes_get_size(data));
  is_text = strlen(text) == g_bytes_get_size(data) && g_utf8_validate(text, -1, NULL);

  //the clipboard dies with us on wayland, so wl-copy holds it (the window may be about to close)
  argv = sink->kind == WAYTATOR_ACTION_SINK_CLIPBOARD
       ? (is_text ? plain_argv : raw_argv)
       : (const char * const *) sink->argv;

  process = g_subprocess_newv(argv,
                              G_SUBPROCESS_FLAGS_STDIN_PIPE
                              | G_SUBPROCESS_FLAGS_STDOUT_SILENCE
                              | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                              &error);
  if (process == NULL) {
    if (sink->kind == WAYTATOR_ACTION_SINK_CLIPBOARD && is_text && gdk_display_get_default() != NULL) {
      gdk_clipboard_set_text(gdk_display_get_clipboard(gdk_display_get_default()), text);
      return;
    }
    waytator_action_fail(run, g_strdup_printf("%s: %s", argv[0], error->message));
    return;
  }

  run->pending++;
  g_subprocess_communicate_async(process, data, NULL, waytator_action_sink_finished, run);
}

static void
waytator_action_finished(GObject      *source_object,
                         GAsyncResult *result,
                         gpointer      user_data)
{
  WaytatorActionRun *run = user_data;
  g_autoptr(GError) error = NULL;
  g_autoptr(GBytes) out_bytes = NULL;
  g_autoptr(GBytes) err_bytes = NULL;

  g_clear_handle_id(&run->timeout_id, g_source_remove);
  g_subprocess_communicate_finish(G_SUBPROCESS(source_object), result, &out_bytes, &err_bytes, &error);

  if (run->timed_out) {
    run->reason = g_strdup_printf("timed out after %u s", run->action->timeout);
  } else if (error != NULL) {
    run->reason = g_strdup(error->message);
  } else if (!g_subprocess_get_successful(run->process)) {
    g_autofree char *text = err_bytes != NULL
                          ? g_strndup(g_bytes_get_data(err_bytes, NULL), MIN(g_bytes_get_size(err_bytes), 400))
                          : NULL;
    char *newline;

    if (text != NULL) {
      g_strstrip(text);
      if ((newline = strchr(text, '\n')) != NULL)
        *newline = '\0';
    }
    run->reason = text != NULL && *text != '\0'
                ? g_strdup(text)
                : g_strdup_printf("exit status %d", g_subprocess_get_exit_status(run->process));
  }

  //the settle at the end drops this one
  run->pending = 1;
  if (!run->timed_out && error == NULL) {
    if (run->reason == NULL && out_bytes != NULL)
      waytator_action_deliver(run, &run->action->out, out_bytes);
    if (err_bytes != NULL)
      waytator_action_deliver(run, &run->action->err, err_bytes);
  }
  waytator_action_settle(run);
}

static GSubprocessFlags
waytator_action_stream_flags(const WaytatorActionSink *sink,
                             GSubprocessFlags          silence,
                             GSubprocessFlags          pipe)
{
  switch (sink->kind) {
  case WAYTATOR_ACTION_SINK_CLIPBOARD:
  case WAYTATOR_ACTION_SINK_COMMAND:
    return pipe;
  case WAYTATOR_ACTION_SINK_FILE:
    return G_SUBPROCESS_FLAGS_NONE;
  default:
    return silence;
  }
}

//the image is on stdin of a detached command, that is all it waits for
static void
waytator_action_detach_written(GObject      *source_object,
                               GAsyncResult *result,
                               gpointer      user_data)
{
  WaytatorActionRun *run = user_data;
  g_autoptr(GError) error = NULL;

  //a command that did not read all of it (or is not reading at all) is not a failure/error
  g_output_stream_splice_finish(G_OUTPUT_STREAM(source_object), result, &error);
  waytator_action_settle(run);
}

static gboolean
waytator_action_detach_grace(gpointer user_data)
{
  WaytatorActionRun *run = user_data;

  run->timeout_id = 0;
  g_cancellable_cancel(run->cancellable);
  return G_SOURCE_REMOVE;
}

#ifdef G_OS_UNIX
static void
waytator_action_detach_setup(gpointer user_data)
{
  (void) user_data;
  //a session of its own, so it goes on after waytator closes and nothing is sent to waytator
  setsid();
}
#endif

static void
waytator_action_prepare_file(const WaytatorActionSink *sink)
{
  if (sink->kind == WAYTATOR_ACTION_SINK_FILE) {
    g_autofree char *dir = g_path_get_dirname(sink->path);

    g_mkdir_with_parents(dir, 0755);
  }
}

void
waytator_actions_run(const WaytatorAction *action,
                     GBytes               *png,
                     int                   width,
                     int                   height,
                     GApplication         *app,
                     WaytatorActionDone    done,
                     gpointer              user_data)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GSubprocessLauncher) launcher = NULL;
  g_autofree char *width_text = g_strdup_printf("%d", width);
  g_autofree char *height_text = g_strdup_printf("%d", height);
  WaytatorActionRun *run = g_new0(WaytatorActionRun, 1);
  //a detached command has its output thrown away, so it must not keep a pipe of ours open
  GSubprocessFlags flags = action->detach
                         ? G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE
                         : G_SUBPROCESS_FLAGS_STDIN_PIPE
                           | waytator_action_stream_flags(&action->out, G_SUBPROCESS_FLAGS_STDOUT_SILENCE, G_SUBPROCESS_FLAGS_STDOUT_PIPE)
                           | waytator_action_stream_flags(&action->err, G_SUBPROCESS_FLAGS_STDERR_SILENCE, G_SUBPROCESS_FLAGS_STDERR_PIPE);

  run->action = waytator_action_copy(action);
  run->app = g_object_ref(app);
  run->cancellable = g_cancellable_new();
  run->done = done;
  run->done_data = user_data;
  run->pending = 1;

  launcher = g_subprocess_launcher_new(flags);
  #ifdef G_OS_UNIX
    if (action->detach)
      g_subprocess_launcher_set_child_setup(launcher, waytator_action_detach_setup, NULL, NULL);
  #endif
  waytator_action_prepare_file(&action->out);
  waytator_action_prepare_file(&action->err);
  if (action->out.kind == WAYTATOR_ACTION_SINK_FILE)
    g_subprocess_launcher_set_stdout_file_path(launcher, action->out.path);
  if (action->err.kind == WAYTATOR_ACTION_SINK_FILE)
    g_subprocess_launcher_set_stderr_file_path(launcher, action->err.path);
  g_subprocess_launcher_setenv(launcher, "WAYTATOR_IMAGE_WIDTH", width_text, TRUE);
  g_subprocess_launcher_setenv(launcher, "WAYTATOR_IMAGE_HEIGHT", height_text, TRUE);

  run->process = g_subprocess_launcher_spawnv(launcher, (const char * const *) action->argv, &error);
  if (run->process == NULL) {
    run->reason = g_strdup(error->message);
    waytator_action_settle(run);
    return;
  }

  if (action->detach) {
    g_autoptr(GInputStream) image = g_memory_input_stream_new_from_bytes(png);

    //done once the image is handed over, the command itself is left alone
    run->timeout_id = g_timeout_add_seconds(WAYTATOR_ACTION_DETACH_GRACE, waytator_action_detach_grace, run);
    g_output_stream_splice_async(g_subprocess_get_stdin_pipe(run->process),
                                 image,
                                 G_OUTPUT_STREAM_SPLICE_CLOSE_SOURCE | G_OUTPUT_STREAM_SPLICE_CLOSE_TARGET,
                                 G_PRIORITY_DEFAULT,
                                 run->cancellable,
                                 waytator_action_detach_written,
                                 run);
    return;
  }

  run->timeout_id = g_timeout_add_seconds(action->timeout, waytator_action_timed_out, run);
  g_subprocess_communicate_async(run->process, png, run->cancellable, waytator_action_finished, run);
}
