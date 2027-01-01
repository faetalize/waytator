#include "waytator-window.h"
#include "waytator-window-private.h"
#include "waytator-actions.h"
#include "waytator-export.h"
#include "waytator-stroke.h"

#include <glib/gstdio.h>

//the buttons of the Actions popover
#define WAYTATOR_ACTION_BUTTON_WIDTH 84
#define WAYTATOR_ACTION_BUTTON_HEIGHT 48
#define WAYTATOR_ACTIONS_SPACING 6
#define WAYTATOR_ACTIONS_PADDING 8
//this many rows are in view at most, however tall the window is, the rest is scrolled. with this many rows or fewer
//there is no scrollbar at all
#define WAYTATOR_ACTIONS_MAX_ROWS 2
//the popover never has fewer columns than this, unless there are fewer buttons
#define WAYTATOR_ACTIONS_MIN_COLUMNS 3
//and never more, however much room the window has, the rest of the buttons are in more rows
#define WAYTATOR_ACTIONS_MAX_COLUMNS 5
//what the popover leaves free between itself and the sides of the window
#define WAYTATOR_ACTIONS_SIDE_GAP 8
//and between itself and the bottom of the window (the arrow included)
#define WAYTATOR_ACTIONS_BOTTOM_GAP 24

static gint64
waytator_window_actions_file_stamp(void)
{
  g_autofree char *path = waytator_actions_file_path();
  GStatBuf st;

  return g_stat(path, &st) == 0 ? (gint64) st.st_mtime * 1000003 + st.st_size : 0;
}

static gboolean
waytator_window_actions_key_taken(WaytatorWindow *self,
                                  GPtrArray      *actions,
                                  guint           upto,
                                  const char     *keybind)
{
  guint keyval;
  GdkModifierType modifiers;

  if (!gtk_accelerator_parse(keybind, &keyval, &modifiers) || keyval == 0)
    return TRUE;
  //these are handled before anything else, whatever they are bound to
  if ((modifiers == 0 && (keyval == GDK_KEY_Escape || keyval == GDK_KEY_Delete
                          || keyval == GDK_KEY_KP_Delete || keyval == GDK_KEY_BackSpace)))
    return TRUE;
  if (waytator_window_accel_taken(self, keybind))
    return TRUE;

  for (guint i = 0; i < upto; i++) {
    WaytatorAction *other = g_ptr_array_index(actions, i);
    guint other_keyval;
    GdkModifierType other_modifiers;

    if (other->keybind != NULL
        && gtk_accelerator_parse(other->keybind, &other_keyval, &other_modifiers)
        && gdk_keyval_to_lower(other_keyval) == gdk_keyval_to_lower(keyval)
        && other_modifiers == modifiers)
      return TRUE;
  }
  return FALSE;
}

typedef struct {
  WaytatorWindow *self;
  WaytatorAction *action;
} WaytatorActionJob;

static void
waytator_action_job_free(WaytatorActionJob *job)
{
  waytator_action_free(job->action);
  g_free(job);
}

//the action is over, the window closes when the action asks for it
static void
waytator_window_action_done(gboolean success,
                            gpointer user_data)
{
  WaytatorActionJob *job = user_data;

  if (success && job->action->close)
    gtk_window_close(GTK_WINDOW(job->self));
  g_object_unref(job->self);
  waytator_action_job_free(job);
}

static void
waytator_window_action_exported(GObject      *source_object,
                                GAsyncResult *result,
                                gpointer      user_data)
{
  WaytatorActionJob *job = user_data;
  g_autoptr(GError) error = NULL;
  WaytatorCopyResult *copy_result = g_task_propagate_pointer(G_TASK(result), &error);
  GdkTexture *size_source;

  (void) source_object;

  if (copy_result == NULL) {
    waytator_window_show_error(job->self, error->message);
    g_object_unref(job->self);
    waytator_action_job_free(job);
    return;
  }

  //the size of the image that was exported
  size_source = copy_result->texture != NULL ? copy_result->texture : job->self->texture;
  waytator_actions_run(job->action,
                       copy_result->bytes,
                       size_source != NULL ? gdk_texture_get_width(size_source) : 0,
                       size_source != NULL ? gdk_texture_get_height(size_source) : 0,
                       G_APPLICATION(gtk_window_get_application(GTK_WINDOW(job->self))),
                       waytator_window_action_done,
                       job);
  waytator_copy_result_free(copy_result);
}

