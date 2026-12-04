//what a selection over the frozen screens takes in, on one screen and across several
#include <glib.h>
#include <math.h>

#include "waytator-capture-area.h"

#define EPSILON 1e-6

//a frozen screen whose every pixel says where it is and which screen it is on
static WaytatorCaptureOutput *
waytator_test_output(guint8 id,
                     int    x,
                     int    y,
                     int    width,
                     int    height,
                     int    pixel_width,
                     int    pixel_height)
{
  WaytatorCaptureOutput *output = g_new0(WaytatorCaptureOutput, 1);
  guchar *data;
  int stride;

  output->x = x;
  output->y = y;
  output->width = width;
  output->height = height;
  output->surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, pixel_width, pixel_height);
  data = cairo_image_surface_get_data(output->surface);
  stride = cairo_image_surface_get_stride(output->surface);

  for (int row = 0; row < pixel_height; row++) {
    guint32 *line = (guint32 *) (data + (gsize) row * stride);

    for (int column = 0; column < pixel_width; column++)
      line[column] = ((guint32) (column & 0xff) << 16) | ((guint32) (row & 0xff) << 8) | id;
  }

  cairo_surface_mark_dirty(output->surface);
  return output;
}

static void
waytator_test_output_free(gpointer data)
{
  WaytatorCaptureOutput *output = data;

  cairo_surface_destroy(output->surface);
  g_free(output);
}

static GPtrArray *
waytator_test_outputs(void)
{
  return g_ptr_array_new_with_free_func(waytator_test_output_free);
}

typedef struct {
  int width;
  int height;
  guint32 *pixels;
} WaytatorTestPicture;

static void
waytator_test_picture_clear(WaytatorTestPicture *picture)
{
  g_free(picture->pixels);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(WaytatorTestPicture, waytator_test_picture_clear)

static WaytatorTestPicture
waytator_test_take(GPtrArray                 *outputs,
                   const WaytatorCaptureArea *area)
{
  g_autoptr(GdkTexture) texture = waytator_capture_area_create_texture(outputs, area);
  WaytatorTestPicture picture = {
    gdk_texture_get_width(texture),
    gdk_texture_get_height(texture),
    NULL,
  };

  picture.pixels = g_new(guint32, (gsize) picture.width * picture.height);
  gdk_texture_download(texture, (guchar *) picture.pixels, (gsize) picture.width * 4);
  return picture;
}

static guint32
waytator_test_pixel(const WaytatorTestPicture *picture,
                    int                        x,
                    int                        y)
{
  return picture->pixels[(gsize) y * picture->width + x];
}

//opaque, from the screen given, at that screen's own pixel
static guint32
waytator_test_expected(guint8 id,
                       int    x,
                       int    y)
{
  return 0xff000000u | ((guint32) (x & 0xff) << 16) | ((guint32) (y & 0xff) << 8) | id;
}

static void
test_one_screen_takes_its_own_pixels(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 200, 100, 200, 100));

  //dragged up and to the left, both corners take in the pixel under them
  g_assert_true(waytator_capture_area_from_corners(outputs, 30.0, 40.9, 10.5, 20.2, &area));
  g_assert_cmpint(area.pixel_width, ==, 21);
  g_assert_cmpint(area.pixel_height, ==, 21);
  g_assert_cmpfloat_with_epsilon(area.x, 10.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(area.y, 20.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(area.width, 21.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(area.height, 21.0, EPSILON);

  picture = waytator_test_take(outputs, &area);
  g_assert_cmpint(picture.width, ==, 21);
  g_assert_cmpint(picture.height, ==, 21);
  for (int y = 0; y < picture.height; y++)
    for (int x = 0; x < picture.width; x++)
      g_assert_cmphex(waytator_test_pixel(&picture, x, y), ==, waytator_test_expected(1, 10 + x, 20 + y));
}

//a screen at 1.25 is 1536 logical pixels wide for its 1920 real ones
static void
test_fractional_screen_keeps_its_grid(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 1536, 0, 1536, 864, 1920, 1080));

  //to the bottom right corner and past it, which is the last pixel
  g_assert_true(waytator_capture_area_from_corners(outputs, 1536.0 + 1000.0, 500.0, 5000.0, 2000.0, &area));
  g_assert_cmpint(area.pixel_width, ==, 1920 - 1250);
  g_assert_cmpint(area.pixel_height, ==, 1080 - 625);
  g_assert_cmpfloat_with_epsilon(area.x + area.width, 1536.0 * 2, EPSILON);
  g_assert_cmpfloat_with_epsilon(area.y + area.height, 864.0, EPSILON);

  picture = waytator_test_take(outputs, &area);
  g_assert_cmphex(waytator_test_pixel(&picture, 0, 0), ==, waytator_test_expected(1, 1250, 625));
  g_assert_cmphex(waytator_test_pixel(&picture, picture.width - 1, picture.height - 1),
                  ==,
                  waytator_test_expected(1, 1919, 1079));
}

