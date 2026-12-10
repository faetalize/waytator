//the Color tool's dials, looks and effects applied to pixels, and the preview drawing what applying them gives. built
//twice: with GSK drawing every step, and with the preview working out posterize and black and white on the CPU as it
//does before GTK 4.20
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
test_stage_one(guint32                   pixel,
               const WaytatorColorStage *stage)
{
  cairo_surface_t *source = test_surface(&pixel, 1, 1);
  cairo_surface_t *result = waytator_color_apply(source, stage);
  const guint32 out = test_pixel(result, 0, 0);

  cairo_surface_destroy(source);
  cairo_surface_destroy(result);
  return out;
}

static guint32
test_edit_one(guint32                  pixel,
              const WaytatorColorEdit *edit)
{
  WaytatorColorStage stage;

  waytator_color_edit_stage(edit, NULL, &stage);
  return test_stage_one(pixel, &stage);
}

static guint32
test_adjust_one(guint32                    pixel,
                const WaytatorColorAdjust *adjust)
{
  WaytatorColorEdit edit;

  waytator_color_edit_init(&edit);
  edit.adjust = *adjust;
  return test_edit_one(pixel, &edit);
}

static guint32
test_effect_one(guint32             pixel,
                WaytatorColorEffect effect)
{
  WaytatorColorEdit edit;

  waytator_color_edit_init(&edit);
  edit.effects[effect] = TRUE;
  return test_edit_one(pixel, &edit);
}

static gboolean
test_is_grey(guint32 pixel)
{
  return test_channel(pixel, 0) == test_channel(pixel, 1) && test_channel(pixel, 1) == test_channel(pixel, 2);
}

//nothing switched on changes nothing, down to the last bit of a half see-through pixel
static void
test_identity(void)
{
  const guint32 pixels[] = { 0xff102030, 0x80402010, 0x00000000, 0x01010000, 0xffffffff };
  WaytatorColorEdit edit;
  WaytatorColorStage stage;
  cairo_surface_t *source = test_surface(pixels, G_N_ELEMENTS(pixels), 1);
  cairo_surface_t *result;

  waytator_color_edit_init(&edit);
  g_assert_true(waytator_color_edit_is_default(&edit));
  waytator_color_edit_stage(&edit, NULL, &stage);
  g_assert_true(waytator_color_stage_is_identity(&stage));

  result = waytator_color_apply(source, &stage);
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

  g_assert_true(test_is_grey(test_adjust_one(red, &grey)));

  //half way round from red is cyan
  out = test_adjust_one(red, &turned);
  g_assert_cmpuint(test_channel(out, 0), <, test_channel(out, 1));
  g_assert_cmpuint(test_channel(out, 0), <, test_channel(out, 2));

  out = test_adjust_one(muted, &stronger);
  g_assert_cmpint((int) test_channel(out, 0) - (int) test_channel(out, 1), >, 0xa0 - 0x60);
}

//a look at no strength is no look, Noir is grey, Sepia brown, and half of Warm sits between none and all of it
static void
test_looks(void)
{
  WaytatorColorEdit edit;
  guint32 full;
  guint32 half;
  guint32 out;

  waytator_color_edit_init(&edit);
  edit.look = WAYTATOR_COLOR_LOOK_VIVID;
  g_assert_false(waytator_color_edit_is_default(&edit));
  edit.strength = 0;
  g_assert_cmphex(test_edit_one(0xff3080c0, &edit), ==, 0xff3080c0);

  edit.strength = 100;
  edit.look = WAYTATOR_COLOR_LOOK_NOIR;
  g_assert_true(test_is_grey(test_edit_one(0xff3080c0, &edit)));

  edit.look = WAYTATOR_COLOR_LOOK_SEPIA;
  out = test_edit_one(0xff808080, &edit);
  g_assert_cmpuint(test_channel(out, 0), >, test_channel(out, 1));
  g_assert_cmpuint(test_channel(out, 1), >, test_channel(out, 2));

  edit.look = WAYTATOR_COLOR_LOOK_WARM;
  full = test_edit_one(0xff808080, &edit);
  edit.strength = 50;
  half = test_edit_one(0xff808080, &edit);
  g_assert_cmpuint(test_channel(half, 0), >, 0x80);
  g_assert_cmpuint(test_channel(half, 0), <, test_channel(full, 0));
}

