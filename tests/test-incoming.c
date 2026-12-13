//what a drop or the clipboard brings in to open, read from a real GTK clipboard on a Broadway display of the
//test's own. a drop is read through the same steps, only its first call differs. skips where gtk4-broadwayd
//isn't installed, and fails where it is but doesn't come up
#include <gio/gunixsocketaddress.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>
#include <sys/un.h>
#include <unistd.h>

#include "waytator-incoming.h"

#include "test-process.h"

typedef struct {
  gboolean          done;
  WaytatorIncoming *incoming;
  GError           *error;
} TestRead;

static void
test_read_done(GObject      *source,
               GAsyncResult *result,
               gpointer      user_data)
{
  TestRead *read = user_data;

  (void) source;

  read->incoming = waytator_incoming_read_finish(result, &read->error);
  read->done = TRUE;
}

//what the clipboard holds once provider is put on it
static TestRead
test_read(GdkContentProvider *provider)
{
  GdkClipboard *clipboard = gdk_display_get_clipboard(gdk_display_get_default());
  const gint64 until = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
  TestRead read = { 0 };

  gdk_clipboard_set_content(clipboard, provider);
  waytator_incoming_read_clipboard_async(clipboard, test_read_done, &read);
  while (!read.done && g_get_monotonic_time() < until)
    g_main_context_iteration(NULL, FALSE);

  g_assert_true(read.done);
  gdk_clipboard_set_content(clipboard, NULL);
  return read;
}

static GdkTexture *
test_texture(void)
{
  static const guchar red[] = { 0xff, 0x00, 0x00, 0xff };
  g_autoptr(GBytes) bytes = g_bytes_new_static(red, sizeof red);

  return gdk_memory_texture_new(1, 1, GDK_MEMORY_R8G8B8A8, bytes, 4);
}

static GdkContentProvider *
test_files(const char *uri)
{
  g_autoptr(GFile) file = g_file_new_for_uri(uri);
  GSList files = { file, NULL };
  GdkFileList *list = gdk_file_list_new_from_list(&files);
  GdkContentProvider *provider = gdk_content_provider_new_typed(GDK_TYPE_FILE_LIST, list);

  g_boxed_free(GDK_TYPE_FILE_LIST, list);
  return provider;
}

static GdkContentProvider *
test_files_and_picture(const char *uri)
{
  g_autoptr(GdkTexture) texture = test_texture();
  GdkContentProvider *providers[] = {
    test_files(uri),
    gdk_content_provider_new_typed(GDK_TYPE_TEXTURE, texture),
  };

  return gdk_content_provider_new_union(providers, G_N_ELEMENTS(providers));
}

static void
assert_file(TestRead   *read,
            const char *uri)
{
  g_autofree char *got = NULL;

  g_assert_no_error(read->error);
  g_assert_nonnull(read->incoming);
  g_assert_null(read->incoming->texture);
  g_assert_cmpuint(g_slist_length(read->incoming->files), ==, 1);
  got = g_file_get_uri(read->incoming->files->data);
  g_assert_cmpstr(got, ==, uri);
}

static void
assert_red_picture(TestRead *read)
{
  guchar pixel[4] = { 0 };

  g_assert_no_error(read->error);
  g_assert_nonnull(read->incoming);
  g_assert_null(read->incoming->files);
  g_assert_nonnull(read->incoming->texture);
  g_assert_cmpint(gdk_texture_get_width(read->incoming->texture), ==, 1);
  g_assert_cmpint(gdk_texture_get_height(read->incoming->texture), ==, 1);
  gdk_texture_download(read->incoming->texture, pixel, 4);
  //downloads come as premultiplied BGRA, opaque red either way
  g_assert_cmpuint(pixel[0], ==, 0x00);
  g_assert_cmpuint(pixel[1], ==, 0x00);
  g_assert_cmpuint(pixel[2], ==, 0xff);
  g_assert_cmpuint(pixel[3], ==, 0xff);
}

static void
test_read_clear(TestRead *read)
{
  waytator_incoming_free(read->incoming);
  g_clear_error(&read->error);
}

//a file copied in a file manager, which may come with a picture of it, opens as the file
static void
test_file_before_picture(void)
{
  g_autoptr(GdkContentProvider) provider = test_files_and_picture("file:///tmp/shot.png");
  TestRead read = test_read(provider);

  assert_file(&read, "file:///tmp/shot.png");
  test_read_clear(&read);
}

