//the Color tool. three tabs: Adjust with its dials, Looks with a picture of the image in each, and Effects that add
//up. a ruler slides in above them whenever there is something to set: the picked dial, how strong the look is, or
//the setting of Black & white or Posterize. what is set shows on the image straight away through the GPU and
//becomes part of it as one undo step on Apply, on leaving the tool, or before a copy, a save, a turn or a flip.
//annotations are left as they are, they stay on top
#include "waytator-window-private.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "waytator-color-widgets.h"

enum {
  WAYTATOR_COLOR_TAB_ADJUST,
  WAYTATOR_COLOR_TAB_LOOKS,
  WAYTATOR_COLOR_TAB_EFFECTS,
};

static const char *const waytator_color_tab_names[] = { "adjust", "looks", "effects" };
static const char *const waytator_color_tab_labels[] = { "Adjust", "Looks", "Effects" };

static const struct {
  const char *name;
  const char *icon;
  gsize field;
  int limit;
  const char *unit;
} waytator_color_dials[WAYTATOR_COLOR_N_SLIDERS] = {
  { "Brightness", "waytator-color-brightness-symbolic", offsetof(WaytatorColorAdjust, brightness), 100, "" },
  { "Contrast", "waytator-color-symbolic", offsetof(WaytatorColorAdjust, contrast), 100, "" },
  { "Saturation", "waytator-color-saturation-symbolic", offsetof(WaytatorColorAdjust, saturation), 100, "" },
  { "Warmth", "waytator-color-warmth-symbolic", offsetof(WaytatorColorAdjust, temperature), 100, "" },
  { "Tint", "waytator-color-tint-symbolic", offsetof(WaytatorColorAdjust, tint), 100, "" },
  { "Hue", "waytator-color-hue-symbolic", offsetof(WaytatorColorAdjust, hue), 180, "°" },
};

static const char *const waytator_color_look_names[WAYTATOR_COLOR_N_LOOKS] = {
  [WAYTATOR_COLOR_LOOK_ORIGINAL] = "Original",
  [WAYTATOR_COLOR_LOOK_VIVID] = "Vivid",
  [WAYTATOR_COLOR_LOOK_WARM] = "Warm",
  [WAYTATOR_COLOR_LOOK_COOL] = "Cool",
  [WAYTATOR_COLOR_LOOK_FADE] = "Fade",
  [WAYTATOR_COLOR_LOOK_NOIR] = "Noir",
  [WAYTATOR_COLOR_LOOK_SEPIA] = "Sepia",
};

static const struct {
  const char *name;
  const char *icon;
} waytator_color_effects[WAYTATOR_COLOR_N_EFFECTS] = {
  [WAYTATOR_COLOR_EFFECT_GRAYSCALE] = { "Grayscale", "waytator-effect-grayscale-symbolic" },
  [WAYTATOR_COLOR_EFFECT_BLACK_WHITE] = { "Black & white", "waytator-effect-black-white-symbolic" },
  [WAYTATOR_COLOR_EFFECT_POSTERIZE] = { "Posterize", "waytator-effect-posterize-symbolic" },
  [WAYTATOR_COLOR_EFFECT_INVERT] = { "Invert", "waytator-effect-invert-symbolic" },
};

//the looks' pictures, twice their size on screen so they stay sharp on a doubled display
#define WAYTATOR_COLOR_THUMB_WIDTH 116
#define WAYTATOR_COLOR_THUMB_HEIGHT 80
//how long the ruler takes to slide in or out and the tabs' rows to change height, the same for both so the pill
//moves one way when both happen at once
#define WAYTATOR_COLOR_MORPH 260
//how far a drag over the looks has to go before it moves them instead of being a click
#define WAYTATOR_COLOR_DRAG_SLOP 5.0

static double *
waytator_window_color_field(WaytatorWindow *self,
                            int             dial)
{
  return &G_STRUCT_MEMBER(double, &self->color_edit.adjust, waytator_color_dials[dial].field);
}

static gboolean
waytator_color_effect_has_setting(int effect)
{
  return effect == WAYTATOR_COLOR_EFFECT_BLACK_WHITE || effect == WAYTATOR_COLOR_EFFECT_POSTERIZE;
}

gboolean
waytator_window_color_pending(WaytatorWindow *self)
{
  return self->texture != NULL && !waytator_color_edit_is_default(&self->color_edit);
}

static void
waytator_window_color_stage(WaytatorWindow     *self,
                            WaytatorColorStage *stage)
{
  if (self->color_edit.automatic && !self->color_auto_ready && self->image_surface != NULL) {
    waytator_color_auto_matrix(self->image_surface, &self->color_auto_matrix);
    self->color_auto_ready = TRUE;
  }

  waytator_color_edit_stage(&self->color_edit, self->color_auto_ready ? &self->color_auto_matrix : NULL, stage);
}

