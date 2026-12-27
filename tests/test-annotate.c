//what the tools of the image editor and of the video editor have in common, with no window
#include "waytator-annotate.h"

#include <math.h>

#include "waytator-stroke.h"

#define SCREEN_WIDTH 400
#define SCREEN_HEIGHT 300
#define EPSILON 1e-6

static WaytatorStroke *
waytator_test_stroke(WaytatorTool tool,
                     double       x0,
                     double       y0,
                     double       x1,
                     double       y1)
{
  const GdkRGBA red = { 1.0, 0.0, 0.0, 1.0 };
  WaytatorStroke *stroke = waytator_stroke_new(tool, 4.0, &red, NULL, 0);

  waytator_stroke_add_point(stroke, x0, y0);
  waytator_stroke_add_point(stroke, x1, y1);
  return stroke;
}

static void
waytator_test_assert_area(const WaytatorSelectArea *area,
                          double                    left,
                          double                    top,
                          double                    right,
                          double                    bottom)
{
  g_assert_cmpfloat_with_epsilon(area->left, left, EPSILON);
  g_assert_cmpfloat_with_epsilon(area->top, top, EPSILON);
  g_assert_cmpfloat_with_epsilon(area->right, right, EPSILON);
  g_assert_cmpfloat_with_epsilon(area->bottom, bottom, EPSILON);
}

//premultiplied, four bytes to a pixel, nothing drawn on it yet
static cairo_surface_t *
waytator_test_screen(int width,
                     int height)
{
  return cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
}

static guint32
waytator_test_pixel(cairo_surface_t *surface,
                    int              x,
                    int              y)
{
  const guchar *data;

  cairo_surface_flush(surface);
  data = cairo_image_surface_get_data(surface);
  g_assert_cmpint(x, >=, 0);
  g_assert_cmpint(y, >=, 0);
  g_assert_cmpint(x, <, cairo_image_surface_get_width(surface));
  g_assert_cmpint(y, <, cairo_image_surface_get_height(surface));
  return *(const guint32 *) (const void *) (data + y * cairo_image_surface_get_stride(surface) + x * 4);
}

static guint
waytator_test_difference(guint32 first,
                         guint32 second)
{
  guint most = 0;

  for (int shift = 0; shift < 32; shift += 8)
    most = MAX(most, (guint) abs((int) ((first >> shift) & 0xff) - (int) ((second >> shift) & 0xff)));
  return most;
}

//a size looks the same on every video, whichever way round its picture is
static void
test_size_scale(void)
{
  g_assert_cmpfloat(waytator_annotate_get_size_scale(1920, 1080), ==, 1.0);
  g_assert_cmpfloat(waytator_annotate_get_size_scale(3840, 2160), ==, 2.0);
  g_assert_cmpfloat(waytator_annotate_get_size_scale(540, 960), ==, 0.5);
}

//each tool has the size controls that suit it, and never the presets together with the spinner
static void
test_sizes(void)
{
  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    const gboolean is_text = tool == WAYTATOR_TOOL_TEXT || tool == WAYTATOR_TOOL_KEYS;
    const gboolean draws = !waytator_tool_is_non_drawing(tool);

    g_assert_cmpint(waytator_annotate_has_size(tool), ==, draws);
    g_assert_cmpint(waytator_annotate_has_text_size(tool), ==, is_text);
    g_assert_cmpint(waytator_annotate_has_size_presets(tool), ==, draws && !is_text);
    if (!draws)
      continue;

    g_assert_cmpfloat(waytator_annotate_clamp_size(tool, 0.0), ==, is_text ? 8.0 : 1.0);
    g_assert_cmpfloat(waytator_annotate_clamp_size(tool, 31.6), ==, 32.0);
    g_assert_cmpfloat(waytator_annotate_clamp_size(tool, 1000.0), ==, is_text ? 200.0 : 100.0);
    //what a tool starts with is a size it can have
    g_assert_cmpfloat(waytator_annotate_clamp_size(tool, waytator_tool_width(tool)), ==, waytator_tool_width(tool));
    if (is_text)
      continue;

    for (guint i = 0; i < WAYTATOR_N_SIZE_PRESETS; i++) {
      const double preset = waytator_annotate_get_size_preset(tool, i);

      g_assert_cmpfloat(waytator_annotate_clamp_size(tool, preset), ==, preset);
      if (i > 0)
        g_assert_cmpfloat(preset, >, waytator_annotate_get_size_preset(tool, i - 1));
    }
  }

  g_assert_cmpfloat(waytator_annotate_get_size_preset(WAYTATOR_TOOL_BRUSH, 1), ==, 14.0);
  g_assert_cmpfloat(waytator_annotate_get_size_preset(WAYTATOR_TOOL_MARKER, 1), ==, 24.0);
  g_assert_cmpfloat(waytator_annotate_get_size_preset(WAYTATOR_TOOL_ERASER, 1), ==, 28.0);
  g_assert_cmpfloat(waytator_annotate_get_size_preset(WAYTATOR_TOOL_BLUR, 1), ==, 32.0);
}

