#include "waytator-color-widgets.h"

#include <adwaita.h>
#include <math.h>

//how far apart a step of the ruler's -100 to 100 is, in pixels. a range of another size is fitted into it
#define WAYTATOR_RULER_PX 2.6
#define WAYTATOR_RULER_HEIGHT 58
//where a drag lets go of 0 again, in steps of -100 to 100
#define WAYTATOR_RULER_CATCH 1.6
//how far a drag over a row has to go before it moves the row instead of being a click
#define WAYTATOR_DRAG_SCROLL_SLOP 5.0

//the yellow that marks what is set: the ruler's mark, a dial's arc, Auto when it is on
static const GdkRGBA waytator_color_mark = { 1.0, 0.824, 0.369, 1.0 };

//the whole steps a scroll makes: a wheel notch is one, ten with Shift, scrolling right or up being up. a touchpad's
//movement adds up in rest until it makes whole steps, steps_per_px of them a pixel
static int
waytator_color_scroll_steps(GtkEventControllerScroll *controller,
                            double                    dx,
                            double                    dy,
                            double                   *rest,
                            double                    steps_per_px)
{
  int steps;

  if (gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_WHEEL) {
    const GdkModifierType state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    const int step = (state & GDK_SHIFT_MASK) != 0 ? 10 : 1;

    if (dy < 0.0 || (dy == 0.0 && dx > 0.0))
      return step;
    return dy > 0.0 || dx < 0.0 ? -step : 0;
  }

  *rest += (dx - dy) * steps_per_px;
  steps = (int) trunc(*rest);
  *rest -= steps;
  return steps;
}

static GskPath *
waytator_color_circle_path(double x,
                           double y,
                           double radius)
{
  g_autoptr(GskPathBuilder) builder = gsk_path_builder_new();

  gsk_path_builder_add_circle(builder, &GRAPHENE_POINT_INIT(x, y), radius);
  return gsk_path_builder_to_path(builder);
}

struct _WaytatorColorRuler {
  GtkWidget parent_instance;

  int min;
  int max;
  gboolean centred;
  int reset_to;
  int value;
  //where the ticks are drawn, from -100 to 100. it glides to the value rather than jumping
  double shown;
  AdwAnimation *glide;
  PangoLayout *layout;
  int drag_start;
  //what the touchpad has moved that hasn't made a whole step yet
  double scroll_rest;
};

enum {
  RULER_VALUE_CHANGED,
  RULER_N_SIGNALS,
};

static guint waytator_color_ruler_signals[RULER_N_SIGNALS];

G_DEFINE_FINAL_TYPE(WaytatorColorRuler, waytator_color_ruler, GTK_TYPE_WIDGET)

static double
waytator_color_ruler_norm(WaytatorColorRuler *self,
                          double              value)
{
  if (self->max <= self->min)
    return 0.0;

  return (value - self->min) / (double) (self->max - self->min) * 200.0 - 100.0;
}

//one step of -100 to 100 in the ruler's own steps
static double
waytator_color_ruler_scale(WaytatorColorRuler *self)
{
  return (self->max - self->min) / 200.0;
}

static void
waytator_color_ruler_glide_to(WaytatorColorRuler *self,
                              gboolean            animate)
{
  const double to = waytator_color_ruler_norm(self, self->value);
  const gboolean gliding = adw_animation_get_state(self->glide) == ADW_ANIMATION_PLAYING;

  //already there, or on the way there
  if (gliding ? adw_timed_animation_get_value_to(ADW_TIMED_ANIMATION(self->glide)) == to : fabs(to - self->shown) < 1e-6)
    return;

  if (!animate || !gtk_widget_get_mapped(GTK_WIDGET(self))) {
    adw_animation_reset(self->glide);
    self->shown = to;
    gtk_widget_queue_draw(GTK_WIDGET(self));
    return;
  }

  adw_timed_animation_set_value_from(ADW_TIMED_ANIMATION(self->glide), self->shown);
  adw_timed_animation_set_value_to(ADW_TIMED_ANIMATION(self->glide), to);
  adw_animation_play(self->glide);
}

static void
waytator_color_ruler_glide_step(double   value,
                                gpointer user_data)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(user_data);

  self->shown = value;
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

static void
waytator_color_ruler_update_accessible(WaytatorColorRuler *self)
{
  gtk_accessible_update_property(GTK_ACCESSIBLE(self),
                                 GTK_ACCESSIBLE_PROPERTY_VALUE_MIN, (double) self->min,
                                 GTK_ACCESSIBLE_PROPERTY_VALUE_MAX, (double) self->max,
                                 GTK_ACCESSIBLE_PROPERTY_VALUE_NOW, (double) self->value,
                                 -1);
}

//the value from the person using it: kept, glided to, and said
static void
waytator_color_ruler_take(WaytatorColorRuler *self,
                          int                 value,
                          gboolean            animate)
{
  value = CLAMP(value, self->min, self->max);
  if (value == self->value)
    return;

  self->value = value;
  waytator_color_ruler_glide_to(self, animate);
  waytator_color_ruler_update_accessible(self);
  g_signal_emit(self, waytator_color_ruler_signals[RULER_VALUE_CHANGED], 0, value);
}

