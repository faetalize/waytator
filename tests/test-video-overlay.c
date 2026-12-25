//objects drawn as pictures to go over a video: that all of their ink is in them and nothing else, by its pixels
#include <gio/gio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "waytator-stroke.h"
#include "waytator-video-overlay.h"

#define EPSILON 1e-6

//every turn with every flip: the quarter turns in the low two bits, then across, then down
#define N_TURNS 16

//the result scaled as asked, from the target's top left corner
static WaytatorVideoPlace
make_place(int                      width,
           int                      height,
           const WaytatorVideoCrop *crop,
           int                      turn,
           double                   scale)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(2);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  WaytatorVideoSegment values = { 0 };
  int output_width;
  int output_height;

  frames->pts[1] = 100000;
  frames->keyframe[0] = TRUE;
  frames->duration = 200000;
  frames->rate_num = 10;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, width, height, FALSE);
  if (crop != NULL)
    waytator_video_edit_set_crop(edit, crop);
  waytator_video_edit_set_rotation(edit, turn & 3);
  values.flip_horizontal = (turn & 4) != 0;
  values.flip_vertical = (turn & 8) != 0;
  waytator_video_edit_set(edit, 0, frames->duration, &values,
                          WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
  state = waytator_video_edit_get_state(edit);
  waytator_video_state_get_output_size(state, &output_width, &output_height);
  return waytator_video_place_new_output(state, waytator_video_state_get_segment(state, 0),
                                         0.0, 0.0, output_width * scale, output_height * scale);
}

static WaytatorStroke *
make_stroke(WaytatorTool tool,
            double       width,
            double       x0,
            double       y0,
            double       x1,
            double       y1)
{
  const GdkRGBA orange = { 1.0, 0.5, 0.0, 0.8 };
  const GdkRGBA blue = { 0.0, 0.0, 1.0, 0.5 };
  WaytatorStroke *stroke = waytator_stroke_new(tool, width, &orange, &blue, 0);

  waytator_stroke_add_point(stroke, x0, y0);
  if (tool != WAYTATOR_TOOL_TEXT && tool != WAYTATOR_TOOL_KEYS)
    waytator_stroke_add_point(stroke, x1, y1);
  return stroke;
}

static WaytatorStroke *
make_text(const char *text,
          double      size,
          double      x,
          double      y)
{
  WaytatorStroke *stroke = make_stroke(WAYTATOR_TOOL_TEXT, size, x, y, 0.0, 0.0);

  stroke->text = g_strdup(text);
  return stroke;
}

static gboolean
has_box(const WaytatorStroke *stroke)
{
  double left;
  double top;
  double right;
  double bottom;

  return waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom) && right - left > 1.0 && bottom - top > 1.0;
}

//a build sandbox may have no font to draw a text with
static gboolean
skip_without_font(void)
{
  g_autoptr(WaytatorStroke) stroke = make_text("Fg", 48.0, 0.0, 0.0);

  if (has_box(stroke))
    return FALSE;

  g_test_skip("no font to draw text with");
  return TRUE;
}

//one of everything that is drawn, in the middle of a 400x300 picture and well inside its edges
static GPtrArray *
make_strokes(void)
{
  GPtrArray *strokes = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_stroke_free);
  const WaytatorTool shapes[] = {
    WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_CIRCLE, WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_ARROW,
  };
  WaytatorStroke *stroke;

  for (guint i = 0; i < G_N_ELEMENTS(shapes); i++)
    g_ptr_array_add(strokes, make_stroke(shapes[i], 7.0, 150.0, 130.0, 231.0, 171.0));

  stroke = make_stroke(WAYTATOR_TOOL_RECTANGLE, 6.0, 150.0, 130.0, 231.0, 171.0);
  stroke->rotation = 0.6;
  g_ptr_array_add(strokes, stroke);

  for (int tool = 0; tool < 2; tool++) {
    stroke = make_stroke(tool == 0 ? WAYTATOR_TOOL_BRUSH : WAYTATOR_TOOL_MARKER, 14.0, 150.0, 130.0, 170.0, 170.0);
    waytator_stroke_add_point(stroke, 200.0, 140.0);
    waytator_stroke_add_point(stroke, 240.0, 165.0);
    g_ptr_array_add(strokes, stroke);
  }

  stroke = make_stroke(WAYTATOR_TOOL_BRUSH, 20.0, 150.0, 130.0, 170.0, 170.0);
  waytator_stroke_add_pressure_point(stroke, 200.0, 140.0, 0.4);
  waytator_stroke_add_pressure_point(stroke, 240.0, 165.0, 0.2);
  g_ptr_array_add(strokes, stroke);

  stroke = make_text("Qjf Ay", 30.0, 150.0, 150.0);
  g_ptr_array_add(strokes, stroke);
  stroke = make_text("Qjf Ay", 30.0, 170.0, 130.0);
  stroke->rotation = 0.5;
  g_ptr_array_add(strokes, stroke);

  //a little beside whole pixels, where rounding could put a letter either way
  stroke = make_stroke(WAYTATOR_TOOL_KEYS, 24.0, 200.1, 150.1, 0.0, 0.0);
  stroke->text = g_strdup("Ctrl+P");
  g_ptr_array_add(strokes, stroke);
  return strokes;
}