//a browser's image comes with its web address, which only the picture can stand in for
static void
test_picture_before_web_address(void)
{
  g_autoptr(GdkContentProvider) provider = test_files_and_picture("https://example.com/shot.png");
  TestRead read = test_read(provider);

  assert_red_picture(&read);
  test_read_clear(&read);
}

//a link dragged out of a browser. opening it would fetch it over the network, holding up the window meanwhile
static void
test_web_address_alone(void)
{
  g_autoptr(GdkContentProvider) provider = test_files("https://example.com/shot.png");
  TestRead read = test_read(provider);

  g_assert_null(read.incoming);
  g_assert_error(read.error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
  test_read_clear(&read);
}

//the files that are here still open when a web address comes along with them
static void
test_web_address_left_out(void)
{
  g_autoptr(GFile) here = g_file_new_for_uri("file:///tmp/shot.png");
  g_autoptr(GFile) web = g_file_new_for_uri("https://example.com/shot.png");
  GSList second = { web, NULL };
  GSList first = { here, &second };
  GdkFileList *list = gdk_file_list_new_from_list(&first);
  g_autoptr(GdkContentProvider) provider = gdk_content_provider_new_typed(GDK_TYPE_FILE_LIST, list);
  TestRead read;

  g_boxed_free(GDK_TYPE_FILE_LIST, list);
  read = test_read(provider);
  assert_file(&read, "file:///tmp/shot.png");
  test_read_clear(&read);
}

static void
test_picture_alone(void)
{
  g_autoptr(GdkTexture) texture = test_texture();
  g_autoptr(GdkContentProvider) provider = gdk_content_provider_new_typed(GDK_TYPE_TEXTURE, texture);
  TestRead read = test_read(provider);

  assert_red_picture(&read);
  test_read_clear(&read);
}

static void
test_text_is_nothing(void)
{
  g_autoptr(GdkContentProvider) provider = gdk_content_provider_new_typed(G_TYPE_STRING, "/tmp/shot.png");
  TestRead read = test_read(provider);

  g_assert_null(read.incoming);
  g_assert_error(read.error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
  test_read_clear(&read);
}

//a drop from another program names only mime types, the drop target has to take those
static void
test_drop_takes_mime_types(void)
{
  g_autoptr(GdkContentFormats) formats = waytator_incoming_formats();

  g_assert_true(gdk_content_formats_contain_mime_type(formats, "text/uri-list"));
  g_assert_true(gdk_content_formats_contain_mime_type(formats, "image/png"));
  g_assert_false(gdk_content_formats_contain_mime_type(formats, "text/plain"));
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
  g_autofree char *folder = g_dir_make_tmp("waytator-incoming-XXXXXX", NULL);

  if (folder != NULL && strlen(folder) + strlen("/broadway6.socket") <= longest)
    return g_steal_pointer(&folder);
  if (folder != NULL)
    g_rmdir(folder);
  g_free(folder);
  folder = g_strdup("/tmp/waytator-incoming-XXXXXX");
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
  g_setenv("GTK_A11Y", "none", TRUE);
  g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
  //web addresses stay plain addresses, without gvfs looking at them
  g_setenv("GIO_USE_VFS", "local", TRUE);

  g_test_init(&argc, &argv, NULL);
  broadway = program != NULL ? test_start_broadway(program, folder) : NULL;
  if (program == NULL) {
    g_print("1..0 # SKIP gtk4-broadwayd isn't installed\n");
    result = 77;
  } else if (broadway == NULL || !gtk_init_check()) {
    g_print("Bail out! %s didn't bring up a display with its sockets in %s\n", program, folder);
    result = 1;
  } else {
    //Broadway warns about frame timings, which says nothing about the clipboard
    g_log_set_always_fatal(G_LOG_FATAL_MASK);
    g_test_add_func("/incoming/file-before-picture", test_file_before_picture);
    g_test_add_func("/incoming/picture-before-web-address", test_picture_before_web_address);
    g_test_add_func("/incoming/web-address-alone", test_web_address_alone);
    g_test_add_func("/incoming/web-address-left-out", test_web_address_left_out);
    g_test_add_func("/incoming/picture-alone", test_picture_alone);
    g_test_add_func("/incoming/text-is-nothing", test_text_is_nothing);
    g_test_add_func("/incoming/drop-takes-mime-types", test_drop_takes_mime_types);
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
