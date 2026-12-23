#include "waytator-window-private.h"

#include "waytator-stroke.h"
#include "waytator-tablet-button.h"
#include "waytator-transform.h"
#include "waytator-dot-cursor.h"
#include "waytator-tool-behaviour.h"
#include "waytator-window-test-report.h"

#include <math.h>

#define WAYTATOR_TOUCH_TAP_MAX_DISTANCE 24.0
#define WAYTATOR_TOUCH_TAP_MAX_DURATION_US (700 * G_TIME_SPAN_MILLISECOND)

typedef struct {
  double x;
  double y;
} WaytatorTouchTapPoint;

static void waytator_window_commit_blur_stroke(WaytatorWindow *self);
static void waytator_window_discard_blur_stroke(WaytatorWindow *self);

static gboolean
waytator_window_parse_shortcut_match(const char      *accelerator,
                                     guint            keyval,
                                     GdkModifierType  state)
{
  guint accelerator_keyval = 0;
  GdkModifierType accelerator_modifiers = 0;

  if (accelerator == NULL || *accelerator == '\0')
    return FALSE;

  gtk_accelerator_parse(accelerator, &accelerator_keyval, &accelerator_modifiers);
  if (accelerator_keyval == 0)
    return FALSE;

  return gdk_keyval_to_lower(accelerator_keyval) == gdk_keyval_to_lower(keyval)
      && (accelerator_modifiers & gtk_accelerator_get_default_mod_mask())
      == (state & gtk_accelerator_get_default_mod_mask());
}

//non-Latin layouts (e.g. Cyrillic, Greek, Arabic) report a non-Latin keyval for Latin shortcuts, so fall back to GTK's
//layout-independent matching on the physical key, matching how gtk_application_set_accels_for_action() handles them
static gboolean
waytator_window_event_shortcut_match(const char *accelerator,
                                     GdkEvent   *event)
{
  guint accelerator_keyval = 0;
  GdkModifierType accelerator_modifiers = 0;

  if (event == NULL || accelerator == NULL || *accelerator == '\0')
    return FALSE;

  gtk_accelerator_parse(accelerator, &accelerator_keyval, &accelerator_modifiers);
  if (accelerator_keyval == 0)
    return FALSE;

  return gdk_key_event_matches(event, accelerator_keyval, accelerator_modifiers) != GDK_KEY_MATCH_NONE;
}

static void
waytator_window_blur_warning_response(GObject      *source_object,
                                      GAsyncResult *result,
                                      gpointer      user_data)
{
  GtkAlertDialog *dialog = GTK_ALERT_DIALOG(source_object);
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  g_autoptr(GError) error = NULL;
  const int response = gtk_alert_dialog_choose_finish(dialog, result, &error);

  self->blur_commit_warning_showing = FALSE;
  if (error == NULL && response == 1) {
    self->blur_commit_warning_accepted = TRUE;
    waytator_window_commit_blur_stroke(self);
    waytator_window_maybe_auto_copy_latest_change(self);
  } else {
    waytator_window_discard_blur_stroke(self);
  }

  self->interaction_has_undo_step = FALSE;

  g_object_unref(self);
}

static void
waytator_window_show_blur_warning(WaytatorWindow *self)
{
  const char *buttons[] = { "Cancel", "Apply Blur", NULL };
  g_autoptr(GtkAlertDialog) dialog = NULL;

  if (self->blur_commit_warning_showing)
    return;

  self->blur_commit_warning_showing = TRUE;
  dialog = gtk_alert_dialog_new("Apply blur?");
  gtk_alert_dialog_set_detail(dialog,
                              "For performance, blur will be merged into the image. It cannot be erased afterward; use Undo to revert it.");
  gtk_alert_dialog_set_buttons(dialog, buttons);
  gtk_alert_dialog_set_cancel_button(dialog, 0);
  gtk_alert_dialog_set_default_button(dialog, 1);
  gtk_alert_dialog_choose(dialog,
                          GTK_WINDOW(self),
                          NULL,
                          waytator_window_blur_warning_response,
                          g_object_ref(self));
}

//undoes whatever the drag under way has done so far
static void
waytator_window_call_off_interaction(WaytatorWindow *self)
{
  GPtrArray *strokes;

  if (self->active_tool == WAYTATOR_TOOL_PAN)
    return;

  if (self->active_tool == WAYTATOR_TOOL_SELECT) {
    waytator_window_cancel_selection_drag(self);
    return;
  }

  if (self->active_tool == WAYTATOR_TOOL_CROP) {
    self->crop_start_x = 0.0;
    self->crop_start_y = 0.0;
    self->crop_end_x = 0.0;
    self->crop_end_y = 0.0;
    gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
    return;
  }

  if (self->active_touch_draw_sequence != NULL) {
    self->cancelled_touch_draw_sequence = self->active_touch_draw_sequence;
    self->active_touch_draw_sequence = NULL;
  }

  strokes = waytator_window_strokes(self);
  if (self->current_stroke != NULL && strokes != NULL)
    g_ptr_array_remove(strokes, self->current_stroke);

  self->current_stroke = NULL;
  if (!self->interaction_has_undo_step) {
    gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
    return;
  }

  waytator_document_discard_undo_step(self->document);
  waytator_window_refresh_document_state(self);
  waytator_window_update_history_buttons(self);
}

gboolean
waytator_window_cancel_current_interaction(WaytatorWindow *self)
{
  const gboolean had_stroke = self->current_stroke != NULL;

  if (!self->drawing)
    return FALSE;

  self->drawing = FALSE;
  waytator_window_call_off_interaction(self);
  waytator_window_report_cancel(self, had_stroke);
  return TRUE;
}

static void
waytator_window_cancel_touch_tool_gestures(WaytatorWindow *self)
{
  if (self->touch_pan_gesture != NULL)
    gtk_gesture_set_state(self->touch_pan_gesture, GTK_EVENT_SEQUENCE_DENIED);

  if (self->crop_gesture != NULL)
    gtk_gesture_set_state(self->crop_gesture, GTK_EVENT_SEQUENCE_DENIED);

  if (self->draw_gesture != NULL)
    gtk_gesture_set_state(self->draw_gesture, GTK_EVENT_SEQUENCE_DENIED);

  if (self->select_gesture != NULL)
    gtk_gesture_set_state(self->select_gesture, GTK_EVENT_SEQUENCE_DENIED);
}

//like waytator_window_cancel_touch_tool_gestures, but the touches' points are dropped rather than turned away.
//a gesture holding a point from one device ignores every other device until that point ends, so a palm that was
//only turned away kept the pen from drawing for as long as it rested there
static void
waytator_window_reset_touch_tool_gestures(WaytatorWindow *self)
{
  GtkGesture *gestures[] = {
    self->touch_pan_gesture, self->crop_gesture, self->draw_gesture, self->select_gesture,
  };

  for (guint i = 0; i < G_N_ELEMENTS(gestures); i++) {
    if (gestures[i] != NULL)
      gtk_event_controller_reset(GTK_EVENT_CONTROLLER(gestures[i]));
  }
}

static void
waytator_window_reset_touch_tap(WaytatorWindow *self)
{
  self->touch_tap_candidate = FALSE;
  self->touch_tap_cancelled = FALSE;
  self->touch_tap_max_points = 0;
  self->touch_tap_started_at = 0;
  g_hash_table_remove_all(self->touch_tap_points);
}

static void
waytator_window_cancel_touch_tap(WaytatorWindow *self,
                                 const char     *reason)
{
  (void) reason;

  if (!self->touch_tap_candidate || self->touch_tap_cancelled)
    return;

  self->touch_tap_cancelled = TRUE;
}

static void
waytator_window_update_touch_tap_motion(WaytatorWindow  *self,
                                        GdkEventSequence *sequence,
                                        GdkEvent         *event)
{
  WaytatorTouchTapPoint *point;
  double x;
  double y;

  if (!self->touch_tap_candidate || self->touch_tap_cancelled || sequence == NULL)
    return;

  point = g_hash_table_lookup(self->touch_tap_points, sequence);
  if (point == NULL || !gdk_event_get_position(event, &x, &y))
    return;

  if (hypot(x - point->x, y - point->y) > WAYTATOR_TOUCH_TAP_MAX_DISTANCE)
    waytator_window_cancel_touch_tap(self, "after movement threshold");
}

