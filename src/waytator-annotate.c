#include "waytator-annotate.h"

#include <math.h>
#include <string.h>

#include "waytator-stroke.h"

//sizes on screen, the same at every zoom
#define WAYTATOR_ANNOTATE_PADDING 6.0
#define WAYTATOR_ANNOTATE_KNOB_DISTANCE 26.0
#define WAYTATOR_ANNOTATE_HANDLE_RADIUS 5.0
#define WAYTATOR_ANNOTATE_KNOB_RADIUS 7.0
#define WAYTATOR_ANNOTATE_REACH 10.0
//a finger covers more than a pointer does
#define WAYTATOR_ANNOTATE_TOUCH_REACH 22.0

const char *
waytator_annotate_get_icon_name(WaytatorTool tool)
{
  switch (tool) {
  case WAYTATOR_TOOL_PAN:
    return "waytator-pan-symbolic";
  case WAYTATOR_TOOL_SELECT:
    return "waytator-select-symbolic";
  case WAYTATOR_TOOL_CROP:
    return "waytator-crop-symbolic";
  case WAYTATOR_TOOL_BRUSH:
    return "waytator-pencil-symbolic";
  case WAYTATOR_TOOL_MARKER:
    return "waytator-highlight-symbolic";
  case WAYTATOR_TOOL_ERASER:
    return "waytator-eraser-symbolic";
  case WAYTATOR_TOOL_RECTANGLE:
    return "waytator-rectangle-symbolic";
  case WAYTATOR_TOOL_CIRCLE:
    return "waytator-circle-symbolic";
  case WAYTATOR_TOOL_LINE:
    return "waytator-line-symbolic";
  case WAYTATOR_TOOL_ARROW:
    return "waytator-arrow-symbolic";
  case WAYTATOR_TOOL_OCR:
    return "waytator-scanner-symbolic";
  case WAYTATOR_TOOL_TEXT:
    return "waytator-text-symbolic";
  case WAYTATOR_TOOL_BLUR:
    return "waytator-blur-symbolic";
  case WAYTATOR_TOOL_COLOR:
    return "waytator-color-symbolic";
  case WAYTATOR_TOOL_KEYS:
    return "waytator-keys-symbolic";
  default:
    return "waytator-shapes-symbolic";
  }
}

const char *
waytator_annotate_get_tool_name(WaytatorTool tool)
{
  switch (tool) {
  case WAYTATOR_TOOL_BRUSH:
    return "Brush";
  case WAYTATOR_TOOL_MARKER:
    return "Highlighter";
  case WAYTATOR_TOOL_RECTANGLE:
    return "Rectangle";
  case WAYTATOR_TOOL_CIRCLE:
    return "Circle";
  case WAYTATOR_TOOL_LINE:
    return "Line";
  case WAYTATOR_TOOL_ARROW:
    return "Arrow";
  case WAYTATOR_TOOL_TEXT:
    return "Text";
  case WAYTATOR_TOOL_BLUR:
    return "Blur";
  case WAYTATOR_TOOL_KEYS:
    return "Keys";
  default:
    g_return_val_if_reached("");
  }
}

gboolean
waytator_annotate_has_size(WaytatorTool tool)
{
  return !waytator_tool_is_non_drawing(tool);
}

gboolean
waytator_annotate_has_text_size(WaytatorTool tool)
{
  return waytator_tool_has_words(tool);
}

gboolean
waytator_annotate_has_size_presets(WaytatorTool tool)
{
  return waytator_annotate_has_size(tool) && !waytator_annotate_has_text_size(tool);
}

gboolean
waytator_annotate_has_fill(WaytatorTool tool,
                           gboolean     on_video)
{
  return tool == WAYTATOR_TOOL_RECTANGLE
      || tool == WAYTATOR_TOOL_CIRCLE
      || (on_video && tool == WAYTATOR_TOOL_TEXT);
}

