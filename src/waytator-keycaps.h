#pragma once

//a shortcut drawn as the caps of its keys. waytator_stroke_get_bounds and waytator_stroke_render call these for a
//stroke of the Keys tool, everything else goes through those two

#include <cairo.h>

#include "waytator-stroke-types.h"

G_BEGIN_DECLS

//both take a stroke whose text is a shortcut, see waytator-keys.h, whose one point is the middle of the caps and whose
//width is the size of their letters. both leave out its rotation, and can be called from any thread

//the box around the caps and the plate under them, everything they draw on. the point is exactly the middle of this box,
//which turning and mirroring go by. FALSE when the text has no keys in it
gboolean waytator_keycaps_get_bounds(const WaytatorStroke *stroke,
                                     double               *left,
                                     double               *top,
                                     double               *right,
                                     double               *bottom);
//in the stroke's color, with letters in black or white, whichever reads better on it
void waytator_keycaps_render(cairo_t              *cr,
                             const WaytatorStroke *stroke);

G_END_DECLS
