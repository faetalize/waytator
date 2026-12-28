#pragma once

#include "waytator-types.h"

double waytator_tool_width(WaytatorTool tool);
gboolean waytator_tool_is_shape(WaytatorTool tool);
gboolean waytator_tool_is_non_drawing(WaytatorTool tool);

//the fill is what is inside a rectangle or a circle, and the plate under a text, which only a text on a video has: give
//NULL for one on an image
WaytatorStroke *waytator_stroke_new(WaytatorTool    tool,
                                    double          width,
                                    const GdkRGBA  *color,
                                    const GdkRGBA  *fill_color,
                                    int             blur_type);
void waytator_stroke_add_point(WaytatorStroke *stroke,
                               double          x,
                               double          y);
//pressure runs from 0 to 1 and gives the point a width of its own, see waytator_stroke_point_width
void waytator_stroke_add_pressure_point(WaytatorStroke *stroke,
                                        double          x,
                                        double          y,
                                        double          pressure);
//where the pen or mouse let go
void waytator_stroke_add_release_point(WaytatorStroke *stroke,
                                       double          x,
                                       double          y);
double waytator_stroke_point_width(const WaytatorStroke *stroke,
                                   const WaytatorPoint  *point);
void waytator_stroke_set_last_point(WaytatorStroke *stroke,
                                    double          x,
                                    double          y);
//the box around a stroke before it is turned: the ink of a text or the plate under it when it has a fill, that of key
//caps, the ink of a freehand line, the two points of a shape without its outline. FALSE when there is nothing to put a
//box around
gboolean waytator_stroke_get_bounds(const WaytatorStroke *stroke,
                                    double               *left,
                                    double               *top,
                                    double               *right,
                                    double               *bottom);
//how far an arrow's barbs reach back from its tip, 30 degrees either side of the shaft
double waytator_arrowhead_length(const WaytatorStroke *stroke);
//the point a stroke turns about: where a text starts, so that changing the text leaves it in place, the middle of key
//caps, which is their one point for the same reason, and the middle of the bounds of everything else
void waytator_stroke_get_pivot(const WaytatorStroke *stroke,
                               double               *x,
                               double               *y);
//where a point of the stroke as it was drawn ends up once the stroke is turned, and back
void waytator_stroke_to_image(const WaytatorStroke *stroke,
                              double               *x,
                              double               *y);
void waytator_stroke_from_image(const WaytatorStroke *stroke,
                                double               *x,
                                double               *y);
void waytator_stroke_move(WaytatorStroke *stroke,
                          double          dx,
                          double          dy);
void waytator_stroke_render(cairo_t              *cr,
                            const WaytatorStroke *stroke,
                            cairo_surface_t      *source_surface);
//how much of what is under it a pen or highlighter stroke hides, 0 to 1. the highlighter's is always the same
double waytator_stroke_get_opacity(const WaytatorStroke *stroke);
//n_points of a pen or highlighter stroke from the one at first, in its color but solid, for a stroke that is drawn a
//part at a time while the pen is still down. two parts that share a point join up, and showing all of them together at
//waytator_stroke_get_opacity looks like the whole stroke. shown one by one they would darken where they overlap
void waytator_stroke_render_part(cairo_t              *cr,
                                 const WaytatorStroke *stroke,
                                 guint                 first,
                                 guint                 n_points);
//has text come out equally wide whatever cr is scaled by. cairo rounds each letter to whole pixels otherwise, and a
//video is drawn at one size on screen and at another in the file
void waytator_stroke_unhint_text(cairo_t *cr);
gboolean waytator_stroke_intersects_segment(const WaytatorStroke *stroke,
                                            double                x0,
                                            double                y0,
                                            double                x1,
                                            double                y1,
                                            double                radius);
//a press within radius of the stroke's ink, or anywhere inside a filled shape or a blur
gboolean waytator_stroke_hit(const WaytatorStroke *stroke,
                             double                x,
                             double                y,
                             double                radius);
