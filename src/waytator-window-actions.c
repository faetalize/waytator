#include "waytator-window.h"
#include "waytator-window-private.h"
#include "waytator-actions.h"
#include "waytator-export.h"
#include "waytator-stroke.h"

#include <glib/gstdio.h>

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

static GtkWidget *
waytator_window_new_action_button(WaytatorWindow *self,
                                  WaytatorAction *action,
                                  GtkSizeGroup   *sizes)
{
  GtkWidget *button = gtk_button_new();
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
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
  gtk_box_append(GTK_BOX(box), image);

  //every button shows a caption and has the same size, with or without a keybind
  {
    guint keyval = 0;
    GdkModifierType modifiers = 0;
    g_autofree char *label = NULL;
    GtkWidget *hint;

    if (action->keybind != NULL && gtk_accelerator_parse(action->keybind, &keyval, &modifiers) && keyval != 0)
      label = gtk_accelerator_get_label(gdk_keyval_to_upper(keyval), modifiers);

    hint = gtk_label_new(label != NULL ? label : "No shortcut");
    gtk_label_set_width_chars(GTK_LABEL(hint), 12);
    gtk_label_set_max_width_chars(GTK_LABEL(hint), 12);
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
  gtk_widget_set_size_request(button, 96, 56);
  gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
  //every button is as big as the biggest one, with or without a keybind
  gtk_size_group_add_widget(sizes, button);
  gtk_widget_add_css_class(button, "flat");
  g_object_set_data(G_OBJECT(button), "waytator-action", action);
  g_signal_connect(button, "clicked", G_CALLBACK(waytator_window_action_button_clicked), self);
  return button;
}

//the popover is never wider than the window, the rest is scrolled
static void
waytator_window_limit_actions_width(WaytatorWindow *self)
{
  GtkPopover *popover = gtk_menu_button_get_popover(self->actions_button);
  GtkWidget *scroller = popover != NULL ? gtk_popover_get_child(popover) : NULL;
  const int width = gtk_widget_get_width(GTK_WIDGET(self));

  if (scroller != NULL)
    gtk_scrolled_window_set_max_content_width(GTK_SCROLLED_WINDOW(scroller), width > 120 ? width - 48 : 400);
}

static void
waytator_window_rebuild_actions(WaytatorWindow *self)
{
  GtkWidget *popover = gtk_popover_new();
  GtkWidget *rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  const guint count = self->actions != NULL ? self->actions->len : 0;
  const guint first_row = waytator_actions_first_row_size(count);
  GtkWidget *row = NULL;
  GtkWidget *scroller;
  g_autoptr(GtkSizeGroup) sizes = gtk_size_group_new(GTK_SIZE_GROUP_BOTH);

  for (guint i = 0; i < count; i++) {
    if (i == 0 || i == first_row) {
      row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_box_append(GTK_BOX(rows), row);
    }
    gtk_box_append(GTK_BOX(row), waytator_window_new_action_button(self, g_ptr_array_index(self->actions, i), sizes));
  }

  gtk_widget_set_margin_start(rows, 8);
  gtk_widget_set_margin_end(rows, 8);
  gtk_widget_set_margin_top(rows, 8);
  gtk_widget_set_margin_bottom(rows, 8);
  //a long row scrolls sideways instead of running out of the window
  scroller = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroller), TRUE);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), rows);
  gtk_popover_set_child(GTK_POPOVER(popover), scroller);
  gtk_menu_button_set_popover(self->actions_button, popover);
  waytator_window_limit_actions_width(self);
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
  waytator_window_limit_actions_width(WAYTATOR_WINDOW(user_data));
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
