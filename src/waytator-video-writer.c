#include "waytator-video-writer.h"

#include "waytator-key-catcher.h"
#include "waytator-keys.h"

//as wide as the view has to be for the popover to have room for a whole label
#define WAYTATOR_VIDEO_WRITER_ROOMY 560

struct _WaytatorVideoWriter {
  WaytatorVideoAnnotate *annotate;
  GtkWidget *view;

  //made the first time something is written
  GtkWidget *popover;
  GtkWidget *content;
  GtkEditable *entry;
  //what only a shortcut needs
  GtkWidget *listen_button;
  GtkStack *hints;

  //set while the entry is filled, which types nothing
  gboolean filling;
  //made with the popover, and goes with it
  WaytatorKeyCatcher *catcher;
  //what was written before it listened, for when that ends without a shortcut
  char *before;
};

static gboolean
waytator_video_writer_is_writing_keys(WaytatorVideoWriter *self)
{
  WaytatorTool tool;

  return waytator_video_annotate_get_writing(self->annotate, &tool, NULL, NULL) && tool == WAYTATOR_TOOL_KEYS;
}

static void
waytator_video_writer_fill(WaytatorVideoWriter *self,
                           const char          *text)
{
  self->filling = TRUE;
  gtk_editable_set_text(self->entry, text);
  gtk_editable_set_position(self->entry, -1);
  self->filling = FALSE;
}

static void
waytator_video_writer_show(WaytatorVideoWriter *self,
                           const char          *text)
{
  waytator_video_writer_fill(self, text);
  waytator_video_annotate_set_text(self->annotate, text);
}

static void
waytator_video_writer_show_listening(WaytatorVideoWriter *self)
{
  const gboolean listening = waytator_key_catcher_is_listening(self->catcher);

  gtk_entry_set_placeholder_text(GTK_ENTRY(self->entry), listening ? "Press a shortcut" : NULL);
  gtk_stack_set_visible_child_name(self->hints, listening ? "listening" : "typing");
}

//a shortcut being pressed, with the label the one before it had: whoever corrects the keys still says the same about them
static void
waytator_video_writer_show_pressed(WaytatorVideoWriter *self,
                                   const char          *shortcut)
{
  g_autofree char *label = NULL;
  g_autofree char *text = NULL;
  g_autoptr(GArray) before = waytator_keys_parse_with_label(self->before, &label);
  g_autoptr(GArray) keys = waytator_keys_parse(shortcut);

  if (label != NULL)
    text = waytator_keys_print_with_label(keys, label);
  waytator_video_writer_show(self, text != NULL ? text : shortcut);
}

static void
waytator_video_writer_caught(const char *text,
                             gboolean    done,
                             gpointer    user_data)
{
  WaytatorVideoWriter *self = user_data;

  waytator_video_writer_show_pressed(self, text);
  if (!done)
    return;

  waytator_video_writer_show_listening(self);
  gtk_widget_grab_focus(GTK_WIDGET(self->entry));
  //all of it selected would be typed over by the next key
  gtk_editable_set_position(self->entry, -1);
}

//every key press is taken from here on, whatever it would do otherwise. again while it listens starts over, and the button
//for it is never insensitive: GTK gives a button that was no clicks until the pointer moves
static void
waytator_video_writer_listen(WaytatorVideoWriter *self)
{
  //half a shortcut is nothing to come back to
  if (!waytator_key_catcher_is_listening(self->catcher) || waytator_key_catcher_has_caught(self->catcher)) {
    g_free(self->before);
    self->before = g_strdup(gtk_editable_get_text(self->entry));
  }
  waytator_video_writer_show(self, "");
  waytator_key_catcher_listen(self->catcher);
  waytator_video_writer_show_listening(self);
}

//without a whole shortcut what was there before comes back
static void
waytator_video_writer_stop_listening(WaytatorVideoWriter *self)
{
  if (!waytator_key_catcher_is_listening(self->catcher))
    return;

  if (!waytator_key_catcher_has_caught(self->catcher))
    waytator_video_writer_show(self, self->before);
  waytator_key_catcher_stop(self->catcher);
  waytator_video_writer_show_listening(self);
}

//after the entry had its turn, whose input method may have an Escape of its own
static gboolean
waytator_video_writer_key_pressed(GtkEventControllerKey *controller,
                                  guint                  keyval,
                                  guint                  keycode,
                                  GdkModifierType        state,
                                  gpointer               user_data)
{
  WaytatorVideoWriter *self = user_data;

  (void) controller;
  (void) keycode;

  if (keyval != GDK_KEY_Escape || (state & gtk_accelerator_get_default_mod_mask()) != 0)
    return FALSE;

  waytator_video_annotate_finish_writing(self->annotate, FALSE);
  return TRUE;
}

