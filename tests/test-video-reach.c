//that the step a move is held to is the nearest one which leaves every stroke in the picture, for strokes of every kind
//lying anywhere. in the reach is what test-video-annotate.c checks by the ink that shows, this is about the arithmetic
#include <glib.h>
#include <math.h>

#include "waytator-stroke.h"
#include "waytator-video-reach.h"

#define SOURCE_WIDTH 1920
#define SOURCE_HEIGHT 1080

static const WaytatorVideoCrop test_crop = { 400, 200, 1000, 600 };

//shown at a third of its size, so 24 on screen are 72 of the source
static WaytatorVideoPlace
test_place_new(int      turn,
               gboolean cropped)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(2);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  WaytatorVideoSegment values = { .flip_horizontal = (turn & 4) != 0, .flip_vertical = (turn & 8) != 0 };
  int width;
  int height;

  frames->pts[1] = 100000;
  frames->keyframe[0] = TRUE;
  frames->duration = 200000;
  frames->rate_num = 10;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
  if (cropped)
    waytator_video_edit_set_crop(edit, &test_crop);
  waytator_video_edit_set_rotation(edit, turn & 3);
  waytator_video_edit_set(edit, 0, frames->duration, &values,
                          WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
  state = waytator_video_edit_get_state(edit);
  waytator_video_state_get_output_size(state, &width, &height);
  return waytator_video_place_new_output(state, waytator_video_state_get_segment(state, 0), 10, 20, width / 3.0, height / 3.0);
}

static WaytatorStroke *
test_stroke_new(WaytatorTool tool,
                double       x,
                double       y,
                double       width,
                double       height)
{
  const GdkRGBA red = { 1.0f, 0.0f, 0.0f, 1.0f };
  WaytatorStroke *stroke = waytator_stroke_new(tool, 20.0, &red, NULL, 0);

  waytator_stroke_add_point(stroke, x, y);
  if (tool == WAYTATOR_TOOL_BRUSH)
    waytator_stroke_add_point(stroke, x + width, y + height / 3.0);
  if (tool == WAYTATOR_TOOL_TEXT)
    stroke->text = g_strdup("Hello");
  else
    waytator_stroke_add_point(stroke, x + width, y + height);
  return stroke;
}

static WaytatorStroke *
test_random_stroke(GRand *rand)
{
  static const WaytatorTool tools[] = {
    WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_CIRCLE, WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_ARROW,
    WAYTATOR_TOOL_TEXT, WAYTATOR_TOOL_BLUR,
  };
  const WaytatorTool tool = tools[g_rand_int_range(rand, 0, G_N_ELEMENTS(tools))];
  //some of them bigger than the picture, which only their outline can keep in it
  const double size = g_rand_int_range(rand, 0, 3) == 0 ? 3000 : 500;
  WaytatorStroke *stroke = test_stroke_new(tool,
                                           g_rand_double_range(rand, -500, 2400),
                                           g_rand_double_range(rand, -500, 1500),
                                           g_rand_double_range(rand, -size, size),
                                           g_rand_double_range(rand, -size, size));

  if (tool != WAYTATOR_TOOL_BLUR && tool != WAYTATOR_TOOL_LINE && tool != WAYTATOR_TOOL_ARROW)
    stroke->rotation = g_rand_double_range(rand, -G_PI, G_PI);
  if (g_rand_boolean(rand) && (tool == WAYTATOR_TOOL_RECTANGLE || tool == WAYTATOR_TOOL_CIRCLE))
    stroke->fill_a = 1.0;
  return stroke;
}

static gboolean
test_is_in_reach(const WaytatorVideoPlace *place,
                 const WaytatorStroke     *stroke,
                 double                    dx,
                 double                    dy)
{
  g_autoptr(WaytatorStroke) moved = waytator_stroke_copy(stroke);
  const WaytatorStroke *strokes[] = { moved };
  double off_x = 0.0;
  double off_y = 0.0;

  waytator_stroke_move(moved, dx, dy);
  g_assert_true(waytator_video_reach_hold_step(place, strokes, 1, &off_x, &off_y));
  return hypot(off_x, off_y) < 0.001;
}