double
waytator_annotate_get_size_preset(WaytatorTool tool,
                                  guint        index)
{
  static const double strokes[WAYTATOR_N_SIZE_PRESETS] = { 8.0, 14.0, 24.0 };
  static const double marker[WAYTATOR_N_SIZE_PRESETS] = { 16.0, 24.0, 40.0 };
  static const double eraser[WAYTATOR_N_SIZE_PRESETS] = { 16.0, 28.0, 48.0 };
  static const double blur[WAYTATOR_N_SIZE_PRESETS] = { 20.0, 32.0, 56.0 };

  g_return_val_if_fail(index < WAYTATOR_N_SIZE_PRESETS, 1.0);

  switch (tool) {
  case WAYTATOR_TOOL_MARKER:
    return marker[index];
  case WAYTATOR_TOOL_ERASER:
    return eraser[index];
  case WAYTATOR_TOOL_BLUR:
    return blur[index];
  default:
    return strokes[index];
  }
}

void
waytator_annotate_get_size_limits(WaytatorTool tool,
                                  double      *min,
                                  double      *max)
{
  const gboolean is_text = waytator_annotate_has_text_size(tool);

  *min = is_text ? 8.0 : 1.0;
  *max = is_text ? 200.0 : 100.0;
}

double
waytator_annotate_clamp_size(WaytatorTool tool,
                             double       size)
{
  double min;
  double max;

  waytator_annotate_get_size_limits(tool, &min, &max);
  return CLAMP(round(size), min, max);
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
  const double dx = *x - start_x;
  const double dy = *y - start_y;

  if (fabs(dx) < 0.0001 && fabs(dy) < 0.0001)
    return;

  if (tool == WAYTATOR_TOOL_LINE || tool == WAYTATOR_TOOL_ARROW) {
    const double distance = hypot(dx, dy);
    const double angle = round(atan2(dy, dx) / (G_PI / 4.0)) * (G_PI / 4.0);

    *x = start_x + cos(angle) * distance;
    *y = start_y + sin(angle) * distance;
  } else if (tool == WAYTATOR_TOOL_RECTANGLE || tool == WAYTATOR_TOOL_CIRCLE) {
    const double side = MAX(fabs(dx), fabs(dy));

    *x = start_x + (dx < 0.0 ? -side : side);
    *y = start_y + (dy < 0.0 ? -side : side);
  }
}

const char *
waytator_annotate_get_cursor_name(WaytatorHandle handle,
                                  gboolean       held)
{
  switch (handle) {
  case WAYTATOR_HANDLE_NONE:
    return NULL;
  case WAYTATOR_HANDLE_MOVE:
    return "move";
  case WAYTATOR_HANDLE_ROTATE:
    return held ? "grabbing" : "grab";
  default:
    //the corners turn with the stroke, an arrow along one of the screen's diagonals would point the wrong way
    return "crosshair";
  }
}

WaytatorSelectMetrics
waytator_annotate_get_metrics(double   scale,
                              gboolean is_touch)
{
  return (WaytatorSelectMetrics) {
    .padding = WAYTATOR_ANNOTATE_PADDING / scale,
    .knob_distance = WAYTATOR_ANNOTATE_KNOB_DISTANCE / scale,
    .reach = (is_touch ? WAYTATOR_ANNOTATE_TOUCH_REACH : WAYTATOR_ANNOTATE_REACH) / scale,
  };
}

//a drag only ever moves the points, turns the stroke or resizes a text
gboolean
waytator_annotate_is_unchanged(const WaytatorStroke *stroke,
                               const WaytatorStroke *original)
{
  return stroke->rotation == original->rotation
      && stroke->width == original->width
      && stroke->points->len == original->points->len
      && memcmp(stroke->points->data, original->points->data, stroke->points->len * sizeof(WaytatorPoint)) == 0;
}

//the box of a stroke and the sizes around it, with how the picture lies on screen taken into account. FALSE for a
//stroke without ink and for a picture that takes no room
static gboolean
waytator_annotate_get_frame(const WaytatorStroke  *stroke,
                            const cairo_matrix_t  *to_screen,
                            WaytatorSelectMetrics *metrics,
                            WaytatorSelectBox     *box)
{
  //the scales across and down can differ by a rounding, this is between them. turning and mirroring don't change it
  const double scale = sqrt(fabs(to_screen->xx * to_screen->yy - to_screen->xy * to_screen->yx));

  if (!(scale > 0.0))
    return FALSE;

  *metrics = waytator_annotate_get_metrics(scale, FALSE);
  return waytator_select_get_frame(stroke, metrics, box);
}