static void
waytator_video_writer_changed(GtkEditable *entry,
                              gpointer     user_data)
{
  WaytatorVideoWriter *self = user_data;

  if (!self->filling)
    waytator_video_annotate_set_text(self->annotate, gtk_editable_get_text(entry));
}

static void
waytator_video_writer_activated(GtkEntry *entry,
                                gpointer  user_data)
{
  WaytatorVideoWriter *self = user_data;

  (void) entry;

  waytator_video_annotate_finish_writing(self->annotate, TRUE);
}

static void
waytator_video_writer_entry_focused(GtkEventControllerFocus *controller,
                                    gpointer                 user_data)
{
  (void) controller;

  waytator_video_writer_stop_listening(user_data);
}

static void
waytator_video_writer_listen_clicked(GtkButton *button,
                                     gpointer   user_data)
{
  (void) button;

  waytator_video_writer_listen(user_data);
}

//a click beside it, or anything else that isn't Escape
static void
waytator_video_writer_closed(GtkPopover *popover,
                             gpointer    user_data)
{
  WaytatorVideoWriter *self = user_data;

  (void) popover;

  waytator_video_writer_stop_listening(self);
  waytator_video_annotate_finish_writing(self->annotate, TRUE);
}

//a text grows from its start and a shortcut from its middle, so the popover stays where it opened
static void
waytator_video_writer_point(WaytatorVideoWriter *self)
{
  WaytatorTool tool;
  GdkRectangle area;

  if (!waytator_video_annotate_get_writing(self->annotate, &tool, NULL, &area))
    return;

  if (tool == WAYTATOR_TOOL_TEXT)
    area.width = 1;
  gtk_popover_set_pointing_to(GTK_POPOVER(self->popover), &area);
}

static void
waytator_video_writer_add_hint(WaytatorVideoWriter *self,
                               const char          *name,
                               const char          *text)
{
  GtkWidget *label = gtk_label_new(text);

  gtk_label_set_xalign(GTK_LABEL(label), 0.0);
  gtk_widget_add_css_class(label, "caption");
  gtk_widget_add_css_class(label, "dim-label");
  gtk_widget_set_margin_start(label, 4);
  gtk_widget_set_margin_end(label, 4);
  gtk_stack_add_named(self->hints, label, name);
}

static void
waytator_video_writer_build(WaytatorVideoWriter *self)
{
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkEventController *keys = gtk_event_controller_key_new();
  GtkEventController *focus = gtk_event_controller_focus_new();

  self->popover = gtk_popover_new();
  gtk_popover_set_has_arrow(GTK_POPOVER(self->popover), FALSE);
  self->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_focusable(self->content, TRUE);
  self->entry = GTK_EDITABLE(gtk_entry_new());
  gtk_widget_set_hexpand(GTK_WIDGET(self->entry), TRUE);
  self->listen_button = gtk_button_new_with_label("Record again");
  gtk_widget_set_focus_on_click(self->listen_button, FALSE);
  //as wide as the wider of them all along: GTK closes an open popover that wants another size on Wayland
  self->hints = GTK_STACK(gtk_stack_new());
  waytator_video_writer_add_hint(self, "listening", "Or click above to type one, such as Ctrl+Click");
  waytator_video_writer_add_hint(self, "typing", "A space goes between two pressed one after the other\n"
                                                  "A colon adds a label, as in Super+T: Open terminal");

  gtk_box_append(GTK_BOX(row), GTK_WIDGET(self->entry));
  gtk_box_append(GTK_BOX(row), self->listen_button);
  gtk_box_append(GTK_BOX(self->content), row);
  gtk_box_append(GTK_BOX(self->content), GTK_WIDGET(self->hints));
  gtk_popover_set_child(GTK_POPOVER(self->popover), self->content);
  gtk_widget_set_parent(self->popover, self->view);

  //the window doesn't hear the keys while the popover is open. nothing in it but its content has the keyboard while it
  //listens, or the entry would type them too
  self->catcher = waytator_key_catcher_new(self->popover, self->content, waytator_video_writer_caught, self);
  g_signal_connect(keys, "key-pressed", G_CALLBACK(waytator_video_writer_key_pressed), self);
  gtk_widget_add_controller(self->popover, keys);
  g_signal_connect(focus, "enter", G_CALLBACK(waytator_video_writer_entry_focused), self);
  gtk_widget_add_controller(GTK_WIDGET(self->entry), focus);
  g_signal_connect(self->entry, "changed", G_CALLBACK(waytator_video_writer_changed), self);
  g_signal_connect(self->entry, "activate", G_CALLBACK(waytator_video_writer_activated), self);
  g_signal_connect(self->listen_button, "clicked", G_CALLBACK(waytator_video_writer_listen_clicked), self);
  g_signal_connect(self->popover, "closed", G_CALLBACK(waytator_video_writer_closed), self);
}

