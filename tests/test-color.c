//the Color tool's sliders and looks, applied to pixels, and the preview drawing what applying them gives
#include <glib.h>
#include <math.h>
#include <string.h>

#include "waytator-color.h"

//a surface of the given ARGB32 pixels, premultiplied as cairo keeps them
static cairo_surface_t *
test_surface(const guint32 *pixels,
             int            width,
             int            height)
{
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  const int stride = cairo_image_surface_get_stride(surface);
  guchar *data = cairo_image_surface_get_data(surface);

  cairo_surface_flush(surface);
  for (int y = 0; y < height; y++)
    memcpy(data + (gsize) y * stride, pixels + (gsize) y * width, width * sizeof(guint32));
  cairo_surface_mark_dirty(surface);
  return surface;
}

static guint32
test_pixel(cairo_surface_t *surface,
           int              x,
           int              y)
{
  cairo_surface_flush(surface);
  return ((guint32 *) (cairo_image_surface_get_data(surface)
                       + (gsize) y * cairo_image_surface_get_stride(surface)))[x];
}

static guint
test_channel(guint32 pixel,
             int     channel)
{
  return (pixel >> (16 - 8 * channel)) & 0xff;
}

static guint32
test_apply_one(guint32                    pixel,
               const WaytatorColorMatrix *matrix)
{
  cairo_surface_t *source = test_surface(&pixel, 1, 1);
  cairo_surface_t *result = waytator_color_apply(source, matrix);
  const guint32 out = test_pixel(result, 0, 0);

  cairo_surface_destroy(source);
  cairo_surface_destroy(result);
  return out;
}

static guint32
test_adjust_one(guint32                    pixel,
                const WaytatorColorAdjust *adjust)
{
  WaytatorColorMatrix matrix;

  waytator_color_adjust_matrix(adjust, &matrix);
  return test_apply_one(pixel, &matrix);
}

//every slider at 0 changes nothing, down to the last bit of a half see-through pixel
static void
test_identity(void)
{
  const WaytatorColorAdjust none = { 0 };
  const guint32 pixels[] = { 0xff102030, 0x80402010, 0x00000000, 0x01010000, 0xffffffff };
  WaytatorColorMatrix matrix;
  cairo_surface_t *source = test_surface(pixels, G_N_ELEMENTS(pixels), 1);
  cairo_surface_t *result;

  g_assert_true(waytator_color_adjust_is_identity(&none));
  waytator_color_adjust_matrix(&none, &matrix);
  g_assert_true(waytator_color_matrix_is_identity(&matrix));

  result = waytator_color_apply(source, &matrix);
  for (guint i = 0; i < G_N_ELEMENTS(pixels); i++)
    g_assert_cmphex(test_pixel(result, i, 0), ==, pixels[i]);

  cairo_surface_destroy(source);
  cairo_surface_destroy(result);
}

static void
test_brightness_and_contrast(void)
{
  const guint32 grey = 0xff808080;
  const WaytatorColorAdjust brighter = { .brightness = 50.0 };
  const WaytatorColorAdjust darker = { .brightness = -50.0 };
  const WaytatorColorAdjust more_contrast = { .contrast = 50.0 };
  const WaytatorColorAdjust no_contrast = { .contrast = -100.0 };
  const guint32 dark = 0xff404040;

  g_assert_cmpuint(test_channel(test_adjust_one(grey, &brighter), 0), >, 0xb0);
  g_assert_cmpuint(test_channel(test_adjust_one(grey, &darker), 0), <, 0x50);
  //contrast spreads about mid grey: dark gets darker, mid grey stays, 0x80 being a hair above the middle
  g_assert_cmpuint(test_channel(test_adjust_one(dark, &more_contrast), 0), <, 0x30);
  g_assert_cmpint(ABS((int) test_channel(test_adjust_one(grey, &more_contrast), 0) - 0x80), <=, 1);
  g_assert_cmpuint(test_channel(test_adjust_one(dark, &no_contrast), 0), >, 0x60);
}

