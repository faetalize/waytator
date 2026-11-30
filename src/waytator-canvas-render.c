#include "waytator-window-private.h"

#include "waytator-render.h"
#include "waytator-stroke.h"

static void
waytator_window_draw_eraser_dual_ring(cairo_t *cr,
                                      double   x,
                                      double   y,
                                      double   radius,
                                      double   scale)
{
  const double outer_width = 2.5 / scale;
  const double inner_width = 1.25 / scale;

  cairo_arc(cr, x, y, radius, 0.0, 2.0 * G_PI);
  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.95);
  cairo_set_line_width(cr, outer_width);
  cairo_stroke_preserve(cr);
  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
  cairo_set_line_width(cr, inner_width);
  cairo_stroke(cr);
}

static void
waytator_window_draw_eraser_dashed_ring(cairo_t *cr,
                                        double   x,
                                        double   y,
                                        double   radius,
                                        double   scale)
{
  const double line_width = 2.0 / scale;
  const double dash[] = { 8.0 / scale, 5.0 / scale };

  cairo_arc(cr, x, y, radius, 0.0, 2.0 * G_PI);
  cairo_set_line_width(cr, line_width);
  cairo_set_dash(cr, dash, G_N_ELEMENTS(dash), 0.0);
  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
  cairo_stroke_preserve(cr);
  cairo_set_dash(cr, dash, G_N_ELEMENTS(dash), dash[0]);
  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.95);
  cairo_stroke(cr);
  cairo_set_dash(cr, NULL, 0, 0.0);
}

static void
waytator_window_draw_eraser_pattern(cairo_t *cr,
                                    double   x,
                                    double   y,
                                    double   radius,
                                    double   scale)
{
  const double stripe_spacing = 7.0 / scale;
  const double stripe_width = 1.5 / scale;
  const double extent = radius * 2.0 + stripe_spacing * 2.0;

  cairo_arc(cr, x, y, radius, 0.0, 2.0 * G_PI);
  cairo_clip_preserve(cr);
  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.28);
  cairo_fill(cr);

  for (double offset = -extent; offset <= extent; offset += stripe_spacing) {
    cairo_move_to(cr, x - radius + offset, y + radius);
    cairo_line_to(cr, x + radius + offset, y - radius);
  }

  cairo_set_line_width(cr, stripe_width);
  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.55);
  cairo_stroke(cr);
}

static void
waytator_window_draw_eraser_preview(WaytatorWindow *self,
                                    cairo_t        *cr,
                                    double          scale,
                                    double          radius)
{
  switch (self->eraser_style) {
  case WAYTATOR_ERASER_STYLE_DASHED_RING:
    waytator_window_draw_eraser_dashed_ring(cr, self->pointer_x, self->pointer_y, radius, scale);
    break;
  case WAYTATOR_ERASER_STYLE_PATTERN:
    waytator_window_draw_eraser_pattern(cr, self->pointer_x, self->pointer_y, radius, scale);
    break;
  case WAYTATOR_ERASER_STYLE_DUAL_RING:
  default:
    waytator_window_draw_eraser_dual_ring(cr, self->pointer_x, self->pointer_y, radius, scale);
    break;
  }
}