//where the label of a shortcut begins, for typing another one without losing the keys. without a label that is the start,
//since the keys are all there is to change
static int
waytator_video_writer_find_label(WaytatorVideoWriter *self)
{
  const char *text = gtk_editable_get_text(self->entry);
  g_autofree char *label = NULL;
  g_autoptr(GArray) keys = waytator_keys_parse_with_label(text, &label);

  if (label == NULL || keys->len == 0 || !g_str_has_suffix(text, label))
    return 0;
  return (int) (g_utf8_strlen(text, -1) - g_utf8_strlen(label, -1));
}

static void
waytator_video_writer_open(WaytatorVideoWriter *self)
{
  const gboolean keys = waytator_video_writer_is_writing_keys(self);
  const char *text;
  GdkRectangle area;

  if (self->popover == NULL)
    waytator_video_writer_build(self);

  waytator_video_annotate_get_writing(self->annotate, NULL, &text, &area);
  waytator_video_writer_fill(self, text);
  waytator_key_catcher_stop(self->catcher);
  waytator_video_writer_show_listening(self);
  gtk_accessible_update_property(GTK_ACCESSIBLE(self->entry),
                                 GTK_ACCESSIBLE_PROPERTY_LABEL, keys ? "Shortcut" : "Text",
                                 -1);
  //with the button beside it no wider than the narrowest window, and otherwise with room for a label
  gtk_editable_set_width_chars(self->entry, gtk_widget_get_width(self->view) >= WAYTATOR_VIDEO_WRITER_ROOMY ? 36 : keys ? 21 : 24);
  gtk_widget_set_visible(self->listen_button, keys);
  gtk_widget_set_visible(GTK_WIDGET(self->hints), keys);
  waytator_video_writer_point(self);
  gtk_popover_set_position(GTK_POPOVER(self->popover),
                           area.y + area.height / 2 < gtk_widget_get_height(self->view) / 2 ? GTK_POS_BOTTOM : GTK_POS_TOP);
  gtk_popover_popup(GTK_POPOVER(self->popover));

  //one that says something already is there to be corrected
  if (keys && *gtk_editable_get_text(self->entry) == '\0') {
    waytator_video_writer_listen(self);
  } else {
    gtk_widget_grab_focus(GTK_WIDGET(self->entry));
    gtk_editable_select_region(self->entry, keys ? waytator_video_writer_find_label(self) : 0, -1);
  }
}

static void
waytator_video_writer_writing_changed(WaytatorVideoAnnotate *annotate,
                                      gpointer               user_data)
{
  WaytatorVideoWriter *self = user_data;

  if (waytator_video_annotate_get_writing(annotate, NULL, NULL, NULL)) {
    waytator_video_writer_open(self);
    return;
  }

  if (self->popover == NULL)
    return;
  //what it says is settled, whatever listening would have made of it
  waytator_key_catcher_stop(self->catcher);
  gtk_popover_popdown(GTK_POPOVER(self->popover));
}

static void
waytator_video_writer_area_changed(WaytatorVideoAnnotate *annotate,
                                   gpointer               user_data)
{
  WaytatorVideoWriter *self = user_data;

  (void) annotate;

  if (self->popover != NULL)
    waytator_video_writer_point(self);
}

WaytatorVideoWriter *
waytator_video_writer_new(WaytatorVideoAnnotate *annotate,
                          GtkWidget             *view)
{
  WaytatorVideoWriter *self = g_new0(WaytatorVideoWriter, 1);

  self->annotate = g_object_ref(annotate);
  self->view = view;
  g_signal_connect(annotate, "writing-changed", G_CALLBACK(waytator_video_writer_writing_changed), self);
  g_signal_connect(annotate, "area-changed", G_CALLBACK(waytator_video_writer_area_changed), self);
  return self;
}

void
waytator_video_writer_free(WaytatorVideoWriter *self)
{
  g_signal_handlers_disconnect_by_data(self->annotate, self);
  if (self->popover != NULL) {
    //the popover gives up the keyboard as it goes
    waytator_key_catcher_stop(self->catcher);
    g_signal_handlers_disconnect_by_data(self->popover, self);
    g_signal_handlers_disconnect_by_data(self->entry, self);
    gtk_widget_unparent(self->popover);
  }
  g_clear_object(&self->annotate);
  g_free(self->before);
  g_free(self);
}