static const guint32 *
get_row(cairo_surface_t *surface,
        int              y)
{
  return (const guint32 *) (cairo_image_surface_get_data(surface) + y * cairo_image_surface_get_stride(surface));
}

static guint
get_alpha(cairo_surface_t *surface,
          int              x,
          int              y)
{
  return get_row(surface, y)[x] >> 24;
}

//how far two pixels are apart in the channel they differ most in
static int
get_difference(guint32 first,
               guint32 second)
{
  int difference = 0;

  for (int shift = 0; shift < 32; shift += 8)
    difference = MAX(difference, abs((int) (first >> shift & 0xff) - (int) (second >> shift & 0xff)));
  return difference;
}

//a pixel of the target, nothing where the layer doesn't reach
static guint32
get_layer_pixel(const WaytatorVideoLayer *layer,
                int                       x,
                int                       y)
{
  x -= layer->x;
  y -= layer->y;
  if (x < 0 || y < 0
      || x >= cairo_image_surface_get_width(layer->surface)
      || y >= cairo_image_surface_get_height(layer->surface))
    return 0;
  return get_row(layer->surface, y)[x];
}

//the stroke drawn straight onto a target as big as all of the result
static cairo_surface_t *
draw_whole(const WaytatorStroke     *stroke,
           const WaytatorVideoPlace *place,
           const cairo_matrix_t     *matrix)
{
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                        (int) ceil(place->width), (int) ceil(place->height));
  cairo_t *cr = cairo_create(surface);

  waytator_stroke_unhint_text(cr);
  cairo_set_matrix(cr, matrix);
  waytator_stroke_render(cr, stroke, NULL);
  cairo_destroy(cr);
  cairo_surface_flush(surface);
  return surface;
}

//how many pixels of the target differ visibly
static guint
count_differences(const WaytatorVideoLayer *layer,
                  cairo_surface_t          *whole,
                  int                       tolerance)
{
  const int width = cairo_image_surface_get_width(whole);
  const int height = cairo_image_surface_get_height(whole);
  guint n = 0;

  for (int y = 0; y < height; y++) {
    const guint32 *row = get_row(whole, y);

    for (int x = 0; x < width; x++)
      n += get_difference(get_layer_pixel(layer, x, y), row[x]) > tolerance;
  }
  return n;
}

static void
test_layer_holds_all_ink(void)
{
  const double scales[] = { 0.4, 1.0, 2.5 };
  g_autoptr(GPtrArray) strokes = make_strokes();

  for (guint i = 0; i < strokes->len; i++) {
    const WaytatorStroke *stroke = g_ptr_array_index(strokes, i);

    if (!has_box(stroke)) {
      g_test_message("tool %d draws nothing here", stroke->tool);
      continue;
    }

    for (int turn = 0; turn < N_TURNS; turn++) {
      const WaytatorVideoPlace place = make_place(400, 300, NULL, turn, scales[turn % 3]);
      const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(&place, stroke);
      g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(stroke, &place);
      cairo_surface_t *whole = draw_whole(stroke, &place, &matrix);
      int width;
      int height;

      g_assert_nonnull(layer);
      width = cairo_image_surface_get_width(layer->surface);
      height = cairo_image_surface_get_height(layer->surface);
      g_assert_cmpint(cairo_image_surface_get_format(layer->surface), ==, CAIRO_FORMAT_ARGB32);
      g_assert_false(layer->clipped);
      g_assert_cmpuint(count_differences(layer, whole, 1), ==, 0);

      //no bigger than it has to be, and the ink ends before the layer does
      g_assert_cmpfloat(width * height, <, place.width * place.height / 4.0);
      for (int x = 0; x < width; x++)
        g_assert_cmpuint(get_alpha(layer->surface, x, 0) + get_alpha(layer->surface, x, height - 1), ==, 0);
      for (int y = 0; y < height; y++)
        g_assert_cmpuint(get_alpha(layer->surface, 0, y) + get_alpha(layer->surface, width - 1, y), ==, 0);

      cairo_surface_destroy(whole);
    }
  }
}

