#include "waytator-video-place.h"

#include <math.h>

#include "waytator-stroke.h"

//the turn and the flips on their own, about the origin. whole numbers, so a quarter turn stays exact where cos and sin
//would leave a hair of the other axis in
static cairo_matrix_t
waytator_video_place_get_turn(const WaytatorVideoPlace *place)
{
  static const int cosines[4] = { 1, 0, -1, 0 };
  static const int sines[4] = { 0, 1, 0, -1 };
  const int across = place->flip_horizontal ? -1 : 1;
  const int down = place->flip_vertical ? -1 : 1;
  cairo_matrix_t turn;

  cairo_matrix_init(&turn,
                    across * cosines[place->rotation],
                    down * sines[place->rotation],
                    across * -sines[place->rotation],
                    down * cosines[place->rotation],
                    0.0,
                    0.0);
  return turn;
}

static void
waytator_video_place_set_matrix(WaytatorVideoPlace   *place,
                                const cairo_matrix_t *to_target)
{
  place->to_target = *to_target;
  place->to_source = *to_target;
  cairo_matrix_invert(&place->to_source);
}

//part is what is shown of the source, and fills the rectangle once turned and flipped
static WaytatorVideoPlace
waytator_video_place_new(const WaytatorVideoState   *state,
                         const WaytatorVideoSegment *segment,
                         WaytatorVideoCrop           part,
                         double                      x,
                         double                      y,
                         double                      width,
                         double                      height)
{
  WaytatorVideoPlace place = {
    .x = x,
    .y = y,
    .width = MAX(width, 0.0),
    .height = MAX(height, 0.0),
    .rotation = waytator_video_state_get_rotation(state),
    .flip_horizontal = segment != NULL && segment->flip_horizontal,
    .flip_vertical = segment != NULL && segment->flip_vertical,
    .source_width = waytator_video_state_get_source_width(state),
    .source_height = waytator_video_state_get_source_height(state),
  };
  const gboolean sideways = place.rotation % 2 == 1;
  const double turned_width = MAX(sideways ? part.height : part.width, 1);
  const double turned_height = MAX(sideways ? part.width : part.height, 1);
  const cairo_matrix_t turn = waytator_video_place_get_turn(&place);
  cairo_matrix_t step;
  cairo_matrix_t to_target;

  //about the middle of what is shown, which stays the middle however it is turned
  cairo_matrix_init_translate(&to_target, -(part.x + part.width / 2.0), -(part.y + part.height / 2.0));
  cairo_matrix_multiply(&to_target, &to_target, &turn);
  //never quite nothing, so there is a way back also from a view without any room
  cairo_matrix_init_scale(&step,
                          MAX(place.width / turned_width, 0.0001),
                          MAX(place.height / turned_height, 0.0001));
  cairo_matrix_multiply(&to_target, &to_target, &step);
  cairo_matrix_init_translate(&step, x + place.width / 2.0, y + place.height / 2.0);
  cairo_matrix_multiply(&to_target, &to_target, &step);

  waytator_video_place_set_matrix(&place, &to_target);
  return place;
}

WaytatorVideoPlace
waytator_video_place_new_output(const WaytatorVideoState   *state,
                                const WaytatorVideoSegment *segment,
                                double                      x,
                                double                      y,
                                double                      width,
                                double                      height)
{
  return waytator_video_place_new(state, segment, waytator_video_state_get_crop(state), x, y, width, height);
}

WaytatorVideoPlace
waytator_video_place_new_cropping(const WaytatorVideoState *state,
                                  double                    x,
                                  double                    y,
                                  double                    width,
                                  double                    height)
{
  const WaytatorVideoCrop whole = {
    0,
    0,
    waytator_video_state_get_source_width(state),
    waytator_video_state_get_source_height(state),
  };

  return waytator_video_place_new(state, NULL, whole, x, y, width, height);
}

WaytatorVideoPlace
waytator_video_place_to_pixels(const WaytatorVideoPlace *place,
                               double                    origin_x,
                               double                    origin_y,
                               double                    scale)
{
  WaytatorVideoPlace pixels = *place;
  cairo_matrix_t to_pixels;
  cairo_matrix_t to_target;

  g_return_val_if_fail(scale > 0.0, *place);

  cairo_matrix_init(&to_pixels, scale, 0.0, 0.0, scale, origin_x * scale, origin_y * scale);
  cairo_matrix_multiply(&to_target, &place->to_target, &to_pixels);
  waytator_video_place_set_matrix(&pixels, &to_target);
  pixels.x = (place->x + origin_x) * scale;
  pixels.y = (place->y + origin_y) * scale;
  pixels.width = place->width * scale;
  pixels.height = place->height * scale;
  return pixels;
}

//far less than what shows, and more than what is left of rounding when the same place is worked out another way
#define WAYTATOR_VIDEO_PLACE_SLACK 0.001

static gboolean
waytator_video_place_near(double first,
                          double second)
{
  return fabs(first - second) < WAYTATOR_VIDEO_PLACE_SLACK;
}