static void
test_grayscale_and_invert(void)
{
  WaytatorColorEdit edit;
  WaytatorColorStage stage;

  g_assert_true(test_is_grey(test_effect_one(0xff3080c0, WAYTATOR_COLOR_EFFECT_GRAYSCALE)));

  g_assert_cmphex(test_effect_one(0xffff0000, WAYTATOR_COLOR_EFFECT_INVERT), ==, 0xff00ffff);
  //alpha stays, the colour under it is inverted: half see-through red becomes half see-through cyan
  g_assert_cmphex(test_effect_one(0x80800000, WAYTATOR_COLOR_EFFECT_INVERT), ==, 0x80008080);
  //see-through stays see-through, invert's offset doesn't turn it white
  g_assert_cmphex(test_effect_one(0x00000000, WAYTATOR_COLOR_EFFECT_INVERT), ==, 0x00000000);

  //on its own invert is folded into the matrix
  waytator_color_edit_init(&edit);
  edit.effects[WAYTATOR_COLOR_EFFECT_INVERT] = TRUE;
  waytator_color_edit_stage(&edit, NULL, &stage);
  g_assert_false(stage.invert);
}

//two levels leave each channel black or full, the threshold splits greys at the given lightness
static void
test_posterize_and_black_white(void)
{
  WaytatorColorEdit edit;
  WaytatorColorStage stage;
  guint32 out;

  waytator_color_edit_init(&edit);
  edit.effects[WAYTATOR_COLOR_EFFECT_POSTERIZE] = TRUE;
  edit.levels = 2;
  //0x80 is a hair past the middle, so it goes up
  out = test_edit_one(0xff3080c0, &edit);
  g_assert_cmphex(out, ==, 0xff00ffff);
  edit.levels = 3;
  g_assert_cmphex(test_edit_one(0xff3080c0, &edit), ==, 0xff0080ff);

  waytator_color_edit_init(&edit);
  edit.effects[WAYTATOR_COLOR_EFFECT_BLACK_WHITE] = TRUE;
  g_assert_cmphex(test_edit_one(0xff707070, &edit), ==, 0xff000000);
  g_assert_cmphex(test_edit_one(0xff909090, &edit), ==, 0xffffffff);
  edit.threshold = 70;
  g_assert_cmphex(test_edit_one(0xff909090, &edit), ==, 0xff000000);
  //on top of black and white, invert swaps the two
  edit.effects[WAYTATOR_COLOR_EFFECT_INVERT] = TRUE;
  waytator_color_edit_stage(&edit, NULL, &stage);
  g_assert_true(stage.invert);
  g_assert_cmphex(test_edit_one(0xff909090, &edit), ==, 0xffffffff);
}

//a dull picture from 0x40 to 0xc0 is stretched to black and white
static void
test_auto(void)
{
  guint32 pixels[256];
  WaytatorColorMatrix matrix;
  WaytatorColorEdit edit;
  WaytatorColorStage stage;
  cairo_surface_t *source;
  cairo_surface_t *result;

  for (guint i = 0; i < G_N_ELEMENTS(pixels); i++) {
    const guint value = 0x40 + (i * 0x80) / (G_N_ELEMENTS(pixels) - 1);

    pixels[i] = 0xff000000 | value << 16 | value << 8 | value;
  }
  source = test_surface(pixels, 16, 16);
  waytator_color_auto_matrix(source, &matrix);
  waytator_color_edit_init(&edit);
  edit.automatic = TRUE;
  waytator_color_edit_stage(&edit, &matrix, &stage);
  result = waytator_color_apply(source, &stage);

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

  waytator_color_auto_matrix(source, &matrix);
  g_assert_true(waytator_color_matrix_is_identity(&matrix));
  cairo_surface_destroy(source);

  source = test_surface(clear, 2, 2);
  waytator_color_auto_matrix(source, &matrix);
  g_assert_true(waytator_color_matrix_is_identity(&matrix));
  cairo_surface_destroy(source);
}

//the preview of 8×8 pixels drawn by GSK's cairo renderer, which needs no display. FALSE where it can't start
static gboolean
test_preview_draw(const guint32            *pixels,
                  const WaytatorColorStage *stage,
                  guint32                  *drawn)
{
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GError) error = NULL;
  g_autoptr(GBytes) bytes = g_bytes_new(pixels, 64 * sizeof(guint32));
  g_autoptr(GdkTexture) texture = gdk_memory_texture_new(8, 8, GDK_MEMORY_DEFAULT, bytes, 8 * 4);
  g_autoptr(GdkTexture) rendered = NULL;
  g_autoptr(WaytatorColorPreview) preview = waytator_color_preview_new(texture, stage);
  g_autoptr(GskRenderNode) node = NULL;
  GtkSnapshot *snapshot;

  if (!gsk_renderer_realize(renderer, NULL, &error)) {
    g_test_skip(error->message);
    return FALSE;
  }

  snapshot = gtk_snapshot_new();
  gdk_paintable_snapshot(GDK_PAINTABLE(preview), snapshot, 8.0, 8.0);
  node = gtk_snapshot_free_to_node(snapshot);
  rendered = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, 8, 8));
  gdk_texture_download(rendered, (guchar *) drawn, 8 * 4);
  gsk_renderer_unrealize(renderer);
  return TRUE;
}