//what sticks out of the picture is cut at its edge, and what is left looks as it did
static void
test_layer_ends_at_the_picture(void)
{
  const WaytatorVideoCrop crop = { 100, 80, 120, 80 };
  g_autoptr(GPtrArray) strokes = make_strokes();

  for (guint i = 0; i < strokes->len; i++) {
    const WaytatorStroke *stroke = g_ptr_array_index(strokes, i);

    if (!has_box(stroke))
      continue;

    for (int turn = 0; turn < N_TURNS; turn++) {
      const WaytatorVideoPlace result = make_place(400, 300, &crop, turn, 2.0);
      const WaytatorVideoPlace place = waytator_video_place_to_pixels(&result, 30.0, 17.0, 1.0);
      const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(&result, stroke);
      g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(stroke, &place);
      cairo_surface_t *whole = draw_whole(stroke, &result, &matrix);

      g_assert_nonnull(layer);
      g_assert_true(layer->clipped);
      g_assert_cmpint(layer->x, >=, 30);
      g_assert_cmpint(layer->y, >=, 17);
      g_assert_cmpint(layer->x + cairo_image_surface_get_width(layer->surface), <=, 30 + (int) place.width);
      g_assert_cmpint(layer->y + cairo_image_surface_get_height(layer->surface), <=, 17 + (int) place.height);

      //the picture starts at 0, 0 in the drawing it is compared with
      layer->x -= 30;
      layer->y -= 17;
      g_assert_cmpuint(count_differences(layer, whole, 1), ==, 0);
      cairo_surface_destroy(whole);
    }
  }
}

//a corner of a 4k video shown as big as all of it: cairo has no surface as big as what is drawn over it
static void
test_huge_scale(void)
{
  const WaytatorVideoCrop crop = { 1800, 1000, 160, 90 };
  const WaytatorVideoPlace place = make_place(3840, 2160, &crop, 0, 24.0);
  g_autoptr(WaytatorStroke) filled = make_stroke(WAYTATOR_TOOL_RECTANGLE, 4.0, 1000.0, 500.0, 3000.0, 1500.0);
  g_autoptr(WaytatorStroke) edge = make_stroke(WAYTATOR_TOOL_RECTANGLE, 4.0, 1880.0, 500.0, 3180.0, 1300.0);
  g_autoptr(WaytatorVideoLayer) filled_layer = waytator_video_layer_new(filled, &place);
  g_autoptr(WaytatorVideoLayer) edge_layer = waytator_video_layer_new(edge, &place);

  //only its inside shows, everywhere
  g_assert_nonnull(filled_layer);
  g_assert_true(filled_layer->clipped);
  g_assert_cmpint(filled_layer->x, ==, 0);
  g_assert_cmpint(filled_layer->y, ==, 0);
  g_assert_cmpint(cairo_image_surface_get_width(filled_layer->surface), ==, 3840);
  g_assert_cmpint(cairo_image_surface_get_height(filled_layer->surface), ==, 2160);
  for (int y = 0; y < 2160; y += 2159) {
    for (int x = 0; x < 3840; x += 3839)
      g_assert_cmpint(get_difference(get_layer_pixel(filled_layer, x, y), 0x80000080), <=, 1);
  }

  //its left edge goes down the middle, 4 source pixels wide around 1880, which is 96 on the target around 1920
  g_assert_nonnull(edge_layer);
  g_assert_cmpint(edge_layer->x, >=, 1868);
  g_assert_cmpint(edge_layer->x, <=, 1872);
  g_assert_cmpuint(get_layer_pixel(edge_layer, 1860, 1000), ==, 0);
  g_assert_cmpint(get_layer_pixel(edge_layer, 1920 - 40, 1000) >> 16 & 0xff, ==, 204);
  g_assert_cmpint(get_difference(get_layer_pixel(edge_layer, 1980, 1000), 0x80000080), <=, 1);
}

static void
test_nothing_to_see(void)
{
  const WaytatorVideoCrop crop = { 0, 0, 100, 100 };
  const WaytatorVideoPlace place = make_place(400, 300, &crop, 0, 1.0);
  const WaytatorVideoPlace all = make_place(400, 300, NULL, 0, 1.0);
  const WaytatorVideoPlace no_room = make_place(400, 300, NULL, 0, 0.0);
  g_autoptr(WaytatorStroke) line = make_stroke(WAYTATOR_TOOL_LINE, 8.0, 200.0, 20.0, 250.0, 60.0);
  g_autoptr(WaytatorStroke) blur = make_stroke(WAYTATOR_TOOL_BLUR, 32.0, 10.0, 10.0, 60.0, 60.0);
  g_autoptr(WaytatorStroke) empty = make_text("", 24.0, 20.0, 50.0);
  g_autoptr(WaytatorStroke) wordless = make_stroke(WAYTATOR_TOOL_TEXT, 24.0, 20.0, 50.0, 0.0, 0.0);
  g_autoptr(WaytatorVideoLayer) shown = waytator_video_layer_new(line, &all);

  g_assert_nonnull(shown);
  g_assert_null(waytator_video_layer_new(line, &place));
  g_assert_null(waytator_video_layer_new(line, &no_room));
  g_assert_null(waytator_video_layer_new(blur, &all));
  g_assert_null(waytator_video_layer_new(empty, &all));
  g_assert_null(waytator_video_layer_new(wordless, &all));
}

//the columns of the target with any ink in them
static void
get_ink_columns(const WaytatorVideoLayer *layer,
                int                      *first,
                int                      *last)
{
  const int width = cairo_image_surface_get_width(layer->surface);
  const int height = cairo_image_surface_get_height(layer->surface);

  *first = G_MAXINT;
  *last = -1;
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      if (get_alpha(layer->surface, x, y) < 32)
        continue;
      *first = MIN(*first, layer->x + x);
      *last = MAX(*last, layer->x + x);
    }
  }
}