//no two tools look alike
static void
test_icons(void)
{
  g_autoptr(GHashTable) names = g_hash_table_new(g_str_hash, g_str_equal);

  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++)
    g_assert_true(g_hash_table_add(names, (gpointer) waytator_annotate_get_icon_name(tool)));
}

static void
test_snap_end(void)
{
  double x = 90.0;
  double y = 14.0;

  //nearly level, so it becomes level and keeps its length
  waytator_annotate_snap_end(WAYTATOR_TOOL_LINE, 10.0, 10.0, &x, &y);
  g_assert_cmpfloat_with_epsilon(x, 10.0 + hypot(80.0, 4.0), EPSILON);
  g_assert_cmpfloat_with_epsilon(y, 10.0, EPSILON);

  //up and to the left, a little off the diagonal
  x = -40.0;
  y = -30.0;
  waytator_annotate_snap_end(WAYTATOR_TOOL_ARROW, 0.0, 0.0, &x, &y);
  g_assert_cmpfloat_with_epsilon(x, -50.0 / sqrt(2.0), EPSILON);
  g_assert_cmpfloat_with_epsilon(y, -50.0 / sqrt(2.0), EPSILON);

  //as wide as it is tall, towards where the pointer is
  x = -20.0;
  y = 40.0;
  waytator_annotate_snap_end(WAYTATOR_TOOL_RECTANGLE, 10.0, 10.0, &x, &y);
  g_assert_cmpfloat(x, ==, -20.0);
  g_assert_cmpfloat(y, ==, 40.0);
  x = 15.0;
  y = -40.0;
  waytator_annotate_snap_end(WAYTATOR_TOOL_CIRCLE, 10.0, 10.0, &x, &y);
  g_assert_cmpfloat(x, ==, 60.0);
  g_assert_cmpfloat(y, ==, -40.0);

  //where it starts there is no direction yet, and other tools go wherever they like
  x = y = 10.0;
  waytator_annotate_snap_end(WAYTATOR_TOOL_LINE, 10.0, 10.0, &x, &y);
  g_assert_cmpfloat(x, ==, 10.0);
  g_assert_cmpfloat(y, ==, 10.0);
  x = 90.0;
  y = 14.0;
  waytator_annotate_snap_end(WAYTATOR_TOOL_BRUSH, 10.0, 10.0, &x, &y);
  waytator_annotate_snap_end(WAYTATOR_TOOL_BLUR, 10.0, 10.0, &x, &y);
  g_assert_cmpfloat(x, ==, 90.0);
  g_assert_cmpfloat(y, ==, 14.0);
}

