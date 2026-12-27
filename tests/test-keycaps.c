//key caps drawn for real, offscreen, and measured in pixels
#include <glib.h>
#include <math.h>
#include <pango/pangocairo.h>
#include <string.h>

#include "waytator-keycaps.h"
#include "waytator-stroke.h"

#define CANVAS_WIDTH 900
#define CANVAS_HEIGHT 300
#define MIDDLE_X 450.0
#define MIDDLE_Y 150.0
//big enough that a pixel is little
#define SIZE 60.0

typedef struct {
  double left;
  double top;
  double right;
  double bottom;
} WaytatorTestBox;

static WaytatorStroke *
waytator_test_keys(const char *text,
                   double      size,
                   guint32     rgb,
                   double      alpha)
{
  const GdkRGBA color = { (rgb >> 16) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0, alpha };
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_KEYS, size, &color, NULL, 0);

  waytator_stroke_add_point(stroke, MIDDLE_X, MIDDLE_Y);
  stroke->text = g_strdup(text);
  return stroke;
}

static WaytatorTestBox
waytator_test_box(const WaytatorStroke *stroke)
{
  WaytatorTestBox box;

  g_assert_true(waytator_stroke_get_bounds(stroke, &box.left, &box.top, &box.right, &box.bottom));
  return box;
}

static cairo_surface_t *
waytator_test_render(const WaytatorStroke *stroke)
{
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, CANVAS_WIDTH, CANVAS_HEIGHT);
  cairo_t *cr = cairo_create(surface);

  waytator_stroke_render(cr, stroke, NULL);
  cairo_destroy(cr);
  cairo_surface_flush(surface);
  return surface;
}

static guint32
waytator_test_pixel(cairo_surface_t *surface,
                    int              x,
                    int              y)
{
  return *(const guint32 *) (cairo_image_surface_get_data(surface)
                             + y * cairo_image_surface_get_stride(surface) + x * 4);
}

//0 to 255, by what the eye makes of a color
static int
waytator_test_brightness(guint32 pixel)
{
  return (int) (0.299 * ((pixel >> 16) & 0xff) + 0.587 * ((pixel >> 8) & 0xff) + 0.114 * (pixel & 0xff));
}

//a build sandbox may have no font, and a cap is drawn empty then or with a box for a letter
static gboolean
waytator_test_has_font(void)
{
  PangoContext *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
  g_autoptr(PangoLayout) layout = pango_layout_new(context);
  PangoRectangle ink;

  g_object_unref(context);
  pango_layout_set_text(layout, "CtrlShif", -1);
  pango_layout_get_extents(layout, &ink, NULL);
  if (pango_layout_get_unknown_glyphs_count(layout) == 0 && ink.width > 0)
    return TRUE;

  g_test_skip("no font to draw letters with");
  return FALSE;
}

//the point is the middle of the box, which is what turning and mirroring go by, and all of the ink is in it
static void
test_box_holds_the_ink(void)
{
  const char *const texts[] = {
    "Ctrl+Shift+P", "Ctrl+K S", "Escape", "Left", "Super+Enter", "Ctrl+Plus", "Ctrl+K: Save", "Left Right: jgy",
    //marks that would go on past the plate
    "K: a\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81",
  };

  for (guint i = 0; i < G_N_ELEMENTS(texts); i++) {
    WaytatorStroke *stroke = waytator_test_keys(texts[i], SIZE, 0xffffff, 1.0);
    const WaytatorTestBox box = waytator_test_box(stroke);
    cairo_surface_t *surface = waytator_test_render(stroke);
    WaytatorTestBox ink = { CANVAS_WIDTH, CANVAS_HEIGHT, 0.0, 0.0 };

    g_assert_cmpfloat_with_epsilon((box.left + box.right) / 2.0, MIDDLE_X, 1e-6);
    g_assert_cmpfloat_with_epsilon((box.top + box.bottom) / 2.0, MIDDLE_Y, 1e-6);

    for (int y = 0; y < CANVAS_HEIGHT; y++) {
      for (int x = 0; x < CANVAS_WIDTH; x++) {
        if (waytator_test_pixel(surface, x, y) >> 24 == 0)
          continue;
        ink.left = MIN(ink.left, x);
        ink.top = MIN(ink.top, y);
        ink.right = MAX(ink.right, x + 1);
        ink.bottom = MAX(ink.bottom, y + 1);
      }
    }
    g_assert_cmpfloat_with_epsilon(ink.left, box.left, 1.0);
    g_assert_cmpfloat_with_epsilon(ink.top, box.top, 1.0);
    g_assert_cmpfloat_with_epsilon(ink.right, box.right, 1.0);
    g_assert_cmpfloat_with_epsilon(ink.bottom, box.bottom, 1.0);

    cairo_surface_destroy(surface);
    waytator_stroke_free(stroke);
  }
}