static void
waytator_window_finish_touch_tap(WaytatorWindow *self)
{
  const gint64 duration = g_get_monotonic_time() - self->touch_tap_started_at;

  if (!self->touch_tap_candidate)
    return;

  if (!self->touch_tap_cancelled && duration <= WAYTATOR_TOUCH_TAP_MAX_DURATION_US) {
    if (self->touch_tap_max_points == 2) {
      gtk_widget_activate_action(GTK_WIDGET(self), "win.undo", NULL);
    } else if (self->touch_tap_max_points == 3) {
      gtk_widget_activate_action(GTK_WIDGET(self), "win.redo", NULL);
    }
  }

  waytator_window_reset_touch_tap(self);
}

static gboolean
waytator_window_touch_event(GtkEventControllerLegacy *controller,
                            GdkEvent                 *event,
                            gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GdkEventSequence *sequence;
  double x;
  double y;

  (void) controller;

  if (event == NULL)
    return FALSE;

  sequence = gdk_event_get_event_sequence(event);

  switch (gdk_event_get_event_type(event)) {
  case GDK_TOUCH_BEGIN:
    if (g_hash_table_size(self->active_touch_sequences) == 0) {
      waytator_window_reset_touch_tap(self);
      self->touch_tap_candidate = TRUE;
      self->touch_tap_started_at = g_get_monotonic_time();
    }

    if (sequence != NULL)
      g_hash_table_add(self->active_touch_sequences, sequence);

    self->touch_tap_max_points = MAX(self->touch_tap_max_points,
                                     g_hash_table_size(self->active_touch_sequences));
    if (sequence != NULL && gdk_event_get_position(event, &x, &y)) {
      WaytatorTouchTapPoint *point = g_new0(WaytatorTouchTapPoint, 1);

      point->x = x;
      point->y = y;
      g_hash_table_insert(self->touch_tap_points, sequence, point);
    }

    if (g_hash_table_size(self->active_touch_sequences) > 3)
      waytator_window_cancel_touch_tap(self, "after more than 3 fingers");

    if (g_hash_table_size(self->active_touch_sequences) >= 2) {
      waytator_window_cancel_current_interaction(self);
      waytator_window_cancel_touch_tool_gestures(self);
    }
    break;
  case GDK_TOUCH_UPDATE:
    waytator_window_update_touch_tap_motion(self, sequence, event);
    break;
  case GDK_TOUCH_END:
    waytator_window_update_touch_tap_motion(self, sequence, event);

    if (sequence != NULL) {
      g_hash_table_remove(self->active_touch_sequences, sequence);
      g_hash_table_remove(self->touch_tap_points, sequence);
    }

    if (g_hash_table_size(self->active_touch_sequences) == 0)
      waytator_window_finish_touch_tap(self);
    break;
  case GDK_TOUCH_CANCEL:
    waytator_window_cancel_touch_tap(self, "after touch cancel");

    if (sequence != NULL)
      g_hash_table_remove(self->active_touch_sequences, sequence);

    if (sequence != NULL)
      g_hash_table_remove(self->touch_tap_points, sequence);

    if (g_hash_table_size(self->active_touch_sequences) == 0)
      waytator_window_reset_touch_tap(self);
    break;
  default:
    break;
  }

  waytator_window_report_touch(self, event, FALSE);
  return FALSE;
}

//the pen has come near: whatever a touch had under way stops and leaves nothing behind. the touches go on to their
//end, with every gesture turned away from them
void
waytator_window_call_off_touches(WaytatorWindow *self)
{
  //touches beside the image count too, a pan or a drag of the select tool can begin there
  if (waytator_palm_rejection_touches_down(&self->palm_rejection) == 0)
    return;

  waytator_window_cancel_current_interaction(self);
  waytator_window_reset_touch_tool_gestures(self);
  if (self->zoom_gesture != NULL)
    gtk_gesture_set_state(self->zoom_gesture, GTK_EVENT_SEQUENCE_DENIED);
  if (self->view_pan_gesture != NULL)
    gtk_gesture_set_state(self->view_pan_gesture, GTK_EVENT_SEQUENCE_DENIED);
  waytator_window_cancel_touch_tap(self, "after the pen came near");
}

//a touch landing on the buttons beside the selected stroke, which are controls like the toolbar
static gboolean
waytator_window_touch_on_selection_actions(WaytatorWindow *self,
                                           GdkEvent       *event)
{
  graphene_point_t in_window;
  graphene_point_t in_view;
  double surface_x;
  double surface_y;
  double x;
  double y;

  if (!gtk_widget_get_mapped(self->selection_actions) || !gdk_event_get_position(event, &x, &y))
    return FALSE;

  //events come in surface coordinates, the window's own moved by its shadow when it has one
  gtk_native_get_surface_transform(GTK_NATIVE(self), &surface_x, &surface_y);
  in_window = GRAPHENE_POINT_INIT(x - surface_x, y - surface_y);
  return gtk_widget_compute_point(GTK_WIDGET(self), GTK_WIDGET(self->canvas_view), &in_window, &in_view)
      && waytator_window_selection_actions_at(self, in_view.x, in_view.y);
}

//a touch landing anywhere on the canvas view, TRUE when it is to be ignored
gboolean
waytator_window_canvas_touch_begin(WaytatorWindow *self,
                                   gconstpointer   sequence,
                                   gint64          now)
{
  if (waytator_palm_rejection_touch_begin(&self->palm_rejection, sequence, now))
    return TRUE;

  //a second finger ends a drag of the select tool wherever on the view either of them is, as such a drag can begin
  //beside the image. the other tools only draw on the image, and the fingers on it are counted there: a thumb
  //holding a tablet by its edge must not cost a stroke
  if (self->select_original != NULL && waytator_palm_rejection_touches_down(&self->palm_rejection) >= 2) {
    waytator_window_cancel_current_interaction(self);
    waytator_window_cancel_touch_tool_gestures(self);
  }
  return FALSE;
}

//ahead of everything on the canvas view, image and the space around it, so an ignored touch reaches none of it.
//the toolbars aren't inside it, and the selection's buttons, which are, are let through: both keep taking taps
static gboolean
waytator_window_palm_rejection_touch(GtkEventControllerLegacy *controller,
                                     GdkEvent                 *event,
                                     gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GdkEventSequence *sequence = gdk_event_get_event_sequence(event);
  gboolean ignored;

  (void) controller;

  //a popover on the canvas is a surface of its own, with its own controls
  if (gdk_event_get_surface(event) != gtk_native_get_surface(GTK_NATIVE(self)))
    return FALSE;

  switch (gdk_event_get_event_type(event)) {
  case GDK_TOUCH_BEGIN:
    if (waytator_window_touch_on_selection_actions(self, event)) {
      //its id may be one an ignored touch had, whose end never came
      waytator_palm_rejection_touch_event(&self->palm_rejection, sequence, TRUE);
      return FALSE;
    }
    ignored = waytator_window_canvas_touch_begin(self, sequence, g_get_monotonic_time());
    break;
  case GDK_TOUCH_UPDATE:
    ignored = waytator_palm_rejection_touch_event(&self->palm_rejection, sequence, FALSE);
    break;
  case GDK_TOUCH_END:
  case GDK_TOUCH_CANCEL:
    ignored = waytator_palm_rejection_touch_event(&self->palm_rejection, sequence, TRUE);
    break;
  default:
    return FALSE;
  }

  if (ignored)
    waytator_window_report_touch(self, event, TRUE);
  return ignored;
}

static WaytatorPenInput
waytator_window_classify_pen_input(GdkEvent *event)
{
  GdkDeviceTool *tool = gdk_event_get_device_tool(event);
  GdkDevice *device = gdk_event_get_device(event);

  return waytator_pen_input_classify(tool != NULL,
                                     tool != NULL ? gdk_device_tool_get_tool_type(tool) : GDK_DEVICE_TOOL_TYPE_UNKNOWN,
                                     device != NULL ? gdk_device_get_source(device) : GDK_SOURCE_KEYBOARD,
                                     gdk_event_get_pointer_emulated(event),
                                     gdk_event_get_time(event));
}

gboolean
waytator_window_pointer_is_pen(WaytatorWindow *self)
{
  return self->last_pointer_input == WAYTATOR_PEN_INPUT_NIB || self->last_pointer_input == WAYTATOR_PEN_INPUT_ERASER;
}

gboolean
waytator_window_shows_preview(WaytatorWindow *self)
{
  const WaytatorToolBehaviour behaviour = waytator_tool_behaviour(self->active_tool);

  return waytator_window_pointer_is_pen(self) ? behaviour.pen.preview : behaviour.mouse.preview;
}

