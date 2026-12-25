//the stroke's pinned colors on the toolbar. each is a circle with its key in the corner, the one in use ringed, and a
//rainbow circle after them for any other color. at most four show, with half of the next fading out when there are
//more, until the chevron after them shows them all. the window may have no room for even that, then they are a
//rail. the rail moves a whole circle at a time and glides there, whatever moved it: a key, the wheel, a click on a
//circle half out of sight or the end of a drag. picking a color never changes a pinned one, only a right click on
//it does
#include "waytator-window-private.h"

#include <math.h>

#include "waytator-color-widgets.h"
#include "waytator-key-hint.h"

//a circle's button and the gap after it
#define WAYTATOR_PALETTE_STEP 34
#define WAYTATOR_PALETTE_FEW 4
//half of the next circle, which fades out where the row is cut
#define WAYTATOR_PALETTE_PEEK 15
//the chevron and the gap before it
#define WAYTATOR_PALETTE_EXPAND_ROOM 26
//how much of a touchpad's scroll moves the rail one circle
#define WAYTATOR_PALETTE_SWIPE 50.0

//the pinned color the options show, or -1 for another one. alpha is left out: the highlighter has its own
static int
waytator_window_palette_current(WaytatorWindow *self)
{
  WaytatorVideoAnnotateStyle options;

  waytator_window_get_options(self, &options);
  for (guint i = 0; i < self->n_palette_colors; i++) {
    if (waytator_window_same_color(&self->palette_colors[i], &options.color))
      return i;
  }
  return -1;
}

void
waytator_window_palette_sync(WaytatorWindow *self)
{
  const int current = waytator_window_palette_current(self);
  WaytatorVideoAnnotateStyle options;

  if (self->palette_custom_swatch == NULL)
    return;

  waytator_window_get_options(self, &options);

  for (guint i = 0; i < self->palette_built; i++)
    waytator_color_swatch_set_selected(WAYTATOR_COLOR_SWATCH(self->palette_swatches[i]), (int) i == current);

  //another color fills the rainbow circle's middle, and the ring goes round it
  waytator_color_swatch_set_rainbow(WAYTATOR_COLOR_SWATCH(self->palette_custom_swatch),
                                    current < 0 ? &options.color : NULL);
  waytator_color_swatch_set_selected(WAYTATOR_COLOR_SWATCH(self->palette_custom_swatch), current < 0);
  gtk_widget_set_tooltip_text(self->palette_custom, current < 0 ? "Another color, in use" : "Another color");
}

//the drawing tools draw in one color, so what is picked stays picked whichever of them is in use. the highlighter keeps
//its own: translucent yellow to start with, and switching between marking up and highlighting shouldn't make either
//pick its color again. so do the key caps, which start out white like the ones on a keyboard, and the captions of a
//video, which are read on a plate of their own rather than on the picture
gboolean
waytator_tool_shares_color(WaytatorTool tool,
                           gboolean     on_video)
{
  switch (tool) {
  case WAYTATOR_TOOL_BRUSH:
  case WAYTATOR_TOOL_RECTANGLE:
  case WAYTATOR_TOOL_CIRCLE:
  case WAYTATOR_TOOL_LINE:
  case WAYTATOR_TOOL_ARROW:
    return TRUE;
  case WAYTATOR_TOOL_TEXT:
    return !on_video;
  default:
    return FALSE;
  }
}

gboolean
waytator_tool_has_stroke_color(WaytatorTool tool)
{
  return waytator_tool_shares_color(tool, FALSE) || tool == WAYTATOR_TOOL_MARKER || tool == WAYTATOR_TOOL_KEYS;
}

//a remembered tool saved when each tool kept a color of its own: the tools sharing one take the color of the tool in
//use, or the brush's, and the shapes the fill of the one in use, or the rectangle's
void
waytator_window_share_tool_colors(WaytatorWindow *self)
{
  const gboolean on_video = self->tools_lent;
  const WaytatorTool from = waytator_tool_shares_color(self->active_tool, on_video) ? self->active_tool : WAYTATOR_TOOL_BRUSH;
  const WaytatorTool fill_from = self->active_tool == WAYTATOR_TOOL_CIRCLE ? WAYTATOR_TOOL_CIRCLE : WAYTATOR_TOOL_RECTANGLE;
  const GdkRGBA color = self->tool_colors[from];
  const GdkRGBA fill = self->tool_fill_colors[fill_from];

  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    if (waytator_tool_shares_color(tool, on_video))
      self->tool_colors[tool] = color;
    //the plate under a caption is no shape's fill
    if (!on_video || tool != WAYTATOR_TOOL_TEXT)
      self->tool_fill_colors[tool] = fill;
  }
}