void
waytator_window_drawing_area_draw(GtkDrawingArea *area,
                                  cairo_t        *cr,
                                  int             width,
                                  int             height,
                                  gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const int image_width = self->texture != NULL
                        ? gdk_paintable_get_intrinsic_width(GDK_PAINTABLE(self->texture))
                        : 0;
  const int image_height = self->texture != NULL
                         ? gdk_paintable_get_intrinsic_height(GDK_PAINTABLE(self->texture))
                         : 0;
  GPtrArray *strokes = waytator_window_strokes(self);
  double scale_x;
  double scale_y;

  if (strokes == NULL || width <= 0 || height <= 0 || image_width <= 0 || image_height <= 0)
    return;

  //the canvas view lays the image out to fill the drawing area exactly
  scale_x = (double) width / image_width;
  scale_y = (double) height / image_height;

  cairo_save(cr);
  cairo_rectangle(cr, 0, 0, width, height);
  cairo_clip(cr);
  cairo_scale(cr, scale_x, scale_y);
  waytator_render_strokes(cr,
                          strokes,
                          self->image_surface,
                          self->allow_highlighter_overlap,
                          waytator_stroke_render);

  cairo_restore(cr);

  if (self->active_tool == WAYTATOR_TOOL_CROP && self->drawing) {
    const double crop_left = MIN(self->crop_start_x, self->crop_end_x);
    const double crop_top = MIN(self->crop_start_y, self->crop_end_y);
    const double crop_width = fabs(self->crop_end_x - self->crop_start_x);
    const double crop_height = fabs(self->crop_end_y - self->crop_start_y);
    const double rect_x = crop_left * scale_x;
    const double rect_y = crop_top * scale_y;
    const double rect_width = crop_width * scale_x;
    const double rect_height = crop_height * scale_y;
    const double dash[] = { 8.0, 6.0 };

    if (rect_width > 0.0 && rect_height > 0.0) {
      cairo_save(cr);
      cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
      cairo_rectangle(cr, 0, 0, width, height);
      cairo_rectangle(cr, rect_x, rect_y, rect_width, rect_height);
      cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.4);
      cairo_fill(cr);

      cairo_rectangle(cr, rect_x, rect_y, rect_width, rect_height);
      cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
      cairo_set_line_width(cr, 2.0);
      cairo_set_dash(cr, dash, G_N_ELEMENTS(dash), 0.0);
      cairo_stroke(cr);
      cairo_restore(cr);
    }
  }

  if (self->pointer_in
      && (!self->drawing || self->active_tool == WAYTATOR_TOOL_ERASER)
      && waytator_window_shows_preview(self)) {
    //where the pointer is over the image now that this frame is laid out. the last motion was measured against
    //where the image was before, which a pan or zoom since has moved
    if (!self->drawing && self->pointer_over_canvas) {
      const graphene_point_t viewport_point = GRAPHENE_POINT_INIT(self->pointer_viewport_x, self->pointer_viewport_y);
      graphene_point_t point;

      if (gtk_widget_compute_point(GTK_WIDGET(self->canvas_view), GTK_WIDGET(area), &viewport_point, &point))
        waytator_window_get_image_point(self, point.x, point.y, TRUE, &self->pointer_x, &self->pointer_y);
    }

    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_clip(cr);
    cairo_scale(cr, scale_x, scale_y);

    double tool_width = self->tool_widths[self->active_tool];
    GdkRGBA tool_color = self->tool_colors[self->active_tool];
    const double scale = scale_x;

    if (self->active_tool == WAYTATOR_TOOL_TEXT) {
      cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
      cairo_set_font_size(cr, tool_width);
      cairo_move_to(cr, self->pointer_x, self->pointer_y);
      cairo_set_source_rgba(cr, tool_color.red, tool_color.green, tool_color.blue, tool_color.alpha);
      cairo_show_text(cr, "T");
    } else {
      if (self->active_tool == WAYTATOR_TOOL_ERASER) {
        waytator_window_draw_eraser_preview(self, cr, scale, waytator_window_eraser_radius(self));
      } else if (self->active_tool == WAYTATOR_TOOL_MARKER) {
        cairo_rectangle(cr,
                        self->pointer_x - tool_width / 4.0,
                        self->pointer_y - tool_width / 2.0,
                        tool_width / 2.0,
                        tool_width);
        cairo_set_source_rgba(cr, tool_color.red, tool_color.green, tool_color.blue, 0.45);
        cairo_fill(cr);
      } else if (self->active_tool == WAYTATOR_TOOL_BLUR) {
        cairo_arc(cr, self->pointer_x, self->pointer_y, tool_width / 2.0, 0.0, 2.0 * G_PI);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.6);
        cairo_fill(cr);
      } else {
        cairo_arc(cr, self->pointer_x, self->pointer_y, tool_width / 2.0, 0.0, 2.0 * G_PI);
        cairo_set_source_rgba(cr, tool_color.red, tool_color.green, tool_color.blue, tool_color.alpha);
        cairo_fill(cr);
      }
    }
    cairo_restore(cr);
  }
}