//GTK has one cursor for a widget, whatever pointer is over it, so it follows whichever moved last. with a mouse
//and a pen both over the image, the one left still shows the other's cursor until it moves
void
waytator_window_update_canvas_cursor(WaytatorWindow *self)
{
  const WaytatorToolBehaviour behaviour = waytator_tool_behaviour(self->active_tool);
  const WaytatorToolCursor cursor = waytator_window_pointer_is_pen(self) ? behaviour.pen.cursor
                                                                         : behaviour.mouse.cursor;
  GtkWidget *area = GTK_WIDGET(self->drawing_area);

  switch (cursor) {
  case WAYTATOR_TOOL_CURSOR_ARROW:
  case WAYTATOR_TOOL_CURSOR_OWN:
    gtk_widget_set_cursor(area, NULL);
    break;
  case WAYTATOR_TOOL_CURSOR_NONE:
    gtk_widget_set_cursor_from_name(area, "none");
    break;
  case WAYTATOR_TOOL_CURSOR_DOT:
    if (self->pen_dot_cursor == NULL)
      self->pen_dot_cursor = waytator_dot_cursor_new();
    gtk_widget_set_cursor(area, self->pen_dot_cursor);
    break;
  case WAYTATOR_TOOL_CURSOR_CROSSHAIR:
    gtk_widget_set_cursor_from_name(area, "crosshair");
    break;
  }

  gtk_widget_queue_draw(area);
  waytator_window_report_cursor(self);
}

//flipping the pen to its eraser end picks the eraser, the nib or the mouse brings the tool back, see waytator-pen-eraser.c
static gboolean
waytator_window_pen_eraser_event(GtkEventControllerLegacy *controller,
                                 GdkEvent                 *event,
                                 gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const GdkEventType type = gdk_event_get_event_type(event);
  WaytatorPenInput input;
  WaytatorTool next_tool;

  (void) controller;

  waytator_window_report_pen(self, event);
  if (type == GDK_PROXIMITY_OUT && self->palm_rejection.pen_in_range)
    waytator_palm_rejection_pen_out(&self->palm_rejection, g_get_monotonic_time());

  if (type != GDK_MOTION_NOTIFY && type != GDK_PROXIMITY_IN && type != GDK_BUTTON_PRESS)
    return FALSE;

  input = waytator_window_classify_pen_input(event);

  //any event of the nib or the eraser end says the pen is near, should its coming into range have gone unseen
  if ((input == WAYTATOR_PEN_INPUT_NIB || input == WAYTATOR_PEN_INPUT_ERASER)
      && waytator_palm_rejection_pen_in(&self->palm_rejection, g_get_monotonic_time()))
    waytator_window_call_off_touches(self);

  //GTK's layout motion, kept from every gesture in the window, mid-stroke included
  if (type == GDK_MOTION_NOTIFY && waytator_pen_input_swallows_layout_motion(self->last_pointer_input, input))
    return TRUE;

  {
    const gboolean was_pen = waytator_window_pointer_is_pen(self);

    self->last_pointer_input = waytator_pen_input_note(self->last_pointer_input, input);
    if (waytator_window_pointer_is_pen(self) != was_pen)
      waytator_window_update_canvas_cursor(self);
  }

  //not halfway through a drag, the tool under it would change
  if (type == GDK_MOTION_NOTIFY
      && (gdk_event_get_modifier_state(event) & (GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK)))
    return FALSE;

  //like the tool shortcuts: the image tools have nothing to work on in a video, and dialogs aren't the canvas
  if (self->drawing
      || waytator_window_is_video(self)
      || adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(self)) != NULL)
    return FALSE;

  if (!waytator_pen_eraser_step(&self->pen_eraser, input, self->active_tool, &next_tool))
    return FALSE;

  self->pen_eraser_switching = TRUE;
  waytator_window_select_tool(self, next_tool);
  self->pen_eraser_switching = FALSE;

  return FALSE;
}

void
waytator_window_record_interaction_undo_step(WaytatorWindow *self)
{
  if (self->interaction_has_undo_step)
    return;

  waytator_window_record_undo_step(self);
  self->interaction_has_undo_step = TRUE;
}

//only for a tool whose width follows the pen's pressure, see waytator-tool-behaviour.c
static double
waytator_window_event_pressure(WaytatorWindow     *self,
                               GtkEventController *controller)
{
  GdkEvent *event = gtk_event_controller_get_current_event(controller);
  GdkDeviceTool *tool;
  double pressure = 0.0;
  gboolean has_axis;

  if (event == NULL)
    return -1.0;

  has_axis = gdk_event_get_axis(event, GDK_AXIS_PRESSURE, &pressure);
  tool = gdk_event_get_device_tool(event);
  return waytator_tool_event_pressure(self->active_tool,
                                      has_axis,
                                      pressure,
                                      tool != NULL ? gdk_device_tool_get_axes(tool) : GDK_AXIS_FLAG_PRESSURE);
}

static void
waytator_window_add_draw_point(WaytatorWindow *self,
                               double          x,
                               double          y)
{
  if (self->draw_pressure >= 0.0)
    waytator_stroke_add_pressure_point(self->current_stroke, x, y, self->draw_pressure);
  else
    waytator_stroke_add_point(self->current_stroke, x, y);
}

