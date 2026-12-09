//a real window on a Broadway display of the test's own: changing tool in the middle of a drag, which a second
//finger on the toolbar does, and when the Color tool's sliders become part of the image. skips where
//gtk4-broadwayd isn't installed
#include <adwaita.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/un.h>

#include "waytator-stroke.h"
#include "waytator-window-private.h"

static AdwApplication *test_app;

static WaytatorWindow *
test_window_with_image(void)
{
  g_autoptr(GBytes) pixels = g_bytes_new_take(g_malloc0(64 * 48 * 4), 64 * 48 * 4);
  g_autoptr(GdkTexture) texture = gdk_memory_texture_new(64, 48, GDK_MEMORY_DEFAULT, pixels, 64 * 4);
  g_autoptr(GBytes) png = gdk_texture_save_to_png_bytes(texture);
  g_autoptr(GError) error = NULL;
  WaytatorWindow *window = waytator_window_new(test_app);

  g_assert_true(waytator_window_open_bytes(window, png, "test.png", NULL, &error));
  g_assert_no_error(error);
  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_BRUSH);
  return window;
}

//where a brush drag leaves things after its first moves: drawing, with the stroke it draws into in the document
static WaytatorStroke *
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

//picking the eraser mid-stroke calls the stroke off. left to the eraser, its next move erased the stroke still
//being drawn into, and picking the brush again wrote into the freed stroke
static void
test_tool_change_calls_off_the_stroke(void)
{
  WaytatorWindow *window = test_window_with_image();

  test_begin_stroke(window);
  gtk_toggle_button_set_active(window->eraser_tool_button, TRUE);

  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_ERASER);
  g_assert_false(window->drawing);
  g_assert_null(window->current_stroke);
  g_assert_cmpuint(waytator_window_strokes(window)->len, ==, 0);

  gtk_window_destroy(GTK_WINDOW(window));
}

//an opaque orange image in the Color tool
static WaytatorWindow *
test_window_in_color_tool(void)
{
  guint32 *data = g_new(guint32, 64 * 48);
  g_autoptr(GBytes) pixels = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  g_autoptr(GBytes) png = NULL;
  g_autoptr(GError) error = NULL;
  WaytatorWindow *window = waytator_window_new(test_app);

  for (guint i = 0; i < 64 * 48; i++)
    data[i] = 0xffc06020;
  pixels = g_bytes_new_take(data, 64 * 48 * 4);
  texture = gdk_memory_texture_new(64, 48, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, pixels, 64 * 4);
  png = gdk_texture_save_to_png_bytes(texture);
  g_assert_true(waytator_window_open_bytes(window, png, "test.png", NULL, &error));
  g_assert_no_error(error);
  gtk_toggle_button_set_active(window->color_tool_button, TRUE);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_COLOR);
  return window;
}

//the document's first pixel, as cairo keeps it
static guint32
test_document_pixel(WaytatorWindow *window)
{
  g_autoptr(GBytes) pixels = NULL;
  int width;
  int height;
  gsize stride;

  g_assert_true(waytator_document_get_image(window->document, &pixels, &width, &height, &stride));
  return *(const guint32 *) g_bytes_get_data(pixels, NULL);
}

//a slider shows on the image without changing it, and leaving the tool makes it one step that undo takes back
static void
test_color_applies_on_leaving(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const guint32 before = test_document_pixel(window);

  gtk_range_set_value(GTK_RANGE(window->color_scales[0]), 50.0);
  g_assert_true(waytator_window_color_pending(window));
  g_assert_nonnull(window->color_preview);
  g_assert_true(gtk_picture_get_paintable(window->picture) == GDK_PAINTABLE(window->color_preview));
  g_assert_cmphex(test_document_pixel(window), ==, before);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_false(waytator_window_color_pending(window));
  g_assert_null(window->color_preview);
  g_assert_true(gtk_picture_get_paintable(window->picture) == GDK_PAINTABLE(window->texture));
  g_assert_cmphex(test_document_pixel(window), !=, before);
  g_assert_cmpfloat(gtk_range_get_value(GTK_RANGE(window->color_scales[0])), ==, 0.0);

  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmphex(test_document_pixel(window), ==, before);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//undo, Reset and Escape put the sliders back without touching the image or its history
static void
test_color_undo_resets_sliders(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const guint32 before = test_document_pixel(window);

  gtk_range_set_value(GTK_RANGE(window->color_scales[2]), -100.0);
  g_assert_true(gtk_widget_get_sensitive(GTK_WIDGET(window->undo_button)));
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_false(waytator_window_color_pending(window));
  g_assert_cmpfloat(gtk_range_get_value(GTK_RANGE(window->color_scales[2])), ==, 0.0);

  gtk_range_set_value(GTK_RANGE(window->color_scales[2]), -100.0);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.color-reset", NULL);
  g_assert_false(waytator_window_color_pending(window));

  //nothing was applied, so leaving the tool leaves the image as it was
  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_cmphex(test_document_pixel(window), ==, before);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//Apply turns the orange grey with the saturation slider all the way down, and a look goes on top as its own step
static void
test_color_apply_and_looks(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  guint32 pixel;

  gtk_range_set_value(GTK_RANGE(window->color_scales[2]), -100.0);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.color-apply", NULL);
  g_assert_false(waytator_window_color_pending(window));
  pixel = test_document_pixel(window);
  g_assert_cmpuint((pixel >> 16) & 0xff, ==, (pixel >> 8) & 0xff);
  g_assert_cmpuint((pixel >> 8) & 0xff, ==, pixel & 0xff);

  gtk_widget_activate_action(GTK_WIDGET(window), "win.color-look", "s", "invert");
  g_assert_cmphex(test_document_pixel(window), ==, 0xff000000 | (~pixel & 0x00ffffff));

  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmphex(test_document_pixel(window), ==, pixel);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmphex(test_document_pixel(window), ==, 0xffc06020);

  gtk_window_destroy(GTK_WINDOW(window));
}

//a flip from the keyboard while the sliders are off 0 applies them first, so the flipped image keeps them
static void
test_color_applies_before_flip(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const guint32 before = test_document_pixel(window);

  gtk_range_set_value(GTK_RANGE(window->color_scales[0]), -60.0);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.flip-horizontal", NULL);
  g_assert_false(waytator_window_color_pending(window));
  g_assert_cmphex(test_document_pixel(window), !=, before);

  gtk_window_destroy(GTK_WINDOW(window));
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

static void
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

int
main(int   argc,
     char *argv[])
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
  g_setenv("GTK_A11Y", "none", TRUE);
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
    g_test_add_func("/window-tool/tool-change-calls-off-the-stroke", test_tool_change_calls_off_the_stroke);
    g_test_add_func("/window-tool/color-applies-on-leaving", test_color_applies_on_leaving);
    g_test_add_func("/window-tool/color-undo-resets-sliders", test_color_undo_resets_sliders);
    g_test_add_func("/window-tool/color-apply-and-looks", test_color_apply_and_looks);
    g_test_add_func("/window-tool/color-applies-before-flip", test_color_applies_before_flip);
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