static void
waytator_annotate_grow_area(WaytatorSelectArea *area,
                            double              x,
                            double              y)
{
  area->left = MIN(area->left, x);
  area->top = MIN(area->top, y);
  area->right = MAX(area->right, x);
  area->bottom = MAX(area->bottom, y);
}

static void
waytator_annotate_grow_area_by_box(WaytatorSelectArea      *area,
                                   const WaytatorSelectBox *box,
                                   const cairo_matrix_t    *to_screen)
{
  for (int corner = 0; corner < 4; corner++) {
    double x;
    double y;

    waytator_select_box_point(box, (corner & 1) ? 1.0 : -1.0, (corner & 2) ? 1.0 : -1.0, &x, &y);
    cairo_matrix_transform_point(to_screen, &x, &y);
    waytator_annotate_grow_area(area, x, y);
  }
}

static void
waytator_annotate_pad_area(WaytatorSelectArea *area,
                           double              padding)
{
  area->left -= padding;
  area->top -= padding;
  area->right += padding;
  area->bottom += padding;
}

gboolean
waytator_annotate_get_selection_area(const WaytatorStroke *stroke,
                                     const cairo_matrix_t *to_screen,
                                     WaytatorSelectArea   *area)
{
  WaytatorSelectMetrics metrics;
  WaytatorSelectBox box;
  double x;
  double y;

  if (!waytator_annotate_get_frame(stroke, to_screen, &metrics, &box))
    return FALSE;

  *area = (WaytatorSelectArea) { G_MAXDOUBLE, G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
  waytator_annotate_grow_area_by_box(area, &box, to_screen);
  if (waytator_select_get_frame_handle(stroke, &metrics, &box, WAYTATOR_HANDLE_ROTATE, &x, &y)) {
    cairo_matrix_transform_point(to_screen, &x, &y);
    waytator_annotate_grow_area(area, x, y);
  }

  //the knob is a little wider than the point it sits on
  waytator_annotate_pad_area(area, WAYTATOR_ANNOTATE_KNOB_RADIUS);
  return TRUE;
}

//light over dark, so it shows on any picture
static void
waytator_annotate_stroke_path(cairo_t  *cr,
                              gboolean  dashed)
{
  const double dash[] = { 5.0, 4.0 };

  cairo_set_dash(cr, NULL, 0, 0.0);
  cairo_set_line_width(cr, 2.5);
  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.55);
  cairo_stroke_preserve(cr);
  if (dashed)
    cairo_set_dash(cr, dash, G_N_ELEMENTS(dash), 0.0);
  cairo_set_line_width(cr, 1.5);
  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
  cairo_stroke(cr);
  cairo_set_dash(cr, NULL, 0, 0.0);
}

static void
waytator_annotate_draw_handle(cairo_t *cr,
                              double   x,
                              double   y,
                              double   radius)
{
  cairo_new_path(cr);
  cairo_arc(cr, x, y, radius, 0.0, 2.0 * G_PI);
  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
  cairo_fill_preserve(cr);
  cairo_set_line_width(cr, 1.5);
  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.7);
  cairo_stroke(cr);
}