static void
test_size_scales_everything(void)
{
  WaytatorStroke *small = waytator_test_keys("Ctrl+Shift+P", 24.0, 0xffffff, 1.0);
  WaytatorStroke *big = waytator_test_keys("Ctrl+Shift+P", 120.0, 0xffffff, 1.0);
  const WaytatorTestBox small_box = waytator_test_box(small);
  const WaytatorTestBox big_box = waytator_test_box(big);

  g_assert_cmpfloat_with_epsilon((big_box.right - big_box.left) / (small_box.right - small_box.left), 5.0, 1e-6);
  g_assert_cmpfloat_with_epsilon((big_box.bottom - big_box.top) / (small_box.bottom - small_box.top), 5.0, 1e-6);

  waytator_stroke_free(small);
  waytator_stroke_free(big);
}

//the caps on the row through the middle of the letters: where each starts and ends, seen as white with something dark
//either side. returns how many there are
static int
waytator_test_find_caps(cairo_surface_t *surface,
                        double           y,
                        int              starts[8],
                        int              ends[8])
{
  int n = 0;
  gboolean inside = FALSE;

  for (int x = 0; x < CANVAS_WIDTH; x++) {
    const gboolean cap = waytator_test_brightness(waytator_test_pixel(surface, x, (int) y)) > 225;

    if (cap && !inside) {
      g_assert_cmpint(n, <, 8);
      starts[n] = x;
    } else if (!cap && inside) {
      ends[n++] = x;
    }
    inside = cap;
  }

  return n;
}

//just under the upper edge of the caps, over any letters
static double
waytator_test_upper_row(const WaytatorStroke *stroke)
{
  const WaytatorTestBox box = waytator_test_box(stroke);

  for (double y = box.top; y < box.bottom; y += 1.0) {
    cairo_surface_t *surface = waytator_test_render(stroke);
    int starts[8];
    int ends[8];
    const int n = waytator_test_find_caps(surface, y, starts, ends);

    cairo_surface_destroy(surface);
    if (n > 0)
      return y + SIZE * 0.3;
  }

  g_assert_not_reached();
}

//a letter's cap is about as wide as it is tall, a word's as wide as it needs, and what comes after a shortcut is further
//away than what is pressed with it
static void
test_caps_and_gaps(void)
{
  WaytatorStroke *stroke = waytator_test_keys("K+S K", SIZE, 0xffffff, 1.0);
  WaytatorStroke *word = waytator_test_keys("Control Shift", SIZE, 0xffffff, 1.0);
  cairo_surface_t *surface = waytator_test_render(stroke);
  int starts[8];
  int ends[8];

  g_assert_cmpint(waytator_test_find_caps(surface, waytator_test_upper_row(stroke), starts, ends), ==, 3);
  g_assert_cmpint(abs((ends[0] - starts[0]) - (ends[1] - starts[1])), <=, 1);
  g_assert_cmpint(abs((ends[0] - starts[0]) - (ends[2] - starts[2])), <=, 1);
  g_assert_cmpfloat(ends[0] - starts[0], >, SIZE * 1.4);
  g_assert_cmpfloat(ends[0] - starts[0], <, SIZE * 2.0);
  g_assert_cmpfloat(starts[2] - ends[1], >, (starts[1] - ends[0]) + SIZE * 0.1);
  cairo_surface_destroy(surface);

  if (waytator_test_has_font()) {
    int word_starts[8];
    int word_ends[8];

    surface = waytator_test_render(word);
    g_assert_cmpint(waytator_test_find_caps(surface, waytator_test_upper_row(word), word_starts, word_ends), ==, 2);
    g_assert_cmpint(word_ends[0] - word_starts[0], >, (ends[0] - starts[0]) + 20);
    cairo_surface_destroy(surface);
  }

  waytator_stroke_free(word);
  waytator_stroke_free(stroke);
}

