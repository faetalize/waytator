#pragma once

//where the picture of a video ends up on a view or in a file, for everything that draws on it or presses on it. the
//source is the upright source picture in its own pixels, which objects and the crop are measured in, and the target is
//whatever is drawn on: the view in its own units, the screen's pixels, or a frame of the result. plain arithmetic

#include <cairo.h>

#include "waytator-video-edit.h"

G_BEGIN_DECLS

//only made by the functions below, so the parts always go together. holds nothing to free
typedef struct {
  //a source point to its target point, and back. the scales across and down can differ a little, the size of a file is
  //rounded to even numbers each way
  cairo_matrix_t to_target;
  cairo_matrix_t to_source;
  //the part of the target the picture shows in, nothing is drawn outside it
  double x;
  double y;
  double width;
  double height;
  //what the edit does to the picture on the way: quarter turns clockwise, then the segment's flips
  int rotation;
  gboolean flip_horizontal;
  gboolean flip_vertical;
  //the size of the whole source picture
  int source_width;
  int source_height;
} WaytatorVideoPlace;

//the result, cropped, turned and flipped, filling a rectangle of the target. the flips are the segment's, or none for
//NULL, which is what a segment that is gone from the state leaves
WaytatorVideoPlace waytator_video_place_new_output(const WaytatorVideoState   *state,
                                                   const WaytatorVideoSegment *segment,
                                                   double                      x,
                                                   double                      y,
                                                   double                      width,
                                                   double                      height);
//the whole picture turned but neither cropped nor flipped, the way it is shown while cropping
WaytatorVideoPlace waytator_video_place_new_cropping(const WaytatorVideoState *state,
                                                     double                    x,
                                                     double                    y,
                                                     double                    width,
                                                     double                    height);
//a view's place in the pixels of the screen, for a view that starts at origin on its surface, with scale pixels to each
//of its units: what was at p is at (p + origin) * scale
WaytatorVideoPlace waytator_video_place_to_pixels(const WaytatorVideoPlace *place,
                                                  double                    origin_x,
                                                  double                    origin_y,
                                                  double                    scale);
//whether everything drawn on one lands on the same pixels on the other
gboolean waytator_video_place_equal(const WaytatorVideoPlace *first,
                                    const WaytatorVideoPlace *second);

//a point of the source on the target, and back. neither is held to the picture
void waytator_video_place_point_to_target(const WaytatorVideoPlace *place,
                                          double                   *x,
                                          double                   *y);
void waytator_video_place_point_to_source(const WaytatorVideoPlace *place,
                                          double                   *x,
                                          double                   *y);
//a step as it looks on the target, right being right, as the step to make in the source. turned and mirrored but not
//scaled, so it stays a number of source pixels: for keys that nudge
void waytator_video_place_step_to_source(const WaytatorVideoPlace *place,
                                         double                   *dx,
                                         double                   *dy);
//how many units of the target one pixel of the source takes, for sizes that stay the same on screen
double waytator_video_place_get_scale(const WaytatorVideoPlace *place);

//what a stroke is drawn with: to_target, save for a text or keys in a mirrored picture. those are mirrored a second
//time about the middle of their own box, which leaves them where they are and readable. only for drawing: the box and
//its handles are the same either way, so what is pressed and dragged always goes through the place itself
cairo_matrix_t waytator_video_place_get_stroke_matrix(const WaytatorVideoPlace *place,
                                                      const WaytatorStroke     *stroke);
//the rotation that has a new text or keys stand upright on the target
double waytator_video_place_get_upright_rotation(const WaytatorVideoPlace *place);
//where a text starts on the target as it is drawn, mirrored picture or not, and the middle of the caps for keys. keep it
//from before a text is retyped or given another size and put the new one there, since its middle and so the mirroring
//move with its box
void waytator_video_place_get_anchor(const WaytatorVideoPlace *place,
                                     const WaytatorStroke     *stroke,
                                     double                   *x,
                                     double                   *y);
//gives a text or keys the one point that puts its anchor there. the text, size and rotation have to be set by then
void waytator_video_place_set_anchor(const WaytatorVideoPlace *place,
                                     WaytatorStroke           *stroke,
                                     double                    x,
                                     double                    y);

G_END_DECLS