static void
waytator_window_run_action(WaytatorWindow       *self,
                           const WaytatorAction *action)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GTask) task = NULL;
  WaytatorExportRequest *request;
  WaytatorActionJob *job;

  if (self->texture == NULL || gtk_window_get_application(GTK_WINDOW(self)) == NULL)
    return;

  request = waytator_export_request_new(self->texture,
                                        waytator_window_strokes(self),
                                        WAYTATOR_EXPORT_COPY,
                                        NULL,
                                        "png",
                                        waytator_stroke_copy,
                                        (GDestroyNotify) waytator_stroke_free,
                                        self->allow_highlighter_overlap,
                                        waytator_stroke_render,
                                        &error);
  if (request == NULL) {
    waytator_window_show_error(self, error->message);
    return;
  }

  job = g_new0(WaytatorActionJob, 1);
  job->self = g_object_ref(self);
  job->action = waytator_action_copy(action);
  task = g_task_new(self, NULL, waytator_window_action_exported, job);
  g_task_set_task_data(task, request, (GDestroyNotify) waytator_export_request_free);
  g_task_run_in_thread(task, waytator_export_run_task);
}

static void
waytator_window_action_button_clicked(GtkButton *button,
                                      gpointer   user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  const WaytatorAction *action = g_object_get_data(G_OBJECT(button), "waytator-action");

  gtk_menu_button_popdown(self->actions_button);
  waytator_window_run_action(self, action);
}

//actions that share an icon, or all show the default one, are told apart by a number beside it, counted in the order
//they are listed in. an icon that only one action has gets none. 0 is no number
static guint
waytator_window_action_icon_number(GPtrArray *actions,
                                   guint      index)
{
  const WaytatorAction *action = g_ptr_array_index(actions, index);
  guint number = 0;
  gboolean shared = FALSE;

  for (guint i = 0; i < actions->len; i++) {
    const WaytatorAction *other = g_ptr_array_index(actions, i);

    if (g_strcmp0(other->icon_path, action->icon_path) != 0)
      continue;

    if (i < index)
      number++;
    if (i != index)
      shared = TRUE;
  }

  return shared ? number + 1 : 0;
}