void
waytator_annotate_draw_selection(cairo_t              *cr,
                                 const WaytatorStroke *stroke,
                                 const cairo_matrix_t *to_screen)
{
  static const WaytatorHandle handles[] = {
    WAYTATOR_HANDLE_TOP_LEFT,
    WAYTATOR_HANDLE_TOP_RIGHT,
    WAYTATOR_HANDLE_BOTTOM_RIGHT,
    WAYTATOR_HANDLE_BOTTOM_LEFT,
    WAYTATOR_HANDLE_START,
    WAYTATOR_HANDLE_END,
  };
  WaytatorSelectMetrics metrics;
  WaytatorSelectBox box;
  double x;
  double y;

  if (!waytator_annotate_get_frame(stroke, to_screen, &metrics, &box))
    return;

  cairo_save(cr);
  cairo_new_path(cr);
  for (int corner = 0; corner < 4; corner++) {
    //round the box, not across it
    static const double across[4][2] = { { -1.0, -1.0 }, { 1.0, -1.0 }, { 1.0, 1.0 }, { -1.0, 1.0 } };

    waytator_select_box_point(&box, across[corner][0], across[corner][1], &x, &y);
    cairo_matrix_transform_point(to_screen, &x, &y);
    cairo_line_to(cr, x, y);
  }
  cairo_close_path(cr);
  waytator_annotate_stroke_path(cr, TRUE);

  if (waytator_select_get_frame_handle(stroke, &metrics, &box, WAYTATOR_HANDLE_ROTATE, &x, &y)) {
    double from_x;
    double from_y;

    //a stem from the top of the box out to the knob
    waytator_select_box_point(&box, 0.0, -1.0, &from_x, &from_y);
    cairo_matrix_transform_point(to_screen, &from_x, &from_y);
    cairo_matrix_transform_point(to_screen, &x, &y);
    cairo_move_to(cr, from_x, from_y);
    cairo_line_to(cr, x, y);
    waytator_annotate_stroke_path(cr, FALSE);
    waytator_annotate_draw_handle(cr, x, y, WAYTATOR_ANNOTATE_KNOB_RADIUS);

    //an arrow going round inside it, to tell it from the handles that resize
    cairo_new_path(cr);
    cairo_arc(cr, x, y, 3.2, -0.25 * G_PI, 1.25 * G_PI);
    cairo_set_line_width(cr, 1.3);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.8);
    cairo_stroke(cr);
    cairo_move_to(cr, x + 3.2 * cos(-0.25 * G_PI) + 0.4, y + 3.2 * sin(-0.25 * G_PI) - 2.6);
    cairo_rel_line_to(cr, 0.0, 3.4);
    cairo_rel_line_to(cr, -3.4, 0.0);
    cairo_close_path(cr);
    cairo_fill(cr);
  }

  for (guint i = 0; i < G_N_ELEMENTS(handles); i++) {
    if (!waytator_select_get_frame_handle(stroke, &metrics, &box, handles[i], &x, &y))
      continue;

    cairo_matrix_transform_point(to_screen, &x, &y);
    waytator_annotate_draw_handle(cr, x, y, WAYTATOR_ANNOTATE_HANDLE_RADIUS);
  }
  cairo_restore(cr);
}

gboolean
waytator_annotate_get_group_area(const WaytatorStroke *const *strokes,
                                 guint                        n_strokes,
                                 const cairo_matrix_t        *to_screen,
                                 WaytatorSelectArea          *area)
{
  gboolean has_ink = FALSE;

  *area = (WaytatorSelectArea) { G_MAXDOUBLE, G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
  for (guint i = 0; i < n_strokes; i++) {
    WaytatorSelectMetrics metrics;
    WaytatorSelectBox box;

    if (!waytator_annotate_get_frame(strokes[i], to_screen, &metrics, &box))
      continue;

    //the padding goes round all of them once they are on screen. around one that is turned it would come out wider
    box.half_width -= metrics.padding;
    box.half_height -= metrics.padding;
    waytator_annotate_grow_area_by_box(area, &box, to_screen);
    has_ink = TRUE;
  }

  waytator_annotate_pad_area(area, WAYTATOR_ANNOTATE_PADDING);
  return has_ink;
}

void
waytator_annotate_draw_group(cairo_t                  *cr,
                             const WaytatorSelectArea *area)
{
  cairo_save(cr);
  cairo_new_path(cr);
  cairo_rectangle(cr, area->left, area->top, area->right - area->left, area->bottom - area->top);
  waytator_annotate_stroke_path(cr, TRUE);
  cairo_restore(cr);
}

GtkWidget *
waytator_annotate_new_selection_actions(void)
{
  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);

  gtk_widget_add_css_class(actions, "overlay-pill");
  gtk_widget_add_css_class(actions, "overlay-action-group");
  gtk_widget_set_visible(actions, FALSE);
  return actions;
}

GtkWidget *
waytator_annotate_add_selection_action(GtkWidget  *actions,
                                       const char *icon_name,
                                       const char *tooltip,
                                       GCallback   clicked,
                                       gpointer    user_data)
{
  GtkWidget *button = gtk_button_new_from_icon_name(icon_name);

  gtk_widget_set_tooltip_text(button, tooltip);
  gtk_widget_add_css_class(button, "flat");
  gtk_widget_set_focusable(button, FALSE);
  gtk_widget_set_focus_on_click(button, FALSE);
  g_signal_connect(button, "clicked", clicked, user_data);
  gtk_box_append(GTK_BOX(actions), button);
  return button;
}