//warmer on grey is redder and less blue, a positive tint less green
static void
test_temperature_and_tint(void)
{
  const guint32 grey = 0xff808080;
  const WaytatorColorAdjust warm = { .temperature = 100.0 };
  const WaytatorColorAdjust cool = { .temperature = -100.0 };
  const WaytatorColorAdjust magenta = { .tint = 100.0 };
  guint32 out;

  out = test_adjust_one(grey, &warm);
  g_assert_cmpuint(test_channel(out, 0), >, 0x90);
  g_assert_cmpuint(test_channel(out, 1), ==, 0x80);
  g_assert_cmpuint(test_channel(out, 2), <, 0x70);

  out = test_adjust_one(grey, &cool);
  g_assert_cmpuint(test_channel(out, 0), <, 0x70);
  g_assert_cmpuint(test_channel(out, 2), >, 0x90);

  out = test_adjust_one(grey, &magenta);
  g_assert_cmpuint(test_channel(out, 1), <, 0x70);
  g_assert_cmpuint(test_channel(out, 0), ==, 0x80);
}

static void
test_saturation_and_hue(void)
{
  const guint32 red = 0xffff0000;
  const WaytatorColorAdjust grey = { .saturation = -100.0 };
  const WaytatorColorAdjust turned = { .hue = 180.0 };
  const WaytatorColorAdjust stronger = { .saturation = 100.0 };
  const guint32 muted = 0xffa06060;
  guint32 out;

  out = test_adjust_one(red, &grey);
  g_assert_cmpuint(test_channel(out, 0), ==, test_channel(out, 1));
  g_assert_cmpuint(test_channel(out, 1), ==, test_channel(out, 2));

  //half way round from red is cyan
  out = test_adjust_one(red, &turned);
  g_assert_cmpuint(test_channel(out, 0), <, test_channel(out, 1));
  g_assert_cmpuint(test_channel(out, 0), <, test_channel(out, 2));

  out = test_adjust_one(muted, &stronger);
  g_assert_cmpint((int) test_channel(out, 0) - (int) test_channel(out, 1), >, 0xa0 - 0x60);
}

static void
test_looks(void)
{
  WaytatorColorMatrix matrix;
  guint32 out;

  waytator_color_look_matrix(WAYTATOR_COLOR_LOOK_GRAYSCALE, NULL, &matrix);
  out = test_apply_one(0xff3080c0, &matrix);
  g_assert_cmpuint(test_channel(out, 0), ==, test_channel(out, 1));
  g_assert_cmpuint(test_channel(out, 1), ==, test_channel(out, 2));

  waytator_color_look_matrix(WAYTATOR_COLOR_LOOK_INVERT, NULL, &matrix);
  g_assert_cmphex(test_apply_one(0xffff0000, &matrix), ==, 0xff00ffff);
  //alpha stays, the colour under it is inverted: half see-through red becomes half see-through cyan
  g_assert_cmphex(test_apply_one(0x80800000, &matrix), ==, 0x80008080);
  //see-through stays see-through, invert's offset doesn't turn it white
  g_assert_cmphex(test_apply_one(0x00000000, &matrix), ==, 0x00000000);

  waytator_color_look_matrix(WAYTATOR_COLOR_LOOK_SEPIA, NULL, &matrix);
  out = test_apply_one(0xff808080, &matrix);
  g_assert_cmpuint(test_channel(out, 0), >, test_channel(out, 1));
  g_assert_cmpuint(test_channel(out, 1), >, test_channel(out, 2));
}

//a dull picture from 0x40 to 0xc0 is stretched to black and white
static void
test_auto(void)
{
  guint32 pixels[256];
  WaytatorColorMatrix matrix;
  cairo_surface_t *source;
  cairo_surface_t *result;

  for (guint i = 0; i < G_N_ELEMENTS(pixels); i++) {
    const guint value = 0x40 + (i * 0x80) / (G_N_ELEMENTS(pixels) - 1);

    pixels[i] = 0xff000000 | value << 16 | value << 8 | value;
  }
  source = test_surface(pixels, 16, 16);
  waytator_color_look_matrix(WAYTATOR_COLOR_LOOK_AUTO, source, &matrix);
  result = waytator_color_apply(source, &matrix);

  g_assert_cmpuint(test_channel(test_pixel(result, 0, 0), 0), <=, 0x02);
  g_assert_cmpuint(test_channel(test_pixel(result, 15, 15), 0), >=, 0xfd);

  cairo_surface_destroy(source);
  cairo_surface_destroy(result);
}