static void
waytator_color_ruler_drag_begin(GtkGestureDrag *gesture,
                                double          x,
                                double          y,
                                gpointer        user_data)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(user_data);

  (void) x;
  (void) y;

  gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  gtk_widget_grab_focus(GTK_WIDGET(self));
  self->drag_start = self->value;
}

static void
waytator_color_ruler_drag_update(GtkGestureDrag *gesture,
                                 double          offset_x,
                                 double          offset_y,
                                 gpointer        user_data)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(user_data);
  const double scale = waytator_color_ruler_scale(self);
  //dragging the ticks left brings higher values under the mark, as on a phone
  double value = self->drag_start - offset_x / WAYTATOR_RULER_PX * scale;

  (void) gesture;
  (void) offset_y;

  //a small catch at 0, so going back to it needs no aim
  if (self->centred && fabs(value) < WAYTATOR_RULER_CATCH * scale)
    value = 0.0;
  waytator_color_ruler_take(self, (int) lround(value), FALSE);
}

static void
waytator_color_ruler_pressed(GtkGestureClick *gesture,
                             int              n_press,
                             double           x,
                             double           y,
                             gpointer         user_data)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(user_data);

  (void) gesture;
  (void) x;
  (void) y;

  if (n_press == 2)
    waytator_color_ruler_take(self, self->reset_to, TRUE);
}

static gboolean
waytator_color_ruler_scroll(GtkEventControllerScroll *controller,
                            double                    dx,
                            double                    dy,
                            gpointer                  user_data)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(user_data);
  //a touchpad moves the ticks as a drag would, a notch glides them
  const int steps = waytator_color_scroll_steps(controller, dx, dy, &self->scroll_rest,
                                                waytator_color_ruler_scale(self) / WAYTATOR_RULER_PX);

  if (steps != 0)
    waytator_color_ruler_take(self, self->value + steps,
                              gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_WHEEL);
  return TRUE;
}

static gboolean
waytator_color_ruler_key_pressed(GtkEventControllerKey *controller,
                                 guint                  keyval,
                                 guint                  keycode,
                                 GdkModifierType        state,
                                 gpointer               user_data)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(user_data);
  const int step = (state & GDK_SHIFT_MASK) != 0 ? 10 : 1;

  (void) controller;
  (void) keycode;

  switch (keyval) {
  case GDK_KEY_Left:
  case GDK_KEY_KP_Left:
    waytator_color_ruler_take(self, self->value - step, TRUE);
    return TRUE;
  case GDK_KEY_Right:
  case GDK_KEY_KP_Right:
    waytator_color_ruler_take(self, self->value + step, TRUE);
    return TRUE;
  default:
    return FALSE;
  }
}

static void
waytator_color_ruler_measure(GtkWidget      *widget,
                             GtkOrientation  orientation,
                             int             for_size,
                             int            *minimum,
                             int            *natural,
                             int            *minimum_baseline,
                             int            *natural_baseline)
{
  (void) widget;
  (void) for_size;
  (void) minimum_baseline;
  (void) natural_baseline;

  if (orientation == GTK_ORIENTATION_HORIZONTAL) {
    *minimum = 160;
    *natural = 300;
  } else {
    *minimum = *natural = WAYTATOR_RULER_HEIGHT;
  }
}

static void
waytator_color_ruler_append_rounded(GtkSnapshot   *snapshot,
                                    const GdkRGBA *color,
                                    double         x,
                                    double         y,
                                    double         width,
                                    double         height,
                                    double         radius)
{
  GskRoundedRect rounded;

  gsk_rounded_rect_init_from_rect(&rounded, &GRAPHENE_RECT_INIT(x, y, width, height), radius);
  gtk_snapshot_push_rounded_clip(snapshot, &rounded);
  gtk_snapshot_append_color(snapshot, color, &rounded.bounds);
  gtk_snapshot_pop(snapshot);
}

