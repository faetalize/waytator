//the Color tool: sliders whose change shows on the image straight away, through the GPU, and becomes part of it
//as one undo step on Apply, on leaving the tool, or before a copy or a save. the looks, Auto among them, change
//the image at once like a turn or a flip. annotations are left as they are, they stay on top
#include "waytator-window-private.h"

#include <math.h>
#include <stddef.h>

static const struct {
  const char *label;
  gsize field;
  double limit;
  const char *unit;
} waytator_color_sliders[WAYTATOR_COLOR_N_SLIDERS] = {
  { "Brightness", offsetof(WaytatorColorAdjust, brightness), 100.0, "" },
  { "Contrast", offsetof(WaytatorColorAdjust, contrast), 100.0, "" },
  { "Saturation", offsetof(WaytatorColorAdjust, saturation), 100.0, "" },
  { "Temperature", offsetof(WaytatorColorAdjust, temperature), 100.0, "" },
  { "Tint", offsetof(WaytatorColorAdjust, tint), 100.0, "" },
  { "Hue", offsetof(WaytatorColorAdjust, hue), 180.0, "°" },
};

static const struct {
  const char *name;
  const char *label;
  WaytatorColorLook look;
} waytator_color_looks[] = {
  { "auto", "Auto", WAYTATOR_COLOR_LOOK_AUTO },
  { "grayscale", "Grayscale", WAYTATOR_COLOR_LOOK_GRAYSCALE },
  { "sepia", "Sepia", WAYTATOR_COLOR_LOOK_SEPIA },
  { "invert", "Invert", WAYTATOR_COLOR_LOOK_INVERT },
};

static double *
waytator_window_color_field(WaytatorWindow *self,
                            guint           slider)
{
  return &G_STRUCT_MEMBER(double, &self->color_adjust, waytator_color_sliders[slider].field);
}

gboolean
waytator_window_color_pending(WaytatorWindow *self)
{
  return self->texture != NULL && !waytator_color_adjust_is_identity(&self->color_adjust);
}

static void
waytator_window_update_color_value(WaytatorWindow *self,
                                   guint           slider)
{
  const double value = *waytator_window_color_field(self, slider);
  g_autofree char *text = NULL;

  //a real minus sign, as wide as the plus
  if (value > 0.0)
    text = g_strdup_printf("+%.0f%s", value, waytator_color_sliders[slider].unit);
  else if (value < 0.0)
    text = g_strdup_printf("−%.0f%s", -value, waytator_color_sliders[slider].unit);
  else
    text = g_strdup_printf("0%s", waytator_color_sliders[slider].unit);
  gtk_label_set_text(self->color_values[slider], text);
}

//Apply and Reset only do something with a slider off 0, undo and redo and Save go by it too
static void
waytator_window_update_color_controls(WaytatorWindow *self)
{
  const gboolean pending = waytator_window_color_pending(self);

  gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.color-apply", pending);
  gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.color-reset", pending);
  waytator_window_update_history_buttons(self);
  waytator_window_reset_save_button(self);
}

void
waytator_window_show_color(WaytatorWindow *self)
{
  WaytatorColorMatrix matrix;

  if (!waytator_window_color_pending(self)) {
    if (self->color_preview != NULL) {
      g_clear_object(&self->color_preview);
      gtk_picture_set_paintable(self->picture, GDK_PAINTABLE(self->texture));
    }
    return;
  }

  waytator_color_adjust_matrix(&self->color_adjust, &matrix);
  if (self->color_preview != NULL && waytator_color_preview_get_texture(self->color_preview) == self->texture) {
    waytator_color_preview_set_matrix(self->color_preview, &matrix);
    return;
  }

  g_clear_object(&self->color_preview);
  self->color_preview = waytator_color_preview_new(self->texture, &matrix);
  gtk_picture_set_paintable(self->picture, GDK_PAINTABLE(self->color_preview));
}

gboolean
waytator_window_reset_color(WaytatorWindow *self)
{
  const gboolean was_pending = waytator_window_color_pending(self);

  if (waytator_color_adjust_is_identity(&self->color_adjust) && self->color_preview == NULL)
    return FALSE;

  self->color_adjust = (WaytatorColorAdjust) { 0 };
  self->updating_ui = TRUE;
  for (guint i = 0; i < WAYTATOR_COLOR_N_SLIDERS; i++) {
    gtk_range_set_value(GTK_RANGE(self->color_scales[i]), 0.0);
    waytator_window_update_color_value(self, i);
  }
  self->updating_ui = FALSE;

  waytator_window_show_color(self);
  waytator_window_update_color_controls(self);
  return was_pending;
}

//the image with the matrix applied, as one undo step. the new image coming in puts the sliders back to 0
static void
waytator_window_apply_color_matrix(WaytatorWindow            *self,
                                   const WaytatorColorMatrix *matrix)
{
  cairo_surface_t *result;

  if (self->image_surface == NULL || waytator_color_matrix_is_identity(matrix))
    return;

  waytator_window_record_undo_step(self);
  result = waytator_color_apply(self->image_surface, matrix);
  waytator_window_commit_transformed_surface(self, result);
  cairo_surface_destroy(result);
}

void
waytator_window_apply_color(WaytatorWindow *self)
{
  WaytatorColorMatrix matrix;

  if (!waytator_window_color_pending(self))
    return;

  waytator_color_adjust_matrix(&self->color_adjust, &matrix);
  waytator_window_apply_color_matrix(self, &matrix);
  //a matrix that rounds to nothing leaves no step and no new image, the sliders still go back
  waytator_window_reset_color(self);
}