void
waytator_window_set_stroke_color(WaytatorWindow *self,
                                 const GdkRGBA  *color)
{
  WaytatorVideoAnnotateStyle options;

  waytator_window_get_options(self, &options);
  options.color = *color;
  waytator_window_change_options(self, &options, WAYTATOR_VIDEO_ANNOTATE_FIELD_COLOR, FALSE);
}

static double
waytator_window_palette_max(WaytatorWindow *self)
{
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(self->palette_rail);

  return MAX(0.0, gtk_adjustment_get_upper(adjustment) - gtk_adjustment_get_page_size(adjustment));
}

//the circle the rail has first, or is gliding to have
static int
waytator_window_palette_first(WaytatorWindow *self)
{
  if (adw_animation_get_state(self->palette_scroll_glide) == ADW_ANIMATION_PLAYING)
    return self->palette_first;

  return (int) lround(gtk_adjustment_get_value(gtk_scrolled_window_get_hadjustment(self->palette_rail))
                      / WAYTATOR_PALETTE_STEP);
}

//glides the rail to have that circle first, or as near as it goes. counting from where it is going rather than
//where it is, quick steps one after the other each count
static void
waytator_window_palette_glide_to(WaytatorWindow *self,
                                 int             first)
{
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(self->palette_rail);
  const double max = waytator_window_palette_max(self);
  const int last = (int) ceil(max / WAYTATOR_PALETTE_STEP);
  double target;

  first = CLAMP(first, 0, last);
  target = MIN((double) first * WAYTATOR_PALETTE_STEP, max);
  self->palette_first = first;

  if (!gtk_widget_get_mapped(GTK_WIDGET(self->palette_rail))) {
    adw_animation_reset(self->palette_scroll_glide);
    gtk_adjustment_set_value(adjustment, target);
    return;
  }

  adw_timed_animation_set_value_from(ADW_TIMED_ANIMATION(self->palette_scroll_glide), gtk_adjustment_get_value(adjustment));
  adw_timed_animation_set_value_to(ADW_TIMED_ANIMATION(self->palette_scroll_glide), target);
  adw_animation_play(self->palette_scroll_glide);
}

//a pinned color brought into sight, whole
static void
waytator_window_palette_reveal(WaytatorWindow *self,
                               int             index)
{
  const int count = MAX(1, (int) floor((self->palette_width_to + 2.0) / WAYTATOR_PALETTE_STEP));
  int first;

  if (index < 0 || self->palette_rail == NULL)
    return;

  first = waytator_window_palette_first(self);

  if (index < first)
    waytator_window_palette_glide_to(self, index);
  else if (index > first + count - 1)
    waytator_window_palette_glide_to(self, index - count + 1);
}

void
waytator_window_apply_palette_color(WaytatorWindow *self,
                                    guint           index)
{
  WaytatorVideoAnnotateStyle options;
  GdkRGBA color;

  waytator_window_get_options(self, &options);
  if (index >= self->n_palette_colors || !waytator_tool_has_stroke_color(options.tool))
    return;

  color = self->palette_colors[index];
  color.alpha = options.color.alpha;
  waytator_window_set_stroke_color(self, &color);
  waytator_window_palette_reveal(self, index);
}

//an end of the rail fades only where it cuts through a circle
static gboolean
waytator_palette_cuts(double x)
{
  const double into = fmod(fmod(x, WAYTATOR_PALETTE_STEP) + WAYTATOR_PALETTE_STEP, WAYTATOR_PALETTE_STEP);

  return into > 1.0 && into < WAYTATOR_PALETTE_STEP - 3.0;
}