static void
waytator_window_begin_draw_stroke(WaytatorWindow *self)
{
  if (self->active_tool == WAYTATOR_TOOL_ERASER || self->current_stroke != NULL)
    return;

  waytator_window_record_interaction_undo_step(self);
  self->current_stroke = waytator_stroke_new(self->active_tool,
                                             self->tool_widths[self->active_tool],
                                             &self->tool_colors[self->active_tool],
                                             &self->tool_fill_colors[self->active_tool],
                                             self->blur_type);
  waytator_window_add_draw_point(self, self->last_draw_x, self->last_draw_y);

  if (waytator_tool_is_shape(self->active_tool))
    waytator_stroke_add_point(self->current_stroke, self->last_draw_x, self->last_draw_y);

  //a blur becomes part of the image, which is under every stroke, so it is shown under them while it is drawn too
  if (self->active_tool == WAYTATOR_TOOL_BLUR)
    g_ptr_array_insert(waytator_window_strokes(self), 0, self->current_stroke);
  else
    g_ptr_array_add(waytator_window_strokes(self), self->current_stroke);
  waytator_window_reset_save_button(self);
  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

static GBytes *
waytator_window_surface_copy_bytes(cairo_surface_t *surface,
                                   int             *width,
                                   int             *height,
                                   gsize           *stride)
{
  const gsize rowstride = cairo_image_surface_get_stride(surface);
  const int image_width = cairo_image_surface_get_width(surface);
  const int image_height = cairo_image_surface_get_height(surface);
  guchar *pixels;

  if (surface == NULL || cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE)
    return NULL;

  cairo_surface_flush(surface);
  pixels = g_memdup2(cairo_image_surface_get_data(surface), rowstride * image_height);

  if (width != NULL)
    *width = image_width;
  if (height != NULL)
    *height = image_height;
  if (stride != NULL)
    *stride = rowstride;

  return g_bytes_new_take(pixels, rowstride * image_height);
}

//the blur is merged into the image and stops being a stroke. the other strokes are left as they are, on top of
//it: they are notes on the picture, not part of what the blur hides
static void
waytator_window_commit_blur_stroke(WaytatorWindow *self)
{
  cairo_surface_t *surface;
  g_autoptr(GBytes) pixels = NULL;
  int width = 0;
  int height = 0;
  gsize stride = 0;

  if (self->current_stroke == NULL
      || self->current_stroke->tool != WAYTATOR_TOOL_BLUR
      || self->image_surface == NULL)
    return;

  //a blur stops being a stroke once it is merged, so it is reported while it still is one
  waytator_window_report_stroke(self, self->current_stroke);

  surface = waytator_transform_merge_stroke(self->image_surface, self->current_stroke);
  pixels = waytator_window_surface_copy_bytes(surface, &width, &height, &stride);
  cairo_surface_destroy(surface);
  if (pixels == NULL)
    return;

  waytator_document_set_image(self->document, pixels, width, height, stride);
  g_ptr_array_remove(waytator_window_strokes(self), self->current_stroke);
  self->current_stroke = NULL;
  waytator_window_refresh_document_state(self);
}

static void
waytator_window_discard_blur_stroke(WaytatorWindow *self)
{
  GPtrArray *strokes = waytator_window_strokes(self);

  if (self->current_stroke != NULL && strokes != NULL)
    g_ptr_array_remove(strokes, self->current_stroke);

  self->current_stroke = NULL;
  if (self->interaction_has_undo_step) {
    waytator_document_discard_undo_step(self->document);
    waytator_window_refresh_document_state(self);
    waytator_window_update_history_buttons(self);
  } else {
    gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
  }
}

static gboolean
waytator_window_get_zoom_gesture_center(WaytatorWindow *self,
                                        GtkGesture      *gesture,
                                        double          *viewport_x,
                                        double          *viewport_y)
{
  graphene_point_t surface_point;
  graphene_point_t viewport_point;
  double surface_x;
  double surface_y;

  if (!gtk_gesture_get_bounding_box_center(gesture, &surface_x, &surface_y))
    return FALSE;

  surface_point.x = (float) surface_x;
  surface_point.y = (float) surface_y;
  if (!gtk_widget_compute_point(self->canvas_surface,
                                GTK_WIDGET(self->canvas_view),
                                &surface_point,
                                &viewport_point))
    return FALSE;

  *viewport_x = viewport_point.x;
  *viewport_y = viewport_point.y;
  return TRUE;
}

static void
waytator_window_apply_pinch_gesture(WaytatorWindow   *self,
                                    GtkGestureZoom   *gesture,
                                    double            scale)
{
  double viewport_x;
  double viewport_y;

  if (self->texture == NULL)
    return;

  if (!waytator_window_get_zoom_gesture_center(self,
                                              GTK_GESTURE(gesture),
                                              &viewport_x,
                                              &viewport_y))
    waytator_window_get_viewport_center(self, &viewport_x, &viewport_y);

  waytator_window_zoom_about(self,
                             self->pinch_start_zoom * scale,
                             self->pinch_anchor_rel_x,
                             self->pinch_anchor_rel_y,
                             viewport_x,
                             viewport_y);
}

static gboolean
waytator_window_global_key_pressed(GtkEventControllerKey *controller,
                                   guint                  keyval,
                                   guint                  keycode,
                                   GdkModifierType        state,
                                   gpointer               user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
  GtkWidget *focus;

  focus = gtk_root_get_focus(GTK_ROOT(self));
  if (focus != NULL && GTK_IS_EDITABLE(focus))
    return FALSE;

  //the video editor's keys come first, and the image tools have nothing to work on
  if (waytator_window_is_video(self)) {
    if ((focus == NULL || gtk_widget_get_ancestor(focus, ADW_TYPE_DIALOG) == NULL)
        && waytator_window_video_handle_key(self, keyval, state))
      return TRUE;
  }

  if (keyval == GDK_KEY_Escape
      && (state & gtk_accelerator_get_default_mod_mask()) == 0) {
    if (waytator_window_cancel_current_interaction(self))
      return TRUE;

    //the Color tool's sliders go back before the window would close
    if (waytator_window_reset_color(self))
      return TRUE;

    //the first press lets go of the selected stroke, the window only closes on the next
    if (waytator_window_clear_selection(self))
      return TRUE;

    if (adw_bottom_sheet_get_open(self->ocr_panel_bottom_sheet)) {
      gtk_widget_activate_action(GTK_WIDGET(self), "win.dismiss", NULL);
      return TRUE;
    }
  }

  //applies the Color tool's sliders, unless a button has the focus and Enter is for it. not from inside preferences
  //and friends either
  if ((keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)
      && (state & gtk_accelerator_get_default_mod_mask()) == 0
      && (focus == NULL || (!GTK_IS_BUTTON(focus) && gtk_widget_get_ancestor(focus, ADW_TYPE_DIALOG) == NULL))
      && waytator_window_color_pending(self)) {
    waytator_window_apply_color(self);
    return TRUE;
  }

  //like the tool shortcuts, not from inside preferences and friends
  if ((keyval == GDK_KEY_Delete || keyval == GDK_KEY_KP_Delete || keyval == GDK_KEY_BackSpace)
      && (state & gtk_accelerator_get_default_mod_mask()) == 0
      && (focus == NULL || gtk_widget_get_ancestor(focus, ADW_TYPE_DIALOG) == NULL)
      && waytator_window_delete_selection(self))
    return TRUE;

  //here rather than bound in main.c, where it would come before a text field's own paste
  if (waytator_paste_key_matches_event(event, keyval, state)
      && (focus == NULL || gtk_widget_get_ancestor(focus, ADW_TYPE_DIALOG) == NULL)) {
    if (waytator_paste_key_press(&self->paste_key, keycode))
      gtk_widget_activate_action(GTK_WIDGET(self), "win.paste", NULL);
    return TRUE;
  }

  for (int i = 0; i < WAYTATOR_N_SHORTCUTS; i++) {
    const char *accel = waytator_window_shortcut_accel(self, i);

    if (!waytator_window_shortcut_is_active(self, i)
        || (!waytator_window_parse_shortcut_match(accel, keyval, state)
            && !waytator_window_event_shortcut_match(accel, event)))
      continue;

    if (i >= WAYTATOR_SHORTCUT_TOOL_FIRST && waytator_window_is_video(self))
      continue;

    //the toolbar ones are mostly bare letters, keep them out of preferences and friends
    if (i >= WAYTATOR_SHORTCUT_TOOL_FIRST
        && focus != NULL
        && gtk_widget_get_ancestor(focus, ADW_TYPE_DIALOG) != NULL)
      return FALSE;

    //compare lasts until this key comes up
    if (i == WAYTATOR_SHORTCUT_COMPARE_ORIGINAL)
      self->color_compare_keycode = keycode;
    waytator_window_activate_shortcut(self, i);
    return TRUE;
  }

  return FALSE;
}

static void
waytator_window_global_key_released(GtkEventControllerKey *controller,
                                    guint                  keyval,
                                    guint                  keycode,
                                    GdkModifierType        state,
                                    gpointer               user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) controller;
  (void) state;

  waytator_paste_key_release(&self->paste_key, keyval, keycode);
  waytator_window_release_shortcut(self, keycode, NULL);
}

static void
waytator_window_active_changed(GtkWindow  *window,
                               GParamSpec *pspec,
                               gpointer    user_data)
{
  (void) pspec;
  (void) user_data;

  //the key may be let go of somewhere else, where this window never hears of it
  if (!gtk_window_is_active(window)) {
    waytator_paste_key_reset(&WAYTATOR_WINDOW(window)->paste_key);
    waytator_window_color_compare(WAYTATOR_WINDOW(window), FALSE);
  }
}

//tablet pad buttons reach the window itself, whatever has focus, and fire their shortcut the way a key does
static gboolean
waytator_window_pad_event(GtkEventControllerLegacy *controller,
                          GdkEvent                 *event,
                          gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  g_autofree char *accelerator = NULL;
  GtkWidget *focus;
  guint button;

  (void) controller;

  if (gdk_event_get_event_type(event) == GDK_PAD_BUTTON_RELEASE) {
    accelerator = waytator_tablet_button_shortcut(gdk_pad_event_get_button(event));
    waytator_window_release_shortcut(self, 0, accelerator);
    return FALSE;
  }

  if (gdk_event_get_event_type(event) != GDK_PAD_BUTTON_PRESS)
    return FALSE;

  button = gdk_pad_event_get_button(event);
  if (waytator_window_capture_tablet_button(self, button))
    return TRUE;

  accelerator = waytator_tablet_button_shortcut(button);
  focus = gtk_root_get_focus(GTK_ROOT(self));
  for (int i = 0; i < WAYTATOR_N_SHORTCUTS; i++) {
    if (!waytator_window_shortcut_is_active(self, i)
        || g_strcmp0(waytator_window_shortcut_accel(self, i), accelerator) != 0)
      continue;

    if (i >= WAYTATOR_SHORTCUT_TOOL_FIRST && waytator_window_is_video(self))
      continue;

    //same as the keys, the toolbar ones stay out of preferences and friends
    if (i >= WAYTATOR_SHORTCUT_TOOL_FIRST
        && focus != NULL
        && gtk_widget_get_ancestor(focus, ADW_TYPE_DIALOG) != NULL)
      return FALSE;

    waytator_window_activate_shortcut(self, i);
    return TRUE;
  }

  return FALSE;
}

#define WAYTATOR_ZOOM_STEP 1.15

static gboolean
waytator_tool_uses_angle_snapping(WaytatorTool tool)
{
  return tool == WAYTATOR_TOOL_LINE || tool == WAYTATOR_TOOL_ARROW;
}

static gboolean
waytator_tool_uses_aspect_ratio_snapping(WaytatorTool tool)
{
  return tool == WAYTATOR_TOOL_RECTANGLE || tool == WAYTATOR_TOOL_CIRCLE;
}

gboolean
waytator_window_snap_modifier_active(GtkGestureDrag *gesture,
                                     WaytatorWindow *self)
{
  const GdkModifierType state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));

  return self->angle_snap_modifiers != 0
      && (state & self->angle_snap_modifiers) == self->angle_snap_modifiers;
}