static void
waytator_color_ruler_snapshot(GtkWidget   *widget,
                              GtkSnapshot *snapshot)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(widget);
  const double width = gtk_widget_get_width(widget);
  const double height = gtk_widget_get_height(widget);
  const double middle = width / 2.0;
  //the ticks stand on this line, the ruler's band being the bottom 26 pixels less a little room
  const double base = height - 10.0;
  const GdkRGBA white = { 1.0, 1.0, 1.0, 1.0 };
  const GdkRGBA outline = { 0.0, 0.0, 0.0, 0.25 };

  if (self->layout != NULL) {
    int layout_width;
    int layout_height;

    pango_layout_get_pixel_size(self->layout, &layout_width, &layout_height);
    gtk_snapshot_save(snapshot);
    gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(round((width - layout_width) / 2.0), 4.0));
    gtk_snapshot_append_layout(snapshot, self->layout, &white);
    gtk_snapshot_restore(snapshot);
  }

  for (int step = -100; step <= 100; step += 5) {
    const double x = middle + (step - self->shown) * WAYTATOR_RULER_PX;
    //the ends fade out over the outer fifth either side
    const double fade = CLAMP((middle - fabs(x - middle)) / (0.22 * width), 0.0, 1.0);
    const gboolean zero = self->centred && step == 0;
    const gboolean major = step % 25 == 0;
    const double tick_height = zero ? 16.0 : major ? 13.0 : 8.0;
    const double tick_width = zero ? 2.0 : 1.0;
    GdkRGBA color = { 1.0, 1.0, 1.0, (zero ? 0.8 : major ? 0.55 : 0.32) * fade };

    if (fade <= 0.0)
      continue;

    gtk_snapshot_append_color(snapshot,
                              &color,
                              &GRAPHENE_RECT_INIT(round(x) - tick_width / 2.0, base - tick_height,
                                                  tick_width, tick_height));
    if (zero) {
      color.alpha = fade;
      waytator_color_ruler_append_rounded(snapshot, &color, round(x) - 2.0, base - tick_height - 6.0, 4.0, 4.0, 2.0);
    }
  }

  waytator_color_ruler_append_rounded(snapshot, &outline, middle - 2.5, height - 27.0, 5.0, 26.0, 2.5);
  waytator_color_ruler_append_rounded(snapshot, &waytator_color_mark, middle - 1.5, height - 26.0, 3.0, 24.0, 1.5);
}

static void
waytator_color_ruler_dispose(GObject *object)
{
  WaytatorColorRuler *self = WAYTATOR_COLOR_RULER(object);

  g_clear_object(&self->glide);
  g_clear_object(&self->layout);
  G_OBJECT_CLASS(waytator_color_ruler_parent_class)->dispose(object);
}

static void
waytator_color_ruler_class_init(WaytatorColorRulerClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  G_OBJECT_CLASS(klass)->dispose = waytator_color_ruler_dispose;
  widget_class->measure = waytator_color_ruler_measure;
  widget_class->snapshot = waytator_color_ruler_snapshot;
  gtk_widget_class_set_css_name(widget_class, "colorruler");
  gtk_widget_class_set_accessible_role(widget_class, GTK_ACCESSIBLE_ROLE_SLIDER);

  waytator_color_ruler_signals[RULER_VALUE_CHANGED] =
    g_signal_new("value-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                 G_TYPE_NONE, 1, G_TYPE_INT);
}

static void
waytator_color_ruler_init(WaytatorColorRuler *self)
{
  GtkGesture *drag = gtk_gesture_drag_new();
  GtkGesture *click = gtk_gesture_click_new();
  GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  GtkEventController *keys = gtk_event_controller_key_new();

  self->min = -100;
  self->max = 100;
  self->centred = TRUE;
  self->glide = adw_timed_animation_new(GTK_WIDGET(self), 0.0, 0.0, 220,
                                        adw_callback_animation_target_new(waytator_color_ruler_glide_step, self, NULL));
  adw_timed_animation_set_easing(ADW_TIMED_ANIMATION(self->glide), ADW_EASE_OUT_CUBIC);

  gtk_widget_set_focusable(GTK_WIDGET(self), TRUE);
  gtk_widget_set_hexpand(GTK_WIDGET(self), TRUE);
  gtk_widget_set_cursor_from_name(GTK_WIDGET(self), "ew-resize");

  g_signal_connect(drag, "drag-begin", G_CALLBACK(waytator_color_ruler_drag_begin), self);
  g_signal_connect(drag, "drag-update", G_CALLBACK(waytator_color_ruler_drag_update), self);
  g_signal_connect(click, "pressed", G_CALLBACK(waytator_color_ruler_pressed), self);
  //the press is the drag's and the double click's both
  gtk_gesture_group(click, drag);
  gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(drag));
  gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(click));
  g_signal_connect(scroll, "scroll", G_CALLBACK(waytator_color_ruler_scroll), self);
  gtk_widget_add_controller(GTK_WIDGET(self), scroll);
  g_signal_connect(keys, "key-pressed", G_CALLBACK(waytator_color_ruler_key_pressed), self);
  gtk_widget_add_controller(GTK_WIDGET(self), keys);
  waytator_color_ruler_update_accessible(self);
}

GtkWidget *
waytator_color_ruler_new(void)
{
  return g_object_new(WAYTATOR_TYPE_COLOR_RULER, NULL);
}

void
waytator_color_ruler_set_range(WaytatorColorRuler *ruler,
                               int                 min,
                               int                 max,
                               int                 reset_to)
{
  ruler->min = min;
  ruler->max = MAX(min + 1, max);
  ruler->centred = ruler->min < 0 && ruler->max > 0;
  ruler->reset_to = CLAMP(reset_to, ruler->min, ruler->max);
  ruler->value = CLAMP(ruler->value, ruler->min, ruler->max);
  ruler->scroll_rest = 0.0;
  waytator_color_ruler_update_accessible(ruler);
  gtk_widget_queue_draw(GTK_WIDGET(ruler));
}

void
waytator_color_ruler_set_value(WaytatorColorRuler *ruler,
                               int                 value,
                               gboolean            animate)
{
  ruler->value = CLAMP(value, ruler->min, ruler->max);
  waytator_color_ruler_glide_to(ruler, animate);
  waytator_color_ruler_update_accessible(ruler);
}