//a box drawn around a text in a small preview has to fit around it in the file as well
static void
test_text_is_as_wide_at_every_scale(void)
{
  const double scales[] = { 0.35, 0.4, 0.5, 0.75, 1.0, 1.25, 2.0, 3.0 };
  g_autoptr(WaytatorStroke) stroke = make_text("The quick brown fox jumps over the lazy dog", 24.0, 40.0, 100.0);
  double left;
  double top;
  double right;
  double bottom;

  if (skip_without_font())
    return;

  g_assert_true(waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom));
  for (guint i = 0; i < G_N_ELEMENTS(scales); i++) {
    const WaytatorVideoPlace place = make_place(1280, 200, NULL, 0, scales[i]);
    const WaytatorVideoPlace full = make_place(1280, 200, NULL, 0, 4.0);
    g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(stroke, &place);
    g_autoptr(WaytatorVideoLayer) full_layer = waytator_video_layer_new(stroke, &full);
    int first;
    int last;
    int full_first;
    int full_last;

    get_ink_columns(layer, &first, &last);
    get_ink_columns(full_layer, &full_first, &full_last);
    //a pixel of the target either way
    g_assert_cmpfloat_with_epsilon((last + 1 - first) / scales[i], (full_last + 1 - full_first) / 4.0,
                                   1.5 / scales[i] + 0.5);
  }
}

//how far two layers differ, shifted by whole pixels to lie on each other
static guint
count_layer_differences(const WaytatorVideoLayer *first,
                        const WaytatorVideoLayer *second,
                        int                       dx,
                        int                       dy,
                        int                       tolerance)
{
  const int left = MIN(first->x + dx, second->x);
  const int top = MIN(first->y + dy, second->y);
  const int right = MAX(first->x + dx + cairo_image_surface_get_width(first->surface),
                        second->x + cairo_image_surface_get_width(second->surface));
  const int bottom = MAX(first->y + dy + cairo_image_surface_get_height(first->surface),
                         second->y + cairo_image_surface_get_height(second->surface));
  guint n = 0;

  for (int y = top; y < bottom; y++) {
    for (int x = left; x < right; x++)
      n += get_difference(get_layer_pixel(first, x - dx, y - dy), get_layer_pixel(second, x, y)) > tolerance;
  }
  return n;
}

static guint
count_ink(const WaytatorVideoLayer *layer)
{
  const int width = cairo_image_surface_get_width(layer->surface);
  const int height = cairo_image_surface_get_height(layer->surface);
  guint n = 0;

  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++)
      n += get_alpha(layer->surface, x, y) > 100;
  }
  return n;
}

//put at the same spot of the screen, a text looks the same on a video that is turned and mirrored as on a plain one
static void
test_mirrored_text_reads_the_same(void)
{
  const WaytatorVideoPlace plain = make_place(600, 600, NULL, 0, 1.0);
  const char *const texts[] = { "Rag 27", "Ctrl+F" };
  const WaytatorTool tools[] = { WAYTATOR_TOOL_TEXT, WAYTATOR_TOOL_KEYS };

  if (skip_without_font())
    return;

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_autoptr(WaytatorStroke) expected = make_stroke(tools[i], 48.0, 300.0, 300.0, 0.0, 0.0);
    g_autoptr(WaytatorVideoLayer) expected_layer = NULL;
    guint ink;

    expected->text = g_strdup(texts[i]);
    if (!has_box(expected)) {
      g_test_message("tool %d draws nothing here", tools[i]);
      continue;
    }

    expected_layer = waytator_video_layer_new(expected, &plain);
    g_assert_nonnull(expected_layer);
    ink = count_ink(expected_layer);
    g_assert_cmpuint(ink, >, 500);

    for (int turn = 0; turn < N_TURNS; turn++) {
      const WaytatorVideoPlace place = make_place(600, 600, NULL, turn, 1.0);
      g_autoptr(WaytatorStroke) stroke = waytator_stroke_copy(expected);
      g_autoptr(WaytatorVideoLayer) layer = NULL;
      guint n_off;

      stroke->rotation = waytator_video_place_get_upright_rotation(&place);
      waytator_video_place_set_anchor(&place, stroke, 300.0, 300.0);
      layer = waytator_video_layer_new(stroke, &place);
      g_assert_nonnull(layer);
      //edges of letters may fall on pixels a little differently, their shapes don't
      n_off = count_layer_differences(layer, expected_layer, 0, 0, 64);
      g_assert_cmpuint(n_off, <, ink / 50);

      //half a turn and both flips cancel out
      if (turn != 0 && turn != (2 | 4 | 8)) {
        //drawn like everything else it is far off, so the check above does see letters the wrong way round
        cairo_surface_t *wrong = draw_whole(expected, &place, &place.to_target);

        g_assert_cmpuint(count_differences(expected_layer, wrong, 64), >, MAX(n_off * 10, 500));
        cairo_surface_destroy(wrong);
      }
    }
  }
}