gboolean
waytator_window_event_is_touch(GtkEventController *controller)
{
  GdkDevice *device = gtk_event_controller_get_current_event_device(controller);

  return device != NULL && gdk_device_get_source(device) == GDK_SOURCE_TOUCHSCREEN;
}

static void
waytator_window_maybe_snap_shape_endpoint(GtkGestureDrag *gesture,
                                          WaytatorWindow *self,
                                          double         *x,
                                          double         *y)
{
  if (self->current_stroke == NULL
      || self->current_stroke->points->len == 0
      || x == NULL
      || y == NULL)
    return;

  if (!waytator_window_snap_modifier_active(gesture, self))
    return;

  {
    const WaytatorPoint *start = &g_array_index(self->current_stroke->points, WaytatorPoint, 0);
    const double dx = *x - start->x;
    const double dy = *y - start->y;

    if (fabs(dx) < 0.0001 && fabs(dy) < 0.0001)
      return;

    if (waytator_tool_uses_angle_snapping(self->active_tool)) {
      const double distance = hypot(dx, dy);
      const double snapped_angle = round(atan2(dy, dx) / (G_PI / 4.0)) * (G_PI / 4.0);

      *x = start->x + cos(snapped_angle) * distance;
      *y = start->y + sin(snapped_angle) * distance;
      return;
    }

    if (waytator_tool_uses_aspect_ratio_snapping(self->active_tool)) {
      const double side = MAX(fabs(dx), fabs(dy));

      *x = start->x + (dx < 0.0 ? -side : side);
      *y = start->y + (dy < 0.0 ? -side : side);
    }
  }
}

double
waytator_window_eraser_radius(WaytatorWindow *self)
{
  const double radius = self->tool_widths[WAYTATOR_TOOL_ERASER] / 2.0;

  //pressed with a pen, as wide as it's pressed. never nothing, a light touch still erases under the nib
  if (self->drawing && self->draw_pressure >= 0.0)
    return radius * MAX(self->draw_pressure, 0.05);
  return radius;
}

static gboolean
waytator_window_erase_strokes(WaytatorWindow *self,
                               double          x0,
                              double          y0,
                              double          x1,
                              double          y1)
{
  const double radius = waytator_window_eraser_radius(self);
  GPtrArray *strokes = waytator_window_strokes(self);
  gboolean removed_stroke = FALSE;
  guint n_before;
  guint i;

  if (strokes == NULL)
    return FALSE;

  n_before = strokes->len;

  for (i = strokes->len; i > 0; i--) {
    WaytatorStroke *stroke = g_ptr_array_index(strokes, i - 1);

    if (waytator_stroke_intersects_segment(stroke, x0, y0, x1, y1, radius)) {
      waytator_window_record_interaction_undo_step(self);
      g_ptr_array_remove_index(strokes, i - 1);
      removed_stroke = TRUE;
    }
  }

  if (removed_stroke) {
    waytator_window_reset_save_button(self);
    waytator_window_report_erase(self, n_before - strokes->len);
  }

  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
  return removed_stroke;
}

static void
waytator_window_zoom_in_action(GtkWidget  *widget,
                               const char *action_name,
                               GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  double center_x;
  double center_y;
  double zoom;

  (void) action_name;
  (void) parameter;

  //a video's zoom is its timeline's
  if (waytator_window_is_video(self)) {
    gtk_widget_activate_action(self->video_editor, "video.zoom-in", NULL);
    return;
  }

  waytator_window_get_zoom_anchor(self, &center_x, &center_y);
  zoom = waytator_window_get_effective_zoom(self);
  waytator_window_set_zoom_at(self, zoom * WAYTATOR_ZOOM_STEP, center_x, center_y);
}

static void
waytator_window_zoom_out_action(GtkWidget  *widget,
                                const char *action_name,
                                GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  double center_x;
  double center_y;
  double zoom;

  (void) action_name;
  (void) parameter;

  //a video's zoom is its timeline's
  if (waytator_window_is_video(self)) {
    gtk_widget_activate_action(self->video_editor, "video.zoom-out", NULL);
    return;
  }

  waytator_window_get_zoom_anchor(self, &center_x, &center_y);
  zoom = waytator_window_get_effective_zoom(self);
  waytator_window_set_zoom_at(self, zoom / WAYTATOR_ZOOM_STEP, center_x, center_y);
}

//back to the image's own size, about the pointer when it is over the image
static void
waytator_window_zoom_actual_size_action(GtkWidget  *widget,
                                        const char *action_name,
                                        GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  double center_x;
  double center_y;

  (void) action_name;
  (void) parameter;

  waytator_window_get_zoom_anchor(self, &center_x, &center_y);
  waytator_window_set_zoom_at(self, 1.0, center_x, center_y);
}

static void
waytator_window_zoom_fit_action(GtkWidget  *widget,
                                const char *action_name,
                                GVariant   *parameter)
{
  (void) action_name;
  (void) parameter;

  if (waytator_window_is_video(WAYTATOR_WINDOW(widget))) {
    gtk_widget_activate_action(WAYTATOR_WINDOW(widget)->video_editor, "video.zoom-fit", NULL);
    return;
  }

  waytator_window_toggle_fit(WAYTATOR_WINDOW(widget));
  waytator_window_flash_zoom_readout(WAYTATOR_WINDOW(widget));
}

static void
waytator_window_begin_pan(WaytatorWindow *self)
{
  waytator_canvas_view_get_offset(self->canvas_view, &self->drag_start_offset_x, &self->drag_start_offset_y);
}

static void
waytator_window_update_pan(WaytatorWindow *self,
                           double          offset_x,
                           double          offset_y)
{
  waytator_canvas_view_set_offset(self->canvas_view,
                                  self->drag_start_offset_x + offset_x,
                                  self->drag_start_offset_y + offset_y);
}

static void
waytator_window_drag_begin(GtkGestureDrag *gesture,
                           double          start_x,
                           double          start_y,
                           gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) start_x;
  (void) start_y;

  if (self->texture == NULL)
    return;

  if (gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture)) != GDK_BUTTON_MIDDLE)
    return;

  gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  waytator_window_begin_pan(self);
}

static void
waytator_window_drag_update(GtkGestureDrag *gesture,
                            double          offset_x,
                            double          offset_y,
                            gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) gesture;

  if (self->texture == NULL)
    return;

  if (gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture)) != GDK_BUTTON_MIDDLE)
    return;

  waytator_window_update_pan(self, offset_x, offset_y);
}

static void
waytator_window_pan_begin(GtkGestureDrag *gesture,
                          double          start_x,
                          double          start_y,
                          gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) start_x;
  (void) start_y;

  if (self->texture == NULL || self->active_tool != WAYTATOR_TOOL_PAN)
    return;

  if (!waytator_window_event_is_touch(GTK_EVENT_CONTROLLER(gesture)))
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);

  self->drawing = TRUE;
  self->interaction_has_undo_step = FALSE;
  waytator_window_begin_pan(self);
}

static void
waytator_window_pan_update(GtkGestureDrag *gesture,
                           double          offset_x,
                           double          offset_y,
                           gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) gesture;

  if (self->texture == NULL || self->active_tool != WAYTATOR_TOOL_PAN || !self->drawing)
    return;

  waytator_window_update_pan(self, offset_x, offset_y);
}

static void
waytator_window_pan_end(GtkGestureDrag *gesture,
                        double          offset_x,
                        double          offset_y,
                        gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) gesture;
  (void) offset_x;
  (void) offset_y;

  //nothing claims a finger, so its end comes by here with every tool. what it did is that tool's own to wrap up
  if (self->active_tool != WAYTATOR_TOOL_PAN)
    return;

  self->drawing = FALSE;
  self->interaction_has_undo_step = FALSE;
}