void
waytator_color_ruler_set_text(WaytatorColorRuler *ruler,
                              const char         *name,
                              const char         *value)
{
  g_autofree char *upper = g_utf8_strup(name, -1);
  g_autofree char *markup = g_markup_printf_escaped("<span font_weight='bold' font_size='8.3pt' letter_spacing='900' "
                                                    "foreground='#ffffff8c'>%s</span>  "
                                                    "<span font_weight='bold' font_size='11.3pt' "
                                                    "font_features='tnum'>%s</span>",
                                                    upper, value);

  if (ruler->layout == NULL)
    ruler->layout = gtk_widget_create_pango_layout(GTK_WIDGET(ruler), NULL);
  pango_layout_set_markup(ruler->layout, markup, -1);
  gtk_accessible_update_property(GTK_ACCESSIBLE(ruler),
                                 GTK_ACCESSIBLE_PROPERTY_LABEL, name,
                                 GTK_ACCESSIBLE_PROPERTY_VALUE_TEXT, value,
                                 -1);
  gtk_widget_queue_draw(GTK_WIDGET(ruler));
}

struct _WaytatorColorDial {
  GtkWidget parent_instance;

  GtkWidget *image;
  double fraction;
  gboolean selected;
  gboolean lit;
  double scroll_rest;
};

enum {
  DIAL_CLICKED,
  DIAL_RESET,
  DIAL_STEP,
  DIAL_N_SIGNALS,
};

static guint waytator_color_dial_signals[DIAL_N_SIGNALS];

G_DEFINE_FINAL_TYPE(WaytatorColorDial, waytator_color_dial, GTK_TYPE_WIDGET)

static void
waytator_color_dial_pressed(GtkGestureClick *gesture,
                            int              n_press,
                            double           x,
                            double           y,
                            gpointer         user_data)
{
  (void) x;
  (void) y;

  gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  g_signal_emit(user_data, waytator_color_dial_signals[n_press == 2 ? DIAL_RESET : DIAL_CLICKED], 0);
}

static gboolean
waytator_color_dial_scroll(GtkEventControllerScroll *controller,
                           double                    dx,
                           double                    dy,
                           gpointer                  user_data)
{
  WaytatorColorDial *self = WAYTATOR_COLOR_DIAL(user_data);
  //a touchpad: a step every few pixels
  const int steps = waytator_color_scroll_steps(controller, dx, dy, &self->scroll_rest, 1.0 / 4.0);

  if (steps != 0)
    g_signal_emit(self, waytator_color_dial_signals[DIAL_STEP], 0, steps);
  return TRUE;
}

static void
waytator_color_dial_append_circle(GtkSnapshot   *snapshot,
                                  double         x,
                                  double         y,
                                  double         radius,
                                  const GdkRGBA *fill,
                                  GskStroke     *stroke)
{
  g_autoptr(GskPath) path = waytator_color_circle_path(x, y, radius);

  if (stroke != NULL)
    gtk_snapshot_append_stroke(snapshot, path, stroke, fill);
  else
    gtk_snapshot_append_fill(snapshot, path, GSK_FILL_RULE_WINDING, fill);
}

static void
waytator_color_dial_snapshot(GtkWidget   *widget,
                             GtkSnapshot *snapshot)
{
  WaytatorColorDial *self = WAYTATOR_COLOR_DIAL(widget);
  const double width = gtk_widget_get_width(widget);
  const double height = gtk_widget_get_height(widget);
  const double size = MIN(width, height);
  const double x = width / 2.0;
  const double y = height / 2.0;
  const double ring = size / 2.0 - 3.0;
  const GdkRGBA track = { 1.0, 1.0, 1.0, 0.14 };
  const GdkRGBA picked = { 1.0, 1.0, 1.0, 1.0 };
  const GdkRGBA hover = { 1.0, 1.0, 1.0, 0.08 };
  const GdkRGBA *face = NULL;
  g_autoptr(GskStroke) thin = gsk_stroke_new(2.0f);

  if (self->selected)
    face = &picked;
  else if (self->lit)
    face = &waytator_color_mark;
  else if ((gtk_widget_get_state_flags(widget) & GTK_STATE_FLAG_PRELIGHT) != 0)
    face = &hover;
  if (face != NULL)
    waytator_color_dial_append_circle(snapshot, x, y, size / 2.0 - 6.0, face, NULL);

  waytator_color_dial_append_circle(snapshot, x, y, ring, &track, thin);

  if (fabs(self->fraction) > 0.001) {
    g_autoptr(GskStroke) arc = gsk_stroke_new(2.5f);
    g_autoptr(GskPathBuilder) builder = gsk_path_builder_new();
    g_autoptr(GskPath) path = NULL;

    gsk_stroke_set_line_cap(arc, GSK_LINE_CAP_ROUND);
    if (fabs(self->fraction) >= 0.999) {
      gsk_path_builder_add_circle(builder, &GRAPHENE_POINT_INIT(x, y), ring);
    } else {
      //from the top, clockwise for more
      const double angle = -G_PI / 2.0 + self->fraction * 2.0 * G_PI;

      gsk_path_builder_move_to(builder, x, y - ring);
      gsk_path_builder_svg_arc_to(builder, ring, ring, 0.0f, fabs(self->fraction) > 0.5, self->fraction > 0.0,
                                  x + ring * cos(angle), y + ring * sin(angle));
    }
    path = gsk_path_builder_to_path(builder);
    gtk_snapshot_append_stroke(snapshot, path, arc, &waytator_color_mark);
  }

  gtk_widget_snapshot_child(widget, self->image, snapshot);
}