static void
waytator_window_palette_update_fades(GtkAdjustment *adjustment,
                                     gpointer       user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const double value = gtk_adjustment_get_value(adjustment);
  const double page = gtk_adjustment_get_page_size(adjustment);
  const double upper = gtk_adjustment_get_upper(adjustment);

  waytator_fade_bin_set_fades(WAYTATOR_FADE_BIN(self->palette_fade),
                              value > 1.0 && waytator_palette_cuts(value),
                              value + page < upper - 1.0 && waytator_palette_cuts(value + page + 2.0));
}

static void
waytator_window_palette_width_step(double   value,
                                   gpointer user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  self->palette_width = value;
  gtk_widget_set_size_request(self->palette_fade, (int) lround(value), -1);
}

//back down to four, the color in use comes back into sight
static void
waytator_window_palette_width_done(AdwAnimation *animation,
                                   gpointer      user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) animation;

  if (!self->palette_expanded)
    waytator_window_palette_reveal(self, waytator_window_palette_current(self));
}

static int
waytator_palette_room_for(int room,
                          int others)
{
  return MAX(1, (room - others - 17) / WAYTATOR_PALETTE_STEP);
}

gboolean
waytator_window_palette_fit(WaytatorWindow *self)
{
  const int count = (int) self->palette_built;
  const int all = count * WAYTATOR_PALETTE_STEP - 2;
  const int cap = self->palette_expanded ? G_MAXINT : WAYTATOR_PALETTE_FEW;
  int room;
  int natural = 0;
  int base;
  int others;
  gboolean more;
  double target;

  if (self->palette_fade == NULL || count == 0 || !gtk_widget_get_visible(self->palette_box) || self->chrome_width <= 0)
    return FALSE;

  room = self->chrome_width
       - gtk_widget_get_margin_start(self->bottom_bar)
       - gtk_widget_get_margin_end(self->bottom_bar);

  //everything in the pill but the circles and the chevron, which takes room of its own when it shows
  gtk_widget_measure(self->settings_group, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &natural, NULL, NULL);
  base = natural - (int) lround(self->palette_width);
  if (gtk_widget_get_visible(self->palette_expand)) {
    int chevron = 0;

    gtk_widget_measure(self->palette_expand, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &chevron, NULL, NULL);
    base -= chevron + gtk_box_get_spacing(GTK_BOX(self->palette_box));
  }
  //offered only when showing them all would show more than four
  more = count > WAYTATOR_PALETTE_FEW
      && (base + WAYTATOR_PALETTE_EXPAND_ROOM + all <= room
          || waytator_palette_room_for(room, base + WAYTATOR_PALETTE_EXPAND_ROOM) > WAYTATOR_PALETTE_FEW);
  others = more ? base + WAYTATOR_PALETTE_EXPAND_ROOM : base;

  if (count <= cap && others + all <= room)
    target = all;
  else
    target = MIN(MIN(cap, waytator_palette_room_for(room, others)), count - 1) * WAYTATOR_PALETTE_STEP
           + WAYTATOR_PALETTE_PEEK;

  gtk_widget_set_visible(self->palette_expand, more);
  waytator_widget_set_class(self->palette_expand, "open", self->palette_expanded);
  {
    g_autofree char *tooltip = self->palette_expanded
                             ? g_strdup("Show fewer pinned colors")
                             : g_strdup_printf("Show all %d pinned colors", count);

    gtk_widget_set_tooltip_text(self->palette_expand, tooltip);
  }

  if (target == self->palette_width_to)
    return FALSE;

  self->palette_width_to = target;
  if (!gtk_widget_get_mapped(self->palette_fade) || self->palette_width <= 0.0) {
    adw_animation_reset(self->palette_width_glide);
    waytator_window_palette_width_step(target, self);
    return TRUE;
  }

  adw_timed_animation_set_value_from(ADW_TIMED_ANIMATION(self->palette_width_glide), self->palette_width);
  adw_timed_animation_set_value_to(ADW_TIMED_ANIMATION(self->palette_width_glide), target);
  adw_animation_play(self->palette_width_glide);
  return TRUE;
}

typedef struct {
  WaytatorWindow *self;
  //the pinned color to change, or -1 for the color in use
  int index;
  //what it was when the picker opened
  GdkRGBA was;
} WaytatorPaletteChoice;