static void
waytator_window_color_slider_changed(GtkRange *range,
                                     gpointer  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const guint slider = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(range), "color-slider"));

  if (self->updating_ui)
    return;

  *waytator_window_color_field(self, slider) = round(gtk_range_get_value(range));
  waytator_window_update_color_value(self, slider);
  waytator_window_show_color(self);
  waytator_window_update_color_controls(self);
}

//a click on the number puts that one slider back to 0
static void
waytator_window_color_value_pressed(GtkGestureClick *gesture,
                                    int              n_press,
                                    double           x,
                                    double           y,
                                    gpointer         user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GtkWidget *label = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
  const guint slider = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(label), "color-slider"));

  (void) n_press;
  (void) x;
  (void) y;

  gtk_range_set_value(GTK_RANGE(self->color_scales[slider]), 0.0);
}

static void
waytator_window_color_apply_action(GtkWidget  *widget,
                                   const char *action_name,
                                   GVariant   *parameter)
{
  (void) action_name;
  (void) parameter;

  waytator_window_apply_color(WAYTATOR_WINDOW(widget));
}

static void
waytator_window_color_reset_action(GtkWidget  *widget,
                                   const char *action_name,
                                   GVariant   *parameter)
{
  (void) action_name;
  (void) parameter;

  waytator_window_reset_color(WAYTATOR_WINDOW(widget));
}

//a look goes on top of whatever the sliders were at, which is applied first as a step of its own
static void
waytator_window_color_look_action(GtkWidget  *widget,
                                  const char *action_name,
                                  GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  const char *name = g_variant_get_string(parameter, NULL);
  WaytatorColorMatrix matrix;

  (void) action_name;

  if (self->image_surface == NULL || waytator_window_is_video(self))
    return;

  for (guint i = 0; i < G_N_ELEMENTS(waytator_color_looks); i++) {
    if (g_strcmp0(name, waytator_color_looks[i].name) != 0)
      continue;

    waytator_window_apply_color(self);
    waytator_color_look_matrix(waytator_color_looks[i].look, self->image_surface, &matrix);
    waytator_window_apply_color_matrix(self, &matrix);
    return;
  }
}

void
waytator_window_install_color_actions(GtkWidgetClass *widget_class)
{
  gtk_widget_class_install_action(widget_class, "win.color-apply", NULL, waytator_window_color_apply_action);
  gtk_widget_class_install_action(widget_class, "win.color-reset", NULL, waytator_window_color_reset_action);
  gtk_widget_class_install_action(widget_class, "win.color-look", "s", waytator_window_color_look_action);
}

void
waytator_window_setup_color(WaytatorWindow *self)
{
  g_autoptr(GMenu) looks = g_menu_new();

  for (guint i = 0; i < WAYTATOR_COLOR_N_SLIDERS; i++) {
    const double limit = waytator_color_sliders[i].limit;
    GtkWidget *label = gtk_label_new(waytator_color_sliders[i].label);
    GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, -limit, limit, 1.0);
    GtkWidget *value = gtk_label_new(NULL);
    GtkGesture *click = gtk_gesture_click_new();

    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_widget_add_css_class(label, "color-slider-label");

    gtk_scale_set_draw_value(GTK_SCALE(scale), FALSE);
    //0 is in the middle, a bar filled from the left end would say otherwise
    gtk_scale_set_has_origin(GTK_SCALE(scale), FALSE);
    gtk_range_set_round_digits(GTK_RANGE(scale), 0);
    gtk_range_set_value(GTK_RANGE(scale), 0.0);
    gtk_widget_set_hexpand(scale, TRUE);
    gtk_widget_set_focus_on_click(scale, FALSE);
    g_object_set_data(G_OBJECT(scale), "color-slider", GUINT_TO_POINTER(i));
    g_signal_connect(scale, "value-changed", G_CALLBACK(waytator_window_color_slider_changed), self);

    gtk_label_set_xalign(GTK_LABEL(value), 1.0);
    gtk_label_set_width_chars(GTK_LABEL(value), 5);
    gtk_widget_add_css_class(value, "color-value");
    gtk_widget_set_tooltip_text(value, "Click to reset");
    gtk_widget_set_cursor_from_name(value, "pointer");
    g_object_set_data(G_OBJECT(value), "color-slider", GUINT_TO_POINTER(i));
    g_signal_connect(click, "pressed", G_CALLBACK(waytator_window_color_value_pressed), self);
    gtk_widget_add_controller(value, GTK_EVENT_CONTROLLER(click));

    gtk_grid_attach(self->color_sliders, label, 0, i, 1, 1);
    gtk_grid_attach(self->color_sliders, scale, 1, i, 1, 1);
    gtk_grid_attach(self->color_sliders, value, 2, i, 1, 1);
    self->color_scales[i] = GTK_SCALE(scale);
    self->color_values[i] = GTK_LABEL(value);
    waytator_window_update_color_value(self, i);
  }

  //Auto has a button of its own beside the menu, the rest change the picture's whole look
  for (guint i = 1; i < G_N_ELEMENTS(waytator_color_looks); i++) {
    g_autofree char *action = g_strdup_printf("win.color-look::%s", waytator_color_looks[i].name);

    g_menu_append(looks, waytator_color_looks[i].label, action);
  }
  gtk_menu_button_set_menu_model(self->color_looks_button, G_MENU_MODEL(looks));
  waytator_window_update_color_controls(self);
}