static void
waytator_window_crop_begin(GtkGestureDrag *gesture,
                           double          start_x,
                           double          start_y,
                           gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  if (self->texture == NULL || self->active_tool != WAYTATOR_TOOL_CROP)
    return;

  if (!waytator_window_get_image_point(self,
                                       start_x,
                                       start_y,
                                       FALSE,
                                       &self->crop_start_x,
                                       &self->crop_start_y))
    return;

  if (!waytator_window_event_is_touch(GTK_EVENT_CONTROLLER(gesture)))
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  self->drawing = TRUE;
  self->interaction_has_undo_step = FALSE;
  self->crop_end_x = self->crop_start_x;
  self->crop_end_y = self->crop_start_y;
  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

static void
waytator_window_crop_update(GtkGestureDrag *gesture,
                            double          offset_x,
                            double          offset_y,
                            gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  double start_x;
  double start_y;

  if (self->texture == NULL || self->active_tool != WAYTATOR_TOOL_CROP || !self->drawing)
    return;

  gtk_gesture_drag_get_start_point(gesture, &start_x, &start_y);
  if (!waytator_window_get_image_point(self,
                                       start_x + offset_x,
                                       start_y + offset_y,
                                       TRUE,
                                       &self->crop_end_x,
                                       &self->crop_end_y))
    return;

  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

static void
waytator_window_crop_end(GtkGestureDrag *gesture,
                         double          offset_x,
                         double          offset_y,
                         gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) offset_x;
  (void) offset_y;

  if (self->active_tool != WAYTATOR_TOOL_CROP || !self->drawing) {
    self->drawing = FALSE;
    return;
  }

  self->drawing = FALSE;

  if (gtk_gesture_drag_get_start_point(gesture, NULL, NULL)) {
    int left;
    int top;
    int width;
    int height;

    if (waytator_transform_crop_rect(self->crop_start_x,
                                     self->crop_start_y,
                                     self->crop_end_x,
                                     self->crop_end_y,
                                     gdk_texture_get_width(self->texture),
                                     gdk_texture_get_height(self->texture),
                                     &left,
                                     &top,
                                     &width,
                                     &height))
      waytator_window_apply_crop(self, left, top, width, height);
  }

  self->crop_start_x = 0.0;
  self->crop_start_y = 0.0;
  self->crop_end_x = 0.0;
  self->crop_end_y = 0.0;
  self->interaction_has_undo_step = FALSE;
  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

GtkWidget *
waytator_window_new_text_popover(WaytatorWindow *self,
                                 double          image_x,
                                 double          image_y,
                                 GtkWidget     **entry)
{
  GtkWidget *popover = gtk_popover_new();
  GdkRectangle rect;
  const int img_w = gdk_paintable_get_intrinsic_width(GDK_PAINTABLE(self->texture));
  const int img_h = gdk_paintable_get_intrinsic_height(GDK_PAINTABLE(self->texture));
  const double disp_w = gtk_widget_get_width(GTK_WIDGET(self->drawing_area));
  const double disp_h = gtk_widget_get_height(GTK_WIDGET(self->drawing_area));

  *entry = gtk_entry_new();
  gtk_popover_set_child(GTK_POPOVER(popover), *entry);
  gtk_widget_set_parent(popover, self->canvas_surface);

  rect.x = (int) lround(image_x * (disp_w / img_w));
  rect.y = (int) lround(image_y * (disp_h / img_h));
  rect.width = 1;
  rect.height = 1;

  gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
  gtk_popover_set_position(GTK_POPOVER(popover),
                           rect.y < gtk_widget_get_height(GTK_WIDGET(self->drawing_area)) / 2
                             ? GTK_POS_BOTTOM
                             : GTK_POS_TOP);
  gtk_popover_set_pointing_to(GTK_POPOVER(popover), &rect);
  return popover;
}

static void
waytator_window_text_popover_closed(GtkPopover     *popover,
                                    WaytatorWindow *self)
{
  if (self->current_stroke != NULL
      && self->current_stroke->tool == WAYTATOR_TOOL_TEXT
      && (self->current_stroke->text == NULL || *self->current_stroke->text == '\0')) {
    GPtrArray *strokes = waytator_window_strokes(self);

    if (strokes != NULL)
      g_ptr_array_remove(strokes, self->current_stroke);

    self->current_stroke = NULL;
    waytator_document_discard_undo_step(self->document);
    waytator_window_refresh_document_state(self);
    waytator_window_update_history_buttons(self);
    gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
  }

  gtk_widget_unparent(GTK_WIDGET(popover));
}

static void
waytator_window_text_entry_activated(GtkEntry       *entry,
                                     WaytatorWindow *self)
{
  const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
  GtkWidget *popover = gtk_widget_get_ancestor(GTK_WIDGET(entry), GTK_TYPE_POPOVER);

  if (text != NULL && *text != '\0' && self->current_stroke != NULL) {
    g_free(self->current_stroke->text);
    self->current_stroke->text = g_strdup(text);
    waytator_window_report_stroke(self, self->current_stroke);
    gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
    waytator_window_maybe_auto_copy_latest_change(self);
    self->current_stroke = NULL;
  }

  gtk_popover_popdown(GTK_POPOVER(popover));
}

static void
waytator_window_draw_begin(GtkGestureDrag *gesture,
                           double          start_x,
                           double          start_y,
                           gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const gboolean is_touch = waytator_window_event_is_touch(GTK_EVENT_CONTROLLER(gesture));

  if (self->texture == NULL)
    return;

  if (waytator_tool_is_non_drawing(self->active_tool))
    return;

  if (!waytator_window_event_is_touch(GTK_EVENT_CONTROLLER(gesture)))
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);

  if (!waytator_window_get_image_point(self,
                                       start_x,
                                       start_y,
                                       FALSE,
                                       &self->last_draw_x,
                                       &self->last_draw_y))
    return;

  self->drawing = TRUE;
  self->interaction_has_undo_step = FALSE;
  //a stroke follows pressure only if it starts with it, so it never jumps from full width to the pen's
  self->draw_pressure = waytator_window_event_pressure(self, GTK_EVENT_CONTROLLER(gesture));
  if (is_touch) {
    self->active_touch_draw_sequence = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(gesture));
    self->cancelled_touch_draw_sequence = NULL;
  } else {
    self->active_touch_draw_sequence = NULL;
    self->cancelled_touch_draw_sequence = NULL;
  }

  if (is_touch)
    return;

  waytator_window_begin_draw_stroke(self);

  if (self->active_tool == WAYTATOR_TOOL_ERASER) {
    self->pointer_x = self->last_draw_x;
    self->pointer_y = self->last_draw_y;
    waytator_window_erase_strokes(self,
                                  self->last_draw_x,
                                  self->last_draw_y,
                                  self->last_draw_x,
                                  self->last_draw_y);
    return;
  }
}

static void
waytator_window_draw_update(GtkGestureDrag *gesture,
                            double          offset_x,
                            double          offset_y,
                            gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GdkEventSequence *sequence = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(gesture));
  double start_x;
  double start_y;
  double image_x;
  double image_y;

  if (!self->drawing || self->texture == NULL)
    return;

  if (waytator_window_event_is_touch(GTK_EVENT_CONTROLLER(gesture))
      && sequence != NULL
      && sequence == self->cancelled_touch_draw_sequence)
    return;

  if (waytator_tool_is_non_drawing(self->active_tool))
    return;

  gtk_gesture_drag_get_start_point(gesture, &start_x, &start_y);
  if (!waytator_window_get_image_point(self,
                                       start_x + offset_x,
                                       start_y + offset_y,
                                       TRUE,
                                       &image_x,
                                       &image_y))
    return;

  if (self->active_tool == WAYTATOR_TOOL_ERASER) {
    if (self->draw_pressure >= 0.0) {
      const double pressure = waytator_window_event_pressure(self, GTK_EVENT_CONTROLLER(gesture));

      if (pressure >= 0.0)
        self->draw_pressure = pressure;
    }
    self->pointer_x = image_x;
    self->pointer_y = image_y;
    waytator_window_erase_strokes(self,
                                  self->last_draw_x,
                                  self->last_draw_y,
                                  image_x,
                                  image_y);
  } else {
    waytator_window_begin_draw_stroke(self);

    if (self->current_stroke == NULL)
      return;

    waytator_window_maybe_snap_shape_endpoint(gesture, self, &image_x, &image_y);

    if (self->draw_pressure >= 0.0) {
      const double pressure = waytator_window_event_pressure(self, GTK_EVENT_CONTROLLER(gesture));

      if (pressure >= 0.0)
        self->draw_pressure = pressure;
    }

    if (waytator_tool_is_shape(self->active_tool))
      waytator_stroke_set_last_point(self->current_stroke, image_x, image_y);
    else
      waytator_window_add_draw_point(self, image_x, image_y);

    gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
  }

  self->last_draw_x = image_x;
  self->last_draw_y = image_y;
}