//one flat colour, or nothing but see-through pixels, has no range to stretch and is left alone
static void
test_auto_flat(void)
{
  const guint32 flat[] = { 0xff336699, 0xff336699, 0x00000000, 0x00000000 };
  const guint32 clear[] = { 0, 0, 0, 0 };
  WaytatorColorMatrix matrix;
  cairo_surface_t *source = test_surface(flat, 2, 2);

  waytator_color_look_matrix(WAYTATOR_COLOR_LOOK_AUTO, source, &matrix);
  g_assert_true(waytator_color_matrix_is_identity(&matrix));
  cairo_surface_destroy(source);

  source = test_surface(clear, 2, 2);
  waytator_color_look_matrix(WAYTATOR_COLOR_LOOK_AUTO, source, &matrix);
  g_assert_true(waytator_color_matrix_is_identity(&matrix));
  cairo_surface_destroy(source);
}

//what the preview draws through GSK is what applying gives, so the image doesn't change when Apply is pressed
static void
test_preview_matches_apply(void)
{
  const WaytatorColorAdjust adjust = {
    .brightness = 12.0, .contrast = 30.0, .saturation = -40.0, .temperature = 35.0, .tint = -20.0, .hue = 25.0,
  };
  guint32 pixels[64];
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GError) error = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  g_autoptr(GdkTexture) rendered = NULL;
  g_autoptr(GBytes) bytes = NULL;
  g_autoptr(WaytatorColorPreview) preview = NULL;
  g_autoptr(GskRenderNode) node = NULL;
  GtkSnapshot *snapshot;
  WaytatorColorMatrix matrix;
  cairo_surface_t *source;
  cairo_surface_t *applied;
  guint32 drawn[64];

  for (guint i = 0; i < G_N_ELEMENTS(pixels); i++)
    pixels[i] = 0xff000000 | (i * 4) << 16 | (255 - i * 3) << 8 | (i * 37 % 256);

  //the cairo renderer draws on the CPU and needs no display
  if (!gsk_renderer_realize(renderer, NULL, &error)) {
    g_test_skip(error->message);
    return;
  }

  bytes = g_bytes_new(pixels, sizeof pixels);
  texture = gdk_memory_texture_new(8, 8, GDK_MEMORY_DEFAULT, bytes, 8 * 4);
  waytator_color_adjust_matrix(&adjust, &matrix);
  preview = waytator_color_preview_new(texture, &matrix);

  snapshot = gtk_snapshot_new();
  gdk_paintable_snapshot(GDK_PAINTABLE(preview), snapshot, 8.0, 8.0);
  node = gtk_snapshot_free_to_node(snapshot);
  rendered = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, 8, 8));
  gdk_texture_download(rendered, (guchar *) drawn, 8 * 4);
  gsk_renderer_unrealize(renderer);

  source = test_surface(pixels, 8, 8);
  applied = waytator_color_apply(source, &matrix);
  for (int i = 0; i < 64; i++) {
    const guint32 expected = test_pixel(applied, i % 8, i / 8);

    for (int channel = 0; channel < 3; channel++)
      g_assert_cmpint(ABS((int) test_channel(drawn[i], channel) - (int) test_channel(expected, channel)), <=, 2);
  }

  cairo_surface_destroy(source);
  cairo_surface_destroy(applied);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/color/identity", test_identity);
  g_test_add_func("/color/brightness-and-contrast", test_brightness_and_contrast);
  g_test_add_func("/color/temperature-and-tint", test_temperature_and_tint);
  g_test_add_func("/color/saturation-and-hue", test_saturation_and_hue);
  g_test_add_func("/color/looks", test_looks);
  g_test_add_func("/color/auto", test_auto);
  g_test_add_func("/color/auto-flat", test_auto_flat);
  g_test_add_func("/color/preview-matches-apply", test_preview_matches_apply);
  return g_test_run();
}