static void
test_nearest(void)
{
  g_autoptr(GRand) rand = g_rand_new_with_seed(7);
  guint n_held = 0;

  for (int i = 0; i < 400; i++) {
    const WaytatorVideoPlace place = test_place_new(i % 16, i % 3 != 0);
    g_autoptr(WaytatorStroke) stroke = test_random_stroke(rand);
    const WaytatorStroke *strokes[] = { stroke };
    const double wanted_x = g_rand_double_range(rand, -2500, 2500);
    const double wanted_y = g_rand_double_range(rand, -2500, 2500);
    double dx = wanted_x;
    double dy = wanted_y;
    double off;

    g_assert_true(waytator_video_reach_hold_step(&place, strokes, 1, &dx, &dy));
    g_assert_true(test_is_in_reach(&place, stroke, dx, dy));
    {
      //pushed against the same edge once more it doesn't go anywhere, not even by a hair, which would be a step to undo
      g_autoptr(WaytatorStroke) held = waytator_stroke_copy(stroke);
      const WaytatorStroke *again[] = { held };
      double more_x = wanted_x - dx;
      double more_y = wanted_y - dy;

      waytator_stroke_move(held, dx, dy);
      if (hypot(more_x, more_y) > 2.0 && waytator_video_reach_hold_step(&place, again, 1, &more_x, &more_y))
        g_assert_true((more_x == 0.0 && more_y == 0.0) || hypot(more_x, more_y) > 1e-6);
    }
    off = hypot(dx - wanted_x, dy - wanted_y);
    if (test_is_in_reach(&place, stroke, wanted_x, wanted_y))
      g_assert_cmpfloat(off, ==, 0.0);
    n_held += off > 0.0;

    //none of the steps about the one that was wanted does that is nearer to it
    for (int angle = 0; angle < 48 && off > 2.0; angle++) {
      for (double part = 0.25; part < 1.0; part += 0.25)
        g_assert_false(test_is_in_reach(&place,
                                        stroke,
                                        wanted_x + cos(angle * G_PI / 24.0) * (off - 1.0) * part,
                                        wanted_y + sin(angle * G_PI / 24.0) * (off - 1.0) * part));
    }
  }
  g_assert_cmpuint(n_held, >, 150);
}

//any number of them, wherever they are as long as each is in reach to begin with
static void
test_several(void)
{
  g_autoptr(GRand) rand = g_rand_new_with_seed(11);

  for (int i = 0; i < 400; i++) {
    const WaytatorVideoPlace place = test_place_new(i % 16, i % 3 != 0);
    const int n = g_rand_int_range(rand, 2, 7);
    WaytatorStroke *strokes[7];
    double dx = g_rand_double_range(rand, -2500, 2500);
    double dy = g_rand_double_range(rand, -2500, 2500);

    for (int j = 0; j < n; j++) {
      strokes[j] = test_random_stroke(rand);
      waytator_video_reach_bring_in(&place, &strokes[j], 1);
      g_assert_true(test_is_in_reach(&place, strokes[j], 0.0, 0.0));
    }
    g_assert_true(waytator_video_reach_hold_step(&place, (const WaytatorStroke *const *) strokes, n, &dx, &dy));
    for (int j = 0; j < n; j++) {
      g_assert_true(test_is_in_reach(&place, strokes[j], dx, dy));
      waytator_stroke_free(strokes[j]);
    }
  }
}

//a slanted line that is pushed into a corner goes along with the pointer there, not in jerks
static void
test_slides(void)
{
  const WaytatorVideoPlace place = test_place_new(0, TRUE);
  g_autoptr(WaytatorStroke) stroke = test_stroke_new(WAYTATOR_TOOL_LINE, 600, 300, 500, 400);
  const WaytatorStroke *strokes[] = { stroke };
  double last_x = 0.0;
  double last_y = 0.0;

  for (int i = 0; i <= 400; i++) {
    double dx = -900.0;
    double dy = -200.0 + i * 2.0;

    g_assert_true(waytator_video_reach_hold_step(&place, strokes, 1, &dx, &dy));
    if (i > 0)
      g_assert_cmpfloat(hypot(dx - last_x, dy - last_y), <, 6.0);
    last_x = dx;
    last_y = dy;
  }
}