//while it is dragged, a drawing shows at an offset, and lets go where the one drawn afresh comes in
static void
test_moved_layer_lands_where_a_fresh_one_would(void)
{
  g_autoptr(GPtrArray) strokes = make_strokes();

  for (guint i = 0; i < strokes->len; i++) {
    const WaytatorStroke *drawn = g_ptr_array_index(strokes, i);

    if (!has_box(drawn))
      continue;

    for (int turn = 0; turn < N_TURNS; turn++) {
      const WaytatorVideoPlace place = make_place(400, 300, NULL, turn, 2.0);
      g_autoptr(WaytatorStroke) moved = waytator_stroke_copy(drawn);
      g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(drawn, &place);
      g_autoptr(WaytatorVideoLayer) fresh = NULL;
      cairo_matrix_t matrix;
      double dx;
      double dy;

      waytator_stroke_move(moved, 13.0, -21.0);
      fresh = waytator_video_layer_new(moved, &place);
      matrix = waytator_video_layer_get_matrix(layer, drawn, moved, &place);

      g_assert_cmpfloat_with_epsilon(matrix.xx, 1.0, EPSILON);
      g_assert_cmpfloat_with_epsilon(matrix.yy, 1.0, EPSILON);
      g_assert_cmpfloat_with_epsilon(matrix.xy, 0.0, EPSILON);
      g_assert_cmpfloat_with_epsilon(matrix.yx, 0.0, EPSILON);
      dx = matrix.x0 - layer->x;
      dy = matrix.y0 - layer->y;
      g_assert_cmpfloat_with_epsilon(fabs(dx), turn % 2 == 0 ? 26.0 : 42.0, EPSILON);
      g_assert_cmpfloat_with_epsilon(fabs(dy), turn % 2 == 0 ? 42.0 : 26.0, EPSILON);
      g_assert_cmpuint(count_layer_differences(layer, fresh, (int) round(dx), (int) round(dy), 2), ==, 0);
    }
  }
}

//any change but a move leaves the old drawing where it was until the new one is there
static void
test_changed_layer_stays(void)
{
  const WaytatorVideoPlace place = make_place(400, 300, NULL, 4, 2.0);
  g_autoptr(WaytatorStroke) drawn = make_stroke(WAYTATOR_TOOL_RECTANGLE, 6.0, 150.0, 130.0, 231.0, 171.0);
  g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(drawn, &place);
  g_autoptr(WaytatorStroke) resized = waytator_stroke_copy(drawn);
  g_autoptr(WaytatorStroke) turned = waytator_stroke_copy(drawn);
  g_autoptr(WaytatorStroke) longer = waytator_stroke_copy(drawn);
  g_autoptr(WaytatorStroke) recolored = waytator_stroke_copy(drawn);
  WaytatorStroke *const changed[] = { resized, turned, longer };
  cairo_matrix_t matrix;

  g_array_index(resized->points, WaytatorPoint, 0).x -= 30.0;
  waytator_stroke_move(turned, 5.0, 5.0);
  turned->rotation = 0.3;
  waytator_stroke_move(longer, 5.0, 5.0);
  waytator_stroke_add_point(longer, 10.0, 10.0);

  for (guint i = 0; i < G_N_ELEMENTS(changed); i++) {
    matrix = waytator_video_layer_get_matrix(layer, drawn, changed[i], &place);
    g_assert_cmpfloat_with_epsilon(matrix.x0, layer->x, EPSILON);
    g_assert_cmpfloat_with_epsilon(matrix.y0, layer->y, EPSILON);
  }

  //another color with a move says enough of where it goes
  waytator_stroke_move(recolored, 10.0, 0.0);
  recolored->r = 0.0;
  matrix = waytator_video_layer_get_matrix(layer, drawn, recolored, &place);
  g_assert_cmpfloat_with_epsilon(matrix.x0, layer->x - 20.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(matrix.y0, layer->y, EPSILON);
}

//a layer from before a resize or a cut to other footage is stretched and mirrored along with the picture
static void
test_layer_follows_the_place(void)
{
  const WaytatorVideoPlace before = make_place(400, 300, NULL, 0, 1.0);
  g_autoptr(WaytatorStroke) arrow = make_stroke(WAYTATOR_TOOL_ARROW, 6.0, 150.0, 130.0, 231.0, 171.0);
  g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(arrow, &before);

  for (int turn = 0; turn < N_TURNS; turn++) {
    const WaytatorVideoPlace after = make_place(400, 300, NULL, turn, 1.7);
    const cairo_matrix_t matrix = waytator_video_layer_get_matrix(layer, arrow, arrow, &after);
    double x = 231.0 - layer->x;
    double y = 171.0 - layer->y;
    double tip_x = 231.0;
    double tip_y = 171.0;

    cairo_matrix_transform_point(&matrix, &x, &y);
    waytator_video_place_point_to_target(&after, &tip_x, &tip_y);
    g_assert_cmpfloat_with_epsilon(x, tip_x, EPSILON);
    g_assert_cmpfloat_with_epsilon(y, tip_y, EPSILON);
  }
}

//the parts of a line under the pen are solid and leave no gap where they meet, so that together at the stroke's
//opacity they look like all of it
static void
test_parts_make_up_the_stroke(void)
{
  const WaytatorVideoPlace place = make_place(400, 300, NULL, 5, 1.5);
  const WaytatorTool tools[] = { WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_MARKER };

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_autoptr(WaytatorStroke) stroke = make_stroke(tools[i], 14.0, 50.0, 60.0, 100.0, 120.0);
    g_autoptr(WaytatorVideoLayer) whole = NULL;
    g_autoptr(WaytatorVideoLayer) first = NULL;
    g_autoptr(WaytatorVideoLayer) second = NULL;
    g_autoptr(WaytatorVideoLayer) dot = NULL;
    guint n_solid = 0;
    guint n_off = 0;

    waytator_stroke_add_point(stroke, 180.0, 90.0);
    waytator_stroke_add_point(stroke, 260.0, 200.0);
    waytator_stroke_add_point(stroke, 330.0, 220.0);
    whole = waytator_video_layer_new(stroke, &place);
    first = waytator_video_layer_new_part(stroke, 0, 3, &place);
    second = waytator_video_layer_new_part(stroke, 2, 3, &place);
    dot = waytator_video_layer_new_part(stroke, 4, 1, &place);
    g_assert_null(waytator_video_layer_new_part(stroke, 2, 0, &place));
    g_assert_nonnull(first);
    g_assert_nonnull(second);
    g_assert_nonnull(dot);
    g_assert_cmpint(cairo_image_surface_get_height(first->surface), <,
                    cairo_image_surface_get_height(whole->surface) * 3 / 4);

    for (int y = 0; y < place.height; y++) {
      for (int x = 0; x < place.width; x++) {
        const guint expected = get_layer_pixel(whole, x, y) >> 24;
        const guint first_alpha = get_layer_pixel(first, x, y) >> 24;
        const guint second_alpha = get_layer_pixel(second, x, y) >> 24;
        const double together = 1.0 - (1.0 - first_alpha / 255.0) * (1.0 - second_alpha / 255.0);

        n_solid += together == 1.0;
        n_off += fabs(together * waytator_stroke_get_opacity(stroke) - expected / 255.0) > 0.12;
      }
    }
    g_assert_cmpuint(n_solid, >, 4000);
    //only on the rim right where they meet, both parts have a bit of the same pixel
    g_assert_cmpuint(n_off, <, 20);
  }
}