//the image, drawn through the preview while something is set
static void
waytator_window_color_show(WaytatorWindow *self)
{
  WaytatorColorStage stage;

  if (!waytator_window_color_pending(self)) {
    if (self->color_preview != NULL) {
      g_clear_object(&self->color_preview);
      gtk_picture_set_paintable(self->picture, self->texture != NULL ? GDK_PAINTABLE(self->texture) : NULL);
    }
    return;
  }

  waytator_window_color_stage(self, &stage);
  if (self->color_preview == NULL || waytator_color_preview_get_texture(self->color_preview) != self->texture) {
    g_clear_object(&self->color_preview);
    self->color_preview = waytator_color_preview_new(self->texture, &stage);
    gtk_picture_set_paintable(self->picture, GDK_PAINTABLE(self->color_preview));
  } else {
    waytator_color_preview_set_stage(self->color_preview, &stage);
  }
  waytator_color_preview_set_bypass(self->color_preview, self->color_comparing);
}

static char *
waytator_window_color_dial_text(int    dial,
                                double value)
{
  //a real minus sign, as wide as the plus
  if (value > 0.0)
    return g_strdup_printf("+%.0f%s", value, waytator_color_dials[dial].unit);
  if (value < 0.0)
    return g_strdup_printf("−%.0f%s", -value, waytator_color_dials[dial].unit);
  return g_strdup_printf("0%s", waytator_color_dials[dial].unit);
}

static gboolean
waytator_window_color_ruler_live(WaytatorWindow *self)
{
  switch (self->color_tab) {
  case WAYTATOR_COLOR_TAB_LOOKS:
    return self->color_edit.look != WAYTATOR_COLOR_LOOK_ORIGINAL;
  case WAYTATOR_COLOR_TAB_EFFECTS:
    return self->color_effect >= 0;
  default:
    return TRUE;
  }
}

//the ruler slides in with what it sets, or away. going, it keeps what it said rather than going blank on the way
static void
waytator_window_color_update_ruler(WaytatorWindow *self)
{
  WaytatorColorRuler *ruler = WAYTATOR_COLOR_RULER(self->color_ruler);
  const WaytatorColorEdit *edit = &self->color_edit;
  const gboolean live = waytator_window_color_ruler_live(self);
  g_autofree char *value = NULL;
  g_autofree char *name = NULL;

  gtk_revealer_set_reveal_child(self->color_ruler_revealer, live);
  if (!live)
    return;

  switch (self->color_tab) {
  case WAYTATOR_COLOR_TAB_LOOKS:
    waytator_color_ruler_set_range(ruler, 0, 100, FALSE);
    waytator_color_ruler_set_value(ruler, edit->strength, TRUE);
    value = g_strdup_printf("%d%%", edit->strength);
    waytator_color_ruler_set_text(ruler, waytator_color_look_names[edit->look], value);
    return;
  case WAYTATOR_COLOR_TAB_EFFECTS:
    if (self->color_effect == WAYTATOR_COLOR_EFFECT_BLACK_WHITE) {
      waytator_color_ruler_set_range(ruler, WAYTATOR_COLOR_THRESHOLD_MIN, WAYTATOR_COLOR_THRESHOLD_MAX, FALSE);
      waytator_color_ruler_set_value(ruler, edit->threshold, TRUE);
      value = g_strdup_printf("%d%%", edit->threshold);
      name = g_strdup_printf("%s · Threshold", waytator_color_effects[WAYTATOR_COLOR_EFFECT_BLACK_WHITE].name);
    } else {
      waytator_color_ruler_set_range(ruler, WAYTATOR_COLOR_LEVELS_MIN, WAYTATOR_COLOR_LEVELS_MAX, FALSE);
      waytator_color_ruler_set_value(ruler, edit->levels, TRUE);
      value = g_strdup_printf("%d", edit->levels);
      name = g_strdup_printf("%s · Levels", waytator_color_effects[WAYTATOR_COLOR_EFFECT_POSTERIZE].name);
    }
    waytator_color_ruler_set_text(ruler, name, value);
    return;
  default: {
    const int limit = waytator_color_dials[self->color_dial].limit;
    const double dial_value = *waytator_window_color_field(self, self->color_dial);

    waytator_color_ruler_set_range(ruler, -limit, limit, TRUE);
    waytator_color_ruler_set_value(ruler, (int) dial_value, TRUE);
    value = waytator_window_color_dial_text(self->color_dial, dial_value);
    waytator_color_ruler_set_text(ruler, waytator_color_dials[self->color_dial].name, value);
    return;
  }
  }
}

static void
waytator_window_color_set_class(GtkWidget  *widget,
                                const char *name,
                                gboolean    set)
{
  if (set)
    gtk_widget_add_css_class(widget, name);
  else
    gtk_widget_remove_css_class(widget, name);
}

