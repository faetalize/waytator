#pragma once

#include <gtk/gtk.h>

#include "waytator-capture.h"

G_BEGIN_DECLS

//a selection on the frozen frames, which may run over several screens
typedef struct {
  //on the desktop, in logical pixels
  double x;
  double y;
  double width;
  double height;
  //the size of the picture it makes
  int pixel_width;
  int pixel_height;
} WaytatorCaptureArea;

//where on a screen of size a point moved by the Shift brake stays: on it, short of its far edge, which is the
//first pixel of whatever is next to it
double waytator_capture_keep_on_screen(double value,
                                       double size);

//the smallest rectangle around every screen, in logical pixels on the desktop
void waytator_capture_outputs_get_bounds(GPtrArray    *outputs,
                                         GdkRectangle *bounds);

//the area between two corners on the desktop, each taking in the whole pixel under it. it is lined up with the
//pixels of the sharpest screen it touches, so a selection on one screen takes exactly that screen's pixels.
//FALSE when it touches no screen at all
gboolean waytator_capture_area_from_corners(GPtrArray           *outputs,
                                            double               start_x,
                                            double               start_y,
                                            double               end_x,
                                            double               end_y,
                                            WaytatorCaptureArea *area);

//which of the screens the area's size is shown on, by its index, while its corner at end_x, end_y is dragged: the
//one the corner is on, or with the corner between screens, the nearest one the area is on. -1 for none
int waytator_capture_area_label_output(GPtrArray                 *outputs,
                                       const WaytatorCaptureArea *area,
                                       double                     end_x,
                                       double                     end_y);

//the screens' pixels under the area, at the sharpest one's density, with the others scaled to match: in blocks of
//their own pixels when it is a whole number of times theirs, smoothed otherwise. a part on no screen, between
//screens of different sizes, stays transparent. one too big for that density comes out at the one that fits.
//NULL when there is no memory for it
GdkTexture *waytator_capture_area_create_texture(GPtrArray                 *outputs,
                                                 const WaytatorCaptureArea *area);

//every screen in one picture, laid out as they are on the desktop. NULL when there are none, or no memory for it
GdkTexture *waytator_capture_outputs_create_texture(GPtrArray *outputs);

G_END_DECLS