static void
waytator_palette_choice_free(WaytatorPaletteChoice *choice)
{
  g_object_unref(choice->self);
  g_free(choice);
}

static void
waytator_window_palette_chosen(GObject      *source,
                               GAsyncResult *result,
                               gpointer      user_data)
{
  WaytatorPaletteChoice *choice = user_data;
  WaytatorWindow *self = choice->self;
  g_autoptr(GError) error = NULL;
  GdkRGBA *rgba = gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(source), result, &error);

  if (rgba != NULL && !self->disposed)
    waytator_window_take_picked_color(self, choice->index, &choice->was, rgba);

  g_clear_pointer(&rgba, gdk_rgba_free);
  waytator_palette_choice_free(choice);
}

void
waytator_window_take_picked_color(WaytatorWindow *self,
                                  int             index,
                                  const GdkRGBA  *was,
                                  const GdkRGBA  *picked)
{
  if (index < 0) {
    waytator_window_set_stroke_color(self, picked);
    return;
  }

  //a pin taken away in another window moves the others up, and the one there now isn't the one the picker was for
  if (index < (int) self->n_palette_colors && waytator_window_same_color(&self->palette_colors[index], was))
    waytator_window_change_pinned_color(self, index, picked);
}

//GTK's color picker for a pinned color, which is always whole, or for the color in use, which may be see-through
static void
waytator_window_palette_choose(WaytatorWindow *self,
                               int             index)
{
  g_autoptr(GtkColorDialog) dialog = gtk_color_dialog_new();
  WaytatorPaletteChoice *choice = g_new0(WaytatorPaletteChoice, 1);
  g_autofree char *title = index >= 0 ? g_strdup_printf("Pinned color %d", index + 1) : g_strdup("Color");
  WaytatorVideoAnnotateStyle options;

  waytator_window_get_options(self, &options);
  choice->self = g_object_ref(self);
  choice->index = index;
  choice->was = index >= 0 ? self->palette_colors[index] : options.color;
  gtk_color_dialog_set_title(dialog, title);
  gtk_color_dialog_set_with_alpha(dialog, index < 0);
  gtk_color_dialog_choose_rgba(dialog,
                               GTK_WINDOW(self),
                               &choice->was,
                               NULL,
                               waytator_window_palette_chosen,
                               choice);
}

static void
waytator_window_palette_change_action(GtkWidget  *widget,
                                      const char *action_name,
                                      GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  const int index = g_variant_get_int32(parameter);

  (void) action_name;

  if (index >= 0 && index < (int) self->n_palette_colors)
    waytator_window_palette_choose(self, index);
}

static void
waytator_window_palette_custom_action(GtkWidget  *widget,
                                      const char *action_name,
                                      GVariant   *parameter)
{
  (void) action_name;
  (void) parameter;

  waytator_window_palette_choose(WAYTATOR_WINDOW(widget), -1);
}

static void
waytator_window_palette_pin_action(GtkWidget  *widget,
                                   const char *action_name,
                                   GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  WaytatorVideoAnnotateStyle options;

  (void) action_name;
  (void) parameter;

  waytator_window_get_options(self, &options);
  if (waytator_window_palette_current(self) < 0)
    waytator_window_pin_color(self, &options.color);
}

static void
waytator_window_palette_edit_action(GtkWidget  *widget,
                                    const char *action_name,
                                    GVariant   *parameter)
{
  (void) action_name;
  (void) parameter;

  waytator_window_show_pinned_colors(WAYTATOR_WINDOW(widget));
}

void
waytator_window_install_palette_actions(GtkWidgetClass *widget_class)
{
  gtk_widget_class_install_action(widget_class, "win.palette-change", "i", waytator_window_palette_change_action);
  gtk_widget_class_install_action(widget_class, "win.palette-custom", NULL, waytator_window_palette_custom_action);
  gtk_widget_class_install_action(widget_class, "win.palette-pin", NULL, waytator_window_palette_pin_action);
  gtk_widget_class_install_action(widget_class, "win.palette-edit", NULL, waytator_window_palette_edit_action);
}

