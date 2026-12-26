//where a point of the source ends up through every crop, turn and flip, and back, and that a text reads the right way
//round and starts where it was put in all of them
#include <glib.h>
#include <math.h>

#include "waytator-stroke.h"
#include "waytator-video-place.h"

#define EPSILON 1e-6

//small enough to turn by hand below, wider than tall and cropped off the middle, so nothing fits by accident
#define SOURCE_WIDTH 14
#define SOURCE_HEIGHT 10
static const WaytatorVideoCrop test_crop = { 2, 4, 8, 4 };

static WaytatorVideoState *
make_state(int                      width,
           int                      height,
           const WaytatorVideoCrop *crop,
           int                      rotation,
           gboolean                 flip_horizontal,
           gboolean                 flip_vertical)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(2);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  WaytatorVideoSegment values = { 0 };

  frames->pts[1] = 100000;
  frames->keyframe[0] = TRUE;
  frames->duration = 200000;
  frames->rate_num = 10;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, width, height, FALSE);
  if (crop != NULL)
    waytator_video_edit_set_crop(edit, crop);
  waytator_video_edit_set_rotation(edit, rotation);
  values.flip_horizontal = flip_horizontal;
  values.flip_vertical = flip_vertical;
  waytator_video_edit_set(edit, 0, frames->duration, &values,
                          WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
  return waytator_video_edit_get_state(edit);
}

static WaytatorVideoPlace
make_place(int                      width,
           int                      height,
           const WaytatorVideoCrop *crop,
           int                      turn,
           double                   x,
           double                   y,
           double                   target_width,
           double                   target_height)
{
  g_autoptr(WaytatorVideoState) state = make_state(width, height, crop, turn & 3, (turn & 4) != 0, (turn & 8) != 0);

  return waytator_video_place_new_output(state, waytator_video_state_get_segment(state, 0),
                                         x, y, target_width, target_height);
}

//every turn with every flip: the quarter turns in the low two bits, then across, then down
#define N_TURNS 16

//a picture whose pixels say where in the source they are from, for doing the edit by hand, a step at a time
typedef struct {
  int width;
  int height;
  int from[SOURCE_WIDTH * SOURCE_WIDTH];
} Picture;

static Picture
crop_picture(WaytatorVideoCrop crop)
{
  Picture picture = { .width = crop.width, .height = crop.height };

  for (int y = 0; y < crop.height; y++) {
    for (int x = 0; x < crop.width; x++)
      picture.from[y * crop.width + x] = (crop.y + y) * SOURCE_WIDTH + crop.x + x;
  }
  return picture;
}

//the bottom left corner goes to the top left
static Picture
turn_picture_clockwise(const Picture *picture)
{
  Picture turned = { .width = picture->height, .height = picture->width };

  for (int y = 0; y < turned.height; y++) {
    for (int x = 0; x < turned.width; x++)
      turned.from[y * turned.width + x] = picture->from[(picture->height - 1 - x) * picture->width + y];
  }
  return turned;
}

static Picture
flip_picture(const Picture *picture,
             gboolean       horizontal,
             gboolean       vertical)
{
  Picture flipped = { .width = picture->width, .height = picture->height };

  for (int y = 0; y < picture->height; y++) {
    for (int x = 0; x < picture->width; x++) {
      const int from_x = horizontal ? picture->width - 1 - x : x;
      const int from_y = vertical ? picture->height - 1 - y : y;

      flipped.from[y * picture->width + x] = picture->from[from_y * picture->width + from_x];
    }
  }
  return flipped;
}

//the middle of every pixel of the picture is where the place says the source pixel it is from goes, and the other way
static void
assert_place_shows(const WaytatorVideoPlace *place,
                   const Picture            *picture)
{
  for (int row = 0; row < picture->height; row++) {
    for (int column = 0; column < picture->width; column++) {
      const int from = picture->from[row * picture->width + column];
      const double target_x = place->x + place->width * (column + 0.5) / picture->width;
      const double target_y = place->y + place->height * (row + 0.5) / picture->height;
      const double source_x = from % SOURCE_WIDTH + 0.5;
      const double source_y = from / SOURCE_WIDTH + 0.5;
      double x = source_x;
      double y = source_y;

      waytator_video_place_point_to_target(place, &x, &y);
      g_assert_cmpfloat_with_epsilon(x, target_x, EPSILON);
      g_assert_cmpfloat_with_epsilon(y, target_y, EPSILON);

      waytator_video_place_point_to_source(place, &x, &y);
      g_assert_cmpfloat_with_epsilon(x, source_x, EPSILON);
      g_assert_cmpfloat_with_epsilon(y, source_y, EPSILON);
    }
  }
}