static void
waytator_window_draw_end(GtkGestureDrag *gesture,
                         double          offset_x,
                         double          offset_y,
                         gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const gboolean was_drawing = self->drawing;
  GdkEventSequence *sequence = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(gesture));
  double start_x;
  double start_y;
  double image_x;
  double image_y;

  //a finger is seen by the crop, select and pan gestures too, and nothing claims it for them. this gesture's end
  //comes first and leaves their drag alone, or the crop finds it over and drops the crop
  if (!waytator_tool_uses_draw_gesture(self->active_tool))
    return;

  self->drawing = FALSE;

  if (waytator_window_event_is_touch(GTK_EVENT_CONTROLLER(gesture))
      && sequence != NULL
      && sequence == self->active_touch_draw_sequence)
    self->active_touch_draw_sequence = NULL;

  if (!was_drawing)
    goto done;

  if (waytator_window_event_is_touch(GTK_EVENT_CONTROLLER(gesture))
      && sequence != NULL
      && sequence == self->cancelled_touch_draw_sequence)
    goto done;

  if (self->texture == NULL)
    goto done;

  if (waytator_tool_is_non_drawing(self->active_tool))
    goto done;

  if (self->active_tool == WAYTATOR_TOOL_ERASER) {
    const gboolean erased_anything = self->interaction_has_undo_step;

    self->interaction_has_undo_step = FALSE;
    if (erased_anything)
      waytator_window_maybe_auto_copy_latest_change(self);
    goto done;
  }

  if (gtk_gesture_drag_get_start_point(gesture, &start_x, &start_y)) {
    if (!waytator_window_get_image_point(self,
                                         start_x + offset_x,
                                         start_y + offset_y,
                                         TRUE,
                                         &image_x,
                                         &image_y))
      goto done;
  } else {
    //GTK drops the drag when another button is pressed, a pen's barrel button too, and has taken its point away by
    //now. the stroke ends where it last got to, like any other. a finger that drew nothing yet has none to end, and
    //a canvas going away has nowhere to ask about a blur or a text
    if (self->current_stroke == NULL || !gtk_widget_get_mapped(GTK_WIDGET(self->drawing_area)))
      goto done;
    image_x = self->last_draw_x;
    image_y = self->last_draw_y;
  }

  if (self->current_stroke == NULL)
    waytator_window_begin_draw_stroke(self);

  if (self->current_stroke == NULL)
    goto done;

  waytator_window_maybe_snap_shape_endpoint(gesture, self, &image_x, &image_y);

  if (waytator_tool_is_shape(self->active_tool))
    waytator_stroke_set_last_point(self->current_stroke, image_x, image_y);
  else
    waytator_stroke_add_release_point(self->current_stroke, image_x, image_y);

  if (self->active_tool == WAYTATOR_TOOL_BLUR && !self->blur_commit_warning_accepted) {
    if (sequence != NULL && sequence == self->cancelled_touch_draw_sequence)
      self->cancelled_touch_draw_sequence = NULL;
    waytator_window_show_blur_warning(self);
    return;
  }

  if (self->active_tool == WAYTATOR_TOOL_BLUR)
    waytator_window_commit_blur_stroke(self);

  if (self->active_tool == WAYTATOR_TOOL_TEXT) {
    const WaytatorPoint *p = &g_array_index(self->current_stroke->points, WaytatorPoint, 0);
    GtkWidget *entry;
    GtkWidget *popover = waytator_window_new_text_popover(self, p->x, p->y, &entry);

    g_signal_connect(entry, "activate", G_CALLBACK(waytator_window_text_entry_activated), self);
    g_signal_connect(popover, "closed", G_CALLBACK(waytator_window_text_popover_closed), self);

    gtk_popover_popup(GTK_POPOVER(popover));
    gtk_widget_grab_focus(entry);
  }

  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
  if (self->active_tool != WAYTATOR_TOOL_TEXT) {
    //a blur has been reported and merged into the image by now
    if (self->active_tool != WAYTATOR_TOOL_BLUR)
      waytator_window_report_stroke(self, self->current_stroke);
    waytator_window_maybe_auto_copy_latest_change(self);
  }

done:
  self->interaction_has_undo_step = FALSE;
  if (sequence != NULL && sequence == self->cancelled_touch_draw_sequence)
    self->cancelled_touch_draw_sequence = NULL;
  self->current_stroke = (self->active_tool == WAYTATOR_TOOL_TEXT) ? self->current_stroke : NULL;
}

//with Ctrl held the wheel moves the image. a wheel's notches go further the bigger the window, the way GTK's own
//scrolling does, and Shift turns them sideways
static void
waytator_window_scroll_pan(WaytatorWindow           *self,
                           GtkEventControllerScroll *controller,
                           double                    dx,
                           double                    dy,
                           GdkModifierType           state)
{
  double viewport_width;
  double viewport_height;
  double x;
  double y;

  waytator_canvas_view_get_viewport_size(self->canvas_view, &viewport_width, &viewport_height);
  if (gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_WHEEL) {
    if ((state & GDK_SHIFT_MASK) != 0 && dx == 0.0) {
      dx = dy;
      dy = 0.0;
    }
    dx *= pow(viewport_width, 2.0 / 3.0);
    dy *= pow(viewport_height, 2.0 / 3.0);
  }

  waytator_canvas_view_get_offset(self->canvas_view, &x, &y);
  waytator_canvas_view_set_offset(self->canvas_view, x - dx, y - dy);
}

static gboolean
waytator_window_scroll_zoom(GtkEventControllerScroll *controller,
                            double                    dx,
                            double                    dy,
                            gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GdkModifierType state;
  double anchor_x;
  double anchor_y;
  const double zoom = waytator_window_get_effective_zoom(self);

  if (self->texture == NULL)
    return FALSE;

  state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
  if ((state & GDK_CONTROL_MASK) != 0) {
    waytator_window_scroll_pan(self, controller, dx, dy, state);
    return TRUE;
  }

  //not the event's own position, that is across the whole window surface, shadow and all
  waytator_window_get_zoom_anchor(self, &anchor_x, &anchor_y);

  waytator_window_set_zoom_at(self,
                              zoom * pow(WAYTATOR_ZOOM_STEP, -dy),
                              anchor_x,
                              anchor_y);

  return TRUE;
}

static void
waytator_window_zoom_gesture_begin(GtkGesture       *gesture,
                                   GdkEventSequence *sequence,
                                   gpointer          user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  double viewport_x;
  double viewport_y;

  (void) sequence;

  if (self->texture == NULL)
    return;

  waytator_window_cancel_current_interaction(self);
  waytator_window_cancel_touch_tool_gestures(self);
  gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
  self->pinch_start_zoom = waytator_window_get_effective_zoom(self);
  if (!waytator_window_get_zoom_gesture_center(self,
                                              gesture,
                                              &viewport_x,
                                              &viewport_y))
    waytator_window_get_viewport_center(self,
                                        &viewport_x,
                                        &viewport_y);

  self->pointer_viewport_x = viewport_x;
  self->pointer_viewport_y = viewport_y;

  waytator_canvas_view_get_child_point(self->canvas_view,
                                       viewport_x,
                                       viewport_y,
                                       &self->pinch_anchor_rel_x,
                                       &self->pinch_anchor_rel_y);
}

static void
waytator_window_zoom_gesture_update(GtkGesture *gesture,
                                    GdkEventSequence *sequence,
                                    gpointer          user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  (void) sequence;

  if (self->texture == NULL)
    return;

  gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
  waytator_window_apply_pinch_gesture(self,
                                      GTK_GESTURE_ZOOM(gesture),
                                      gtk_gesture_zoom_get_scale_delta(GTK_GESTURE_ZOOM(gesture)));
}

//where the pointer is over the canvas, on the image or beside it, to zoom about
static void
waytator_window_canvas_pointer_motion(GtkEventControllerMotion *controller,
                                      double                    x,
                                      double                    y,
                                      gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) controller;

  self->pointer_over_canvas = TRUE;
  self->pointer_viewport_x = x;
  self->pointer_viewport_y = y;
  waytator_window_update_select_cursor(self, x, y);
}

static void
waytator_window_canvas_pointer_leave(GtkEventControllerMotion *controller,
                                     gpointer                  user_data)
{
  (void) controller;

  WAYTATOR_WINDOW(user_data)->pointer_over_canvas = FALSE;
}

static void
waytator_window_pointer_enter(GtkEventControllerMotion *controller,
                              double                    x,
                              double                    y,
                              gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) controller;

  (void) x;
  (void) y;

  self->pointer_in = TRUE;
  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

static void
waytator_window_pointer_leave(GtkEventControllerMotion *controller,
                              gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) controller;

  self->pointer_in = FALSE;
  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

static void
waytator_window_pointer_motion(GtkEventControllerMotion *controller,
                               double                    x,
                               double                    y,
                               gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) controller;

  if (!waytator_window_get_image_point(self, x, y, TRUE, &self->pointer_x, &self->pointer_y))
    return;

  if (self->pointer_in)
    gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

void
waytator_window_install_canvas_actions(GtkWidgetClass *widget_class)
{
  waytator_window_install_history_actions(widget_class);
  gtk_widget_class_install_action(widget_class, "win.zoom-in", NULL, waytator_window_zoom_in_action);
  gtk_widget_class_install_action(widget_class, "win.zoom-out", NULL, waytator_window_zoom_out_action);
  gtk_widget_class_install_action(widget_class, "win.zoom-fit", NULL, waytator_window_zoom_fit_action);
  gtk_widget_class_install_action(widget_class, "win.zoom-actual-size", NULL, waytator_window_zoom_actual_size_action);
}