//a picture of each look over everything else that is set, made on the CPU from a small copy of the image
static gboolean
waytator_window_color_make_thumbs(gpointer user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  WaytatorColorEdit edit = self->color_edit;

  self->color_thumbs_id = 0;
  if (self->image_surface == NULL)
    return G_SOURCE_REMOVE;

  if (self->color_thumb == NULL) {
    const int width = cairo_image_surface_get_width(self->image_surface);
    const int height = cairo_image_surface_get_height(self->image_surface);
    const double scale = MAX(WAYTATOR_COLOR_THUMB_WIDTH / (double) width, WAYTATOR_COLOR_THUMB_HEIGHT / (double) height);
    cairo_t *cr;

    self->color_thumb = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                   WAYTATOR_COLOR_THUMB_WIDTH,
                                                   WAYTATOR_COLOR_THUMB_HEIGHT);
    cr = cairo_create(self->color_thumb);
    //the middle of the image, cut to the picture's shape
    cairo_translate(cr,
                    (WAYTATOR_COLOR_THUMB_WIDTH - width * scale) / 2.0,
                    (WAYTATOR_COLOR_THUMB_HEIGHT - height * scale) / 2.0);
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, self->image_surface, 0.0, 0.0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_destroy(cr);
  }

  if (self->color_edit.automatic && !self->color_auto_ready) {
    waytator_color_auto_matrix(self->image_surface, &self->color_auto_matrix);
    self->color_auto_ready = TRUE;
  }

  edit.strength = 100;
  for (int look = 0; look < WAYTATOR_COLOR_N_LOOKS; look++) {
    WaytatorColorStage stage;
    cairo_surface_t *surface;
    g_autoptr(GBytes) bytes = NULL;
    g_autoptr(GdkTexture) texture = NULL;

    edit.look = look;
    waytator_color_edit_stage(&edit, self->color_auto_ready ? &self->color_auto_matrix : NULL, &stage);
    surface = waytator_color_apply(self->color_thumb, &stage);
    cairo_surface_flush(surface);
    bytes = g_bytes_new(cairo_image_surface_get_data(surface),
                        (gsize) cairo_image_surface_get_stride(surface) * WAYTATOR_COLOR_THUMB_HEIGHT);
    texture = gdk_memory_texture_new(WAYTATOR_COLOR_THUMB_WIDTH,
                                     WAYTATOR_COLOR_THUMB_HEIGHT,
                                     GDK_MEMORY_DEFAULT,
                                     bytes,
                                     cairo_image_surface_get_stride(surface));
    waytator_color_thumb_set_texture(WAYTATOR_COLOR_THUMB(self->color_look_pictures[look]), texture);
    cairo_surface_destroy(surface);
  }

  self->color_thumbs_edit = edit;
  self->color_thumbs_ready = TRUE;
  return G_SOURCE_REMOVE;
}

//the pictures only change with what is set outside the look, and are only made while they can be seen
static void
waytator_window_color_queue_thumbs(WaytatorWindow *self)
{
  WaytatorColorEdit edit = self->color_edit;

  if (self->color_tab != WAYTATOR_COLOR_TAB_LOOKS || self->image_surface == NULL || self->color_thumbs_id != 0)
    return;

  edit.strength = 100;
  edit.look = self->color_thumbs_edit.look;
  if (self->color_thumbs_ready && memcmp(&edit, &self->color_thumbs_edit, sizeof edit) == 0)
    return;

  self->color_thumbs_id = g_idle_add(waytator_window_color_make_thumbs, self);
}

static void
waytator_window_color_update_looks_edges(WaytatorWindow *self)
{
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(self->color_looks_scroller);
  const double value = gtk_adjustment_get_value(adjustment);
  const double end = gtk_adjustment_get_upper(adjustment) - gtk_adjustment_get_page_size(adjustment);

  gtk_widget_set_visible(self->color_looks_back, value > 1.0);
  gtk_widget_set_visible(self->color_looks_forward, value < end - 1.0);
}

//the picked look scrolled clear of the arrow and the end it is near
static void
waytator_window_color_reveal_look(WaytatorWindow *self)
{
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(self->color_looks_scroller);
  GtkWidget *button = self->color_look_buttons[self->color_edit.look];
  graphene_rect_t bounds;
  const double value = gtk_adjustment_get_value(adjustment);
  const double page = gtk_adjustment_get_page_size(adjustment);

  if (!gtk_widget_compute_bounds(button, gtk_widget_get_parent(button), &bounds) || page <= 0.0)
    return;

  if (bounds.origin.x < value + 40.0)
    gtk_adjustment_set_value(adjustment, bounds.origin.x - 40.0);
  else if (bounds.origin.x + bounds.size.width > value + page - 40.0)
    gtk_adjustment_set_value(adjustment, bounds.origin.x + bounds.size.width - page + 40.0);
}