//strokes that are further apart than the picture is wide come in each by itself, the others go together
static void
test_brings_in(void)
{
  const WaytatorVideoPlace place = test_place_new(6, TRUE);
  g_autoptr(WaytatorStroke) left = test_stroke_new(WAYTATOR_TOOL_RECTANGLE, 0, 400, 100, 100);
  g_autoptr(WaytatorStroke) near = test_stroke_new(WAYTATOR_TOOL_RECTANGLE, 200, 450, 100, 100);
  g_autoptr(WaytatorStroke) right = test_stroke_new(WAYTATOR_TOOL_RECTANGLE, 1800, 400, 100, 100);
  WaytatorStroke *together[] = { left, near };
  WaytatorStroke *apart[] = { left, right };

  g_assert_false(waytator_video_reach_shows(&place, left));
  g_assert_true(waytator_video_reach_bring_in(&place, together, 2));
  g_assert_false(waytator_video_reach_bring_in(&place, together, 2));
  //72 of the left one's 100 are in the picture, which begins at 400
  g_assert_cmpfloat_with_epsilon(g_array_index(left->points, WaytatorPoint, 0).x, 372, 0.001);
  g_assert_cmpfloat_with_epsilon(g_array_index(left->points, WaytatorPoint, 0).y, 400, 0.001);
  g_assert_cmpfloat_with_epsilon(g_array_index(near->points, WaytatorPoint, 0).x, 572, 0.001);
  g_assert_true(waytator_video_reach_shows(&place, left));

  waytator_stroke_move(left, -372, 0);
  g_assert_true(waytator_video_reach_bring_in(&place, apart, 2));
  g_assert_cmpfloat_with_epsilon(g_array_index(left->points, WaytatorPoint, 0).x, 372, 0.001);
  g_assert_cmpfloat_with_epsilon(g_array_index(right->points, WaytatorPoint, 0).x, 1400 - 72, 0.001);
}

//a line along the edge is half in and stays where it was drawn, and an outline round all of the picture isn't in it
static void
test_shows(void)
{
  const WaytatorVideoPlace place = test_place_new(3, TRUE);
  g_autoptr(WaytatorStroke) edge = test_stroke_new(WAYTATOR_TOOL_LINE, 500, 200, 300, 0);
  g_autoptr(WaytatorStroke) above = test_stroke_new(WAYTATOR_TOOL_LINE, 500, 189, 300, 0);
  g_autoptr(WaytatorStroke) round = test_stroke_new(WAYTATOR_TOOL_RECTANGLE, 300, 100, 1200, 800);
  g_autoptr(WaytatorStroke) empty = test_stroke_new(WAYTATOR_TOOL_TEXT, 600, 400, 0, 0);

  g_assert_true(waytator_video_reach_shows(&place, edge));
  g_assert_true(test_is_in_reach(&place, edge, 0.0, 0.0));
  g_assert_false(waytator_video_reach_shows(&place, above));
  g_assert_false(waytator_video_reach_shows(&place, round));
  g_assert_false(test_is_in_reach(&place, round, 0.0, 0.0));
  round->fill_a = 1.0;
  g_assert_true(waytator_video_reach_shows(&place, round));
  g_assert_true(test_is_in_reach(&place, round, 0.0, 0.0));
  g_assert_true(waytator_video_reach_shows(&place, empty));
  empty->text[0] = '\0';
  g_assert_false(waytator_video_reach_shows(&place, empty));
  g_assert_true(test_is_in_reach(&place, empty, 0.0, 0.0));
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/video-reach/nearest", test_nearest);
  g_test_add_func("/video-reach/several", test_several);
  g_test_add_func("/video-reach/slides", test_slides);
  g_test_add_func("/video-reach/brings-in", test_brings_in);
  g_test_add_func("/video-reach/shows", test_shows);
  return g_test_run();
}