//what is on a white cap, by its dark pixels between the cap's sides
static WaytatorTestBox
waytator_test_label(cairo_surface_t *surface,
                    int              start,
                    int              end)
{
  WaytatorTestBox label = { CANVAS_WIDTH, CANVAS_HEIGHT, 0.0, 0.0 };
  const int margin = SIZE * 0.2;

  for (int y = MIDDLE_Y - SIZE * 0.6; y < MIDDLE_Y + SIZE * 0.5; y++) {
    for (int x = start + margin; x < end - margin; x++) {
      if (waytator_test_brightness(waytator_test_pixel(surface, x, y)) > 128)
        continue;
      label.left = MIN(label.left, x);
      label.top = MIN(label.top, y);
      label.right = MAX(label.right, x + 1);
      label.bottom = MAX(label.bottom, y + 1);
    }
  }

  return label;
}

//letters and arrows sit in the middle of their caps, and letters all on one line
static void
test_labels_in_the_middle(void)
{
  WaytatorStroke *stroke = waytator_test_keys("I+H+Up+Left", SIZE, 0xffffff, 1.0);
  cairo_surface_t *surface = waytator_test_render(stroke);
  WaytatorTestBox labels[4];
  int starts[8];
  int ends[8];

  if (!waytator_test_has_font())
    goto out;

  g_assert_cmpint(waytator_test_find_caps(surface, waytator_test_upper_row(stroke), starts, ends), ==, 4);
  for (int i = 0; i < 4; i++) {
    labels[i] = waytator_test_label(surface, starts[i], ends[i]);
    g_test_message("cap %d to %d, label %g to %g, %g to %g", starts[i], ends[i],
                   labels[i].left, labels[i].right, labels[i].top, labels[i].bottom);
    g_assert_cmpfloat(labels[i].right, >, labels[i].left);
    g_assert_cmpfloat_with_epsilon((labels[i].left + labels[i].right) / 2.0, (starts[i] + ends[i]) / 2.0, 1.5);
    //all on one middle, that of the capitals
    g_assert_cmpfloat_with_epsilon((labels[i].top + labels[i].bottom) / 2.0,
                                   (labels[0].top + labels[0].bottom) / 2.0,
                                   1.5);
  }
  g_assert_cmpfloat(labels[0].bottom, ==, labels[1].bottom);
  //an arrow up is taller than wide and one to the left wider than tall
  g_assert_cmpfloat(labels[2].bottom - labels[2].top, >, labels[2].right - labels[2].left);
  g_assert_cmpfloat(labels[3].bottom - labels[3].top, <, labels[3].right - labels[3].left);

out:
  cairo_surface_destroy(surface);
  waytator_stroke_free(stroke);
}

//the white ink to the right of a cap that ends at from
static WaytatorTestBox
waytator_test_what_it_does(cairo_surface_t *surface,
                           int              from)
{
  WaytatorTestBox ink = { CANVAS_WIDTH, CANVAS_HEIGHT, 0.0, 0.0 };

  for (int y = 0; y < CANVAS_HEIGHT; y++) {
    for (int x = from; x < CANVAS_WIDTH; x++) {
      if (waytator_test_brightness(waytator_test_pixel(surface, x, y)) < 160)
        continue;
      ink.left = MIN(ink.left, x);
      ink.top = MIN(ink.top, y);
      ink.right = MAX(ink.right, x + 1);
      ink.bottom = MAX(ink.bottom, y + 1);
    }
  }

  return ink;
}

//what a shortcut does is written beside it on the same plate, on the line its letters stand on, in white whatever the
//color, with room on both sides
static void
test_what_it_does(void)
{
  const guint32 colors[] = { 0xffffff, 0x241f31, 0xe01b24 };
  WaytatorStroke *plain = waytator_test_keys("H", SIZE, 0xffffff, 1.0);
  const WaytatorTestBox plain_box = waytator_test_box(plain);

  if (!waytator_test_has_font())
    goto out;

  for (guint i = 0; i < G_N_ELEMENTS(colors); i++) {
    WaytatorStroke *stroke = waytator_test_keys("H: HOH", SIZE, colors[i], 1.0);
    const WaytatorTestBox box = waytator_test_box(stroke);
    cairo_surface_t *surface = waytator_test_render(stroke);
    //the cap is as far from its end of the plate as without a label
    const int cap_end = box.left + (plain_box.right - plain_box.left) - SIZE * 0.34 + 1;
    const WaytatorTestBox ink = waytator_test_what_it_does(surface, cap_end + 1);

    g_test_message("%06x: plate %g to %g, cap to %d, words %g to %g and %g to %g",
                   colors[i], box.left, box.right, cap_end, ink.left, ink.right, ink.top, ink.bottom);
    g_assert_cmpfloat_with_epsilon(box.bottom - box.top, plain_box.bottom - plain_box.top, 1e-6);
    //three capitals next to each other
    g_assert_cmpfloat(ink.right - ink.left, >, SIZE * 1.8);
    g_assert_cmpfloat(ink.left - cap_end, >, SIZE * 0.5);
    g_assert_cmpfloat(box.right - ink.right, >, SIZE * 0.5);
    g_assert_cmpfloat(box.right - ink.right, <, SIZE * 1.1);
    //in the middle of the H's bar
    g_assert_cmphex(waytator_test_pixel(surface, ink.left + 4, (ink.top + ink.bottom) / 2), ==, 0xffffffff);

    if (colors[i] == 0xffffff) {
      const WaytatorTestBox letter = waytator_test_label(surface, box.left + SIZE * 0.34, cap_end);

      g_assert_cmpfloat_with_epsilon(ink.bottom, letter.bottom, 1.5);
      g_assert_cmpfloat_with_epsilon(ink.top, letter.top, 1.5);
    }

    cairo_surface_destroy(surface);
    waytator_stroke_free(stroke);
  }

  //none leaves the plate as it is
  {
    WaytatorStroke *stroke = waytator_test_keys("H: ", SIZE, 0xffffff, 1.0);
    const WaytatorTestBox box = waytator_test_box(stroke);

    g_assert_cmpfloat(box.left, ==, plain_box.left);
    g_assert_cmpfloat(box.right, ==, plain_box.right);
    waytator_stroke_free(stroke);
  }

out:
  waytator_stroke_free(plain);
}