//every control from what is set
static void
waytator_window_color_sync(WaytatorWindow *self)
{
  const WaytatorColorEdit *edit = &self->color_edit;
  const gboolean pending = waytator_window_color_pending(self);
  int with_setting = 0;

  if (self->color_ruler == NULL)
    return;

  self->updating_ui = TRUE;
  for (int tab = 0; tab < (int) G_N_ELEMENTS(self->color_tabs); tab++)
    gtk_toggle_button_set_active(self->color_tabs[tab], tab == self->color_tab);
  self->updating_ui = FALSE;
  gtk_stack_set_visible_child_name(self->color_pages, waytator_color_tab_names[self->color_tab]);

  waytator_color_dial_set_lit(WAYTATOR_COLOR_DIAL(self->color_dials[0]), edit->automatic);
  for (int dial = 0; dial < WAYTATOR_COLOR_N_SLIDERS; dial++) {
    WaytatorColorDial *widget = WAYTATOR_COLOR_DIAL(self->color_dials[dial + 1]);

    waytator_color_dial_set_fraction(widget, *waytator_window_color_field(self, dial) / waytator_color_dials[dial].limit);
    waytator_color_dial_set_selected(widget, dial == self->color_dial);
  }

  for (int look = 0; look < WAYTATOR_COLOR_N_LOOKS; look++)
    waytator_window_color_set_class(self->color_look_buttons[look], "selected", look == (int) edit->look);

  for (int effect = 0; effect < WAYTATOR_COLOR_N_EFFECTS; effect++)
    with_setting += edit->effects[effect] && waytator_color_effect_has_setting(effect);
  for (int effect = 0; effect < WAYTATOR_COLOR_N_EFFECTS; effect++) {
    waytator_window_color_set_class(self->color_effect_buttons[effect], "on", edit->effects[effect]);
    //with two on that have a setting, the one on the ruler is marked
    waytator_window_color_set_class(self->color_effect_buttons[effect], "ruled",
                                    with_setting > 1 && effect == self->color_effect);
  }

  waytator_window_color_update_ruler(self);
  gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.color-apply", pending);
  gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.color-reset", pending);
  waytator_window_update_history_buttons(self);
  waytator_window_reset_save_button(self);
  waytator_window_color_queue_thumbs(self);
}

void
waytator_window_color_edit_changed(WaytatorWindow *self)
{
  waytator_window_color_show(self);
  waytator_window_color_sync(self);
}

gboolean
waytator_window_reset_color(WaytatorWindow *self)
{
  const gboolean was_pending = waytator_window_color_pending(self);

  if (waytator_color_edit_is_default(&self->color_edit) && self->color_preview == NULL)
    return FALSE;

  waytator_color_edit_init(&self->color_edit);
  self->color_effect = -1;
  waytator_window_color_edit_changed(self);
  return was_pending;
}

void
waytator_window_apply_color(WaytatorWindow *self)
{
  WaytatorColorStage stage;

  if (!waytator_window_color_pending(self) || self->image_surface == NULL)
    return;

  waytator_window_color_stage(self, &stage);
  if (!waytator_color_stage_is_identity(&stage)) {
    cairo_surface_t *result;

    waytator_window_record_undo_step(self);
    result = waytator_color_apply(self->image_surface, &stage);
    //the new image coming in puts everything back
    waytator_window_commit_transformed_surface(self, result);
    cairo_surface_destroy(result);
  }

  //something that comes to nothing, like a look at no strength, leaves no step and no new image
  waytator_window_reset_color(self);
}

void
waytator_window_color_image_changed(WaytatorWindow *self)
{
  self->color_auto_ready = FALSE;
  self->color_thumbs_ready = FALSE;
  self->color_comparing = FALSE;
  g_clear_pointer(&self->color_thumb, cairo_surface_destroy);
  //the picture was given the new image already
  g_clear_object(&self->color_preview);
  waytator_color_edit_init(&self->color_edit);
  self->color_effect = -1;
  waytator_window_color_sync(self);
}

void
waytator_window_color_compare(WaytatorWindow *self,
                              gboolean        comparing)
{
  self->color_comparing = comparing;
  if (self->color_preview != NULL)
    waytator_color_preview_set_bypass(self->color_preview, comparing);
}

void
waytator_window_color_dispose(WaytatorWindow *self)
{
  g_clear_handle_id(&self->color_thumbs_id, g_source_remove);
  g_clear_object(&self->color_preview);
  g_clear_object(&self->color_looks_glide);
  g_clear_pointer(&self->color_thumb, cairo_surface_destroy);
}

static void
waytator_window_color_tab_toggled(GtkToggleButton *button,
                                  gpointer         user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  if (self->updating_ui || !gtk_toggle_button_get_active(button))
    return;

  self->color_tab = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "color-tab"));
  waytator_window_color_sync(self);
  if (self->color_tab == WAYTATOR_COLOR_TAB_LOOKS)
    waytator_window_color_reveal_look(self);
}

static void
waytator_window_color_ruler_changed(WaytatorColorRuler *ruler,
                                    int                 value,
                                    gpointer            user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) ruler;

  switch (self->color_tab) {
  case WAYTATOR_COLOR_TAB_LOOKS:
    self->color_edit.strength = value;
    break;
  case WAYTATOR_COLOR_TAB_EFFECTS:
    if (self->color_effect == WAYTATOR_COLOR_EFFECT_BLACK_WHITE)
      self->color_edit.threshold = value;
    else if (self->color_effect == WAYTATOR_COLOR_EFFECT_POSTERIZE)
      self->color_edit.levels = value;
    break;
  default:
    *waytator_window_color_field(self, self->color_dial) = value;
    break;
  }

  waytator_window_color_edit_changed(self);
}