static void
waytator_window_palette_menu_unparent(gpointer user_data)
{
  GtkWidget *popover = user_data;
  GtkWidget *button = gtk_widget_get_parent(popover);

  gtk_widget_unparent(popover);
  g_object_unref(button);
}

static void
waytator_window_palette_menu_closed(GtkPopover *popover,
                                    gpointer    user_data)
{
  (void) user_data;

  //only once it is done closing, the popover is still in the middle of it here. its circle is held on to until then,
  //a rebuild may take the circle away first
  g_object_ref(gtk_widget_get_parent(GTK_WIDGET(popover)));
  g_idle_add_once(waytator_window_palette_menu_unparent, popover);
}

//a right click: change a pinned color, or pin the one in use when it is none of them
static void
waytator_window_palette_menu(WaytatorWindow *self,
                             GtkWidget      *button,
                             int             index)
{
  g_autoptr(GMenu) menu = g_menu_new();
  GtkWidget *popover;

  if (index >= 0) {
    g_autofree char *label = g_strdup_printf("Change pinned color %d…", index + 1);
    g_autoptr(GMenuItem) item = g_menu_item_new(label, NULL);

    g_menu_item_set_action_and_target_value(item, "win.palette-change", g_variant_new_int32(index));
    g_menu_append_item(menu, item);
    g_menu_append(menu, "Edit pinned colors…", "win.palette-edit");
  } else {
    const gboolean full = self->n_palette_colors >= WAYTATOR_MAX_PALETTE_COLORS;
    g_autofree char *pin = full ? g_strdup("Pin it (all 9 are taken)")
                                : g_strdup_printf("Pin it as color %u", self->n_palette_colors + 1);

    g_menu_append(menu, "Pick another color…", "win.palette-custom");
    g_menu_append(menu, pin, "win.palette-pin");
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.palette-pin",
                                  !full && waytator_window_palette_current(self) < 0);
  }

  popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
  gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_TOP);
  gtk_widget_set_parent(popover, button);
  g_signal_connect(popover, "closed", G_CALLBACK(waytator_window_palette_menu_closed), NULL);
  gtk_popover_popup(GTK_POPOVER(popover));
}

static void
waytator_window_palette_right_pressed(GtkGestureClick *gesture,
                                      int              n_press,
                                      double           x,
                                      double           y,
                                      gpointer         user_data)
{
  GtkWidget *button = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));

  (void) n_press;
  (void) x;
  (void) y;

  gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  waytator_window_palette_menu(WAYTATOR_WINDOW(user_data),
                               button,
                               GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "palette-index")));
}

static void
waytator_window_palette_add_menu(WaytatorWindow *self,
                                 GtkWidget      *button)
{
  GtkGesture *right = gtk_gesture_click_new();

  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right), GDK_BUTTON_SECONDARY);
  g_signal_connect(right, "pressed", G_CALLBACK(waytator_window_palette_right_pressed), self);
  gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(right));
}

static void
waytator_window_palette_clicked(GtkButton *button,
                                gpointer   user_data)
{
  waytator_window_apply_palette_color(WAYTATOR_WINDOW(user_data),
                                      GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "palette-index")));
}

void
waytator_window_palette_rebuild(WaytatorWindow *self)
{
  if (self->palette_row == NULL)
    return;

  //as many as before: at most their colors changed, in another window say
  if (self->palette_built > 0 && self->palette_built == self->n_palette_colors) {
    for (guint i = 0; i < self->palette_built; i++)
      waytator_color_swatch_set_color(WAYTATOR_COLOR_SWATCH(self->palette_swatches[i]), &self->palette_colors[i]);
    waytator_window_palette_sync(self);
    return;
  }

  for (guint i = 0; i < self->palette_built; i++) {
    gtk_box_remove(GTK_BOX(self->palette_row), self->palette_buttons[i]);
    self->palette_buttons[i] = NULL;
    self->palette_swatches[i] = NULL;
    self->palette_hints[i] = NULL;
  }

  for (guint i = 0; i < self->n_palette_colors; i++) {
    GtkWidget *button = gtk_button_new();
    GtkWidget *swatch = waytator_color_swatch_new(20, 6);
    GtkWidget *hint;

    waytator_color_swatch_set_color(WAYTATOR_COLOR_SWATCH(swatch), &self->palette_colors[i]);
    gtk_button_set_child(GTK_BUTTON(button), waytator_key_hint_wrap(swatch, &hint));
    gtk_widget_add_css_class(button, "flat");
    gtk_widget_add_css_class(button, "palette-swatch");
    gtk_widget_set_focus_on_click(button, FALSE);
    g_object_set_data(G_OBJECT(button), "palette-index", GUINT_TO_POINTER(i));
    g_signal_connect(button, "clicked", G_CALLBACK(waytator_window_palette_clicked), self);
    waytator_window_palette_add_menu(self, button);
    gtk_box_append(GTK_BOX(self->palette_row), button);
    self->palette_buttons[i] = button;
    self->palette_swatches[i] = swatch;
    self->palette_hints[i] = hint;
  }

  self->palette_built = self->n_palette_colors;
  waytator_window_update_tool_shortcut_hints(self);
  waytator_window_palette_sync(self);
  //how wide the circles may be is worked out with the rest of the floating controls
  waytator_window_queue_chrome_layout(self);
}

