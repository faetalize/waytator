#include "window-test.h"

#include <glib/gstdio.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/un.h>

#include "waytator-stroke.h"

AdwApplication *test_app;

//a window open on a 64 by 48 image all of one pixel, as cairo keeps it
WaytatorWindow *
test_window_open(guint32 pixel)
{
  guint32 *data = g_new(guint32, 64 * 48);
  g_autoptr(GBytes) pixels = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  g_autoptr(GBytes) png = NULL;
  g_autoptr(GError) error = NULL;
  WaytatorWindow *window = waytator_window_new(test_app);

  for (guint i = 0; i < 64 * 48; i++)
    data[i] = pixel;
  pixels = g_bytes_new_take(data, 64 * 48 * 4);
  texture = gdk_memory_texture_new(64, 48, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, pixels, 64 * 4);
  png = gdk_texture_save_to_png_bytes(texture);
  g_assert_true(waytator_window_open_bytes(window, png, "test.png", NULL, &error));
  g_assert_no_error(error);
  return window;
}

//where a brush drag leaves things after its first moves: drawing, with the stroke it draws into in the document
WaytatorStroke *
test_begin_stroke(WaytatorWindow *window)
{
  const GdkRGBA red = { 1.0, 0.0, 0.0, 1.0 };
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_BRUSH, 8.0, &red, &red, 0);

  waytator_stroke_add_point(stroke, 10.0, 10.0);
  waytator_stroke_add_point(stroke, 30.0, 20.0);
  g_ptr_array_add(waytator_window_strokes(window), stroke);
  window->current_stroke = stroke;
  window->drawing = TRUE;
  window->last_draw_x = 30.0;
  window->last_draw_y = 20.0;
  return stroke;
}

//shows the window and waits until its image has been laid out, for tests that say where on it something happens
void
test_show(WaytatorWindow *window)
{
  gtk_window_present(GTK_WINDOW(window));
  while (!gtk_widget_get_mapped(GTK_WIDGET(window->drawing_area))
         || gtk_widget_get_width(GTK_WIDGET(window->drawing_area)) == 0)
    g_main_context_iteration(NULL, TRUE);
}

//big enough that writing it takes a while, for a click that comes before it is done
GdkTexture *
test_big_texture(void)
{
  g_autoptr(GBytes) pixels = g_bytes_new_take(g_malloc0(1600 * 1000 * 4), 1600 * 1000 * 4);

  return gdk_memory_texture_new(1600, 1000, GDK_MEMORY_DEFAULT, pixels, 1600 * 4);
}

//a click on a button. gtk_widget_activate would only click it after GtkButton's short pressed-down look
void
test_click(GtkWidget *button)
{
  g_signal_emit_by_name(button, "clicked");
}

//turns a dial the way the wheel over it does, the dials counted from Brightness
void
test_turn_dial(WaytatorWindow *window,
               int             dial,
               int             steps)
{
  g_signal_emit_by_name(window->color_dials[dial + 1], "step", steps);
}

GtkWindow *
test_find_alert(WaytatorWindow *window)
{
  GListModel *toplevels = gtk_window_get_toplevels();

  for (guint i = 0; i < g_list_model_get_n_items(toplevels); i++) {
    g_autoptr(GtkWindow) toplevel = g_list_model_get_item(toplevels, i);

    if (gtk_window_get_transient_for(toplevel) == GTK_WINDOW(window))
      return toplevel;
  }
  return NULL;
}

void
test_remove_tree(const char *path)
{
  g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
  const char *name;

  while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
    g_autofree char *child = g_build_filename(path, name, NULL);

    if (g_file_test(child, G_FILE_TEST_IS_DIR))
      test_remove_tree(child);
    else
      g_remove(child);
  }
  g_rmdir(path);
}

static void
test_die_with_us(gpointer user_data)
{
  (void) user_data;

  prctl(PR_SET_PDEATHSIG, SIGKILL);
}