static void
test_two_screens_side_by_side_are_joined(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 100, 50, 100, 50));
  g_ptr_array_add(outputs, waytator_test_output(2, 100, 0, 100, 50, 100, 50));

  g_assert_true(waytator_capture_area_from_corners(outputs, 90.0, 10.0, 110.0, 20.0, &area));
  g_assert_cmpint(area.pixel_width, ==, 21);
  g_assert_cmpint(area.pixel_height, ==, 11);

  picture = waytator_test_take(outputs, &area);
  for (int y = 0; y < picture.height; y++) {
    for (int x = 0; x < 10; x++)
      g_assert_cmphex(waytator_test_pixel(&picture, x, y), ==, waytator_test_expected(1, 90 + x, 10 + y));
    for (int x = 10; x < picture.width; x++)
      g_assert_cmphex(waytator_test_pixel(&picture, x, y), ==, waytator_test_expected(2, x - 10, 10 + y));
  }
}

//a corner just past a screen's right edge is on the first pixel of the one next to it
static void
test_shared_edge_belongs_to_the_next_screen(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 100, 50, 100, 50));
  g_ptr_array_add(outputs, waytator_test_output(2, 100, 0, 100, 50, 100, 50));

  g_assert_true(waytator_capture_area_from_corners(outputs, 50.0, 0.0, 100.0, 10.0, &area));
  g_assert_cmpint(area.pixel_width, ==, 51);
}

//the sharper screen sets the density, the other one is scaled up to it
static void
test_mixed_scales_take_the_sharpest(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 100, 50, 100, 50));
  g_ptr_array_add(outputs, waytator_test_output(2, 100, 0, 100, 50, 200, 100));

  g_assert_true(waytator_capture_area_from_corners(outputs, 90.0, 10.0, 109.9, 19.9, &area));
  g_assert_cmpint(area.pixel_width, ==, 40);
  g_assert_cmpint(area.pixel_height, ==, 20);
  g_assert_cmpfloat_with_epsilon(area.x, 90.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(area.width, 20.0, EPSILON);

  picture = waytator_test_take(outputs, &area);
  g_assert_cmpint(picture.width, ==, 40);
  g_assert_cmpint(picture.height, ==, 20);
  //the sharp screen pixel for pixel
  for (int y = 0; y < picture.height; y++)
    for (int x = 20; x < picture.width; x++)
      g_assert_cmphex(waytator_test_pixel(&picture, x, y), ==, waytator_test_expected(2, x - 20, 20 + y));
  //the other one opaque and from itself
  for (int y = 0; y < picture.height; y++) {
    for (int x = 0; x < 20; x++) {
      const guint32 pixel = waytator_test_pixel(&picture, x, y);

      g_assert_cmphex(pixel >> 24, ==, 0xff);
      g_assert_cmphex(pixel & 0xff, ==, 1);
    }
  }
}

//a screen at half the picture's density is doubled pixel for pixel, as it looked on screen, rather than smoothed
static void
test_whole_ratio_doubles_pixels(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 100, 50, 100, 50));
  g_ptr_array_add(outputs, waytator_test_output(2, 100, 0, 100, 50, 200, 100));

  g_assert_true(waytator_capture_area_from_corners(outputs, 80.0, 10.0, 109.9, 29.9, &area));
  picture = waytator_test_take(outputs, &area);
  for (int y = 0; y < picture.height; y++)
    for (int x = 0; x < 40; x++)
      g_assert_cmphex(waytator_test_pixel(&picture, x, y), ==, waytator_test_expected(1, 80 + x / 2, 10 + y / 2));
}