static WaytatorVideoObject *
make_line_object(double y)
{
  return waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 10.0, 50.0, y, 350.0, y));
}

static void
test_cache_keeps_a_layer(void)
{
  const WaytatorVideoPlace place = make_place(400, 300, NULL, 0, 1.0);
  const WaytatorVideoPlace again = make_place(400, 300, NULL, 0, 1.0);
  const WaytatorVideoPlace flipped = make_place(400, 300, NULL, 4, 1.0);
  g_autoptr(WaytatorVideoOverlay) overlay = waytator_video_overlay_new(WAYTATOR_VIDEO_OVERLAY_BUDGET);
  g_autoptr(WaytatorVideoObject) object = make_line_object(100.0);
  g_autoptr(WaytatorVideoObject) other = make_line_object(200.0);
  g_autoptr(WaytatorVideoObject) blur = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_BLUR, 32.0, 0, 0, 90, 90));
  g_autoptr(WaytatorVideoLayer) layer = waytator_video_overlay_get(overlay, object, &place);
  g_autoptr(WaytatorVideoLayer) kept = waytator_video_overlay_get(overlay, object, &again);
  g_autoptr(WaytatorVideoLayer) other_layer = waytator_video_overlay_get(overlay, other, &place);
  g_autoptr(WaytatorVideoLayer) flipped_layer = waytator_video_overlay_get(overlay, object, &flipped);
  g_autoptr(WaytatorVideoLayer) still_kept = waytator_video_overlay_get(overlay, object, &place);

  g_assert_nonnull(layer);
  g_assert_true(layer == kept);
  g_assert_true(layer == still_kept);
  g_assert_true(layer != flipped_layer);
  g_assert_cmpuint(get_layer_pixel(layer, 200, 100) >> 24, ==, 204);
  g_assert_cmpuint(get_layer_pixel(layer, 200, 200) >> 24, ==, 0);
  g_assert_cmpuint(get_layer_pixel(other_layer, 200, 200) >> 24, ==, 204);
  g_assert_null(waytator_video_overlay_get(overlay, blur, &place));
  g_assert_null(waytator_video_overlay_get(overlay, blur, &place));
}