gboolean
waytator_video_place_equal(const WaytatorVideoPlace *first,
                           const WaytatorVideoPlace *second)
{
  //the flips by themselves too: both of them put the picture where half a turn does, but leave a text upright
  if (first->flip_horizontal != second->flip_horizontal
      || first->flip_vertical != second->flip_vertical
      || first->source_width != second->source_width
      || first->source_height != second->source_height
      || !waytator_video_place_near(first->x, second->x)
      || !waytator_video_place_near(first->y, second->y)
      || !waytator_video_place_near(first->width, second->width)
      || !waytator_video_place_near(first->height, second->height))
    return FALSE;

  //opposite corners of the source say where all of it is once the flips are the same
  for (int corner = 0; corner < 2; corner++) {
    double first_x = corner * first->source_width;
    double first_y = corner * first->source_height;
    double second_x = first_x;
    double second_y = first_y;

    waytator_video_place_point_to_target(first, &first_x, &first_y);
    waytator_video_place_point_to_target(second, &second_x, &second_y);
    if (!waytator_video_place_near(first_x, second_x) || !waytator_video_place_near(first_y, second_y))
      return FALSE;
  }

  return TRUE;
}

void
waytator_video_place_point_to_target(const WaytatorVideoPlace *place,
                                     double                   *x,
                                     double                   *y)
{
  cairo_matrix_transform_point(&place->to_target, x, y);
}

void
waytator_video_place_point_to_source(const WaytatorVideoPlace *place,
                                     double                   *x,
                                     double                   *y)
{
  cairo_matrix_transform_point(&place->to_source, x, y);
}

void
waytator_video_place_step_to_source(const WaytatorVideoPlace *place,
                                    double                   *dx,
                                    double                   *dy)
{
  cairo_matrix_t back = waytator_video_place_get_turn(place);

  cairo_matrix_invert(&back);
  cairo_matrix_transform_distance(&back, dx, dy);
}

double
waytator_video_place_get_scale(const WaytatorVideoPlace *place)
{
  const cairo_matrix_t *matrix = &place->to_target;

  //between the scales across and down, which are nearly the same
  return sqrt(fabs(matrix->xx * matrix->yy - matrix->xy * matrix->yx));
}

static gboolean
waytator_video_place_has_anchor(const WaytatorStroke *stroke)
{
  return stroke->tool == WAYTATOR_TOOL_TEXT || stroke->tool == WAYTATOR_TOOL_KEYS;
}

cairo_matrix_t
waytator_video_place_get_stroke_matrix(const WaytatorVideoPlace *place,
                                       const WaytatorStroke     *stroke)
{
  cairo_matrix_t matrix;
  double left;
  double top;
  double right;
  double bottom;
  double x;
  double y;

  if (!waytator_video_place_has_anchor(stroke)
      || (!place->flip_horizontal && !place->flip_vertical)
      || !waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom))
    return place->to_target;

  x = (left + right) / 2.0;
  y = (top + bottom) / 2.0;
  waytator_stroke_to_image(stroke, &x, &y);

  //along the lines of the text and not those of the picture, or a text turned to stand upright in a turned picture ends
  //up on its head. cairo has whatever is added last happen first
  cairo_matrix_init_translate(&matrix, x, y);
  cairo_matrix_rotate(&matrix, stroke->rotation);
  cairo_matrix_scale(&matrix, place->flip_horizontal ? -1.0 : 1.0, place->flip_vertical ? -1.0 : 1.0);
  cairo_matrix_rotate(&matrix, -stroke->rotation);
  cairo_matrix_translate(&matrix, -x, -y);
  cairo_matrix_multiply(&matrix, &matrix, &place->to_target);
  return matrix;
}

double
waytator_video_place_get_upright_rotation(const WaytatorVideoPlace *place)
{
  //the short way round, a turn is shown as an angle too. the flips don't matter, a text is mirrored back first
  static const double rotations[4] = { 0.0, -G_PI / 2.0, G_PI, G_PI / 2.0 };

  return rotations[place->rotation];
}

void
waytator_video_place_get_anchor(const WaytatorVideoPlace *place,
                                const WaytatorStroke     *stroke,
                                double                   *x,
                                double                   *y)
{
  const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(place, stroke);

  //the start of a text and the middle of keys are what they turn about
  waytator_stroke_get_pivot(stroke, x, y);
  cairo_matrix_transform_point(&matrix, x, y);
}

void
waytator_video_place_set_anchor(const WaytatorVideoPlace *place,
                                WaytatorStroke           *stroke,
                                double                    x,
                                double                    y)
{
  WaytatorPoint point = { x, y, 1.0 };
  double drawn_x;
  double drawn_y;

  g_return_if_fail(waytator_video_place_has_anchor(stroke));

  waytator_video_place_point_to_source(place, &point.x, &point.y);
  g_array_set_size(stroke->points, 0);
  g_array_append_val(stroke->points, point);

  //mirroring a text about its middle puts its start as far off from any point, so what it is off by from this one is
  //what it takes to get it right
  waytator_video_place_get_anchor(place, stroke, &drawn_x, &drawn_y);
  waytator_video_place_point_to_source(place, &drawn_x, &drawn_y);
  waytator_stroke_move(stroke, point.x - drawn_x, point.y - drawn_y);
}