//a folder of the test's own for broadwayd's sockets, short enough for a socket's path
static char *
test_make_folder(void)
{
  const gsize longest = sizeof ((struct sockaddr_un *) NULL)->sun_path - 1;
  g_autofree char *folder = g_dir_make_tmp("waytator-window-XXXXXX", NULL);

  if (folder != NULL && strlen(folder) + strlen("/broadway6.socket") <= longest)
    return g_steal_pointer(&folder);
  if (folder != NULL)
    g_rmdir(folder);
  g_free(folder);
  folder = g_strdup("/tmp/waytator-window-XXXXXX");
  return g_mkdtemp(folder) != NULL ? g_steal_pointer(&folder) : NULL;
}

static GSubprocess *
test_start_broadway(const char *program,
                    const char *folder)
{
  g_autofree char *http = g_build_filename(folder, "http", NULL);
  g_autofree char *socket_path = g_build_filename(folder, "broadway6.socket", NULL);
  g_autoptr(GSubprocessLauncher) launcher = NULL;
  GSubprocess *broadway;

  launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  g_subprocess_launcher_set_child_setup(launcher, test_die_with_us, NULL, NULL);
  broadway = g_subprocess_launcher_spawn(launcher, NULL, program, "--unixsocket", http, ":5", NULL);
  for (int i = 0; broadway != NULL && i < 500; i++) {
    if (g_file_test(socket_path, G_FILE_TEST_EXISTS))
      return broadway;
    g_usleep(10000);
  }

  g_clear_object(&broadway);
  return NULL;
}

int
window_test_main(int    argc,
                 char **argv,
                 void (*add_tests)(void))
{
  g_autofree char *program = g_find_program_in_path("gtk4-broadwayd");
  g_autofree char *folder = test_make_folder();
  g_autofree char *config = NULL;
  g_autoptr(GSubprocess) broadway = NULL;
  int result;

  g_assert_nonnull(folder);
  config = g_build_filename(folder, "config", NULL);
  //set before anything of GTK or GLib reads them. no portals, accessibility bus, settings or session from outside
  g_setenv("XDG_RUNTIME_DIR", folder, TRUE);
  g_setenv("XDG_CONFIG_HOME", config, TRUE);
  g_setenv("XDG_DATA_HOME", folder, TRUE);
  g_setenv("XDG_CACHE_HOME", folder, TRUE);
  g_setenv("HOME", folder, TRUE);
  g_setenv("GDK_BACKEND", "broadway", TRUE);
  g_setenv("BROADWAY_DISPLAY", ":5", TRUE);
  g_setenv("GDK_DEBUG", "no-portals", TRUE);
  g_setenv("GTK_USE_PORTAL", "0", TRUE);
  g_setenv("ADW_DISABLE_PORTAL", "1", TRUE);
  //tells nobody, and keeps what a screen reader would be told for gtk_test_accessible_check_property
  g_setenv("GTK_A11Y", "test", TRUE);
  g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
  g_setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);

  g_test_init(&argc, &argv, NULL);
  broadway = program != NULL ? test_start_broadway(program, folder) : NULL;
  if (program == NULL) {
    g_print("1..0 # SKIP gtk4-broadwayd isn't installed\n");
    result = 77;
  } else if (broadway == NULL || !gtk_init_check()) {
    g_print("Bail out! %s didn't bring up a display with its sockets in %s\n", program, folder);
    result = 1;
  } else {
    //Broadway warns about frame timings and the window about the session bus it has none of here
    g_log_set_always_fatal(G_LOG_FATAL_MASK);
    test_app = adw_application_new("dev.faetalize.waytator.test", G_APPLICATION_NON_UNIQUE);
    g_application_set_resource_base_path(G_APPLICATION(test_app), "/dev/faetalize/waytator");
    g_assert_true(g_application_register(G_APPLICATION(test_app), NULL, NULL));
    add_tests();
    result = g_test_run();
    g_clear_object(&test_app);
  }

  if (broadway != NULL) {
    g_subprocess_force_exit(broadway);
    g_subprocess_wait(broadway, NULL, NULL);
  }
  test_remove_tree(folder);

  return result;
}