static void
waytator_color_dial_state_flags_changed(GtkWidget     *widget,
                                        GtkStateFlags  previous)
{
  GTK_WIDGET_CLASS(waytator_color_dial_parent_class)->state_flags_changed(widget, previous);
  gtk_widget_queue_draw(widget);
}

static void
waytator_color_dial_dispose(GObject *object)
{
  WaytatorColorDial *self = WAYTATOR_COLOR_DIAL(object);

  g_clear_pointer(&self->image, gtk_widget_unparent);
  G_OBJECT_CLASS(waytator_color_dial_parent_class)->dispose(object);
}

static void
waytator_color_dial_class_init(WaytatorColorDialClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  G_OBJECT_CLASS(klass)->dispose = waytator_color_dial_dispose;
  widget_class->snapshot = waytator_color_dial_snapshot;
  widget_class->state_flags_changed = waytator_color_dial_state_flags_changed;
  gtk_widget_class_set_css_name(widget_class, "colordial");
  gtk_widget_class_set_layout_manager_type(widget_class, GTK_TYPE_BIN_LAYOUT);
  gtk_widget_class_set_accessible_role(widget_class, GTK_ACCESSIBLE_ROLE_BUTTON);

  waytator_color_dial_signals[DIAL_CLICKED] =
    g_signal_new("clicked", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  waytator_color_dial_signals[DIAL_RESET] =
    g_signal_new("reset", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  waytator_color_dial_signals[DIAL_STEP] =
    g_signal_new("step", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
}

static void
waytator_color_dial_init(WaytatorColorDial *self)
{
  GtkGesture *click = gtk_gesture_click_new();
  GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);

  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
  g_signal_connect(click, "pressed", G_CALLBACK(waytator_color_dial_pressed), self);
  gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(click));
  g_signal_connect(scroll, "scroll", G_CALLBACK(waytator_color_dial_scroll), self);
  gtk_widget_add_controller(GTK_WIDGET(self), scroll);
  gtk_widget_set_cursor_from_name(GTK_WIDGET(self), "pointer");
}

GtkWidget *
waytator_color_dial_new(const char *icon_name,
                        const char *name)
{
  WaytatorColorDial *self = g_object_new(WAYTATOR_TYPE_COLOR_DIAL, NULL);

  self->image = gtk_image_new_from_icon_name(icon_name);
  gtk_widget_set_halign(self->image, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(self->image, GTK_ALIGN_CENTER);
  gtk_widget_set_parent(self->image, GTK_WIDGET(self));
  gtk_widget_set_tooltip_text(GTK_WIDGET(self), name);
  gtk_accessible_update_property(GTK_ACCESSIBLE(self), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
  return GTK_WIDGET(self);
}

void
waytator_color_dial_set_fraction(WaytatorColorDial *dial,
                                 double             fraction)
{
  fraction = CLAMP(fraction, -1.0, 1.0);
  if (fraction == dial->fraction)
    return;

  dial->fraction = fraction;
  gtk_widget_queue_draw(GTK_WIDGET(dial));
}

void
waytator_color_dial_set_selected(WaytatorColorDial *dial,
                                 gboolean           selected)
{
  if (dial->selected == selected)
    return;

  dial->selected = selected;
  if (selected)
    gtk_widget_add_css_class(GTK_WIDGET(dial), "selected");
  else
    gtk_widget_remove_css_class(GTK_WIDGET(dial), "selected");
  gtk_widget_queue_draw(GTK_WIDGET(dial));
}

void
waytator_color_dial_set_lit(WaytatorColorDial *dial,
                            gboolean           lit)
{
  if (dial->lit == lit)
    return;

  dial->lit = lit;
  if (lit)
    gtk_widget_add_css_class(GTK_WIDGET(dial), "lit");
  else
    gtk_widget_remove_css_class(GTK_WIDGET(dial), "lit");
  gtk_accessible_update_state(GTK_ACCESSIBLE(dial), GTK_ACCESSIBLE_STATE_PRESSED, lit, -1);
  gtk_widget_queue_draw(GTK_WIDGET(dial));
}

struct _WaytatorColorThumb {
  GtkWidget parent_instance;

  int width;
  int height;
  GdkTexture *texture;
};

G_DEFINE_FINAL_TYPE(WaytatorColorThumb, waytator_color_thumb, GTK_TYPE_WIDGET)

static void
waytator_color_thumb_measure(GtkWidget      *widget,
                             GtkOrientation  orientation,
                             int             for_size,
                             int            *minimum,
                             int            *natural,
                             int            *minimum_baseline,
                             int            *natural_baseline)
{
  WaytatorColorThumb *self = WAYTATOR_COLOR_THUMB(widget);

  (void) for_size;
  (void) minimum_baseline;
  (void) natural_baseline;

  *minimum = *natural = orientation == GTK_ORIENTATION_HORIZONTAL ? self->width : self->height;
}

static void
waytator_color_thumb_snapshot(GtkWidget   *widget,
                              GtkSnapshot *snapshot)
{
  WaytatorColorThumb *self = WAYTATOR_COLOR_THUMB(widget);
  const double width = gtk_widget_get_width(widget);
  const double height = gtk_widget_get_height(widget);

  if (self->texture == NULL)
    return;

  gtk_snapshot_append_scaled_texture(snapshot,
                                     self->texture,
                                     GSK_SCALING_FILTER_TRILINEAR,
                                     &GRAPHENE_RECT_INIT(0, 0, width, height));
}

static void
waytator_color_thumb_dispose(GObject *object)
{
  g_clear_object(&WAYTATOR_COLOR_THUMB(object)->texture);
  G_OBJECT_CLASS(waytator_color_thumb_parent_class)->dispose(object);
}

static void
waytator_color_thumb_class_init(WaytatorColorThumbClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  G_OBJECT_CLASS(klass)->dispose = waytator_color_thumb_dispose;
  widget_class->measure = waytator_color_thumb_measure;
  widget_class->snapshot = waytator_color_thumb_snapshot;
  gtk_widget_class_set_css_name(widget_class, "colorthumb");
  gtk_widget_class_set_accessible_role(widget_class, GTK_ACCESSIBLE_ROLE_IMG);
}

static void
waytator_color_thumb_init(WaytatorColorThumb *self)
{
  //the rounded corners in the CSS cut the picture too
  gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_HIDDEN);
}

GtkWidget *
waytator_color_thumb_new(int width,
                         int height)
{
  WaytatorColorThumb *self = g_object_new(WAYTATOR_TYPE_COLOR_THUMB, NULL);

  self->width = width;
  self->height = height;
  return GTK_WIDGET(self);
}

void
waytator_color_thumb_set_texture(WaytatorColorThumb *thumb,
                                 GdkTexture         *texture)
{
  g_set_object(&thumb->texture, texture);
  gtk_widget_queue_draw(GTK_WIDGET(thumb));
}

struct _WaytatorColorSwatch {
  GtkWidget parent_instance;

  int diameter;
  int margin;
  GdkRGBA color;
  gboolean selected;
  gboolean rainbow;
  gboolean has_middle;
};

G_DEFINE_FINAL_TYPE(WaytatorColorSwatch, waytator_color_swatch, GTK_TYPE_WIDGET)

static void
waytator_color_swatch_measure(GtkWidget      *widget,
                              GtkOrientation  orientation,
                              int             for_size,
                              int            *minimum,
                              int            *natural,
                              int            *minimum_baseline,
                              int            *natural_baseline)
{
  WaytatorColorSwatch *self = WAYTATOR_COLOR_SWATCH(widget);

  (void) orientation;
  (void) for_size;
  (void) minimum_baseline;
  (void) natural_baseline;

  *minimum = *natural = self->diameter + 2 * self->margin;
}

static void
waytator_color_swatch_snapshot(GtkWidget   *widget,
                               GtkSnapshot *snapshot)
{
  WaytatorColorSwatch *self = WAYTATOR_COLOR_SWATCH(widget);
  const double x = gtk_widget_get_width(widget) / 2.0;
  const double y = gtk_widget_get_height(widget) / 2.0;
  const double radius = self->diameter / 2.0;
  const GdkRGBA white = { 1.0, 1.0, 1.0, 1.0 };
  GdkRGBA color = self->color;
  GdkRGBA edge;

  color.alpha = 1.0;
  gtk_widget_get_color(widget, &edge);
  edge.alpha *= 0.22f;

  if (self->rainbow) {
    //the ring is cut out of a full circle, so what is behind shows through its middle
    static const GskColorStop stops[] = {
      { 0.0f, { 1.0f, 0.2f, 0.2f, 1.0f } },
      { 0.16f, { 1.0f, 0.73f, 0.13f, 1.0f } },
      { 0.33f, { 0.93f, 0.93f, 0.2f, 1.0f } },
      { 0.5f, { 0.2f, 0.8f, 0.33f, 1.0f } },
      { 0.66f, { 0.2f, 0.73f, 0.93f, 1.0f } },
      { 0.83f, { 0.67f, 0.27f, 0.93f, 1.0f } },
      { 1.0f, { 1.0f, 0.2f, 0.2f, 1.0f } },
    };
    g_autoptr(GskPathBuilder) builder = gsk_path_builder_new();
    g_autoptr(GskPath) ring = NULL;
    const graphene_rect_t bounds = GRAPHENE_RECT_INIT(x - radius, y - radius, radius * 2.0, radius * 2.0);

    gsk_path_builder_add_circle(builder, &GRAPHENE_POINT_INIT(x, y), radius);
    gsk_path_builder_add_circle(builder, &GRAPHENE_POINT_INIT(x, y), radius - 4.0);
    ring = gsk_path_builder_to_path(builder);
    gtk_snapshot_push_fill(snapshot, ring, GSK_FILL_RULE_EVEN_ODD);
    gtk_snapshot_append_conic_gradient(snapshot, &bounds, &GRAPHENE_POINT_INIT(x, y), 0.0f, stops, G_N_ELEMENTS(stops));
    gtk_snapshot_pop(snapshot);

    if (self->has_middle) {
      g_autoptr(GskPath) middle = waytator_color_circle_path(x, y, radius - 4.0);

      gtk_snapshot_append_fill(snapshot, middle, GSK_FILL_RULE_WINDING, &color);
    }
  } else {
    g_autoptr(GskPath) dot = waytator_color_circle_path(x, y, radius);
    g_autoptr(GskPath) rim = waytator_color_circle_path(x, y, radius - 0.5);
    g_autoptr(GskStroke) hairline = gsk_stroke_new(1.0f);

    gtk_snapshot_append_fill(snapshot, dot, GSK_FILL_RULE_WINDING, &color);
    //edged in the text color, so white still reads as a dot on the light Preferences page and black on the dark pill
    gtk_snapshot_append_stroke(snapshot, rim, hairline, &edge);
  }

  if (self->selected) {
    g_autoptr(GskPath) ring = waytator_color_circle_path(x, y, radius + 3.0);
    g_autoptr(GskStroke) stroke = gsk_stroke_new(2.0f);

    gtk_snapshot_append_stroke(snapshot, ring, stroke, &white);
  }
}

static void
waytator_color_swatch_class_init(WaytatorColorSwatchClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  widget_class->measure = waytator_color_swatch_measure;
  widget_class->snapshot = waytator_color_swatch_snapshot;
  gtk_widget_class_set_css_name(widget_class, "colorswatch");
  gtk_widget_class_set_accessible_role(widget_class, GTK_ACCESSIBLE_ROLE_IMG);
}

static void
waytator_color_swatch_init(WaytatorColorSwatch *self)
{
  self->diameter = 20;
  self->margin = 6;
  self->color = (GdkRGBA) { 0.0, 0.0, 0.0, 1.0 };
  gtk_widget_set_can_target(GTK_WIDGET(self), FALSE);
}

GtkWidget *
waytator_color_swatch_new(int diameter,
                          int margin)
{
  WaytatorColorSwatch *self = g_object_new(WAYTATOR_TYPE_COLOR_SWATCH, NULL);

  self->diameter = diameter;
  self->margin = margin;
  return GTK_WIDGET(self);
}

void
waytator_color_swatch_set_color(WaytatorColorSwatch *swatch,
                                const GdkRGBA       *color)
{
  swatch->color = *color;
  gtk_widget_queue_draw(GTK_WIDGET(swatch));
}

void
waytator_color_swatch_set_selected(WaytatorColorSwatch *swatch,
                                   gboolean             selected)
{
  if (swatch->selected == selected)
    return;

  swatch->selected = selected;
  gtk_widget_queue_draw(GTK_WIDGET(swatch));
}

void
waytator_color_swatch_set_rainbow(WaytatorColorSwatch *swatch,
                                  const GdkRGBA       *middle)
{
  swatch->rainbow = TRUE;
  swatch->has_middle = middle != NULL;
  if (middle != NULL)
    swatch->color = *middle;
  gtk_widget_queue_draw(GTK_WIDGET(swatch));
}

struct _WaytatorFadeBin {
  GtkWidget parent_instance;

  GtkWidget *child;
  double fade;
  gboolean start;
  gboolean end;
};

G_DEFINE_FINAL_TYPE(WaytatorFadeBin, waytator_fade_bin, GTK_TYPE_WIDGET)

static void
waytator_fade_bin_snapshot(GtkWidget   *widget,
                           GtkSnapshot *snapshot)
{
  WaytatorFadeBin *self = WAYTATOR_FADE_BIN(widget);
  const double width = gtk_widget_get_width(widget);
  const double height = gtk_widget_get_height(widget);
  const float fade = (float) MIN(self->fade / width, 0.5);
  //a couple of pixels wholly gone at the very edge, then up to whole over the rest of the fade
  const float gone = (float) MIN(2.0 / width, fade / 2.0f);
  const GskColorStop stops[] = {
    { 0.0f, { 0.0f, 0.0f, 0.0f, self->start ? 0.0f : 1.0f } },
    { gone, { 0.0f, 0.0f, 0.0f, self->start ? 0.0f : 1.0f } },
    { fade, { 0.0f, 0.0f, 0.0f, 1.0f } },
    { 1.0f - fade, { 0.0f, 0.0f, 0.0f, 1.0f } },
    { 1.0f - gone, { 0.0f, 0.0f, 0.0f, self->end ? 0.0f : 1.0f } },
    { 1.0f, { 0.0f, 0.0f, 0.0f, self->end ? 0.0f : 1.0f } },
  };

  if (self->child == NULL)
    return;

  if ((!self->start && !self->end) || width <= 0.0) {
    gtk_widget_snapshot_child(widget, self->child, snapshot);
    return;
  }

  gtk_snapshot_push_mask(snapshot, GSK_MASK_MODE_ALPHA);
  gtk_snapshot_append_linear_gradient(snapshot,
                                      &GRAPHENE_RECT_INIT(0, 0, width, height),
                                      &GRAPHENE_POINT_INIT(0, 0),
                                      &GRAPHENE_POINT_INIT(width, 0),
                                      stops,
                                      G_N_ELEMENTS(stops));
  gtk_snapshot_pop(snapshot);
  gtk_widget_snapshot_child(widget, self->child, snapshot);
  gtk_snapshot_pop(snapshot);
}

static void
waytator_fade_bin_dispose(GObject *object)
{
  WaytatorFadeBin *self = WAYTATOR_FADE_BIN(object);

  g_clear_pointer(&self->child, gtk_widget_unparent);
  G_OBJECT_CLASS(waytator_fade_bin_parent_class)->dispose(object);
}

static void
waytator_fade_bin_class_init(WaytatorFadeBinClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  G_OBJECT_CLASS(klass)->dispose = waytator_fade_bin_dispose;
  widget_class->snapshot = waytator_fade_bin_snapshot;
  gtk_widget_class_set_layout_manager_type(widget_class, GTK_TYPE_BIN_LAYOUT);
  gtk_widget_class_set_css_name(widget_class, "fadebin");
}

static void
waytator_fade_bin_init(WaytatorFadeBin *self)
{
  (void) self;
}

GtkWidget *
waytator_fade_bin_new(double fade)
{
  WaytatorFadeBin *self = g_object_new(WAYTATOR_TYPE_FADE_BIN, NULL);

  self->fade = fade;
  return GTK_WIDGET(self);
}

void
waytator_fade_bin_set_child(WaytatorFadeBin *bin,
                            GtkWidget       *child)
{
  g_clear_pointer(&bin->child, gtk_widget_unparent);
  bin->child = child;
  if (child != NULL)
    gtk_widget_set_parent(child, GTK_WIDGET(bin));
}

void
waytator_fade_bin_set_fades(WaytatorFadeBin *bin,
                            gboolean         start,
                            gboolean         end)
{
  if (bin->start == start && bin->end == end)
    return;

  bin->start = start;
  bin->end = end;
  gtk_widget_queue_draw(GTK_WIDGET(bin));
}

typedef struct {
  GtkScrolledWindow *scroller;
  AdwAnimation *glide;
  double from;
  gboolean moved;
} WaytatorDragScroll;

static double
waytator_drag_scroll_range(WaytatorDragScroll *drag)
{
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(drag->scroller);

  return gtk_adjustment_get_upper(adjustment) - gtk_adjustment_get_page_size(adjustment);
}

static void
waytator_drag_scroll_begin(GtkGestureDrag *gesture,
                           double          x,
                           double          y,
                           gpointer        user_data)
{
  WaytatorDragScroll *drag = user_data;

  (void) gesture;
  (void) x;
  (void) y;

  drag->from = gtk_adjustment_get_value(gtk_scrolled_window_get_hadjustment(drag->scroller));
  drag->moved = FALSE;
}

static void
waytator_drag_scroll_update(GtkGestureDrag *gesture,
                            double          offset_x,
                            double          offset_y,
                            gpointer        user_data)
{
  WaytatorDragScroll *drag = user_data;

  (void) offset_y;

  //a row that fits has nowhere to go, the press stays a click
  if (waytator_drag_scroll_range(drag) <= 0.0 || (!drag->moved && fabs(offset_x) < WAYTATOR_DRAG_SCROLL_SLOP))
    return;

  if (!drag->moved) {
    drag->moved = TRUE;
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    adw_animation_reset(drag->glide);
  }
  gtk_adjustment_set_value(gtk_scrolled_window_get_hadjustment(drag->scroller), drag->from - offset_x);
}

GtkGesture *
waytator_drag_scroll_new(GtkScrolledWindow *scroller,
                         AdwAnimation      *glide)
{
  GtkGesture *gesture = gtk_gesture_drag_new();
  WaytatorDragScroll *drag = g_new0(WaytatorDragScroll, 1);

  drag->scroller = scroller;
  drag->glide = glide;
  g_object_set_data_full(G_OBJECT(gesture), "waytator-drag-scroll", drag, g_free);
  //before the buttons, so it can take the press from them
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(gesture), GTK_PHASE_CAPTURE);
  g_signal_connect(gesture, "drag-begin", G_CALLBACK(waytator_drag_scroll_begin), drag);
  g_signal_connect(gesture, "drag-update", G_CALLBACK(waytator_drag_scroll_update), drag);
  gtk_widget_add_controller(GTK_WIDGET(scroller), GTK_EVENT_CONTROLLER(gesture));
  return gesture;
}

gboolean
waytator_drag_scroll_moved(GtkGesture *drag)
{
  WaytatorDragScroll *state = g_object_get_data(G_OBJECT(drag), "waytator-drag-scroll");

  return state != NULL && state->moved;
}