//every step of a drag is a new object, and memory hands out the address of the last one again as soon as it is free.
//without holding on to it, the cache would take the new object for the old one and show it where it was
static void
test_cache_never_mistakes_an_object(void)
{
  const WaytatorVideoPlace place = make_place(400, 300, NULL, 0, 1.0);
  g_autoptr(WaytatorVideoOverlay) overlay = waytator_video_overlay_new(WAYTATOR_VIDEO_OVERLAY_BUDGET);

  for (int step = 0; step < 200; step++) {
    const int y = 20 + step;
    WaytatorVideoObject *object = make_line_object(y);
    g_autoptr(WaytatorVideoLayer) layer = waytator_video_overlay_get(overlay, object, &place);

    g_assert_cmpuint(get_layer_pixel(layer, 200, y) >> 24, ==, 204);
    g_assert_cmpuint(get_layer_pixel(layer, 200, y - 8) >> 24, ==, 0);
    g_assert_cmpuint(get_layer_pixel(layer, 200, y + 8) >> 24, ==, 0);
    waytator_video_object_unref(object);
  }
}

static void
test_cache_stays_in_budget(void)
{
  const WaytatorVideoPlace place = make_place(400, 300, NULL, 0, 1.0);
  g_autoptr(WaytatorVideoObject) first = make_line_object(60.0);
  g_autoptr(WaytatorVideoObject) second = make_line_object(120.0);
  g_autoptr(WaytatorVideoObject) third = make_line_object(180.0);
  g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(waytator_video_object_get_stroke(first), &place);
  const gsize size = (gsize) cairo_image_surface_get_stride(layer->surface)
                   * cairo_image_surface_get_height(layer->surface);
  //room for two and a half of them
  g_autoptr(WaytatorVideoOverlay) overlay = waytator_video_overlay_new(size * 5 / 2);
  g_autoptr(WaytatorVideoLayer) first_layer = waytator_video_overlay_get(overlay, first, &place);
  g_autoptr(WaytatorVideoLayer) second_layer = waytator_video_overlay_get(overlay, second, &place);
  g_autoptr(WaytatorVideoLayer) first_again = waytator_video_overlay_get(overlay, first, &place);
  g_autoptr(WaytatorVideoLayer) third_layer = waytator_video_overlay_get(overlay, third, &place);
  g_autoptr(WaytatorVideoLayer) first_kept = waytator_video_overlay_get(overlay, first, &place);
  g_autoptr(WaytatorVideoLayer) third_kept = waytator_video_overlay_get(overlay, third, &place);
  g_autoptr(WaytatorVideoLayer) second_afresh = waytator_video_overlay_get(overlay, second, &place);

  //the second was used longest ago when the third came
  g_assert_true(first_again == first_layer);
  g_assert_true(first_kept == first_layer);
  g_assert_true(third_kept == third_layer);
  g_assert_true(second_afresh != second_layer);
  //the one that had to go is still whoever's took it
  g_assert_cmpuint(get_layer_pixel(second_layer, 200, 120) >> 24, ==, 204);
}

//a layer that is bigger than all there is room for is drawn all the same, just not kept
static void
test_cache_without_room(void)
{
  const WaytatorVideoPlace place = make_place(400, 300, NULL, 0, 1.0);
  g_autoptr(WaytatorVideoOverlay) overlay = waytator_video_overlay_new(100);
  g_autoptr(WaytatorVideoObject) object = make_line_object(60.0);
  g_autoptr(WaytatorVideoLayer) layer = waytator_video_overlay_get(overlay, object, &place);
  g_autoptr(WaytatorVideoLayer) again = waytator_video_overlay_get(overlay, object, &place);

  g_assert_nonnull(layer);
  g_assert_true(layer != again);
  g_assert_cmpuint(get_layer_pixel(layer, 200, 60) >> 24, ==, 204);
}

typedef struct {
  GPtrArray *objects;
  GPtrArray *expected;
  WaytatorVideoPlace places[N_TURNS];
  int start;
  int n_wrong;
} ThreadWork;

//small enough a budget that most of it is drawn again and again, while the other thread does the same
static gpointer
draw_in_thread(gpointer data)
{
  ThreadWork *work = data;
  g_autoptr(WaytatorVideoOverlay) overlay = waytator_video_overlay_new(1024 * 1024);
  const guint n = work->expected->len;

  for (guint i = 0; i < n * 6; i++) {
    const guint index = (work->start + i * 7) % n;
    WaytatorVideoObject *object = g_ptr_array_index(work->objects, index / N_TURNS);
    g_autoptr(WaytatorVideoLayer) layer = waytator_video_overlay_get(overlay, object, &work->places[index % N_TURNS]);
    const WaytatorVideoLayer *expected = g_ptr_array_index(work->expected, index);

    if (layer == NULL || expected == NULL)
      work->n_wrong += layer != expected;
    else
      work->n_wrong += layer->x != expected->x
                    || layer->y != expected->y
                    || count_layer_differences(layer, expected, 0, 0, 0) != 0;
  }
  return NULL;
}