static void
waytator_window_canvas_right_clicked(GtkGestureClick *gesture,
                                     int              n_press,
                                     double           x,
                                     double           y,
                                     gpointer         user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) n_press;
  (void) x;
  (void) y;

  for (int i = 0; i < WAYTATOR_N_SHORTCUTS; i++) {
    if (!waytator_window_shortcut_is_active(self, i)
        || g_strcmp0(waytator_window_shortcut_accel(self, i), WAYTATOR_SHORTCUT_RIGHT_CLICK) != 0)
      continue;

    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    waytator_window_activate_shortcut(self, i);
    return;
  }
}

//letting go of the right button, or another gesture taking it, ends a shortcut that acts while it is held
static void
waytator_window_canvas_right_ended(WaytatorWindow *self)
{
  waytator_window_release_shortcut(self, 0, WAYTATOR_SHORTCUT_RIGHT_CLICK);
}

void
waytator_window_setup_controllers(WaytatorWindow *self)
{
  GtkEventController *scroll;
  GtkEventController *keys;
  GtkGesture *drag;
  GtkGesture *pan_drag;
  GtkGesture *pan_drag_touch;
  GtkGesture *crop;
  GtkGesture *draw;
  GtkGesture *zoom;
  GtkGesture *right_click;
  GtkEventController *legacy;
  GtkEventController *palm_rejection;
  GtkEventController *pen_eraser;
  GtkEventController *pad;
  GtkEventController *motion;
  GtkEventController *canvas_motion;

  drag = gtk_gesture_drag_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_MIDDLE);
  g_signal_connect(drag, "drag-begin", G_CALLBACK(waytator_window_drag_begin), self);
  g_signal_connect(drag, "drag-update", G_CALLBACK(waytator_window_drag_update), self);
  gtk_widget_add_controller(GTK_WIDGET(self->canvas_view), GTK_EVENT_CONTROLLER(drag));

  pan_drag = gtk_gesture_drag_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(pan_drag), GDK_BUTTON_PRIMARY);
  g_signal_connect(pan_drag, "drag-begin", G_CALLBACK(waytator_window_pan_begin), self);
  g_signal_connect(pan_drag, "drag-update", G_CALLBACK(waytator_window_pan_update), self);
  g_signal_connect(pan_drag, "drag-end", G_CALLBACK(waytator_window_pan_end), self);
  gtk_widget_add_controller(GTK_WIDGET(self->canvas_view), GTK_EVENT_CONTROLLER(pan_drag));
  self->view_pan_gesture = pan_drag;

  pan_drag_touch = gtk_gesture_drag_new();
  gtk_gesture_single_set_touch_only(GTK_GESTURE_SINGLE(pan_drag_touch), TRUE);
  g_signal_connect(pan_drag_touch, "drag-begin", G_CALLBACK(waytator_window_pan_begin), self);
  g_signal_connect(pan_drag_touch, "drag-update", G_CALLBACK(waytator_window_pan_update), self);
  g_signal_connect(pan_drag_touch, "drag-end", G_CALLBACK(waytator_window_pan_end), self);
  gtk_widget_add_controller(self->canvas_surface, GTK_EVENT_CONTROLLER(pan_drag_touch));
  self->touch_pan_gesture = pan_drag_touch;

  crop = gtk_gesture_drag_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(crop), GDK_BUTTON_PRIMARY);
  g_signal_connect(crop, "drag-begin", G_CALLBACK(waytator_window_crop_begin), self);
  g_signal_connect(crop, "drag-update", G_CALLBACK(waytator_window_crop_update), self);
  g_signal_connect(crop, "drag-end", G_CALLBACK(waytator_window_crop_end), self);
  gtk_widget_add_controller(GTK_WIDGET(self->drawing_area), GTK_EVENT_CONTROLLER(crop));
  self->crop_gesture = crop;

  draw = gtk_gesture_drag_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(draw), GDK_BUTTON_PRIMARY);
  g_signal_connect(draw, "drag-begin", G_CALLBACK(waytator_window_draw_begin), self);
  g_signal_connect(draw, "drag-update", G_CALLBACK(waytator_window_draw_update), self);
  g_signal_connect(draw, "drag-end", G_CALLBACK(waytator_window_draw_end), self);
  gtk_widget_add_controller(GTK_WIDGET(self->drawing_area), GTK_EVENT_CONTROLLER(draw));
  self->draw_gesture = draw;

  zoom = gtk_gesture_zoom_new();
  g_signal_connect(zoom, "begin", G_CALLBACK(waytator_window_zoom_gesture_begin), self);
  g_signal_connect(zoom, "update", G_CALLBACK(waytator_window_zoom_gesture_update), self);
  gtk_widget_add_controller(self->canvas_surface, GTK_EVENT_CONTROLLER(zoom));
  self->zoom_gesture = zoom;

  right_click = gtk_gesture_click_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right_click), GDK_BUTTON_SECONDARY);
  g_signal_connect(right_click, "pressed", G_CALLBACK(waytator_window_canvas_right_clicked), self);
  g_signal_connect_swapped(right_click, "released", G_CALLBACK(waytator_window_canvas_right_ended), self);
  g_signal_connect_swapped(right_click, "cancel", G_CALLBACK(waytator_window_canvas_right_ended), self);
  gtk_widget_add_controller(GTK_WIDGET(self->canvas_view), GTK_EVENT_CONTROLLER(right_click));

  palm_rejection = gtk_event_controller_legacy_new();
  gtk_event_controller_set_propagation_phase(palm_rejection, GTK_PHASE_CAPTURE);
  g_signal_connect(palm_rejection, "event", G_CALLBACK(waytator_window_palm_rejection_touch), self);
  gtk_widget_add_controller(GTK_WIDGET(self->canvas_view), palm_rejection);

  legacy = gtk_event_controller_legacy_new();
  gtk_event_controller_set_propagation_phase(legacy, GTK_PHASE_CAPTURE);
  g_signal_connect(legacy, "event", G_CALLBACK(waytator_window_touch_event), self);
  gtk_widget_add_controller(self->canvas_surface, legacy);
  self->touch_legacy_controller = legacy;

  //on the whole window, so the mouse over the toolbar takes back control too
  pen_eraser = gtk_event_controller_legacy_new();
  gtk_event_controller_set_propagation_phase(pen_eraser, GTK_PHASE_CAPTURE);
  g_signal_connect(pen_eraser, "event", G_CALLBACK(waytator_window_pen_eraser_event), self);
  gtk_widget_add_controller(GTK_WIDGET(self), pen_eraser);

  motion = gtk_event_controller_motion_new();
  g_signal_connect(motion, "enter", G_CALLBACK(waytator_window_pointer_enter), self);
  g_signal_connect(motion, "leave", G_CALLBACK(waytator_window_pointer_leave), self);
  g_signal_connect(motion, "motion", G_CALLBACK(waytator_window_pointer_motion), self);
  gtk_widget_add_controller(GTK_WIDGET(self->drawing_area), motion);

  canvas_motion = gtk_event_controller_motion_new();
  g_signal_connect(canvas_motion, "enter", G_CALLBACK(waytator_window_canvas_pointer_motion), self);
  g_signal_connect(canvas_motion, "motion", G_CALLBACK(waytator_window_canvas_pointer_motion), self);
  g_signal_connect(canvas_motion, "leave", G_CALLBACK(waytator_window_canvas_pointer_leave), self);
  gtk_widget_add_controller(GTK_WIDGET(self->canvas_view), canvas_motion);

  scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  g_signal_connect(scroll, "scroll", G_CALLBACK(waytator_window_scroll_zoom), self);
  gtk_widget_add_controller(GTK_WIDGET(self->canvas_view), scroll);

  pad = gtk_event_controller_legacy_new();
  g_signal_connect(pad, "event", G_CALLBACK(waytator_window_pad_event), self);
  gtk_widget_add_controller(GTK_WIDGET(self), pad);

  keys = gtk_event_controller_key_new();
  g_signal_connect(keys, "key-pressed", G_CALLBACK(waytator_window_global_key_pressed), self);
  g_signal_connect(keys, "key-released", G_CALLBACK(waytator_window_global_key_released), self);
  gtk_widget_add_controller(GTK_WIDGET(self), keys);
  g_signal_connect(self, "notify::is-active", G_CALLBACK(waytator_window_active_changed), NULL);
}
