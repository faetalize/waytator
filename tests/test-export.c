//saving over a file that is already there: what is left of it when the save works and when it fails
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <string.h>

#include "waytator-export.h"
#include "waytator-stroke.h"

static GdkTexture *
make_texture(int width,
             int height)
{
  const gsize stride = (gsize) width * 4;
  g_autofree guint8 *pixels = g_malloc0(stride * height);
  g_autoptr(GBytes) bytes = NULL;

  for (gsize i = 0; i < stride * height; i += 4) {
    pixels[i] = 0x20;
    pixels[i + 1] = 0x40;
    pixels[i + 2] = 0x80;
    pixels[i + 3] = 0xff;
  }

  bytes = g_bytes_new(pixels, stride * height);
  return gdk_memory_texture_new(width, height, GDK_MEMORY_R8G8B8A8, bytes, stride);
}

static gboolean
save(GdkTexture *texture,
     GFile      *file,
     GError    **error)
{
  WaytatorExportRequest *request;
  g_autoptr(GTask) task = NULL;

  request = waytator_export_request_new(texture,
                                        NULL,
                                        WAYTATOR_EXPORT_SAVE,
                                        file,
                                        NULL,
                                        waytator_stroke_copy,
                                        (GDestroyNotify) waytator_stroke_free,
                                        FALSE,
                                        waytator_stroke_render,
                                        error);
  if (request == NULL)
    return FALSE;

  task = g_task_new(NULL, NULL, NULL, NULL);
  g_task_set_task_data(task, request, (GDestroyNotify) waytator_export_request_free);
  g_task_run_in_thread_sync(task, waytator_export_run_task);
  return g_task_propagate_boolean(task, error);
}

static GFile *
existing_file(const char *dir,
              const char *name)
{
  g_autofree char *path = g_build_filename(dir, name, NULL);

  g_assert_true(g_file_set_contents(path, "original", -1, NULL));
  return g_file_new_for_path(path);
}

//a save that fails, here webp's width limit of 16383, leaves the file that was there as it was
static void
test_failed_save_keeps_file(void)
{
  g_autofree char *dir = g_dir_make_tmp("waytator-export-XXXXXX", NULL);
  g_autoptr(GFile) file = existing_file(dir, "keep.webp");
  g_autoptr(GdkTexture) texture = make_texture(20000, 1);
  g_autoptr(GError) error = NULL;
  g_autofree char *contents = NULL;

  g_assert_false(save(texture, file, &error));
  g_assert_nonnull(error);
  g_assert_true(g_file_load_contents(file, NULL, &contents, NULL, NULL, NULL));
  g_assert_cmpstr(contents, ==, "original");

  g_file_delete(file, NULL, NULL);
  g_rmdir(dir);
}

//a save that works replaces the file with the image
static void
test_save_replaces_file(void)
{
  g_autofree char *dir = g_dir_make_tmp("waytator-export-XXXXXX", NULL);
  g_autoptr(GFile) file = existing_file(dir, "over.png");
  g_autoptr(GdkTexture) texture = make_texture(4, 3);
  g_autoptr(GError) error = NULL;
  g_autofree char *path = g_file_get_path(file);
  g_autoptr(GdkTexture) saved = NULL;

  g_assert_true(save(texture, file, &error));
  g_assert_no_error(error);
  saved = gdk_texture_new_from_filename(path, &error);
  g_assert_no_error(error);
  g_assert_cmpint(gdk_texture_get_width(saved), ==, 4);
  g_assert_cmpint(gdk_texture_get_height(saved), ==, 3);

  g_file_delete(file, NULL, NULL);
  g_rmdir(dir);
}

//an extension waytator can't write is refused, the file would otherwise hold png under that name
static void
test_path_unknown_extension(void)
{
  g_autofree char *problem = waytator_export_save_path_problem("/tmp/shot.avif");

  g_assert_nonnull(problem);
  g_assert_nonnull(strstr(problem, ".avif"));
  g_assert_nonnull(strstr(problem, ".png"));
}

//no extension saves as png, and a dot in a folder's name is not an extension
static void
test_path_without_extension(void)
{
  g_autofree char *bare = waytator_export_save_path_problem("/tmp/shot");
  g_autofree char *folder = waytator_export_save_path_problem("/tmp/v1.2/shot");
  g_autofree char *hidden = waytator_export_save_path_problem("/tmp/.shot");

  g_assert_null(bare);
  g_assert_null(folder);
  g_assert_null(hidden);
}

//png and jpeg can always be written, in any case
static void
test_path_known_extension(void)
{
  g_autofree char *png = waytator_export_save_path_problem("/tmp/shot.PNG");
  g_autofree char *jpg = waytator_export_save_path_problem("/tmp/shot.jpg");
  g_autofree char *jpeg = waytator_export_save_path_problem("/tmp/shot.jpeg");

  g_assert_null(png);
  g_assert_null(jpg);
  g_assert_null(jpeg);
}