static void
test_cursors(void)
{
  g_assert_null(waytator_annotate_get_cursor_name(WAYTATOR_HANDLE_NONE, FALSE));
  g_assert_cmpstr(waytator_annotate_get_cursor_name(WAYTATOR_HANDLE_MOVE, FALSE), ==, "move");
  g_assert_cmpstr(waytator_annotate_get_cursor_name(WAYTATOR_HANDLE_MOVE, TRUE), ==, "move");
  g_assert_cmpstr(waytator_annotate_get_cursor_name(WAYTATOR_HANDLE_ROTATE, FALSE), ==, "grab");
  g_assert_cmpstr(waytator_annotate_get_cursor_name(WAYTATOR_HANDLE_ROTATE, TRUE), ==, "grabbing");
  g_assert_cmpstr(waytator_annotate_get_cursor_name(WAYTATOR_HANDLE_TOP_LEFT, FALSE), ==, "crosshair");
}

//a handle is as big and as far away on screen however large the picture is shown, and a finger reaches further
static void
test_metrics(void)
{
  const WaytatorSelectMetrics full = waytator_annotate_get_metrics(1.0, FALSE);
  const WaytatorSelectMetrics small = waytator_annotate_get_metrics(0.25, FALSE);
  const WaytatorSelectMetrics finger = waytator_annotate_get_metrics(1.0, TRUE);

  g_assert_cmpfloat(full.padding, ==, 6.0);
  g_assert_cmpfloat(full.knob_distance, ==, 26.0);
  g_assert_cmpfloat(full.reach, ==, 10.0);
  g_assert_cmpfloat(small.padding, ==, 24.0);
  g_assert_cmpfloat(small.knob_distance, ==, 104.0);
  g_assert_cmpfloat(small.reach, ==, 40.0);
  g_assert_cmpfloat(finger.padding, ==, full.padding);
  g_assert_cmpfloat(finger.reach, ==, 22.0);
}

static void
test_unchanged(void)
{
  g_autoptr(WaytatorStroke) original = waytator_test_stroke(WAYTATOR_TOOL_RECTANGLE, 10.0, 10.0, 60.0, 40.0);
  g_autoptr(WaytatorStroke) stroke = waytator_stroke_copy(original);

  g_assert_true(waytator_annotate_is_unchanged(stroke, original));
  waytator_select_drag(stroke, original, WAYTATOR_HANDLE_MOVE, 0.0, 0.0, 0.5, 0.0, FALSE, 1.0);
  g_assert_false(waytator_annotate_is_unchanged(stroke, original));
  waytator_select_drag(stroke, original, WAYTATOR_HANDLE_ROTATE, 35.0, 0.0, 40.0, 0.0, FALSE, 1.0);
  g_assert_false(waytator_annotate_is_unchanged(stroke, original));
  waytator_select_drag(stroke, original, WAYTATOR_HANDLE_MOVE, 5.0, 5.0, 5.0, 5.0, FALSE, 1.0);
  g_assert_true(waytator_annotate_is_unchanged(stroke, original));
  stroke->width = 5.0;
  g_assert_false(waytator_annotate_is_unchanged(stroke, original));
}