//it is about all of the shortcuts pressed one after the other, so it is no nearer to the last than they are to each other
static void
test_what_a_sequence_does(void)
{
  WaytatorStroke *stroke = waytator_test_keys("H H: H", SIZE, 0xffffff, 1.0);
  cairo_surface_t *surface = waytator_test_render(stroke);
  int starts[8];
  int ends[8];

  if (waytator_test_has_font()) {
    //through the bar of the H, over the edge of the caps
    g_assert_cmpint(waytator_test_find_caps(surface, waytator_test_upper_row(stroke), starts, ends), ==, 2);
    g_assert_cmpfloat(waytator_test_what_it_does(surface, ends[1] + 2).left - ends[1], >=, starts[1] - ends[0] - 1.0);
  }

  cairo_surface_destroy(surface);
  waytator_stroke_free(stroke);
}

//the caps have the stroke's color and letters that can be read on it
static void
test_letters_stand_out(void)
{
  const struct {
    guint32 color;
    gboolean dark_letters;
  } cases[] = {
    { 0xffffff, TRUE }, { 0x000000, FALSE }, { 0xe01b24, FALSE }, { 0xf6d32d, TRUE },
    { 0x3584e4, FALSE }, { 0x33d17a, TRUE }, { 0x241f31, FALSE }, { 0xff7800, TRUE },
  };

  if (!waytator_test_has_font())
    return;

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    //a letter that covers the middle of its cap
    WaytatorStroke *stroke = waytator_test_keys("I", SIZE, cases[i].color, 1.0);
    cairo_surface_t *surface = waytator_test_render(stroke);
    const guint32 letter = waytator_test_pixel(surface, MIDDLE_X, MIDDLE_Y - 4);
    const guint32 cap = waytator_test_pixel(surface, MIDDLE_X - SIZE * 0.5, MIDDLE_Y - 4);

    g_test_message("%06x: letter %08x cap %08x", cases[i].color, letter, cap);
    g_assert_cmpuint(letter >> 24, ==, 0xff);
    if (cases[i].dark_letters)
      g_assert_cmpint(waytator_test_brightness(letter), <, 60);
    else
      g_assert_cmpint(waytator_test_brightness(letter), >, 240);
    g_assert_cmpint(abs(waytator_test_brightness(letter) - waytator_test_brightness(cap)), >, 90);
    //a little lighter or darker than the color, never another one. black is lifted the most, to have an edge at all
    for (int shift = 0; shift <= 16; shift += 8)
      g_assert_cmpint(abs((int) ((cap >> shift) & 0xff) - (int) ((cases[i].color >> shift) & 0xff)), <=, 64);

    cairo_surface_destroy(surface);
    waytator_stroke_free(stroke);
  }
}