//two pixels in cairo's premultiplied layout, opaque red and then the one given
static GdkTexture *
waytator_test_capture(guint32 second)
{
  const guint32 pixels[2] = { 0xffff0000u, second };
  g_autoptr(GBytes) bytes = g_bytes_new(pixels, sizeof pixels);

  return gdk_memory_texture_new(2, 1, GDK_MEMORY_DEFAULT, bytes, sizeof pixels);
}

static GdkPixbuf *
waytator_test_decode_png(GBytes *png)
{
  g_autoptr(GdkPixbufLoader) loader = gdk_pixbuf_loader_new_with_type("png", NULL);
  g_autoptr(GError) error = NULL;

  g_assert_true(gdk_pixbuf_loader_write_bytes(loader, png, &error));
  g_assert_true(gdk_pixbuf_loader_close(loader, &error));
  g_assert_no_error(error);
  return g_object_ref(gdk_pixbuf_loader_get_pixbuf(loader));
}

//screens of different sizes stitched together leave a part on no screen, which stays see-through
static void
test_capture_png_keeps_transparency(void)
{
  g_autoptr(GdkTexture) texture = waytator_test_capture(0x00000000u);
  g_autoptr(GBytes) png = waytator_export_encode_png(texture);
  g_autoptr(GdkPixbuf) pixbuf = waytator_test_decode_png(png);
  const guchar *pixels = gdk_pixbuf_read_pixels(pixbuf);

  g_assert_true(gdk_pixbuf_get_has_alpha(pixbuf));
  g_assert_cmpuint(pixels[0], ==, 0xff);
  g_assert_cmpuint(pixels[3], ==, 0xff);
  g_assert_cmpuint(pixels[7], ==, 0x00);
}

//one that is opaque all over leaves the alpha channel out, which only makes the file bigger
static void
test_capture_png_opaque_has_no_alpha(void)
{
  g_autoptr(GdkTexture) texture = waytator_test_capture(0xff00ff00u);
  g_autoptr(GBytes) png = waytator_export_encode_png(texture);
  g_autoptr(GdkPixbuf) pixbuf = waytator_test_decode_png(png);
  const guchar *pixels = gdk_pixbuf_read_pixels(pixbuf);

  g_assert_false(gdk_pixbuf_get_has_alpha(pixbuf));
  g_assert_cmpuint(pixels[0], ==, 0xff);
  g_assert_cmpuint(pixels[4], ==, 0xff);
}

//the textures made for a copy that are still around, counted by a wrapper the test is linked with
static int copy_textures;

GdkTexture *__real_gdk_memory_texture_new(int width, int height, GdkMemoryFormat format, GBytes *bytes, gsize stride);
GdkTexture *__wrap_gdk_memory_texture_new(int width, int height, GdkMemoryFormat format, GBytes *bytes, gsize stride);

static void
copy_texture_gone(gpointer  data,
                  GObject  *texture)
{
  (void) data;
  (void) texture;
  copy_textures--;
}

GdkTexture *
__wrap_gdk_memory_texture_new(int              width,
                              int              height,
                              GdkMemoryFormat  format,
                              GBytes          *bytes,
                              gsize            stride)
{
  GdkTexture *texture = __real_gdk_memory_texture_new(width, height, format, bytes, stride);

  copy_textures++;
  g_object_weak_ref(G_OBJECT(texture), copy_texture_gone, NULL);
  return texture;
}

//a copy gdk-pixbuf can't encode keeps nothing of the picture around
static void
test_failed_copy_frees_texture(void)
{
  g_autoptr(GdkTexture) texture = make_texture(4, 3);
  g_autoptr(GError) error = NULL;
  g_autoptr(GTask) task = g_task_new(NULL, NULL, NULL, NULL);
  const int before = copy_textures;
  WaytatorExportRequest *request;

  request = waytator_export_request_new(texture,
                                        NULL,
                                        WAYTATOR_EXPORT_COPY,
                                        NULL,
                                        "no-such-format",
                                        waytator_stroke_copy,
                                        (GDestroyNotify) waytator_stroke_free,
                                        FALSE,
                                        waytator_stroke_render,
                                        &error);
  g_assert_no_error(error);
  g_task_set_task_data(task, request, (GDestroyNotify) waytator_export_request_free);
  g_task_run_in_thread_sync(task, waytator_export_run_task);
  g_assert_null(g_task_propagate_pointer(task, &error));
  g_assert_nonnull(error);
  g_assert_cmpint(copy_textures, ==, before);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/export/failed-save-keeps-file", test_failed_save_keeps_file);
  g_test_add_func("/export/save-replaces-file", test_save_replaces_file);
  g_test_add_func("/export/path-unknown-extension", test_path_unknown_extension);
  g_test_add_func("/export/path-without-extension", test_path_without_extension);
  g_test_add_func("/export/path-known-extension", test_path_known_extension);
  g_test_add_func("/export/capture-png-keeps-transparency", test_capture_png_keeps_transparency);
  g_test_add_func("/export/capture-png-opaque-has-no-alpha", test_capture_png_opaque_has_no_alpha);
  g_test_add_func("/export/failed-copy-frees-texture", test_failed_copy_frees_texture);
  return g_test_run();
}