static void
test_preview_compare(const guint32           *pixels,
                     const WaytatorColorEdit *edit)
{
  WaytatorColorStage stage;
  guint32 drawn[64];
  cairo_surface_t *source;
  cairo_surface_t *applied;

  waytator_color_edit_stage(edit, NULL, &stage);
  if (!test_preview_draw(pixels, &stage, drawn))
    return;

  source = test_surface(pixels, 8, 8);
  applied = waytator_color_apply(source, &stage);
  for (int i = 0; i < 64; i++) {
    const guint32 expected = test_pixel(applied, i % 8, i / 8);

    for (int channel = 0; channel < 3; channel++)
      g_assert_cmpint(ABS((int) test_channel(drawn[i], channel) - (int) test_channel(expected, channel)), <=, 2);
  }

  cairo_surface_destroy(source);
  cairo_surface_destroy(applied);
}

//what the preview draws is what applying gives, so the image doesn't change when Apply is pressed
static void
test_preview_matches_apply(void)
{
  guint32 pixels[64];
  WaytatorColorEdit edit;

  for (guint i = 0; i < G_N_ELEMENTS(pixels); i++)
    pixels[i] = 0xff000000 | (i * 4) << 16 | (255 - i * 3) << 8 | (i * 37 % 256);

  waytator_color_edit_init(&edit);
  edit.adjust = (WaytatorColorAdjust) {
    .brightness = 12.0, .contrast = 30.0, .saturation = -40.0, .temperature = 35.0, .tint = -20.0, .hue = 25.0,
  };
  edit.look = WAYTATOR_COLOR_LOOK_SEPIA;
  edit.strength = 40;
  edit.effects[WAYTATOR_COLOR_EFFECT_INVERT] = TRUE;
  test_preview_compare(pixels, &edit);
}

//the same for the steps that aren't a matrix. each channel keeps clear of where posterize and black and white cut,
//where rounding on the way could tip a pixel either side
static void
test_preview_matches_apply_steps(void)
{
  static const guint values[] = { 0x08, 0x28, 0x48, 0x68, 0x98, 0xb8, 0xd8, 0xf8 };
  guint32 pixels[64];
  guint32 greys[64];
  WaytatorColorEdit edit;

  for (guint i = 0; i < G_N_ELEMENTS(pixels); i++) {
    pixels[i] = 0xff000000 | values[i % 8] << 16 | values[i / 8] << 8 | values[(i * 3) % 8];
    greys[i] = 0xff000000 | values[i % 8] * 0x010101;
  }

  waytator_color_edit_init(&edit);
  edit.effects[WAYTATOR_COLOR_EFFECT_POSTERIZE] = TRUE;
  edit.effects[WAYTATOR_COLOR_EFFECT_INVERT] = TRUE;
  test_preview_compare(pixels, &edit);

  waytator_color_edit_init(&edit);
  edit.effects[WAYTATOR_COLOR_EFFECT_BLACK_WHITE] = TRUE;
  edit.effects[WAYTATOR_COLOR_EFFECT_INVERT] = TRUE;
  test_preview_compare(greys, &edit);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);
  //GSK registers its node types as GTK starts, and newer versions also as the first node is made. GTK 4.18 only does
  //when one of the types is asked for, and GTK isn't started here, with no display to start it on
  g_type_ensure(GSK_TYPE_TEXTURE_NODE);
  g_test_add_func("/color/identity", test_identity);
  g_test_add_func("/color/brightness-and-contrast", test_brightness_and_contrast);
  g_test_add_func("/color/temperature-and-tint", test_temperature_and_tint);
  g_test_add_func("/color/saturation-and-hue", test_saturation_and_hue);
  g_test_add_func("/color/looks", test_looks);
  g_test_add_func("/color/grayscale-and-invert", test_grayscale_and_invert);
  g_test_add_func("/color/posterize-and-black-white", test_posterize_and_black_white);
  g_test_add_func("/color/auto", test_auto);
  g_test_add_func("/color/auto-flat", test_auto_flat);
  g_test_add_func("/color/preview-matches-apply", test_preview_matches_apply);
  g_test_add_func("/color/preview-matches-apply-steps", test_preview_matches_apply_steps);
  return g_test_run();
}