//see-through caps are one picture made see-through: no part shows under another
static void
test_see_through_evenly(void)
{
  WaytatorStroke *solid = waytator_test_keys("Ctrl+P: Print", SIZE, 0x3584e4, 1.0);
  WaytatorStroke *faint = waytator_test_keys("Ctrl+P: Print", SIZE, 0x3584e4, 0.5);
  cairo_surface_t *solid_surface = waytator_test_render(solid);
  cairo_surface_t *faint_surface = waytator_test_render(faint);

  for (int y = 0; y < CANVAS_HEIGHT; y++) {
    for (int x = 0; x < CANVAS_WIDTH; x++) {
      const guint32 whole = waytator_test_pixel(solid_surface, x, y);
      const guint32 half = waytator_test_pixel(faint_surface, x, y);

      for (int shift = 0; shift <= 24; shift += 8)
        g_assert_cmpint(abs((int) ((whole >> shift) & 0xff) - 2 * (int) ((half >> shift) & 0xff)), <=, 3);
    }
  }

  cairo_surface_destroy(solid_surface);
  cairo_surface_destroy(faint_surface);
  waytator_stroke_free(solid);
  waytator_stroke_free(faint);
}

static void
test_nothing_without_keys(void)
{
  const char *const texts[] = { NULL, "", "  ", "\n" };

  for (guint i = 0; i < G_N_ELEMENTS(texts); i++) {
    WaytatorStroke *stroke = waytator_test_keys(texts[i], SIZE, 0xffffff, 1.0);
    cairo_surface_t *surface = waytator_test_render(stroke);
    WaytatorTestBox box;

    g_assert_false(waytator_stroke_get_bounds(stroke, &box.left, &box.top, &box.right, &box.bottom));
    for (int y = 0; y < CANVAS_HEIGHT; y++) {
      for (int x = 0; x < CANVAS_WIDTH; x++)
        g_assert_cmphex(waytator_test_pixel(surface, x, y), ==, 0);
    }

    cairo_surface_destroy(surface);
    waytator_stroke_free(stroke);
  }
}

static const char *const thread_texts[] = { "Ctrl+Shift+P", "Super+Enter", "Up", "Ctrl+K Ctrl+S", "é+Й", "Up: Ж é" };

static gpointer
waytator_test_draw_many(gpointer data)
{
  cairo_surface_t *const *expected = data;
  guint wrong = 0;

  for (int run = 0; run < 40; run++) {
    const guint i = run % G_N_ELEMENTS(thread_texts);
    WaytatorStroke *stroke = waytator_test_keys(thread_texts[i], SIZE, 0xe01b24, 1.0);
    cairo_surface_t *surface = waytator_test_render(stroke);

    wrong += memcmp(cairo_image_surface_get_data(surface),
                    cairo_image_surface_get_data(expected[i]),
                    (gsize) cairo_image_surface_get_stride(surface) * CANVAS_HEIGHT) != 0;
    cairo_surface_destroy(surface);
    waytator_stroke_free(stroke);
  }

  return GUINT_TO_POINTER(wrong);
}

//the preview draws them on a thread of its own while an export does on another
static void
test_any_thread(void)
{
  cairo_surface_t *expected[G_N_ELEMENTS(thread_texts)];
  GThread *threads[4];

  for (guint i = 0; i < G_N_ELEMENTS(thread_texts); i++) {
    WaytatorStroke *stroke = waytator_test_keys(thread_texts[i], SIZE, 0xe01b24, 1.0);

    expected[i] = waytator_test_render(stroke);
    waytator_stroke_free(stroke);
  }

  for (guint i = 0; i < G_N_ELEMENTS(threads); i++)
    threads[i] = g_thread_new("caps", waytator_test_draw_many, expected);
  for (guint i = 0; i < G_N_ELEMENTS(threads); i++)
    g_assert_cmpuint(GPOINTER_TO_UINT(g_thread_join(threads[i])), ==, 0);

  for (guint i = 0; i < G_N_ELEMENTS(expected); i++)
    cairo_surface_destroy(expected[i]);
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/keycaps/box-holds-the-ink", test_box_holds_the_ink);
  g_test_add_func("/keycaps/size-scales-everything", test_size_scales_everything);
  g_test_add_func("/keycaps/caps-and-gaps", test_caps_and_gaps);
  g_test_add_func("/keycaps/labels-in-the-middle", test_labels_in_the_middle);
  g_test_add_func("/keycaps/what-it-does", test_what_it_does);
  g_test_add_func("/keycaps/what-a-sequence-does", test_what_a_sequence_does);
  g_test_add_func("/keycaps/letters-stand-out", test_letters_stand_out);
  g_test_add_func("/keycaps/see-through-evenly", test_see_through_evenly);
  g_test_add_func("/keycaps/nothing-without-keys", test_nothing_without_keys);
  g_test_add_func("/keycaps/any-thread", test_any_thread);
  return g_test_run();
}
