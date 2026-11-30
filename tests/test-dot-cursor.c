//the pen's dot cursor is drawn for the screen's scale, so a scaled screen doesn't stretch it soft
#include <math.h>

#include "waytator-dot-cursor.h"

typedef struct {
  guchar *pixels;
  gsize stride;
  int size;
} Pixels;

static Pixels
download(double scale)
{
  g_autoptr(GdkTexture) texture = waytator_dot_cursor_texture(scale);
  Pixels result;

  g_assert_cmpint(gdk_texture_get_width(texture), ==, gdk_texture_get_height(texture));
  result.size = gdk_texture_get_width(texture);
  result.stride = (gsize) result.size * 4;
  result.pixels = g_malloc(result.stride * result.size);
  gdk_texture_download(texture, result.pixels, result.stride);
  return result;
}

//one channel of the pixel, which is gray or white wherever the dot is opaque
static guchar
channel(const Pixels *pixels,
        int           x,
        int           y)
{
  return pixels->pixels[(gsize) y * pixels->stride + (gsize) x * 4 + 1];
}

static guchar
alpha(const Pixels *pixels,
      int           x,
      int           y)
{
  return pixels->pixels[(gsize) y * pixels->stride + (gsize) x * 4 + 3];
}

static void
check_drawn_at(double scale)
{
  Pixels pixels = download(scale);
  const int centre = pixels.size / 2;
  gboolean ring = FALSE;

  g_test_message("scale %g: %d px", scale, pixels.size);
  //as many device pixels as the screen has for its 11 application pixels
  g_assert_cmpint(pixels.size, ==, (int) ceil(WAYTATOR_DOT_CURSOR_SIZE * scale));
  //gray in the middle, white on the ring, nothing in the corner
  g_assert_cmpint(alpha(&pixels, centre, centre), ==, 255);
  g_assert_cmpint(channel(&pixels, centre, centre), <, 140);
  //somewhere out from the middle, a white ring. at a scale like 1.5 it is a pixel and a half wide, so its smoothed
  //edges blend into the gray and the clear outside
  for (int x = centre; x < pixels.size; x++)
    ring = ring || (alpha(&pixels, x, centre) > 200 && channel(&pixels, x, centre) > 200);
  g_assert_true(ring);
  g_assert_cmpint(alpha(&pixels, 0, 0), ==, 0);
  g_free(pixels.pixels);
}

static void
test_scale_1(void)
{
  check_drawn_at(1.0);
}

static void
test_scale_2(void)
{
  check_drawn_at(2.0);
}

static void
test_fractional_scale(void)
{
  check_drawn_at(1.5);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/dot-cursor/scale-1", test_scale_1);
  g_test_add_func("/dot-cursor/scale-2", test_scale_2);
  g_test_add_func("/dot-cursor/fractional-scale", test_fractional_scale);

  return g_test_run();
}