void
waytator_window_change_pinned_color(WaytatorWindow *self,
                                    guint           index,
                                    const GdkRGBA  *color)
{
  GdkRGBA old;
  GdkRGBA whole = *color;

  if (index >= self->n_palette_colors)
    return;

  old = self->palette_colors[index];
  whole.alpha = 1.0;
  if (waytator_window_same_color(&old, &whole))
    return;

  self->palette_colors[index] = whole;
  //a tool drawing with it keeps drawing with it, in its own transparency. the blur's and the eraser's colors are their
  //own, even when a pin is the same black or white
  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    if (waytator_tool_has_stroke_color(tool) && waytator_window_same_color(&self->tool_colors[tool], &old)) {
      self->tool_colors[tool].red = whole.red;
      self->tool_colors[tool].green = whole.green;
      self->tool_colors[tool].blue = whole.blue;
    }
  }

  waytator_window_save_preferences(self);
  if (index < self->palette_built)
    waytator_color_swatch_set_color(WAYTATOR_COLOR_SWATCH(self->palette_swatches[index]), &whole);
  waytator_window_palette_sync(self);
  waytator_window_update_palette_preferences(self);
  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

gboolean
waytator_window_pin_color(WaytatorWindow *self,
                          const GdkRGBA  *color)
{
  const guint index = self->n_palette_colors;

  if (index >= WAYTATOR_MAX_PALETTE_COLORS)
    return FALSE;

  self->palette_colors[index] = *color;
  self->palette_colors[index].alpha = 1.0;
  self->n_palette_colors++;
  waytator_window_palette_count_changed(self);
  return TRUE;
}

static void
waytator_window_palette_expand_clicked(GtkButton *button,
                                       gpointer   user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) button;

  self->palette_expanded = !self->palette_expanded;
  waytator_window_save_preferences(self);
  waytator_window_queue_chrome_layout(self);
}

//a notch of the wheel is one circle, so is a short swipe on a touchpad
static gboolean
waytator_window_palette_scroll(GtkEventControllerScroll *controller,
                               double                    dx,
                               double                    dy,
                               gpointer                  user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const double delta = fabs(dy) >= fabs(dx) ? dy : dx;
  int steps;

  if (waytator_window_palette_max(self) <= 0.0 || delta == 0.0)
    return FALSE;

  if (gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_WHEEL) {
    steps = delta > 0.0 ? 1 : -1;
    self->palette_wheel_rest = 0.0;
  } else {
    self->palette_wheel_rest += delta;
    steps = (int) trunc(self->palette_wheel_rest / WAYTATOR_PALETTE_SWIPE);
    self->palette_wheel_rest -= steps * WAYTATOR_PALETTE_SWIPE;
  }

  if (steps != 0)
    waytator_window_palette_glide_to(self, waytator_window_palette_first(self) + steps);
  return TRUE;
}

//let go of, it settles on the nearest whole circle
static void
waytator_window_palette_drag_end(GtkGestureDrag *gesture,
                                 double          offset_x,
                                 double          offset_y,
                                 gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const double value = gtk_adjustment_get_value(gtk_scrolled_window_get_hadjustment(self->palette_rail));

  (void) offset_x;
  (void) offset_y;

  if (waytator_drag_scroll_moved(GTK_GESTURE(gesture)))
    waytator_window_palette_glide_to(self, (int) lround(value / WAYTATOR_PALETTE_STEP));
}

