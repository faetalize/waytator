#pragma once

//a shortcut drawn as the caps of its keys, on a plate, with its label to the right of them. waytator_stroke_get_bounds and
//waytator_stroke_render call these for a stroke of the Keys tool, everything else goes through those two

#include <cairo.h>

#include "waytator-stroke-types.h"

G_BEGIN_DECLS

//both take a stroke whose text is a shortcut, with a label or without, see waytator_keys_parse_with_label, whose one point
//is the middle of the plate and whose width is the size of the letters, on the caps and in the label alike. both leave out
//its rotation, and can be called from any thread

//the box around the plate, which the caps and the label are on, and so everything they draw on. the point is exactly the
//middle of this box, which turning and mirroring go by. FALSE when the text has no keys in it
gboolean waytator_keycaps_get_bounds(const WaytatorStroke *stroke,
                                     double               *left,
                                     double               *top,
                                     double               *right,
                                     double               *bottom);
//the caps in the stroke's color, with letters in black or white, whichever reads better on it. the label is on the plate and
//not on a cap, so it is white whatever the color, in the letters of a caption
void waytator_keycaps_render(cairo_t              *cr,
                             const WaytatorStroke *stroke);
//adds a box with round corners to the path, like the plate
void waytator_keycaps_add_rounded(cairo_t *cr,
                                  double   x,
                                  double   y,
                                  double   width,
                                  double   height,
                                  double   radius);

G_END_DECLS