//the brake pushed against a screen's far edge stays on that screen, rather than taking in the first pixels of
//the sharper one next to it and making the whole picture at its density
static void
test_brake_stays_on_its_screen(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  WaytatorCaptureArea area;
  const double right = waytator_capture_keep_on_screen(150.0, 100.0);
  const double bottom = waytator_capture_keep_on_screen(80.0, 50.0);

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 100, 50, 100, 50));
  g_ptr_array_add(outputs, waytator_test_output(2, 100, 0, 100, 50, 200, 100));
  g_ptr_array_add(outputs, waytator_test_output(3, 0, 50, 100, 50, 200, 100));

  g_assert_true(waytator_capture_area_from_corners(outputs, 50.0, 10.0, right, bottom, &area));
  g_assert_cmpint(area.pixel_width, ==, 50);
  g_assert_cmpint(area.pixel_height, ==, 40);
  g_assert_cmpfloat_with_epsilon(area.x + area.width, 100.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(area.y + area.height, 50.0, EPSILON);
}

//the size of an area goes on the screen its dragged corner is on, and with the corner in the gap below a shorter
//screen, on the nearest screen the area is on
static void
test_label_follows_the_corner(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 1920, 1200, 1, 1));
  g_ptr_array_add(outputs, waytator_test_output(2, 1920, 0, 1920, 1080, 1, 1));

  g_assert_true(waytator_capture_area_from_corners(outputs, 1000.0, 500.0, 2500.0, 1000.0, &area));
  g_assert_cmpint(waytator_capture_area_label_output(outputs, &area, 2500.0, 1000.0), ==, 1);
  g_assert_cmpint(waytator_capture_area_label_output(outputs, &area, 1000.0, 500.0), ==, 0);

  g_assert_true(waytator_capture_area_from_corners(outputs, 1000.0, 500.0, 2500.0, 1150.0, &area));
  g_assert_cmpint(waytator_capture_area_label_output(outputs, &area, 2500.0, 1150.0), ==, 1);

  g_assert_true(waytator_capture_area_from_corners(outputs, 1000.0, 500.0, 1990.0, 1190.0, &area));
  g_assert_cmpint(waytator_capture_area_label_output(outputs, &area, 1990.0, 1190.0), ==, 0);
}

//screens of different heights leave a part of the desktop that is on neither
static void
test_no_screen_stays_transparent(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 100, 100, 100, 100));
  g_ptr_array_add(outputs, waytator_test_output(2, 100, 0, 100, 50, 100, 50));

  g_assert_true(waytator_capture_area_from_corners(outputs, 50.0, 40.0, 149.0, 59.0, &area));
  g_assert_cmpint(area.pixel_width, ==, 100);
  g_assert_cmpint(area.pixel_height, ==, 20);

  picture = waytator_test_take(outputs, &area);
  g_assert_cmphex(waytator_test_pixel(&picture, 0, 19), ==, waytator_test_expected(1, 50, 59));
  g_assert_cmphex(waytator_test_pixel(&picture, 50, 9), ==, waytator_test_expected(2, 0, 49));
  g_assert_cmphex(waytator_test_pixel(&picture, 50, 10), ==, 0);
  g_assert_cmphex(waytator_test_pixel(&picture, 99, 19), ==, 0);
}

static void
test_nothing_but_a_gap_is_no_area(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 100, 100, 100, 100));
  g_ptr_array_add(outputs, waytator_test_output(2, 100, 0, 100, 50, 100, 50));

  g_assert_false(waytator_capture_area_from_corners(outputs, 150.0, 70.0, 160.0, 80.0, &area));
}

//the whole desktop, from its top left corner, at the sharpest screen's density
static void
test_all_screens_make_one_picture(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_autoptr(GdkTexture) texture = NULL;
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, -100, 20, 100, 50, 100, 50));
  g_ptr_array_add(outputs, waytator_test_output(2, 0, 0, 100, 50, 200, 100));

  texture = waytator_capture_outputs_create_texture(outputs);
  g_assert_nonnull(texture);
  g_assert_cmpint(gdk_texture_get_width(texture), ==, 400);
  g_assert_cmpint(gdk_texture_get_height(texture), ==, 140);

  //the same picture as an area dragged over all of it
  g_assert_true(waytator_capture_area_from_corners(outputs, -100.0, 0.0, 100.0, 70.0, &area));
  picture = waytator_test_take(outputs, &area);
  g_assert_cmpint(picture.width, ==, 400);
  g_assert_cmpint(picture.height, ==, 140);
  g_assert_cmphex(waytator_test_pixel(&picture, 200, 0), ==, waytator_test_expected(2, 0, 0));
  g_assert_cmphex(waytator_test_pixel(&picture, 399, 99), ==, waytator_test_expected(2, 199, 99));
  g_assert_cmphex(waytator_test_pixel(&picture, 0, 0), ==, 0);
  g_assert_cmphex(waytator_test_pixel(&picture, 0, 40) & 0xff0000ffu, ==, 0xff000001u);
}