//a double click puts it back: a dial to 0, a look to full strength, an effect's setting to where it starts
static void
waytator_window_color_ruler_reset(WaytatorColorRuler *ruler,
                                  gpointer            user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) ruler;

  switch (self->color_tab) {
  case WAYTATOR_COLOR_TAB_LOOKS:
    self->color_edit.strength = 100;
    break;
  case WAYTATOR_COLOR_TAB_EFFECTS:
    if (self->color_effect == WAYTATOR_COLOR_EFFECT_BLACK_WHITE)
      self->color_edit.threshold = WAYTATOR_COLOR_THRESHOLD_DEFAULT;
    else if (self->color_effect == WAYTATOR_COLOR_EFFECT_POSTERIZE)
      self->color_edit.levels = WAYTATOR_COLOR_LEVELS_DEFAULT;
    break;
  default:
    *waytator_window_color_field(self, self->color_dial) = 0.0;
    break;
  }

  waytator_window_color_edit_changed(self);
}

static int
waytator_window_color_dial_index(gpointer dial)
{
  return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(dial), "color-dial"));
}

//Auto switches on or off, a dial goes on the ruler, with the keys on it straight away
static void
waytator_window_color_dial_clicked(WaytatorColorDial *dial,
                                   gpointer           user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const int index = waytator_window_color_dial_index(dial);

  if (index < 0) {
    self->color_edit.automatic = !self->color_edit.automatic;
  } else {
    self->color_dial = index;
    gtk_widget_grab_focus(self->color_ruler);
  }
  waytator_window_color_edit_changed(self);
}

static void
waytator_window_color_dial_reset(WaytatorColorDial *dial,
                                 gpointer           user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const int index = waytator_window_color_dial_index(dial);

  if (index < 0)
    return;

  *waytator_window_color_field(self, index) = 0.0;
  waytator_window_color_edit_changed(self);
}

//the wheel over a dial changes it without going through the ruler, which follows
static void
waytator_window_color_dial_step(WaytatorColorDial *dial,
                                int                steps,
                                gpointer           user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const int index = waytator_window_color_dial_index(dial);
  double *value;

  if (index < 0)
    return;

  value = waytator_window_color_field(self, index);
  *value = CLAMP(*value + steps, -waytator_color_dials[index].limit, waytator_color_dials[index].limit);
  self->color_dial = index;
  waytator_window_color_edit_changed(self);
}

static void
waytator_window_color_look_clicked(GtkButton *button,
                                   gpointer   user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const int look = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "color-look"));

  if (look != (int) self->color_edit.look)
    self->color_edit.strength = 100;
  self->color_edit.look = look;
  waytator_window_color_edit_changed(self);
  waytator_window_color_reveal_look(self);
}

//a click switches an effect on. on one that has a setting but isn't on the ruler, it moves the ruler to it
//instead, and the next click switches it off
static void
waytator_window_color_effect_clicked(GtkButton *button,
                                     gpointer   user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const int effect = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "color-effect"));
  const gboolean on = self->color_edit.effects[effect];
  const gboolean has_setting = waytator_color_effect_has_setting(effect);

  if (on && has_setting && self->color_effect != effect) {
    self->color_effect = effect;
  } else {
    self->color_edit.effects[effect] = !on;
    if (!on && has_setting)
      self->color_effect = effect;
    if (on && self->color_effect == effect) {
      self->color_effect = -1;
      for (int other = 0; other < WAYTATOR_COLOR_N_EFFECTS; other++) {
        if (other != effect && self->color_edit.effects[other] && waytator_color_effect_has_setting(other))
          self->color_effect = other;
      }
    }
  }

  waytator_window_color_edit_changed(self);
}

static void
waytator_window_color_compare_pressed(GtkGestureClick *gesture,
                                      int              n_press,
                                      double           x,
                                      double           y,
                                      gpointer         user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) n_press;
  (void) x;
  (void) y;

  //on the image only in the Color tool, where a press does nothing else
  if (gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture)) == GTK_WIDGET(self->drawing_area)
      && self->active_tool != WAYTATOR_TOOL_COLOR)
    return;

  waytator_window_color_compare(self, TRUE);
}

static void
waytator_window_color_compare_released(GtkGestureClick *gesture,
                                       int              n_press,
                                       double           x,
                                       double           y,
                                       gpointer         user_data)
{
  (void) gesture;
  (void) n_press;
  (void) x;
  (void) y;

  waytator_window_color_compare(WAYTATOR_WINDOW(user_data), FALSE);
}

//another gesture took the press, a drag over the image say
static void
waytator_window_color_compare_cancelled(GtkGesture       *gesture,
                                        GdkEventSequence *sequence,
                                        gpointer          user_data)
{
  (void) gesture;
  (void) sequence;

  waytator_window_color_compare(WAYTATOR_WINDOW(user_data), FALSE);
}

static void
waytator_window_color_hold_to_compare(WaytatorWindow *self,
                                      GtkWidget      *widget)
{
  GtkGesture *hold = gtk_gesture_click_new();

  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(hold), GDK_BUTTON_PRIMARY);
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(hold), GTK_PHASE_CAPTURE);
  g_signal_connect(hold, "pressed", G_CALLBACK(waytator_window_color_compare_pressed), self);
  //not "stopped": that comes once the double click time has gone by, with the button still held
  g_signal_connect(hold, "released", G_CALLBACK(waytator_window_color_compare_released), self);
  g_signal_connect(hold, "cancel", G_CALLBACK(waytator_window_color_compare_cancelled), self);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(hold));
}