static void
test_output_matches_turning_by_hand(void)
{
  for (int turn = 0; turn < N_TURNS; turn++) {
    const gboolean sideways = turn % 2 == 1;
    //a little wider than the picture's own shape, as an even size makes it
    const double width = sideways ? 41.0 : 81.0;
    const double height = sideways ? 80.0 : 40.0;
    const WaytatorVideoPlace place = make_place(SOURCE_WIDTH, SOURCE_HEIGHT, &test_crop, turn, 7.5, 3.0, width, height);
    Picture picture = crop_picture(test_crop);

    for (int i = 0; i < turn % 4; i++)
      picture = turn_picture_clockwise(&picture);
    picture = flip_picture(&picture, (turn & 4) != 0, (turn & 8) != 0);

    g_assert_cmpfloat(place.x, ==, 7.5);
    g_assert_cmpfloat(place.y, ==, 3.0);
    g_assert_cmpfloat(place.width, ==, width);
    g_assert_cmpfloat(place.height, ==, height);
    assert_place_shows(&place, &picture);
  }
}

//while cropping the whole picture shows, whatever the crop, and the segment's flips are left out
static void
test_cropping_shows_all_unflipped(void)
{
  const WaytatorVideoCrop whole = { 0, 0, SOURCE_WIDTH, SOURCE_HEIGHT };

  for (int rotation = 0; rotation < 4; rotation++) {
    g_autoptr(WaytatorVideoState) state = make_state(SOURCE_WIDTH, SOURCE_HEIGHT, &test_crop, rotation, TRUE, FALSE);
    const gboolean sideways = rotation % 2 == 1;
    const WaytatorVideoPlace place = waytator_video_place_new_cropping(state, 24.0, 24.0,
                                                                       sideways ? 100.0 : 140.0,
                                                                       sideways ? 140.0 : 100.0);
    Picture picture = crop_picture(whole);

    for (int i = 0; i < rotation; i++)
      picture = turn_picture_clockwise(&picture);

    assert_place_shows(&place, &picture);
  }
}

//a segment that is gone leaves the picture unflipped rather than nothing at all
static void
test_no_segment_is_unflipped(void)
{
  g_autoptr(WaytatorVideoState) state = make_state(SOURCE_WIDTH, SOURCE_HEIGHT, &test_crop, 0, TRUE, TRUE);
  const WaytatorVideoPlace place = waytator_video_place_new_output(state, NULL, 0.0, 0.0, 80.0, 40.0);
  const Picture picture = crop_picture(test_crop);

  assert_place_shows(&place, &picture);
}

static void
test_there_and_back(void)
{
  g_autoptr(GRand) rand = g_rand_new_with_seed(7);

  for (int i = 0; i < 4000; i++) {
    const WaytatorVideoCrop crop = {
      g_rand_int_range(rand, 0, 1800),
      g_rand_int_range(rand, 0, 1000),
      g_rand_int_range(rand, 2, 1920),
      g_rand_int_range(rand, 2, 1080),
    };
    const WaytatorVideoPlace place = make_place(1921, 1080, &crop, i % N_TURNS,
                                                g_rand_double_range(rand, -50.0, 500.0),
                                                g_rand_double_range(rand, -50.0, 500.0),
                                                g_rand_double_range(rand, 1.0, 3840.0),
                                                g_rand_double_range(rand, 1.0, 2160.0));
    //beside the picture too, a drag doesn't end at its edge
    const double from_x = g_rand_double_range(rand, -2000.0, 4000.0);
    const double from_y = g_rand_double_range(rand, -2000.0, 4000.0);
    double x = from_x;
    double y = from_y;

    waytator_video_place_point_to_target(&place, &x, &y);
    waytator_video_place_point_to_source(&place, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, from_x, 1e-5);
    g_assert_cmpfloat_with_epsilon(y, from_y, 1e-5);
  }
}