//the reach of the box, the knob above it and what the knob sticks out, worked out by hand. the stroke is 40 by 20 with
//a line 4 wide, shown twice as large, so its box is 6 + 4 / 2 * 2 = 10 off its points on screen
static void
test_selection_area(void)
{
  g_autoptr(WaytatorStroke) stroke = waytator_test_stroke(WAYTATOR_TOOL_RECTANGLE, 50.0, 60.0, 90.0, 80.0);
  cairo_matrix_t matrix;
  WaytatorSelectArea area;

  cairo_matrix_init(&matrix, 2.0, 0.0, 0.0, 2.0, 7.0, 3.0);
  g_assert_true(waytator_annotate_get_selection_area(stroke, &matrix, &area));
  waytator_test_assert_area(&area, 107.0 - 17.0, 123.0 - 36.0 - 7.0, 187.0 + 17.0, 163.0 + 17.0);

  //a quarter turn clockwise puts the top of the box on the right
  cairo_matrix_init(&matrix, 0.0, 2.0, -2.0, 0.0, 300.0, 0.0);
  g_assert_true(waytator_annotate_get_selection_area(stroke, &matrix, &area));
  waytator_test_assert_area(&area, 140.0 - 17.0, 100.0 - 17.0, 180.0 + 36.0 + 7.0, 180.0 + 17.0);

  //mirrored top to bottom the knob is below
  cairo_matrix_init(&matrix, 2.0, 0.0, 0.0, -2.0, 0.0, 300.0);
  g_assert_true(waytator_annotate_get_selection_area(stroke, &matrix, &area));
  waytator_test_assert_area(&area, 100.0 - 17.0, 140.0 - 17.0, 180.0 + 17.0, 180.0 + 36.0 + 7.0);

  //turned with the stroke and back with the picture, it is straight again
  stroke->rotation = G_PI / 2.0;
  cairo_matrix_init(&matrix, 0.0, -2.0, 2.0, 0.0, 0.0, 300.0);
  g_assert_true(waytator_annotate_get_selection_area(stroke, &matrix, &area));
  waytator_test_assert_area(&area, 100.0 - 17.0, 140.0 - 36.0 - 7.0, 180.0 + 17.0, 180.0 + 17.0);

  //nothing to put a box around, and nowhere to put it
  cairo_matrix_init(&matrix, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
  g_assert_false(waytator_annotate_get_selection_area(stroke, &matrix, &area));
  cairo_matrix_init_identity(&matrix);
  g_array_set_size(stroke->points, 0);
  g_assert_false(waytator_annotate_get_selection_area(stroke, &matrix, &area));
}

//what the drawing covers is what the area says, give or take the edge of a line
static void
waytator_test_assert_covers(cairo_surface_t          *surface,
                            const WaytatorSelectArea *area,
                            double                    slack)
{
  int left = G_MAXINT;
  int top = G_MAXINT;
  int right = -1;
  int bottom = -1;

  for (int y = 0; y < cairo_image_surface_get_height(surface); y++) {
    for (int x = 0; x < cairo_image_surface_get_width(surface); x++) {
      if (waytator_test_pixel(surface, x, y) >> 24 == 0)
        continue;
      left = MIN(left, x);
      top = MIN(top, y);
      right = MAX(right, x + 1);
      bottom = MAX(bottom, y + 1);
    }
  }

  g_assert_cmpfloat_with_epsilon(left, area->left, slack);
  g_assert_cmpfloat_with_epsilon(top, area->top, slack);
  g_assert_cmpfloat_with_epsilon(right, area->right, slack);
  g_assert_cmpfloat_with_epsilon(bottom, area->bottom, slack);
}

//the four quarter turns, each as it is and mirrored, of a picture that fills the screen. x and y are of the screen the
//plain picture is on
static void
waytator_test_orientation(int             orientation,
                          double          scale,
                          cairo_matrix_t *matrix,
                          int            *width,
                          int            *height)
{
  const gboolean on_side = orientation & 1;

  *width = on_side ? SCREEN_HEIGHT : SCREEN_WIDTH;
  *height = on_side ? SCREEN_WIDTH : SCREEN_HEIGHT;
  switch (orientation & 3) {
  case 0:
    cairo_matrix_init(matrix, scale, 0.0, 0.0, scale, 0.0, 0.0);
    break;
  case 1:
    cairo_matrix_init(matrix, 0.0, scale, -scale, 0.0, *width, 0.0);
    break;
  case 2:
    cairo_matrix_init(matrix, -scale, 0.0, 0.0, -scale, *width, *height);
    break;
  default:
    cairo_matrix_init(matrix, 0.0, -scale, scale, 0.0, 0.0, *height);
    break;
  }

  if (orientation & 4) {
    matrix->xx = -matrix->xx;
    matrix->xy = -matrix->xy;
    matrix->x0 = *width - matrix->x0;
  }
}

static cairo_surface_t *
waytator_test_draw(const WaytatorStroke *stroke,
                   const cairo_matrix_t *matrix,
                   int                   width,
                   int                   height)
{
  cairo_surface_t *surface = waytator_test_screen(width, height);
  cairo_t *cr = cairo_create(surface);

  waytator_annotate_draw_selection(cr, stroke, matrix);
  g_assert_cmpint(cairo_status(cr), ==, CAIRO_STATUS_SUCCESS);
  cairo_destroy(cr);
  return surface;
}

//a blur doesn't turn, so it has no knob to leave room for, and its size is how strong it is rather than an outline
static void
test_blur_has_no_knob(void)
{
  g_autoptr(WaytatorStroke) stroke = waytator_test_stroke(WAYTATOR_TOOL_BLUR, 50.0, 60.0, 90.0, 80.0);
  cairo_surface_t *surface;
  cairo_matrix_t matrix;
  WaytatorSelectArea area;

  stroke->width = 32.0;
  cairo_matrix_init(&matrix, 0.0, 2.0, -2.0, 0.0, 300.0, 0.0);
  g_assert_true(waytator_annotate_get_selection_area(stroke, &matrix, &area));
  waytator_test_assert_area(&area, 140.0 - 13.0, 100.0 - 13.0, 180.0 + 13.0, 180.0 + 13.0);

  surface = waytator_test_draw(stroke, &matrix, SCREEN_WIDTH, SCREEN_HEIGHT);
  waytator_test_assert_covers(surface, &area, 2.5);
  cairo_surface_destroy(surface);
}

//in a turned or mirrored picture the box, the stem and the handles are drawn turned and mirrored with it, pixel for
//pixel, at the same size. only the arrow in the knob stays the way it reads
static void
test_draw_follows_picture(void)
{
  static const double scales[] = { 0.5, 1.0, 2.5 };
  static const WaytatorTool tools[] = { WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_ARROW };

  for (guint i = 0; i < G_N_ELEMENTS(scales) * G_N_ELEMENTS(tools); i++) {
    const double scale = scales[i / G_N_ELEMENTS(tools)];
    const WaytatorTool tool = tools[i % G_N_ELEMENTS(tools)];
    g_autoptr(WaytatorStroke) stroke = waytator_test_stroke(tool, 120.0 / scale, 110.0 / scale, 260.0 / scale, 190.0 / scale);
    const WaytatorSelectMetrics metrics = waytator_annotate_get_metrics(scale, FALSE);
    cairo_surface_t *plain;
    cairo_matrix_t matrix;
    double knob_x;
    double knob_y;
    int width;
    int height;

    if (tool == WAYTATOR_TOOL_RECTANGLE)
      stroke->rotation = 0.35;
    waytator_test_orientation(0, scale, &matrix, &width, &height);
    plain = waytator_test_draw(stroke, &matrix, width, height);
    g_assert_true(waytator_select_get_handle(stroke, &metrics, WAYTATOR_HANDLE_ROTATE, &knob_x, &knob_y));
    knob_x *= scale;
    knob_y *= scale;

    for (int orientation = 1; orientation < 8; orientation++) {
      cairo_surface_t *turned;
      cairo_matrix_t to_turned;
      guint drawn = 0;

      waytator_test_orientation(orientation, scale, &matrix, &width, &height);
      waytator_test_orientation(orientation, 1.0, &to_turned, &width, &height);
      turned = waytator_test_draw(stroke, &matrix, width, height);
      for (int y = 0; y < SCREEN_HEIGHT; y++) {
        for (int x = 0; x < SCREEN_WIDTH; x++) {
          double turned_x = x + 0.5;
          double turned_y = y + 0.5;
          guint32 expected;

          if (hypot(x + 0.5 - knob_x, y + 0.5 - knob_y) < 6.0)
            continue;

          cairo_matrix_transform_point(&to_turned, &turned_x, &turned_y);
          expected = waytator_test_pixel(plain, x, y);
          //cairo samples a little finer one way than the other
          g_assert_cmpuint(waytator_test_difference(waytator_test_pixel(turned, (int) turned_x, (int) turned_y), expected), <=, 24);
          drawn += expected >> 24 > 128;
        }
      }
      g_assert_cmpuint(drawn, >, 500);
      cairo_surface_destroy(turned);
    }
    cairo_surface_destroy(plain);
  }
}

//every handle is drawn where a press on it is answered, through any picture, and what is drawn reaches as far as the
//area says
static void
test_draw_matches_press(void)
{
  static const WaytatorHandle handles[] = {
    WAYTATOR_HANDLE_TOP_LEFT,
    WAYTATOR_HANDLE_TOP_RIGHT,
    WAYTATOR_HANDLE_BOTTOM_RIGHT,
    WAYTATOR_HANDLE_BOTTOM_LEFT,
  };
  const double scale = 2.0;
  const WaytatorSelectMetrics metrics = waytator_annotate_get_metrics(scale, FALSE);
  g_autoptr(WaytatorStroke) stroke = waytator_test_stroke(WAYTATOR_TOOL_RECTANGLE, 60.0, 60.0, 120.0, 100.0);

  for (int orientation = 0; orientation < 8; orientation++) {
    cairo_surface_t *surface;
    cairo_matrix_t matrix;
    WaytatorSelectArea area;
    int width;
    int height;

    waytator_test_orientation(orientation, scale, &matrix, &width, &height);
    surface = waytator_test_draw(stroke, &matrix, width, height);
    for (guint i = 0; i < G_N_ELEMENTS(handles); i++) {
      double x;
      double y;

      g_assert_true(waytator_select_get_handle(stroke, &metrics, handles[i], &x, &y));
      g_assert_cmpint(waytator_select_hit(stroke, &metrics, x, y), ==, handles[i]);
      cairo_matrix_transform_point(&matrix, &x, &y);
      //a white disc 5 across from its middle, whatever the scale
      g_assert_cmphex(waytator_test_pixel(surface, (int) x, (int) y), ==, 0xffffffff);
      g_assert_cmphex(waytator_test_pixel(surface, (int) x + 2, (int) y - 2), ==, 0xffffffff);
    }

    g_assert_true(waytator_annotate_get_selection_area(stroke, &matrix, &area));
    //the area leaves room for a knob all round, and a corner's handle is a little smaller
    waytator_test_assert_covers(surface, &area, 2.5);
    cairo_surface_destroy(surface);
  }
}

//several strokes have one box around them all, straight on screen, whichever way each of them and the picture are
//turned
static void
test_group(void)
{
  g_autoptr(WaytatorStroke) first = waytator_test_stroke(WAYTATOR_TOOL_BRUSH, 30.0, 40.0, 50.0, 60.0);
  g_autoptr(WaytatorStroke) second = waytator_test_stroke(WAYTATOR_TOOL_BRUSH, 80.0, 90.0, 120.0, 100.0);
  g_autoptr(WaytatorStroke) empty = waytator_test_stroke(WAYTATOR_TOOL_BRUSH, 0.0, 0.0, 0.0, 0.0);
  const WaytatorStroke *strokes[] = { empty, first, second };
  cairo_surface_t *surface;
  cairo_matrix_t matrix;
  WaytatorSelectArea area;
  cairo_t *cr;

  g_array_set_size(empty->points, 0);
  cairo_matrix_init(&matrix, 2.0, 0.0, 0.0, 2.0, 5.0, 0.0);
  g_assert_false(waytator_annotate_get_group_area(strokes, 0, &matrix, &area));
  g_assert_false(waytator_annotate_get_group_area(strokes, 1, &matrix, &area));

  //the ink is 2 wider than the points all round, and 6 more stay clear on screen
  g_assert_true(waytator_annotate_get_group_area(strokes, 3, &matrix, &area));
  waytator_test_assert_area(&area, 61.0 - 6.0, 76.0 - 6.0, 249.0 + 6.0, 204.0 + 6.0);

  //turned a quarter and mirrored: down is right and right is down
  cairo_matrix_init(&matrix, 0.0, 2.0, 2.0, 0.0, 0.0, 0.0);
  g_assert_true(waytator_annotate_get_group_area(strokes, 3, &matrix, &area));
  waytator_test_assert_area(&area, 76.0 - 6.0, 56.0 - 6.0, 204.0 + 6.0, 244.0 + 6.0);

  //one alone that is turned by an eighth, 24 by 24 with its ink, has its corners straight above and beside its middle.
  //the padding is not turned with it
  first->rotation = G_PI / 4.0;
  cairo_matrix_init_identity(&matrix);
  g_assert_true(waytator_annotate_get_group_area(&strokes[1], 1, &matrix, &area));
  waytator_test_assert_area(&area,
                            40.0 - 12.0 * sqrt(2.0) - 6.0,
                            50.0 - 12.0 * sqrt(2.0) - 6.0,
                            40.0 + 12.0 * sqrt(2.0) + 6.0,
                            50.0 + 12.0 * sqrt(2.0) + 6.0);

  //a dashed box on its edge and nothing else, no handles and no knob
  area = (WaytatorSelectArea) { 40.0, 50.0, 240.0, 150.0 };
  surface = waytator_test_screen(SCREEN_WIDTH, SCREEN_HEIGHT);
  cr = cairo_create(surface);
  waytator_annotate_draw_group(cr, &area);
  cairo_destroy(cr);
  waytator_test_assert_covers(surface, &area, 2.5);
  for (int y = 53; y < 147; y++) {
    for (int x = 43; x < 237; x++)
      g_assert_cmphex(waytator_test_pixel(surface, x, y), ==, 0);
  }
  for (int y = 0; y < SCREEN_HEIGHT; y++) {
    for (int x = 0; x < SCREEN_WIDTH; x++)
      if (x < 38 || x >= 242 || y < 48 || y >= 152)
        g_assert_cmphex(waytator_test_pixel(surface, x, y), ==, 0);
  }
  cairo_surface_destroy(surface);
}

//drawing leaves the context as it was, so what is drawn after it comes out as it would have alone
static void
test_draw_leaves_context(void)
{
  g_autoptr(WaytatorStroke) stroke = waytator_test_stroke(WAYTATOR_TOOL_RECTANGLE, 60.0, 60.0, 120.0, 100.0);
  const WaytatorSelectArea area = { 10.0, 10.0, 50.0, 50.0 };
  cairo_surface_t *surface = waytator_test_screen(SCREEN_WIDTH, SCREEN_HEIGHT);
  cairo_t *cr = cairo_create(surface);
  cairo_matrix_t matrix;

  cairo_matrix_init_identity(&matrix);
  cairo_set_line_width(cr, 9.0);
  waytator_annotate_draw_selection(cr, stroke, &matrix);
  waytator_annotate_draw_group(cr, &area);
  g_assert_cmpfloat(cairo_get_line_width(cr), ==, 9.0);
  g_assert_cmpint(cairo_get_dash_count(cr), ==, 0);
  g_assert_false(cairo_has_current_point(cr));
  cairo_destroy(cr);
  cairo_surface_destroy(surface);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/annotate/size-scale", test_size_scale);
  g_test_add_func("/annotate/sizes", test_sizes);
  g_test_add_func("/annotate/icons", test_icons);
  g_test_add_func("/annotate/snap-end", test_snap_end);
  g_test_add_func("/annotate/cursors", test_cursors);
  g_test_add_func("/annotate/metrics", test_metrics);
  g_test_add_func("/annotate/unchanged", test_unchanged);
  g_test_add_func("/annotate/selection-area", test_selection_area);
  g_test_add_func("/annotate/blur-has-no-knob", test_blur_has_no_knob);
  g_test_add_func("/annotate/draw-follows-picture", test_draw_follows_picture);
  g_test_add_func("/annotate/draw-matches-press", test_draw_matches_press);
  g_test_add_func("/annotate/group", test_group);
  g_test_add_func("/annotate/draw-leaves-context", test_draw_leaves_context);
  return g_test_run();
}