static GtkWidget *
waytator_window_new_action_button(WaytatorWindow *self,
                                  WaytatorAction *action,
                                  GtkSizeGroup   *sizes,
                                  guint           number)
{
  GtkWidget *button = gtk_button_new();
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *icon_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
  GtkWidget *image;
  g_autofree char *tooltip = NULL;

  if (action->icon_path != NULL) {
    g_autoptr(GFile) file = g_file_new_for_path(action->icon_path);
    g_autoptr(GtkIconPaintable) icon = gtk_icon_paintable_new_for_file(file, 16, 1);

    image = gtk_image_new_from_paintable(GDK_PAINTABLE(icon));
  } else {
    image = gtk_image_new_from_icon_name("system-run-symbolic");
  }
  gtk_image_set_pixel_size(GTK_IMAGE(image), 16);
  gtk_box_append(GTK_BOX(icon_row), image);
  if (number > 0) {
    g_autofree char *markup = g_strdup_printf("<span rise=\"-4000\">%u</span>", number);
    GtkWidget *badge = gtk_label_new(NULL);

    gtk_label_set_markup(GTK_LABEL(badge), markup);
    gtk_widget_add_css_class(badge, "caption-heading");
    gtk_widget_set_valign(badge, GTK_ALIGN_END);
    gtk_widget_set_margin_top(badge, 6);
    gtk_box_append(GTK_BOX(icon_row), badge);
  }
  gtk_widget_set_halign(icon_row, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(box), icon_row);

  //every button shows a caption and has the same size, with or without a keybind
  {
    guint keyval = 0;
    GdkModifierType modifiers = 0;
    g_autofree char *label = NULL;
    GtkWidget *hint;

    if (action->keybind != NULL && gtk_accelerator_parse(action->keybind, &keyval, &modifiers) && keyval != 0)
      label = gtk_accelerator_get_label(gdk_keyval_to_upper(keyval), modifiers);

    hint = gtk_label_new(label != NULL ? label : "No shortcut");
    gtk_label_set_width_chars(GTK_LABEL(hint), 10);
    gtk_label_set_max_width_chars(GTK_LABEL(hint), 10);
    gtk_label_set_ellipsize(GTK_LABEL(hint), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(hint, "caption");
    gtk_widget_add_css_class(hint, "dim-label");
    if (label == NULL)
      gtk_widget_set_opacity(hint, 0.6);
    gtk_box_append(GTK_BOX(box), hint);
    tooltip = g_strdup_printf("%s (%s)", action->label, label != NULL ? label : "no shortcut");
  }

  gtk_button_set_child(GTK_BUTTON(button), box);
  gtk_widget_set_tooltip_text(button, tooltip);
  gtk_widget_set_name(button, action->name);
  gtk_widget_set_size_request(button, WAYTATOR_ACTION_BUTTON_WIDTH, WAYTATOR_ACTION_BUTTON_HEIGHT);
  gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
  //every button is as big as the biggest one, with or without a keybind
  gtk_size_group_add_widget(sizes, button);
  gtk_widget_add_css_class(button, "flat");
  g_object_set_data(G_OBJECT(button), "waytator-action", action);
  g_signal_connect(button, "clicked", G_CALLBACK(waytator_window_action_button_clicked), self);
  return button;
}

static GtkScrolledWindow *
waytator_window_actions_scroller(WaytatorWindow *self)
{
  GtkPopover *popover = gtk_menu_button_get_popover(self->actions_button);
  GtkWidget *scroller = popover != NULL ? gtk_popover_get_child(popover) : NULL;

  return scroller != NULL ? GTK_SCROLLED_WINDOW(scroller) : NULL;
}

static int
waytator_window_actions_extent(guint rows,
                               int   cell)
{
  return (int) rows * cell - (rows > 0 ? WAYTATOR_ACTIONS_SPACING : 0) + 2 * WAYTATOR_ACTIONS_PADDING;
}

//the container takes the room its buttons need, in rows of at most WAYTATOR_ACTIONS_MAX_COLUMNS, with at most
//WAYTATOR_ACTIONS_MAX_ROWS of them in view and a vertical scrollbar for the rest, which is only there when there are
//more rows than that. a window that is not tall enough for those rows gets one row in view. when the container runs out of the window it is moved sideways until it is inside.
//when it still does not fit, it loses a column, and another one for every bit the window gets smaller, down to
//WAYTATOR_ACTIONS_MIN_COLUMNS, so one row always has at least 3 buttons. nothing but the size and the offset of the
//popover change, so this is cheap to call again and again
static void
waytator_window_size_actions(WaytatorWindow *self)
{
  GtkPopover *popover = gtk_menu_button_get_popover(self->actions_button);
  GtkScrolledWindow *scroller = waytator_window_actions_scroller(self);
  GtkWidget *viewport = scroller != NULL ? gtk_scrolled_window_get_child(scroller) : NULL;
  GtkWidget *flow = viewport != NULL ? gtk_viewport_get_child(GTK_VIEWPORT(viewport)) : NULL;
  const guint count = self->actions != NULL ? self->actions->len : 0;
  const int window_width = gtk_widget_get_width(GTK_WIDGET(self));
  const int window_height = gtk_widget_get_height(GTK_WIDGET(self));
  const int cell_width = WAYTATOR_ACTION_BUTTON_WIDTH + WAYTATOR_ACTIONS_SPACING;
  const int cell_height = WAYTATOR_ACTION_BUTTON_HEIGHT + WAYTATOR_ACTIONS_SPACING;
  const guint min_columns = MIN(count, (guint) WAYTATOR_ACTIONS_MIN_COLUMNS);
  graphene_rect_t bounds;
  int scrollbar = 0;
  int chrome = 0;
  int available_height;
  int content_width = 0;
  int height = 0;
  gboolean scrolls = FALSE;
  int popover_width;
  int left;
  int offset;
  guint columns;

  if (popover == NULL || flow == NULL || count == 0 || window_width <= 0 || window_height <= 0)
    return;

  //the room is what is left of the window under the button
  if (!gtk_widget_compute_bounds(GTK_WIDGET(self->actions_button), GTK_WIDGET(self), &bounds))
    graphene_rect_init(&bounds, 0, 0, 0, 0);
  available_height = window_height - (int) (bounds.origin.y + bounds.size.height) - WAYTATOR_ACTIONS_BOTTOM_GAP;

  //what the popover has around its scrolled window (its padding and border)
  {
    int popover_natural = 0;
    int scroller_natural = 0;

    gtk_widget_measure(GTK_WIDGET(popover), GTK_ORIENTATION_HORIZONTAL, -1, NULL, &popover_natural, NULL, NULL);
    gtk_widget_measure(GTK_WIDGET(scroller), GTK_ORIENTATION_HORIZONTAL, -1, NULL, &scroller_natural, NULL, NULL);
    chrome = MAX(popover_natural - scroller_natural, 0);
  }
  gtk_widget_measure(gtk_scrolled_window_get_vscrollbar(scroller), GTK_ORIENTATION_HORIZONTAL, -1, &scrollbar, NULL, NULL, NULL);

  //every column count from the widest down, the first that fits the window (moving it sideways is free) is taken
  for (columns = MIN(count, (guint) WAYTATOR_ACTIONS_MAX_COLUMNS); columns >= min_columns; columns--) {
    const guint rows = (count + columns - 1) / columns;
    const int full_height = waytator_window_actions_extent(rows, cell_height);
    const int tall_height = waytator_window_actions_extent(WAYTATOR_ACTIONS_MAX_ROWS, cell_height);

    //this many rows or fewer are all shown, the height of the window does not take any of them away. more rows than
    //that are scrolled, whole rows only: two when the window has the height for them, else one
    if (rows <= (guint) WAYTATOR_ACTIONS_MAX_ROWS)
      height = full_height;
    else
      height = tall_height <= available_height ? tall_height : waytator_window_actions_extent(1, cell_height);
    scrolls = height < full_height;
    //a scrollbar needs room beside the buttons
    content_width = (int) columns * cell_width - WAYTATOR_ACTIONS_SPACING + 2 * WAYTATOR_ACTIONS_PADDING
                  + (scrolls ? scrollbar : 0);
    if (content_width + chrome <= window_width - 2 * WAYTATOR_ACTIONS_SIDE_GAP || columns == min_columns)
      break;
  }

  gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), columns);
  gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), columns);
  //the scrollbar is only there when there are rows to scroll to
  gtk_scrolled_window_set_policy(scroller, GTK_POLICY_NEVER, scrolls ? GTK_POLICY_ALWAYS : GTK_POLICY_NEVER);
  gtk_scrolled_window_set_min_content_width(scroller, content_width);
  gtk_scrolled_window_set_min_content_height(scroller, height);

  //the popover sits centered under the button, a part of it that is outside the window moves it back in
  popover_width = content_width + chrome;
  left = (int) (bounds.origin.x + bounds.size.width / 2) - popover_width / 2;
  offset = 0;
  if (left + popover_width > window_width - WAYTATOR_ACTIONS_SIDE_GAP)
    offset = window_width - WAYTATOR_ACTIONS_SIDE_GAP - (left + popover_width);
  //too far left is the stronger rule, the left of the buttons is the part that is never cut off
  if (left + offset < WAYTATOR_ACTIONS_SIDE_GAP)
    offset = WAYTATOR_ACTIONS_SIDE_GAP - left;
  gtk_popover_set_offset(popover, offset, 0);
}