//\ held shows the image as it was, like holding the compare button
static gboolean
waytator_window_color_key_pressed(GtkEventControllerKey *controller,
                                  guint                  keyval,
                                  guint                  keycode,
                                  GdkModifierType        state,
                                  gpointer               user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(self));

  (void) controller;
  (void) keycode;

  if (keyval != GDK_KEY_backslash
      || (state & gtk_accelerator_get_default_mod_mask()) != 0
      || self->active_tool != WAYTATOR_TOOL_COLOR
      || waytator_window_is_video(self)
      || (focus != NULL && GTK_IS_EDITABLE(focus)))
    return FALSE;

  waytator_window_color_compare(self, TRUE);
  return TRUE;
}

static void
waytator_window_color_key_released(GtkEventControllerKey *controller,
                                   guint                  keyval,
                                   guint                  keycode,
                                   GdkModifierType        state,
                                   gpointer               user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) controller;
  (void) keycode;
  (void) state;

  if (keyval == GDK_KEY_backslash && self->color_comparing)
    waytator_window_color_compare(self, FALSE);
}

//the wheel moves the looks along, there being nothing to scroll up or down
static gboolean
waytator_window_color_looks_scroll(GtkEventControllerScroll *controller,
                                   double                    dx,
                                   double                    dy,
                                   gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(self->color_looks_scroller);
  const double step = gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_WHEEL ? 48.0 : 1.0;

  if (fabs(dy) <= fabs(dx))
    return FALSE;

  adw_animation_reset(self->color_looks_glide);
  gtk_adjustment_set_value(adjustment, gtk_adjustment_get_value(adjustment) + dy * step);
  return TRUE;
}

static void
waytator_window_color_looks_drag_begin(GtkGestureDrag *gesture,
                                       double          x,
                                       double          y,
                                       gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) gesture;
  (void) x;
  (void) y;

  self->color_looks_drag_from = gtk_adjustment_get_value(gtk_scrolled_window_get_hadjustment(self->color_looks_scroller));
  self->color_looks_dragged = FALSE;
}

static void
waytator_window_color_looks_drag_update(GtkGestureDrag *gesture,
                                        double          offset_x,
                                        double          offset_y,
                                        gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) offset_y;

  if (!self->color_looks_dragged && fabs(offset_x) < WAYTATOR_COLOR_DRAG_SLOP)
    return;

  //from here it is a drag: claiming the press takes it from the look's button, which then never clicks
  if (!self->color_looks_dragged) {
    self->color_looks_dragged = TRUE;
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  }
  adw_animation_reset(self->color_looks_glide);
  gtk_adjustment_set_value(gtk_scrolled_window_get_hadjustment(self->color_looks_scroller),
                           self->color_looks_drag_from - offset_x);
}

static void
waytator_window_color_looks_page(GtkButton *button,
                                 gpointer   user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(self->color_looks_scroller);
  const int direction = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "color-direction"));
  const double value = gtk_adjustment_get_value(adjustment);
  const double end = gtk_adjustment_get_upper(adjustment) - gtk_adjustment_get_page_size(adjustment);

  adw_timed_animation_set_value_from(ADW_TIMED_ANIMATION(self->color_looks_glide), value);
  adw_timed_animation_set_value_to(ADW_TIMED_ANIMATION(self->color_looks_glide),
                                   CLAMP(value + direction * 0.75 * gtk_adjustment_get_page_size(adjustment), 0.0, end));
  adw_animation_play(self->color_looks_glide);
}

static void
waytator_window_color_looks_moved(GtkAdjustment *adjustment,
                                  gpointer       user_data)
{
  (void) adjustment;

  waytator_window_color_update_looks_edges(WAYTATOR_WINDOW(user_data));
}

static GtkWidget *
waytator_window_color_icon_button(const char *icon_name,
                                  const char *tooltip,
                                  const char *action)
{
  GtkWidget *button = gtk_button_new_from_icon_name(icon_name);

  gtk_widget_set_tooltip_text(button, tooltip);
  gtk_widget_set_focus_on_click(button, FALSE);
  gtk_widget_add_css_class(button, "flat");
  if (action != NULL)
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
  return button;
}

static GtkWidget *
waytator_window_color_build_header(WaytatorWindow *self)
{
  GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  GtkWidget *tabs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *reset;
  GtkWidget *apply;

  gtk_widget_add_css_class(header, "color-header");
  gtk_widget_add_css_class(tabs, "color-tabs");
  for (int tab = 0; tab < (int) G_N_ELEMENTS(self->color_tabs); tab++) {
    GtkWidget *button = gtk_toggle_button_new_with_label(waytator_color_tab_labels[tab]);

    gtk_widget_set_focus_on_click(button, FALSE);
    g_object_set_data(G_OBJECT(button), "color-tab", GINT_TO_POINTER(tab));
    if (tab > 0)
      gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(button), self->color_tabs[0]);
    g_signal_connect(button, "toggled", G_CALLBACK(waytator_window_color_tab_toggled), self);
    gtk_box_append(GTK_BOX(tabs), button);
    self->color_tabs[tab] = GTK_TOGGLE_BUTTON(button);
  }
  gtk_box_append(GTK_BOX(header), tabs);

  gtk_widget_set_hexpand(spacer, TRUE);
  gtk_box_append(GTK_BOX(header), spacer);

  self->color_compare_button = waytator_window_color_icon_button("waytator-color-compare-symbolic",
                                                                 "Hold to see the original (\\)", NULL);
  waytator_window_color_hold_to_compare(self, self->color_compare_button);
  gtk_box_append(GTK_BOX(header), self->color_compare_button);

  reset = waytator_window_color_icon_button("waytator-color-reset-symbolic", "Reset (Esc)", "win.color-reset");
  gtk_box_append(GTK_BOX(header), reset);

  apply = waytator_window_color_icon_button("object-select-symbolic", "Apply (Enter)", "win.color-apply");
  gtk_widget_remove_css_class(apply, "flat");
  gtk_widget_add_css_class(apply, "color-apply");
  gtk_box_append(GTK_BOX(header), apply);
  return header;
}

