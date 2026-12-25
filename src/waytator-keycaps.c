#include "waytator-keycaps.h"

gboolean
waytator_keycaps_get_bounds(const WaytatorStroke *stroke,
                            double               *left,
                            double               *top,
                            double               *right,
                            double               *bottom)
{
  (void) stroke;
  (void) left;
  (void) top;
  (void) right;
  (void) bottom;

  return FALSE;
}

void
waytator_keycaps_render(cairo_t              *cr,
                        const WaytatorStroke *stroke)
{
  (void) cr;
  (void) stroke;
}