static gboolean
waytator_window_actions_tick(GtkWidget     *widget,
                             GdkFrameClock *clock,
                             gpointer       user_data)
{
  (void) widget;
  (void) clock;
  //the window may be resized while the popover is open
  waytator_window_size_actions(WAYTATOR_WINDOW(user_data));
  return G_SOURCE_CONTINUE;
}

static void
waytator_window_actions_popover_map(GtkWidget *popover,
                                    gpointer   user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) popover;
  if (self->actions_tick_id == 0)
    self->actions_tick_id = gtk_widget_add_tick_callback(GTK_WIDGET(self), waytator_window_actions_tick, self, NULL);
}

static void
waytator_window_actions_popover_unmap(GtkWidget *popover,
                                      gpointer   user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) popover;
  if (self->actions_tick_id != 0) {
    gtk_widget_remove_tick_callback(GTK_WIDGET(self), self->actions_tick_id);
    self->actions_tick_id = 0;
  }
}

static void
waytator_window_rebuild_actions(WaytatorWindow *self)
{
  GtkWidget *popover = gtk_popover_new();
  GtkWidget *flow = gtk_flow_box_new();
  const guint count = self->actions != NULL ? self->actions->len : 0;
  GtkWidget *scroller;
  g_autoptr(GtkSizeGroup) sizes = gtk_size_group_new(GTK_SIZE_GROUP_BOTH);

  gtk_widget_add_css_class(flow, "actions-flow");
  gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
  gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
  gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), WAYTATOR_ACTIONS_SPACING);
  gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), WAYTATOR_ACTIONS_SPACING);
  gtk_widget_set_halign(flow, GTK_ALIGN_START);
  gtk_widget_set_valign(flow, GTK_ALIGN_START);
  gtk_widget_set_margin_start(flow, WAYTATOR_ACTIONS_PADDING);
  gtk_widget_set_margin_end(flow, WAYTATOR_ACTIONS_PADDING);
  gtk_widget_set_margin_top(flow, WAYTATOR_ACTIONS_PADDING);
  gtk_widget_set_margin_bottom(flow, WAYTATOR_ACTIONS_PADDING);

  for (guint i = 0; i < count; i++) {
    GtkWidget *button = waytator_window_new_action_button(self,
                                                           g_ptr_array_index(self->actions, i),
                                                           sizes,
                                                           waytator_window_action_icon_number(self->actions, i));

    gtk_flow_box_append(GTK_FLOW_BOX(flow), button);
    //the button takes the focus, not the cell around it
    gtk_widget_set_focusable(gtk_widget_get_parent(button), FALSE);
  }

  //the buttons wrap by the width of the window, and what does not fit in its height is scrolled
  scroller = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(scroller), FALSE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), flow);
  gtk_popover_set_child(GTK_POPOVER(popover), scroller);
  g_signal_connect(popover, "map", G_CALLBACK(waytator_window_actions_popover_map), self);
  g_signal_connect(popover, "unmap", G_CALLBACK(waytator_window_actions_popover_unmap), self);
  gtk_menu_button_set_popover(self->actions_button, popover);
  waytator_window_size_actions(self);
}