void
waytator_window_setup_palette(WaytatorWindow *self)
{
  GtkWidget *rail = gtk_scrolled_window_new();
  GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(rail));
  GtkGesture *drag;

  self->palette_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(rail), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(rail), TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rail), self->palette_row);
  self->palette_rail = GTK_SCROLLED_WINDOW(rail);

  gtk_event_controller_set_propagation_phase(scroll, GTK_PHASE_CAPTURE);
  g_signal_connect(scroll, "scroll", G_CALLBACK(waytator_window_palette_scroll), self);
  gtk_widget_add_controller(rail, scroll);
  self->palette_scroll_glide = adw_timed_animation_new(rail, 0.0, 0.0, 220,
                                                       adw_property_animation_target_new(G_OBJECT(adjustment), "value"));
  adw_timed_animation_set_easing(ADW_TIMED_ANIMATION(self->palette_scroll_glide), ADW_EASE_OUT_CUBIC);
  drag = waytator_drag_scroll_new(self->palette_rail, self->palette_scroll_glide);
  g_signal_connect(drag, "drag-end", G_CALLBACK(waytator_window_palette_drag_end), self);

  self->palette_fade = waytator_fade_bin_new(WAYTATOR_PALETTE_PEEK + 2.0);
  waytator_fade_bin_set_child(WAYTATOR_FADE_BIN(self->palette_fade), rail);
  gtk_box_append(GTK_BOX(self->palette_box), self->palette_fade);

  g_signal_connect(adjustment, "value-changed", G_CALLBACK(waytator_window_palette_update_fades), self);
  g_signal_connect(adjustment, "changed", G_CALLBACK(waytator_window_palette_update_fades), self);
  self->palette_width_glide = adw_timed_animation_new(self->palette_fade, 0.0, 0.0, 260,
                                                      adw_callback_animation_target_new(waytator_window_palette_width_step,
                                                                                        self, NULL));
  adw_timed_animation_set_easing(ADW_TIMED_ANIMATION(self->palette_width_glide), ADW_EASE_OUT_CUBIC);
  g_signal_connect(self->palette_width_glide, "done", G_CALLBACK(waytator_window_palette_width_done), self);

  self->palette_expand = gtk_button_new_from_icon_name("pan-end-symbolic");
  gtk_widget_add_css_class(self->palette_expand, "flat");
  gtk_widget_add_css_class(self->palette_expand, "palette-more");
  gtk_widget_set_focus_on_click(self->palette_expand, FALSE);
  gtk_widget_set_visible(self->palette_expand, FALSE);
  g_signal_connect(self->palette_expand, "clicked", G_CALLBACK(waytator_window_palette_expand_clicked), self);
  gtk_box_append(GTK_BOX(self->palette_box), self->palette_expand);

  self->palette_custom = gtk_button_new();
  self->palette_custom_swatch = waytator_color_swatch_new(20, 6);
  waytator_color_swatch_set_rainbow(WAYTATOR_COLOR_SWATCH(self->palette_custom_swatch), NULL);
  gtk_button_set_child(GTK_BUTTON(self->palette_custom), self->palette_custom_swatch);
  gtk_widget_add_css_class(self->palette_custom, "flat");
  gtk_widget_add_css_class(self->palette_custom, "palette-swatch");
  gtk_widget_set_focus_on_click(self->palette_custom, FALSE);
  gtk_actionable_set_action_name(GTK_ACTIONABLE(self->palette_custom), "win.palette-custom");
  g_object_set_data(G_OBJECT(self->palette_custom), "palette-index", GINT_TO_POINTER(-1));
  waytator_window_palette_add_menu(self, self->palette_custom);
  gtk_box_append(GTK_BOX(self->palette_box), self->palette_custom);

  waytator_window_palette_rebuild(self);
}

void
waytator_window_palette_dispose(WaytatorWindow *self)
{
  g_clear_object(&self->palette_scroll_glide);
  g_clear_object(&self->palette_width_glide);
}