static GtkWidget *
waytator_window_color_build_dials(WaytatorWindow *self)
{
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  GtkWidget *separator = gtk_separator_new(GTK_ORIENTATION_VERTICAL);

  gtk_widget_add_css_class(row, "color-dials");
  gtk_widget_set_halign(row, GTK_ALIGN_CENTER);
  for (int index = -1; index < WAYTATOR_COLOR_N_SLIDERS; index++) {
    GtkWidget *dial = index < 0 ? waytator_color_dial_new("waytator-color-auto-symbolic", "Auto")
                                : waytator_color_dial_new(waytator_color_dials[index].icon, waytator_color_dials[index].name);

    g_object_set_data(G_OBJECT(dial), "color-dial", GINT_TO_POINTER(index));
    g_signal_connect(dial, "clicked", G_CALLBACK(waytator_window_color_dial_clicked), self);
    g_signal_connect(dial, "reset", G_CALLBACK(waytator_window_color_dial_reset), self);
    g_signal_connect(dial, "step", G_CALLBACK(waytator_window_color_dial_step), self);
    gtk_box_append(GTK_BOX(row), dial);
    self->color_dials[index + 1] = dial;
    //Auto stands apart from the dials
    if (index < 0)
      gtk_box_append(GTK_BOX(row), separator);
  }
  return row;
}

static GtkWidget *
waytator_window_color_build_looks(WaytatorWindow *self)
{
  GtkWidget *overlay = gtk_overlay_new();
  GtkWidget *scroller = gtk_scrolled_window_new();
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  GtkGesture *drag = gtk_gesture_drag_new();
  GtkAdjustment *adjustment;

  gtk_widget_add_css_class(row, "color-looks");
  for (int look = 0; look < WAYTATOR_COLOR_N_LOOKS; look++) {
    GtkWidget *button = gtk_button_new();
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *picture = waytator_color_thumb_new(WAYTATOR_COLOR_THUMB_WIDTH / 2, WAYTATOR_COLOR_THUMB_HEIGHT / 2);
    GtkWidget *label = gtk_label_new(waytator_color_look_names[look]);

    gtk_box_append(GTK_BOX(content), picture);
    gtk_box_append(GTK_BOX(content), label);
    gtk_button_set_child(GTK_BUTTON(button), content);
    gtk_widget_add_css_class(button, "color-look");
    gtk_widget_set_focus_on_click(button, FALSE);
    gtk_widget_set_tooltip_text(button, waytator_color_look_names[look]);
    g_object_set_data(G_OBJECT(button), "color-look", GINT_TO_POINTER(look));
    g_signal_connect(button, "clicked", G_CALLBACK(waytator_window_color_look_clicked), self);
    gtk_box_append(GTK_BOX(row), button);
    self->color_look_buttons[look] = button;
    self->color_look_pictures[look] = picture;
  }

  //sideways only, and no scrollbar: the wheel, a drag and the arrows move it
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), row);
  gtk_event_controller_set_propagation_phase(scroll, GTK_PHASE_CAPTURE);
  g_signal_connect(scroll, "scroll", G_CALLBACK(waytator_window_color_looks_scroll), self);
  gtk_widget_add_controller(scroller, scroll);
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(drag), GTK_PHASE_CAPTURE);
  g_signal_connect(drag, "drag-begin", G_CALLBACK(waytator_window_color_looks_drag_begin), self);
  g_signal_connect(drag, "drag-update", G_CALLBACK(waytator_window_color_looks_drag_update), self);
  gtk_widget_add_controller(scroller, GTK_EVENT_CONTROLLER(drag));
  self->color_looks_scroller = GTK_SCROLLED_WINDOW(scroller);
  gtk_overlay_set_child(GTK_OVERLAY(overlay), scroller);

  for (int direction = -1; direction <= 1; direction += 2) {
    GtkWidget *edge = gtk_button_new_from_icon_name(direction < 0 ? "pan-start-symbolic" : "pan-end-symbolic");

    gtk_widget_add_css_class(edge, "color-looks-edge");
    gtk_widget_set_halign(edge, direction < 0 ? GTK_ALIGN_START : GTK_ALIGN_END);
    gtk_widget_set_valign(edge, GTK_ALIGN_START);
    gtk_widget_set_focus_on_click(edge, FALSE);
    gtk_widget_set_tooltip_text(edge, direction < 0 ? "Scroll left" : "Scroll right");
    gtk_widget_set_visible(edge, FALSE);
    g_object_set_data(G_OBJECT(edge), "color-direction", GINT_TO_POINTER(direction));
    g_signal_connect(edge, "clicked", G_CALLBACK(waytator_window_color_looks_page), self);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), edge);
    if (direction < 0)
      self->color_looks_back = edge;
    else
      self->color_looks_forward = edge;
  }

  adjustment = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(scroller));
  g_signal_connect(adjustment, "value-changed", G_CALLBACK(waytator_window_color_looks_moved), self);
  g_signal_connect(adjustment, "changed", G_CALLBACK(waytator_window_color_looks_moved), self);
  self->color_looks_glide = adw_timed_animation_new(overlay, 0.0, 0.0, 250,
                                                    adw_property_animation_target_new(G_OBJECT(adjustment), "value"));
  adw_timed_animation_set_easing(ADW_TIMED_ANIMATION(self->color_looks_glide), ADW_EASE_OUT_CUBIC);
  return overlay;
}

