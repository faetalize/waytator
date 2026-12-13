//the key in the corner of a tool's button, drawn whole inside the window's rounded corners. GTK's cairo renderer
//cuts small text inside a rounded clip down to the glyphs' measured bounds, which at 8 px is two rows short of
//what it draws, so a T lost its bar. the GL and Vulkan renderers draw that bar faint instead, which this can't
//check without a GPU. shown on a Broadway display of the test's own, so nothing appears on anyone's screen.
//skips where gtk4-broadwayd isn't installed, and fails where it is but doesn't come up
#include <gio/gunixsocketaddress.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>
#include <sys/un.h>
#include <unistd.h>

#include "waytator-key-hint.h"

#include "test-process.h"

//lets GTK map and lay out what it was asked to
static void
test_settle(void)
{
  const gint64 until = g_get_monotonic_time() + 300 * G_TIME_SPAN_MILLISECOND;

  while (g_get_monotonic_time() < until) {
    while (g_main_context_iteration(NULL, FALSE))
      ;
    g_usleep(5000);
  }
}

static GBytes *
test_render(GskRenderer   *renderer,
            GskRenderNode *node)
{
  g_autoptr(GdkTexture) texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, 60, 40));
  g_autoptr(GdkTextureDownloader) downloader = gdk_texture_downloader_new(texture);
  gsize stride;

  return gdk_texture_downloader_download_bytes(downloader, &stride);
}

static gboolean
test_has_ink(GBytes *pixels)
{
  gsize size;
  const guchar *data = g_bytes_get_data(pixels, &size);

  for (gsize i = 0; i < size; i++)
    if (data[i] != 0)
      return TRUE;
  return FALSE;
}

//the hint as GTK draws it in the window, then put at each scale a screen can have and a few positions between
//two pixels, alone and inside a rounded clip like the window's corners. the clip is well clear of the hint, so
//inside it the hint has to come out exactly as it does alone
static void
test_whole_under_rounded_clip(void)
{
  //a bound key can be any key, named in any script
  static const char *const keys[] = { "T", "E", "F12", "\u0416", "\u3042", "\u0642", NULL };
  static const double scales[] = { 1.0, 1.25, 1.5, 1.75, 2.0 };
  g_autoptr(GtkCssProvider) style = gtk_css_provider_new();
  GskRenderer *renderer = gsk_cairo_renderer_new();
  g_autoptr(GString) compared = g_string_new("keys:");
  GskRoundedRect corners;
  guint drawn = 0;

  //as style.css has it
  gtk_css_provider_load_from_string(style,
                                    ".tool-shortcut-hint { font-size: 8px; font-weight: 700;"
                                    " color: alpha(white, 0.6); }");
  gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                             GTK_STYLE_PROVIDER(style),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_assert_true(gsk_renderer_realize_for_display(renderer, gdk_display_get_default(), NULL));
  gsk_rounded_rect_init_from_rect(&corners, &GRAPHENE_RECT_INIT(-100, -100, 260, 240), 15);

  for (guint k = 0; keys[k] != NULL; k++) {
    GtkWidget *window = gtk_window_new();
    GtkWidget *hint = waytator_key_hint_new();
    g_autoptr(GdkPaintable) paintable = NULL;
    g_autoptr(GskRenderNode) node = NULL;
    GtkSnapshot *snapshot;

    waytator_key_hint_set_text(hint, keys[k]);
    gtk_widget_set_halign(hint, GTK_ALIGN_START);
    gtk_widget_set_valign(hint, GTK_ALIGN_START);
    gtk_window_set_child(GTK_WINDOW(window), hint);
    gtk_window_present(GTK_WINDOW(window));
    test_settle();

    paintable = gtk_widget_paintable_new(hint);
    snapshot = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, snapshot, gtk_widget_get_width(hint), gtk_widget_get_height(hint));
    node = gtk_snapshot_free_to_node(snapshot);

    for (guint s = 0; s < G_N_ELEMENTS(scales); s++) {
      for (guint step = 0; step < 4; step++) {
        g_autoptr(GskTransform) place = gsk_transform_scale(gsk_transform_translate(NULL,
                                                                                     &GRAPHENE_POINT_INIT(10.0f, 10.0f + step * 0.3f)),
                                                            scales[s],
                                                            scales[s]);
        g_autoptr(GskRenderNode) alone = gsk_transform_node_new(node, place);
        g_autoptr(GskRenderNode) clipped = gsk_rounded_clip_node_new(alone, &corners);
        g_autoptr(GBytes) expected = test_render(renderer, alone);
        g_autoptr(GBytes) got = test_render(renderer, clipped);

        //a key no font here can draw says nothing
        if (!test_has_ink(expected))
          continue;

        if (!g_bytes_equal(expected, got))
          g_error("\"%s\" at %gx and %.1f px down comes out cut inside the rounded clip", keys[k], scales[s], step * 0.3);
        drawn++;
        if (s == 0 && step == 0)
          g_string_append_printf(compared, " %s", keys[k]);
      }
    }

    gtk_window_destroy(GTK_WINDOW(window));
  }

  g_test_message("%u drawings compared, %s", drawn, compared->str);
  gsk_renderer_unrealize(renderer);
  g_object_unref(renderer);
  if (drawn == 0)
    g_test_skip("no font to draw a key with");
}

