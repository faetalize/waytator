#include "waytator-annotate.h"

const char *
waytator_annotate_get_icon_name(WaytatorTool tool)
{
  (void) tool;

  return "waytator-shapes-symbolic";
}

gboolean
waytator_annotate_has_size(WaytatorTool tool)
{
  (void) tool;

  return FALSE;
}

gboolean
waytator_annotate_has_text_size(WaytatorTool tool)
{
  (void) tool;

  return FALSE;
}

gboolean
waytator_annotate_has_size_presets(WaytatorTool tool)
{
  (void) tool;

  return FALSE;
}

double
waytator_annotate_get_size_preset(WaytatorTool tool,
                                  guint        index)
{
  (void) tool;
  (void) index;

  return 1.0;
}

double
waytator_annotate_clamp_size(WaytatorTool tool,
                             double       size)
{
  (void) tool;

  return size;
}

double
waytator_annotate_get_size_scale(int source_width,
                                 int source_height)
{
  return MIN(source_width, source_height) / 1080.0;
}

void
waytator_annotate_snap_end(WaytatorTool tool,
                           double       start_x,
                           double       start_y,
                           double      *x,
                           double      *y)
{
  (void) tool;
  (void) start_x;
  (void) start_y;
  (void) x;
  (void) y;
}

const char *
waytator_annotate_get_cursor_name(WaytatorHandle handle,
                                  gboolean       held)
{
  (void) handle;
  (void) held;

  return NULL;
}

WaytatorSelectMetrics
waytator_annotate_get_metrics(double   scale,
                              gboolean is_touch)
{
  (void) scale;
  (void) is_touch;

  return (WaytatorSelectMetrics) { 0 };
}

gboolean
waytator_annotate_is_unchanged(const WaytatorStroke *stroke,
                               const WaytatorStroke *original)
{
  (void) stroke;
  (void) original;

  return FALSE;
}

gboolean
waytator_annotate_get_selection_area(const WaytatorStroke *stroke,
                                     const cairo_matrix_t *to_screen,
                                     WaytatorSelectArea   *area)
{
  (void) stroke;
  (void) to_screen;
  (void) area;

  return FALSE;
}

void
waytator_annotate_draw_selection(cairo_t              *cr,
                                 const WaytatorStroke *stroke,
                                 const cairo_matrix_t *to_screen)
{
  (void) cr;
  (void) stroke;
  (void) to_screen;
}

gboolean
waytator_annotate_get_group_area(const WaytatorStroke *const *strokes,
                                 guint                        n_strokes,
                                 const cairo_matrix_t        *to_screen,
                                 WaytatorSelectArea          *area)
{
  (void) strokes;
  (void) n_strokes;
  (void) to_screen;
  (void) area;

  return FALSE;
}

void
waytator_annotate_draw_group(cairo_t                  *cr,
                             const WaytatorSelectArea *area)
{
  (void) cr;
  (void) area;
}