static void
test_two_threads(void)
{
  g_autoptr(GPtrArray) strokes = make_strokes();
  g_autoptr(GPtrArray) objects = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_video_object_unref);
  g_autoptr(GPtrArray) expected = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_video_layer_unref);
  ThreadWork work[2] = {
    { .objects = objects, .expected = expected },
    { .objects = objects, .expected = expected, .start = 3 },
  };
  GThread *threads[2];

  for (int turn = 0; turn < N_TURNS; turn++) {
    work[0].places[turn] = make_place(400, 300, NULL, turn, 1.0);
    work[1].places[turn] = work[0].places[turn];
  }
  for (guint i = 0; i < strokes->len; i++) {
    const WaytatorStroke *stroke = g_ptr_array_index(strokes, i);

    g_ptr_array_add(objects, waytator_video_object_new(waytator_stroke_copy(stroke)));
    for (int turn = 0; turn < N_TURNS; turn++)
      g_ptr_array_add(expected, waytator_video_layer_new(stroke, &work[0].places[turn]));
  }

  for (guint i = 0; i < G_N_ELEMENTS(threads); i++)
    threads[i] = g_thread_new("draw", draw_in_thread, &work[i]);
  for (guint i = 0; i < G_N_ELEMENTS(threads); i++)
    g_thread_join(threads[i]);
  g_assert_cmpint(work[0].n_wrong, ==, 0);
  g_assert_cmpint(work[1].n_wrong, ==, 0);
}

//an object with nothing to show is told from one that couldn't be drawn, which an export has to stop at. a picture wider
//than cairo makes any stands in for running out of memory
static void
test_failure_is_told(void)
{
  const WaytatorVideoPlace place = make_place(400, 300, NULL, 0, 1.0);
  const WaytatorVideoPlace no_room = make_place(400, 300, NULL, 0, 0.0);
  const WaytatorVideoPlace too_wide = make_place(400, 300, NULL, 0, 120.0);
  const double sizes[] = { 0.0, 0.0001, 8.0 };
  g_autoptr(WaytatorVideoOverlay) overlay = waytator_video_overlay_new(WAYTATOR_VIDEO_OVERLAY_BUDGET);
  g_autoptr(WaytatorVideoObject) line = make_line_object(1.0);
  WaytatorVideoLayer *layer = NULL;

  //strokes a click without a drag leaves behind, or a drag straight across
  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    for (int i = 0; i < 24; i++) {
      WaytatorStroke *stroke = make_stroke(tool, sizes[i % 3], 20.0, 50.0, i % 2 ? 90.0 : 20.0, 50.0);
      g_autoptr(WaytatorVideoObject) object = NULL;
      g_autoptr(GError) error = NULL;

      if (tool == WAYTATOR_TOOL_TEXT || tool == WAYTATOR_TOOL_KEYS)
        stroke->text = g_strdup(i % 2 ? "Ctrl+P" : "");
      stroke->rotation = i % 4 < 2 ? 0.0 : 0.5;
      object = waytator_video_object_new(stroke);
      g_assert_true(waytator_video_overlay_draw(overlay, object, i < 12 ? &place : &no_room, &layer, &error));
      g_assert_no_error(error);
      if (i >= 12)
        g_assert_null(layer);
      g_clear_pointer(&layer, waytator_video_layer_unref);
    }
  }

  //it isn't kept as one with nothing to see
  for (int i = 0; i < 2; i++) {
    g_autoptr(GError) error = NULL;

    g_assert_false(waytator_video_overlay_draw(overlay, line, &too_wide, &layer, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_FAILED);
    g_assert_null(layer);
    g_test_expect_message(NULL, G_LOG_LEVEL_WARNING, "Could not draw an annotation*");
    g_assert_null(waytator_video_overlay_get(overlay, line, &too_wide));
    g_test_assert_expected_messages();
  }
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/video-overlay/layer-holds-all-ink", test_layer_holds_all_ink);
  g_test_add_func("/video-overlay/layer-ends-at-the-picture", test_layer_ends_at_the_picture);
  g_test_add_func("/video-overlay/huge-scale", test_huge_scale);
  g_test_add_func("/video-overlay/nothing-to-see", test_nothing_to_see);
  g_test_add_func("/video-overlay/text-is-as-wide-at-every-scale", test_text_is_as_wide_at_every_scale);
  g_test_add_func("/video-overlay/mirrored-text-reads-the-same", test_mirrored_text_reads_the_same);
  g_test_add_func("/video-overlay/moved-layer-lands-where-a-fresh-one-would",
                  test_moved_layer_lands_where_a_fresh_one_would);
  g_test_add_func("/video-overlay/changed-layer-stays", test_changed_layer_stays);
  g_test_add_func("/video-overlay/layer-follows-the-place", test_layer_follows_the_place);
  g_test_add_func("/video-overlay/parts-make-up-the-stroke", test_parts_make_up_the_stroke);
  g_test_add_func("/video-overlay/cache-keeps-a-layer", test_cache_keeps_a_layer);
  g_test_add_func("/video-overlay/cache-never-mistakes-an-object", test_cache_never_mistakes_an_object);
  g_test_add_func("/video-overlay/cache-stays-in-budget", test_cache_stays_in_budget);
  g_test_add_func("/video-overlay/cache-without-room", test_cache_without_room);
  g_test_add_func("/video-overlay/failure-is-told", test_failure_is_told);
  g_test_add_func("/video-overlay/two-threads", test_two_threads);

  return g_test_run();
}