//reads actions.ini again when it changed, so edits show up without restarting
void
waytator_window_refresh_actions(WaytatorWindow *self)
{
  const gint64 stamp = waytator_window_actions_file_stamp();

  if (self->actions != NULL && stamp == self->actions_stamp)
    return;

  self->actions_stamp = stamp;
  g_clear_pointer(&self->actions, g_ptr_array_unref);
  self->actions = waytator_actions_load();

  //a key that is used already, cannot be assigned
  for (guint i = 0; i < self->actions->len; i++) {
    WaytatorAction *action = g_ptr_array_index(self->actions, i);

    if (action->keybind != NULL && waytator_window_actions_key_taken(self, self->actions, i, action->keybind)) {
      g_warning("actions.ini [%s]: keybind %s is invalid or already used, the action has none", action->name, action->keybind);
      g_clear_pointer(&action->keybind, g_free);
    }
  }

  self->actions_generation++;
  waytator_window_rebuild_actions(self);
  waytator_window_queue_chrome_layout(self);
}

static void
waytator_window_create_actions_popover(GtkMenuButton *button,
                                       gpointer       user_data)
{
  (void) button;
  waytator_window_refresh_actions(WAYTATOR_WINDOW(user_data));
  //the window may have been resized since the popover was built
  waytator_window_size_actions(WAYTATOR_WINDOW(user_data));
}

