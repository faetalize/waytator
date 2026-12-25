#include "waytator-video-place.h"

static WaytatorVideoPlace
waytator_video_place_new(const WaytatorVideoState *state,
                         double                    x,
                         double                    y,
                         double                    width,
                         double                    height)
{
  WaytatorVideoPlace place = {
    .x = x,
    .y = y,
    .width = width,
    .height = height,
    .rotation = waytator_video_state_get_rotation(state),
    .source_width = waytator_video_state_get_source_width(state),
    .source_height = waytator_video_state_get_source_height(state),
  };

  cairo_matrix_init_identity(&place.to_target);
  cairo_matrix_init_identity(&place.to_source);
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
  WaytatorVideoPlace place = waytator_video_place_new(state, x, y, width, height);

  if (segment != NULL) {
    place.flip_horizontal = segment->flip_horizontal;
    place.flip_vertical = segment->flip_vertical;
  }
  return place;
}

WaytatorVideoPlace
waytator_video_place_new_cropping(const WaytatorVideoState *state,
                                  double                    x,
                                  double                    y,
                                  double                    width,
                                  double                    height)
{
  return waytator_video_place_new(state, x, y, width, height);
}

WaytatorVideoPlace
waytator_video_place_to_pixels(const WaytatorVideoPlace *place,
                               double                    origin_x,
                               double                    origin_y,
                               double                    scale)
{
  (void) origin_x;
  (void) origin_y;
  (void) scale;

  return *place;
}

gboolean
waytator_video_place_equal(const WaytatorVideoPlace *first,
                           const WaytatorVideoPlace *second)
{
  return first == second;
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
  (void) place;
  (void) dx;
  (void) dy;
}

double
waytator_video_place_get_scale(const WaytatorVideoPlace *place)
{
  (void) place;

  return 1.0;
}

cairo_matrix_t
waytator_video_place_get_stroke_matrix(const WaytatorVideoPlace *place,
                                       const WaytatorStroke     *stroke)
{
  (void) stroke;

  return place->to_target;
}

double
waytator_video_place_get_upright_rotation(const WaytatorVideoPlace *place)
{
  (void) place;

  return 0.0;
}

void
waytator_video_place_get_anchor(const WaytatorVideoPlace *place,
                                const WaytatorStroke     *stroke,
                                double                   *x,
                                double                   *y)
{
  (void) place;
  (void) stroke;

  *x = 0.0;
  *y = 0.0;
}

void
waytator_video_place_set_anchor(const WaytatorVideoPlace *place,
                                WaytatorStroke           *stroke,
                                double                    x,
                                double                    y)
{
  (void) place;
  (void) stroke;
  (void) x;
  (void) y;
}