//a view that got no room yet still has a way there and back
static void
test_no_room(void)
{
  const WaytatorVideoPlace place = make_place(SOURCE_WIDTH, SOURCE_HEIGHT, NULL, 5, 0.0, 0.0, 0.0, -3.0);
  double x = 6.0;
  double y = 5.0;

  g_assert_cmpfloat(place.width, ==, 0.0);
  g_assert_cmpfloat(place.height, ==, 0.0);
  waytator_video_place_point_to_target(&place, &x, &y);
  waytator_video_place_point_to_source(&place, &x, &y);
  g_assert_cmpfloat_with_epsilon(x, 6.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(y, 5.0, EPSILON);
}

static void
test_to_pixels(void)
{
  for (int turn = 0; turn < N_TURNS; turn++) {
    const WaytatorVideoPlace view = make_place(SOURCE_WIDTH, SOURCE_HEIGHT, &test_crop, turn, 7.5, 3.0, 81.0, 40.0);
    const WaytatorVideoPlace pixels = waytator_video_place_to_pixels(&view, 12.0, 46.0, 1.25);
    double view_x = 3.0;
    double view_y = 7.0;
    double x = view_x;
    double y = view_y;

    waytator_video_place_point_to_target(&view, &view_x, &view_y);
    waytator_video_place_point_to_target(&pixels, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, (view_x + 12.0) * 1.25, EPSILON);
    g_assert_cmpfloat_with_epsilon(y, (view_y + 46.0) * 1.25, EPSILON);
    waytator_video_place_point_to_source(&pixels, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, 3.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(y, 7.0, EPSILON);

    g_assert_cmpfloat_with_epsilon(pixels.x, 24.375, EPSILON);
    g_assert_cmpfloat_with_epsilon(pixels.y, 61.25, EPSILON);
    g_assert_cmpfloat_with_epsilon(pixels.width, 101.25, EPSILON);
    g_assert_cmpfloat_with_epsilon(pixels.height, 50.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(waytator_video_place_get_scale(&pixels),
                                   waytator_video_place_get_scale(&view) * 1.25,
                                   EPSILON);
  }
}

//the same picture in the same spot, with another part of it cut away: what is drawn ends elsewhere
static void
test_equal_minds_the_crop(void)
{
  const struct {
    WaytatorVideoCrop crop;
    double x;
    double y;
    double width;
    double height;
  } parts[] = {
    { { 200, 200, 400, 400 }, 100.0, 100.0, 200.0, 200.0 },
    { { 240, 200, 400, 400 }, 120.0, 100.0, 200.0, 200.0 },
    { { 200, 240, 400, 400 }, 100.0, 120.0, 200.0, 200.0 },
    { { 200, 200, 440, 400 }, 100.0, 100.0, 220.0, 200.0 },
    { { 200, 200, 400, 440 }, 100.0, 100.0, 200.0, 220.0 },
  };

  for (guint i = 0; i < G_N_ELEMENTS(parts); i++) {
    const WaytatorVideoPlace first = make_place(1920, 1080, &parts[0].crop, 0, 100.0, 100.0, 200.0, 200.0);
    const WaytatorVideoPlace other = make_place(1920, 1080, &parts[i].crop, 0,
                                                parts[i].x, parts[i].y, parts[i].width, parts[i].height);
    double x = 300.0;
    double y = 300.0;

    waytator_video_place_point_to_target(&other, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, 150.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(y, 150.0, EPSILON);
    g_assert_cmpint(waytator_video_place_equal(&first, &other), ==, i == 0);
  }
}

static void
test_equal(void)
{
  const WaytatorVideoPlace place = make_place(1920, 1080, NULL, 0, 10.0, 20.0, 1280.0, 720.0);
  const WaytatorVideoPlace same = make_place(1920, 1080, NULL, 0, 10.0, 20.0, 1280.0, 720.0);
  const WaytatorVideoPlace moved = make_place(1920, 1080, NULL, 0, 10.1, 20.0, 1280.0, 720.0);
  const WaytatorVideoPlace lower = make_place(1920, 1080, NULL, 0, 10.0, 20.1, 1280.0, 720.0);
  const WaytatorVideoPlace wider = make_place(1920, 1080, NULL, 0, 10.0, 20.0, 1280.1, 720.0);
  const WaytatorVideoPlace taller = make_place(1920, 1080, NULL, 0, 10.0, 20.0, 1280.0, 720.1);
  const WaytatorVideoCrop crop = { 2, 0, 1916, 1080 };
  const WaytatorVideoPlace cropped = make_place(1920, 1080, &crop, 0, 10.0, 20.0, 1280.0, 720.0);
  //these two put every point of the source in the same place, but a text stands on its head in only one
  const WaytatorVideoPlace turned = make_place(1920, 1080, NULL, 2, 10.0, 20.0, 1280.0, 720.0);
  const WaytatorVideoPlace flipped = make_place(1920, 1080, NULL, 12, 10.0, 20.0, 1280.0, 720.0);
  //on a square these two put its corners in the same places, with everything else mirrored
  const WaytatorVideoPlace square_turned = make_place(800, 800, NULL, 1, 0.0, 0.0, 400.0, 400.0);
  const WaytatorVideoPlace square_flipped = make_place(800, 800, NULL, 4, 0.0, 0.0, 400.0, 400.0);
  const WaytatorVideoPlace square_flipped_down = make_place(800, 800, NULL, 3 | 8, 0.0, 0.0, 400.0, 400.0);
  const WaytatorVideoPlace square = make_place(800, 800, NULL, 0, 0.0, 0.0, 400.0, 400.0);
  const WaytatorVideoPlace there = waytator_video_place_to_pixels(&place, 0.1, 0.3, 1.1);
  const WaytatorVideoPlace back = waytator_video_place_to_pixels(&there, -0.1 * 1.1, -0.3 * 1.1, 1.0 / 1.1);

  g_assert_true(waytator_video_place_equal(&place, &same));
  g_assert_true(waytator_video_place_equal(&place, &back));
  g_assert_false(waytator_video_place_equal(&place, &moved));
  g_assert_false(waytator_video_place_equal(&place, &lower));
  g_assert_false(waytator_video_place_equal(&place, &wider));
  g_assert_false(waytator_video_place_equal(&place, &taller));
  g_assert_false(waytator_video_place_equal(&place, &cropped));
  g_assert_false(waytator_video_place_equal(&turned, &flipped));
  g_assert_false(waytator_video_place_equal(&place, &turned));
  g_assert_false(waytator_video_place_equal(&square_turned, &square_flipped));
  g_assert_false(waytator_video_place_equal(&square, &square_flipped_down));
}

//a nudge goes the way of its key on screen, by as many pixels of the source as asked for
static void
test_step_goes_as_it_looks(void)
{
  for (int turn = 0; turn < N_TURNS; turn++) {
    const WaytatorVideoPlace place = make_place(SOURCE_WIDTH, SOURCE_HEIGHT, NULL, turn, 0.0, 0.0,
                                                turn % 2 == 1 ? 30.0 : 42.0, turn % 2 == 1 ? 42.0 : 30.0);
    double right_x = 10.0;
    double right_y = 0.0;
    double down_x = 0.0;
    double down_y = 1.0;

    waytator_video_place_step_to_source(&place, &right_x, &right_y);
    waytator_video_place_step_to_source(&place, &down_x, &down_y);
    g_assert_cmpfloat(hypot(right_x, right_y), ==, 10.0);
    g_assert_cmpfloat(hypot(down_x, down_y), ==, 1.0);

    cairo_matrix_transform_distance(&place.to_target, &right_x, &right_y);
    cairo_matrix_transform_distance(&place.to_target, &down_x, &down_y);
    g_assert_cmpfloat_with_epsilon(right_x, 30.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(right_y, 0.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(down_x, 0.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(down_y, 3.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(waytator_video_place_get_scale(&place), 3.0, EPSILON);
  }
}

static WaytatorStroke *
make_text(const char *text,
          double      size,
          double      x,
          double      y,
          double      rotation)
{
  const GdkRGBA black = { 0.0, 0.0, 0.0, 1.0 };
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_TEXT, size, &black, NULL, 0);

  waytator_stroke_add_point(stroke, x, y);
  stroke->text = g_strdup(text);
  stroke->rotation = rotation;
  return stroke;
}

//a build sandbox may have no font to measure a text with
static gboolean
skip_without_font(void)
{
  g_autoptr(WaytatorStroke) stroke = make_text("Fg", 48.0, 0.0, 0.0, 0.0);
  double left;
  double top;
  double right;
  double bottom;

  if (waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom) && right - left > 1.0 && bottom - top > 1.0)
    return FALSE;

  g_test_skip("no font to measure text with");
  return TRUE;
}

//which way the stroke's own right and down go on the target
static void
get_directions(const WaytatorVideoPlace *place,
               const WaytatorStroke     *stroke,
               double                    across[2],
               double                    down[2])
{
  const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(place, stroke);

  across[0] = cos(stroke->rotation);
  across[1] = sin(stroke->rotation);
  down[0] = -sin(stroke->rotation);
  down[1] = cos(stroke->rotation);
  cairo_matrix_transform_distance(&matrix, &across[0], &across[1]);
  cairo_matrix_transform_distance(&matrix, &down[0], &down[1]);
}

static void
test_new_text_is_upright(void)
{
  if (skip_without_font())
    return;

  for (int turn = 0; turn < N_TURNS; turn++) {
    const WaytatorVideoPlace place = make_place(1920, 1080, NULL, turn, 0.0, 0.0,
                                                turn % 2 == 1 ? 540.0 : 960.0, turn % 2 == 1 ? 960.0 : 540.0);
    g_autoptr(WaytatorStroke) stroke = make_text("Fg", 48.0, 700.0, 400.0,
                                                 waytator_video_place_get_upright_rotation(&place));
    double across[2];
    double down[2];

    get_directions(&place, stroke, across, down);
    g_assert_cmpfloat_with_epsilon(across[0], 0.5, EPSILON);
    g_assert_cmpfloat_with_epsilon(across[1], 0.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(down[0], 0.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(down[1], 0.5, EPSILON);
  }
}

//worked out by hand: turned a quarter clockwise and then mirrored, a text turned back a quarter reads straight. mirrored
//along the picture's lines instead of its own it would stand on its head
static void
test_turned_and_mirrored_text(void)
{
  const WaytatorVideoPlace place = make_place(1920, 1080, NULL, 1 | 4, 0.0, 0.0, 1080.0, 1920.0);
  g_autoptr(WaytatorStroke) stroke = make_text("Fg", 48.0, 700.0, 400.0, -G_PI / 2.0);
  double across[2];
  double down[2];

  if (skip_without_font())
    return;

  get_directions(&place, stroke, across, down);
  g_assert_cmpfloat_with_epsilon(atan2(across[1], across[0]), 0.0, EPSILON);
  g_assert_cmpfloat_with_epsilon(atan2(down[1], down[0]), G_PI / 2.0, EPSILON);
}

//a tilted text in a mirrored picture leans the way its box does, and stays in that box, so the selection drawn
//through the place itself fits around it
static void
test_mirrored_text_keeps_its_box(void)
{
  if (skip_without_font())
    return;

  for (int turn = 0; turn < N_TURNS; turn++) {
    const WaytatorVideoPlace place = make_place(1920, 1080, NULL, turn, 0.0, 0.0, 960.0, 540.0);
    g_autoptr(WaytatorStroke) stroke = make_text("Fg", 48.0, 700.0, 400.0, 0.4);
    const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(&place, stroke);
    double left;
    double top;
    double right;
    double bottom;

    g_assert_true(waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom));
    //letters the wrong way round are what turns the sense of the axes
    g_assert_cmpfloat(matrix.xx * matrix.yy - matrix.xy * matrix.yx, >, 0.0);

    for (int corner = 0; corner < 4; corner++) {
      double x = corner % 2 == 0 ? left : right;
      double y = corner / 2 == 0 ? top : bottom;
      double nearest = G_MAXDOUBLE;

      waytator_stroke_to_image(stroke, &x, &y);
      cairo_matrix_transform_point(&matrix, &x, &y);

      for (int other = 0; other < 4; other++) {
        double other_x = other % 2 == 0 ? left : right;
        double other_y = other / 2 == 0 ? top : bottom;

        waytator_stroke_to_image(stroke, &other_x, &other_y);
        waytator_video_place_point_to_target(&place, &other_x, &other_y);
        nearest = MIN(nearest, hypot(x - other_x, y - other_y));
      }
      g_assert_cmpfloat(nearest, <, EPSILON);
    }
  }
}

//only text and keys are mirrored back, a drawing goes with what it was drawn over
static void
test_drawings_are_mirrored(void)
{
  const GdkRGBA black = { 0.0, 0.0, 0.0, 1.0 };
  const WaytatorVideoPlace place = make_place(1920, 1080, NULL, 4, 0.0, 0.0, 1920.0, 1080.0);
  const WaytatorTool tools[] = {
    WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_MARKER, WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_CIRCLE,
    WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_ARROW, WAYTATOR_TOOL_BLUR,
  };

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_autoptr(WaytatorStroke) stroke = waytator_stroke_new(tools[i], 8.0, &black, NULL, 0);
    cairo_matrix_t matrix;
    double x = 100.0;
    double y = 200.0;

    waytator_stroke_add_point(stroke, 100.0, 200.0);
    waytator_stroke_add_point(stroke, 300.0, 260.0);
    matrix = waytator_video_place_get_stroke_matrix(&place, stroke);
    cairo_matrix_transform_point(&matrix, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, 1820.0, EPSILON);
    g_assert_cmpfloat_with_epsilon(y, 200.0, EPSILON);
  }
}

//the box of the ink as it is drawn on the target, padded by nothing
static void
get_ink(const WaytatorVideoPlace *place,
        const WaytatorStroke     *stroke,
        double                    ink[4])
{
  cairo_surface_t *surface = cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, NULL);
  cairo_t *cr = cairo_create(surface);
  const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(place, stroke);

  waytator_stroke_unhint_text(cr);
  cairo_set_matrix(cr, &matrix);
  waytator_stroke_render(cr, stroke, NULL);
  cairo_recording_surface_ink_extents(surface, &ink[0], &ink[1], &ink[2], &ink[3]);
  cairo_destroy(cr);
  cairo_surface_destroy(surface);
}

//the ink of a text put at a click is where it is for the same click on a video that is neither turned nor mirrored
static void
test_text_starts_at_its_click(void)
{
  const double click_x = 300.0;
  const double click_y = 200.0;

  if (skip_without_font())
    return;

  for (int turn = 0; turn < N_TURNS; turn++) {
    const gboolean sideways = turn % 2 == 1;
    const WaytatorVideoCrop crop = { 100, 60, 1600, 900 };
    const WaytatorVideoPlace plain = make_place(1920, 1080, NULL, 0, 0.0, 0.0, 960.0, 540.0);
    const WaytatorVideoPlace place = make_place(1920, 1080, &crop, turn, 0.0, 0.0,
                                                sideways ? 450.0 : 800.0, sideways ? 800.0 : 450.0);
    g_autoptr(WaytatorStroke) expected = make_text("jump over", 60.0, click_x * 2.0, click_y * 2.0, 0.0);
    g_autoptr(WaytatorStroke) stroke = make_text("jump over", 60.0, 0.0, 0.0,
                                                 waytator_video_place_get_upright_rotation(&place));
    double expected_ink[4];
    double ink[4];
    double x;
    double y;

    waytator_video_place_set_anchor(&place, stroke, click_x, click_y);
    g_assert_cmpuint(stroke->points->len, ==, 1);
    waytator_video_place_get_anchor(&place, stroke, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, click_x, EPSILON);
    g_assert_cmpfloat_with_epsilon(y, click_y, EPSILON);

    get_ink(&plain, expected, expected_ink);
    get_ink(&place, stroke, ink);
    for (int i = 0; i < 4; i++)
      g_assert_cmpfloat_with_epsilon(ink[i], expected_ink[i], 1.01);
  }
}

//more letters or bigger ones grow away from the start, also where the text is mirrored about its middle, and tilted
static void
test_retyped_text_keeps_its_start(void)
{
  if (skip_without_font())
    return;

  for (int turn = 0; turn < N_TURNS; turn++) {
    const WaytatorVideoPlace place = make_place(1920, 1080, NULL, turn, 0.0, 0.0, 960.0, 540.0);
    g_autoptr(WaytatorStroke) stroke = make_text("Fg", 48.0, 700.0, 400.0, 0.4);
    double start_x;
    double start_y;
    double x;
    double y;

    waytator_video_place_get_anchor(&place, stroke, &start_x, &start_y);

    g_free(stroke->text);
    stroke->text = g_strdup("something much longer");
    stroke->width = 90.0;
    waytator_video_place_get_anchor(&place, stroke, &x, &y);
    //what this is all for: left alone it would jump
    if ((turn & 12) != 0)
      g_assert_cmpfloat(hypot(x - start_x, y - start_y), >, 5.0);

    waytator_video_place_set_anchor(&place, stroke, start_x, start_y);
    waytator_video_place_get_anchor(&place, stroke, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, start_x, EPSILON);
    g_assert_cmpfloat_with_epsilon(y, start_y, EPSILON);
  }
}

//the first letter isn't typed yet when a text is put somewhere, and keys are held by their middle, which no flip moves
static void
test_anchor_without_a_box(void)
{
  for (int turn = 0; turn < N_TURNS; turn++) {
    const WaytatorVideoPlace place = make_place(1920, 1080, NULL, turn, 0.0, 0.0, 960.0, 540.0);
    const GdkRGBA white = { 1.0, 1.0, 1.0, 1.0 };
    g_autoptr(WaytatorStroke) text = make_text("", 48.0, 0.0, 0.0, 0.0);
    g_autoptr(WaytatorStroke) keys = waytator_stroke_new(WAYTATOR_TOOL_KEYS, 48.0, &white, NULL, 0);
    WaytatorStroke *const strokes[] = { text, keys };

    keys->text = g_strdup("Ctrl+P");
    keys->rotation = waytator_video_place_get_upright_rotation(&place);

    for (guint i = 0; i < G_N_ELEMENTS(strokes); i++) {
      double x;
      double y;

      //the keys have no point yet
      waytator_video_place_set_anchor(&place, strokes[i], 123.0, 45.0);
      g_assert_cmpuint(strokes[i]->points->len, ==, 1);
      waytator_video_place_get_anchor(&place, strokes[i], &x, &y);
      g_assert_cmpfloat_with_epsilon(x, 123.0, EPSILON);
      g_assert_cmpfloat_with_epsilon(y, 45.0, EPSILON);

      //neither moves a hair when it goes by the place itself, as a press does
      waytator_stroke_get_pivot(strokes[i], &x, &y);
      waytator_video_place_point_to_target(&place, &x, &y);
      g_assert_cmpfloat_with_epsilon(x, 123.0, EPSILON);
      g_assert_cmpfloat_with_epsilon(y, 45.0, EPSILON);
    }
  }
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/video-place/output-matches-turning-by-hand", test_output_matches_turning_by_hand);
  g_test_add_func("/video-place/cropping-shows-all-unflipped", test_cropping_shows_all_unflipped);
  g_test_add_func("/video-place/no-segment-is-unflipped", test_no_segment_is_unflipped);
  g_test_add_func("/video-place/there-and-back", test_there_and_back);
  g_test_add_func("/video-place/no-room", test_no_room);
  g_test_add_func("/video-place/to-pixels", test_to_pixels);
  g_test_add_func("/video-place/equal", test_equal);
  g_test_add_func("/video-place/equal-minds-the-crop", test_equal_minds_the_crop);
  g_test_add_func("/video-place/step-goes-as-it-looks", test_step_goes_as_it_looks);
  g_test_add_func("/video-place/new-text-is-upright", test_new_text_is_upright);
  g_test_add_func("/video-place/turned-and-mirrored-text", test_turned_and_mirrored_text);
  g_test_add_func("/video-place/mirrored-text-keeps-its-box", test_mirrored_text_keeps_its_box);
  g_test_add_func("/video-place/drawings-are-mirrored", test_drawings_are_mirrored);
  g_test_add_func("/video-place/text-starts-at-its-click", test_text_starts_at_its_click);
  g_test_add_func("/video-place/retyped-text-keeps-its-start", test_retyped_text_keeps_its_start);
  g_test_add_func("/video-place/anchor-without-a-box", test_anchor_without_a_box);

  return g_test_run();
}