static void
waytator_window_actions_window_active(GObject    *object,
                                      GParamSpec *pspec,
                                      gpointer    user_data)
{
  (void) pspec;
  if (gtk_window_is_active(GTK_WINDOW(object)))
    waytator_window_refresh_actions(WAYTATOR_WINDOW(user_data));
}

static void
waytator_window_run_action_action(GtkWidget  *widget,
                                  const char *action_name,
                                  GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  const char *name = g_variant_get_string(parameter, NULL);

  (void) action_name;
  for (guint i = 0; self->actions != NULL && i < self->actions->len; i++) {
    WaytatorAction *action = g_ptr_array_index(self->actions, i);

    if (g_strcmp0(action->name, name) == 0) {
      waytator_window_run_action(self, action);
      return;
    }
  }
}

void
waytator_window_install_actions_action(GtkWidgetClass *widget_class)
{
  gtk_widget_class_install_action(widget_class, "win.run-action", "s", waytator_window_run_action_action);
}

void
waytator_window_setup_actions(WaytatorWindow *self)
{
  gtk_menu_button_set_create_popup_func(self->actions_button, waytator_window_create_actions_popover, self, NULL);
  g_signal_connect(self, "notify::is-active", G_CALLBACK(waytator_window_actions_window_active), self);
  waytator_window_refresh_actions(self);
}

void
waytator_window_update_actions_button(WaytatorWindow *self)
{
  gtk_widget_set_visible(GTK_WIDGET(self->actions_button),
                         self->actions != NULL && self->actions->len > 0
                         && self->texture != NULL && self->folds.actions);
}

// anything with not enough space to be in bar, goes in main menu
void
waytator_window_append_actions_menu(WaytatorWindow *self,
                                    GMenu          *menu)
{
  g_autoptr(GMenu) section = g_menu_new();

  for (guint i = 0; self->actions != NULL && i < self->actions->len; i++) {
    WaytatorAction *action = g_ptr_array_index(self->actions, i);
    g_autoptr(GMenuItem) item = g_menu_item_new(action->label, NULL);

    g_menu_item_set_action_and_target(item, "win.run-action", "s", action->name);
    g_menu_append_item(section, item);
  }
  g_menu_append_section(menu, "Actions", G_MENU_MODEL(section));
}

gboolean
waytator_window_actions_handle_key(WaytatorWindow *self,
                                   guint           keyval,
                                   GdkModifierType state)
{
  const GdkModifierType mask = gtk_accelerator_get_default_mod_mask();

  if (self->actions == NULL || self->texture == NULL || self->drawing || waytator_window_is_video(self))
    return FALSE;

  for (guint i = 0; i < self->actions->len; i++) {
    WaytatorAction *action = g_ptr_array_index(self->actions, i);
    guint action_keyval;
    GdkModifierType action_modifiers;

    if (action->keybind != NULL
        && gtk_accelerator_parse(action->keybind, &action_keyval, &action_modifiers)
        && gdk_keyval_to_lower(action_keyval) == gdk_keyval_to_lower(keyval)
        && (state & mask) == action_modifiers) {
      waytator_window_run_action(self, action);
      return TRUE;
    }
  }
  return FALSE;
}