static void
test_die_with_us(gpointer user_data)
{
  (void) user_data;

  test_die_with_parent(SIGKILL);
}

//a folder of the test's own for broadwayd's sockets. in TMPDIR, unless that is long enough to make a socket's
//path longer than a Unix socket can have, in /tmp then
static char *
test_make_folder(void)
{
  const gsize longest = sizeof ((struct sockaddr_un *) NULL)->sun_path - 1;
  g_autofree char *folder = g_dir_make_tmp("waytator-key-hint-XXXXXX", NULL);

  if (folder != NULL && strlen(folder) + strlen("/broadway6.socket") <= longest)
    return g_steal_pointer(&folder);
  if (folder != NULL)
    g_rmdir(folder);
  g_free(folder);
  folder = g_strdup("/tmp/waytator-key-hint-XXXXXX");
  return g_mkdtemp(folder) != NULL ? g_steal_pointer(&folder) : NULL;
}

//program, a broadwayd, keeping its sockets in folder and listening on no network port. NULL when it doesn't
//come up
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
main(int   argc,
     char *argv[])
{
  g_autofree char *program = g_find_program_in_path("gtk4-broadwayd");
  g_autofree char *folder = test_make_folder();
  g_autoptr(GSubprocess) broadway = NULL;
  int result;

  g_assert_nonnull(folder);
  //set before anything of GTK or GLib reads them. no portals, accessibility bus or settings from outside
  g_setenv("XDG_RUNTIME_DIR", folder, TRUE);
  g_setenv("GDK_BACKEND", "broadway", TRUE);
  g_setenv("BROADWAY_DISPLAY", ":5", TRUE);
  g_setenv("GDK_DEBUG", "no-portals", TRUE);
  g_setenv("GTK_USE_PORTAL", "0", TRUE);
  g_setenv("ADW_DISABLE_PORTAL", "1", TRUE);
  g_setenv("GTK_A11Y", "none", TRUE);
  g_setenv("GSETTINGS_BACKEND", "memory", TRUE);

  g_test_init(&argc, &argv, NULL);
  broadway = program != NULL ? test_start_broadway(program, folder) : NULL;
  if (program == NULL) {
    g_print("1..0 # SKIP gtk4-broadwayd isn't installed\n");
    result = 77;
  } else if (broadway == NULL || !gtk_init_check()) {
    g_print("Bail out! %s didn't bring up a display with its sockets in %s\n", program, folder);
    result = 1;
  } else {
    //Broadway warns about frame timings, which says nothing about the hint
    g_log_set_always_fatal(G_LOG_FATAL_MASK);
    g_test_add_func("/key-hint/whole-under-rounded-clip", test_whole_under_rounded_clip);
    result = g_test_run();
  }

  if (broadway != NULL) {
    g_subprocess_force_exit(broadway);
    g_subprocess_wait(broadway, NULL, NULL);
  }
  {
    g_autoptr(GDir) dir = g_dir_open(folder, 0, NULL);
    const char *name;

    while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
      g_autofree char *path = g_build_filename(folder, name, NULL);

      g_remove(path);
    }
  }
  g_rmdir(folder);
  return result;
}