static GtkWidget *
waytator_window_color_build_effects(WaytatorWindow *self)
{
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);

  gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
  gtk_widget_add_css_class(row, "color-effects");
  for (int effect = 0; effect < WAYTATOR_COLOR_N_EFFECTS; effect++) {
    GtkWidget *button = gtk_button_new();
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

    gtk_box_append(GTK_BOX(content), gtk_image_new_from_icon_name(waytator_color_effects[effect].icon));
    gtk_box_append(GTK_BOX(content), gtk_label_new(waytator_color_effects[effect].name));
    gtk_widget_set_valign(content, GTK_ALIGN_CENTER);
    gtk_button_set_child(GTK_BUTTON(button), content);
    gtk_widget_add_css_class(button, "color-effect");
    gtk_widget_set_focus_on_click(button, FALSE);
    gtk_widget_set_tooltip_text(button, waytator_color_effects[effect].name);
    g_object_set_data(G_OBJECT(button), "color-effect", GINT_TO_POINTER(effect));
    g_signal_connect(button, "clicked", G_CALLBACK(waytator_window_color_effect_clicked), self);
    gtk_box_append(GTK_BOX(row), button);
    self->color_effect_buttons[effect] = button;
  }
  return row;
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

void
waytator_window_install_color_actions(GtkWidgetClass *widget_class)
{
  gtk_widget_class_install_action(widget_class, "win.color-apply", NULL, waytator_window_color_apply_action);
  gtk_widget_class_install_action(widget_class, "win.color-reset", NULL, waytator_window_color_reset_action);
}

void
waytator_window_setup_color(WaytatorWindow *self)
{
  GtkEventController *keys = gtk_event_controller_key_new();

  waytator_color_edit_init(&self->color_edit);
  self->color_effect = -1;

  gtk_box_append(GTK_BOX(self->color_panel), waytator_window_color_build_header(self));

  self->color_ruler = waytator_color_ruler_new();
  g_signal_connect(self->color_ruler, "value-changed", G_CALLBACK(waytator_window_color_ruler_changed), self);
  g_signal_connect(self->color_ruler, "reset", G_CALLBACK(waytator_window_color_ruler_reset), self);
  self->color_ruler_revealer = GTK_REVEALER(gtk_revealer_new());
  gtk_revealer_set_transition_type(self->color_ruler_revealer, GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
  gtk_revealer_set_transition_duration(self->color_ruler_revealer, WAYTATOR_COLOR_MORPH);
  gtk_revealer_set_child(self->color_ruler_revealer, self->color_ruler);
  gtk_revealer_set_reveal_child(self->color_ruler_revealer, TRUE);
  gtk_box_append(GTK_BOX(self->color_panel), GTK_WIDGET(self->color_ruler_revealer));

  //the rows change height with the tab, and the pill glides to the new height
  self->color_pages = GTK_STACK(gtk_stack_new());
  gtk_stack_set_transition_type(self->color_pages, GTK_STACK_TRANSITION_TYPE_CROSSFADE);
  gtk_stack_set_transition_duration(self->color_pages, WAYTATOR_COLOR_MORPH);
  gtk_stack_set_interpolate_size(self->color_pages, TRUE);
  gtk_stack_set_vhomogeneous(self->color_pages, FALSE);
  gtk_stack_add_named(self->color_pages, waytator_window_color_build_dials(self), "adjust");
  gtk_stack_add_named(self->color_pages, waytator_window_color_build_looks(self), "looks");
  gtk_stack_add_named(self->color_pages, waytator_window_color_build_effects(self), "effects");
  gtk_box_append(GTK_BOX(self->color_panel), GTK_WIDGET(self->color_pages));

  waytator_window_color_hold_to_compare(self, GTK_WIDGET(self->drawing_area));
  g_signal_connect(keys, "key-pressed", G_CALLBACK(waytator_window_color_key_pressed), self);
  g_signal_connect(keys, "key-released", G_CALLBACK(waytator_window_color_key_released), self);
  gtk_widget_add_controller(GTK_WIDGET(self), keys);

  waytator_window_color_sync(self);
}