//a desktop too wide for one picture at the sharpest screen's density, which cairo can't make past 32767 pixels a
//side, comes out at the density that fits, whole
static void
test_too_wide_fits_in_one_picture(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  g_autoptr(GdkTexture) texture = NULL;
  g_auto(WaytatorTestPicture) picture = { 0 };
  WaytatorCaptureArea area;

  g_ptr_array_add(outputs, waytator_test_output(1, 0, 0, 30000, 1, 30000, 1));
  g_ptr_array_add(outputs, waytator_test_output(2, 30000, 0, 10, 1, 20, 2));

  texture = waytator_capture_outputs_create_texture(outputs);
  g_assert_nonnull(texture);
  g_assert_cmpint(gdk_texture_get_width(texture), <=, 32767);
  g_assert_cmpint(gdk_texture_get_width(texture), >=, 32760);

  g_assert_true(waytator_capture_area_from_corners(outputs, 0.0, 0.0, 30010.0, 1.0, &area));
  picture = waytator_test_take(outputs, &area);
  g_assert_cmpint(picture.width, ==, gdk_texture_get_width(texture));
  g_assert_cmphex(waytator_test_pixel(&picture, 0, 0) & 0xff0000ffu, ==, 0xff000001u);
  g_assert_cmphex(waytator_test_pixel(&picture, picture.width - 1, 0) & 0xff0000ffu, ==, 0xff000002u);
}

static void
test_no_screens_make_no_picture(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();

  g_assert_null(waytator_capture_outputs_create_texture(outputs));
}

static void
test_bounds_take_in_every_screen(void)
{
  g_autoptr(GPtrArray) outputs = waytator_test_outputs();
  GdkRectangle bounds;

  g_ptr_array_add(outputs, waytator_test_output(1, -1920, 200, 1920, 1080, 1920, 1080));
  g_ptr_array_add(outputs, waytator_test_output(2, 0, 0, 1280, 800, 2560, 1600));

  waytator_capture_outputs_get_bounds(outputs, &bounds);
  g_assert_cmpint(bounds.x, ==, -1920);
  g_assert_cmpint(bounds.y, ==, 0);
  g_assert_cmpint(bounds.width, ==, 1920 + 1280);
  g_assert_cmpint(bounds.height, ==, 1280);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/capture-area/one-screen", test_one_screen_takes_its_own_pixels);
  g_test_add_func("/capture-area/fractional-screen", test_fractional_screen_keeps_its_grid);
  g_test_add_func("/capture-area/side-by-side", test_two_screens_side_by_side_are_joined);
  g_test_add_func("/capture-area/shared-edge", test_shared_edge_belongs_to_the_next_screen);
  g_test_add_func("/capture-area/mixed-scales", test_mixed_scales_take_the_sharpest);
  g_test_add_func("/capture-area/whole-ratio", test_whole_ratio_doubles_pixels);
  g_test_add_func("/capture-area/brake-stays-on-its-screen", test_brake_stays_on_its_screen);
  g_test_add_func("/capture-area/label-follows-the-corner", test_label_follows_the_corner);
  g_test_add_func("/capture-area/no-screen", test_no_screen_stays_transparent);
  g_test_add_func("/capture-area/gap-only", test_nothing_but_a_gap_is_no_area);
  g_test_add_func("/capture-area/bounds", test_bounds_take_in_every_screen);
  g_test_add_func("/capture-area/all-screens", test_all_screens_make_one_picture);
  g_test_add_func("/capture-area/no-screens", test_no_screens_make_no_picture);
  g_test_add_func("/capture-area/too-wide", test_too_wide_fits_in_one_picture);

  return g_test_run();
}
