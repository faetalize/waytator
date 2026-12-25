#include "waytator-video-writer.h"

#include "waytator-keys.h"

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
  //every key goes into the shortcut, until a whole one was pressed and all of it let go of
  gboolean listening;
  //the whole one, NULL until there is one
  char *caught;
  //what was written before, for when listening ends without one
  char *before;
  //the keys that went down while listening, by their keycodes
  GArray *held;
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
waytator_video_writer_set_listening(WaytatorVideoWriter *self,
                                    gboolean             listening)
{
  self->listening = listening;
  g_clear_pointer(&self->caught, g_free);
  g_array_set_size(self->held, 0);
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

//every key press is taken from here on, whatever it would do otherwise. nothing in the popover but the popover itself has
//the keyboard meanwhile, or the entry would type them too. again while it listens starts over, and the button for it is
//never insensitive: GTK gives a button that was no clicks until the pointer moves
static void
waytator_video_writer_listen(WaytatorVideoWriter *self)
{
  //half a shortcut is nothing to come back to
  if (!self->listening || self->caught != NULL) {
    g_free(self->before);
    self->before = g_strdup(gtk_editable_get_text(self->entry));
  }
  waytator_video_writer_show(self, "");
  waytator_video_writer_set_listening(self, TRUE);
  gtk_widget_grab_focus(self->content);
}

//without a whole shortcut what was there before comes back
static void
waytator_video_writer_stop_listening(WaytatorVideoWriter *self)
{
  if (!self->listening)
    return;

  if (self->caught == NULL)
    waytator_video_writer_show(self, self->before);
  waytator_video_writer_set_listening(self, FALSE);
}

static void
waytator_video_writer_caught(WaytatorVideoWriter *self)
{
  waytator_video_writer_stop_listening(self);
  gtk_widget_grab_focus(GTK_WIDGET(self->entry));
  //all of it selected would be typed over by the next key
  gtk_editable_set_position(self->entry, -1);
}

static gboolean
waytator_video_writer_find_held(WaytatorVideoWriter *self,
                                guint                keycode,
                                guint               *index)
{
  for (guint i = 0; i < self->held->len; i++) {
    if (g_array_index(self->held, guint, i) == keycode) {
      *index = i;
      return TRUE;
    }
  }
  return FALSE;
}

//what a modifier's own key adds to the state, which an event only has from before it, 0 for any other key
static GdkModifierType
waytator_video_writer_get_modifier(guint keyval)
{
  switch (keyval) {
  case GDK_KEY_Super_L:
  case GDK_KEY_Super_R:
    return GDK_SUPER_MASK;
  case GDK_KEY_Control_L:
  case GDK_KEY_Control_R:
    return GDK_CONTROL_MASK;
  //with Shift down Alt is Meta on many layouts
  case GDK_KEY_Alt_L:
  case GDK_KEY_Alt_R:
  case GDK_KEY_Meta_L:
  case GDK_KEY_Meta_R:
    return GDK_ALT_MASK;
  case GDK_KEY_Shift_L:
  case GDK_KEY_Shift_R:
    return GDK_SHIFT_MASK;
  default:
    return 0;
  }
}

//the modifiers show as they go down and come up, before there is a whole shortcut
static void
waytator_video_writer_show_modifiers(WaytatorVideoWriter *self,
                                     GdkModifierType      state)
{
  static const struct {
    GdkModifierType modifier;
    const char *name;
  } modifiers[] = {
    { GDK_SUPER_MASK, "Super+" }, { GDK_CONTROL_MASK, "Ctrl+" }, { GDK_ALT_MASK, "Alt+" }, { GDK_SHIFT_MASK, "Shift+" },
  };
  g_autoptr(GString) text = g_string_new(NULL);

  for (guint i = 0; i < G_N_ELEMENTS(modifiers); i++) {
    if ((state & modifiers[i].modifier) != 0)
      g_string_append(text, modifiers[i].name);
  }
  waytator_video_writer_show_pressed(self, text->str);
}

static gboolean
waytator_video_writer_listen_pressed(GtkEventControllerKey *controller,
                                     guint                  keyval,
                                     guint                  keycode,
                                     GdkModifierType        state,
                                     gpointer               user_data)
{
  WaytatorVideoWriter *self = user_data;
  GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
  g_autofree GdkKeymapKey *keys = NULL;
  g_autofree guint *keyvals = NULL;
  guint index;
  int n_entries = 0;

  if (!self->listening)
    return FALSE;

  if (!waytator_video_writer_find_held(self, keycode, &index))
    g_array_append_val(self->held, keycode);
  //the first whole one counts, not what is pressed on top of it
  if (self->caught != NULL)
    return TRUE;

  gdk_display_map_keycode(gtk_widget_get_display(self->popover), keycode, &keys, &keyvals, &n_entries);
  self->caught = waytator_keys_from_press(keyval,
                                          state,
                                          event != NULL ? (int) gdk_key_event_get_layout(event) : 0,
                                          keys,
                                          keyvals,
                                          n_entries);
  if (self->caught != NULL)
    waytator_video_writer_show_pressed(self, self->caught);
  else
    waytator_video_writer_show_modifiers(self, state | waytator_video_writer_get_modifier(keyval));
  return TRUE;
}

static void
waytator_video_writer_listen_released(GtkEventControllerKey *controller,
                                      guint                  keyval,
                                      guint                  keycode,
                                      GdkModifierType        state,
                                      gpointer               user_data)
{
  WaytatorVideoWriter *self = user_data;
  guint index;

  (void) controller;

  //one that was down before, like the Enter that began this, comes up without having gone down here
  if (!self->listening || !waytator_video_writer_find_held(self, keycode, &index))
    return;

  g_array_remove_index(self->held, index);
  if (self->caught == NULL)
    waytator_video_writer_show_modifiers(self, state & ~waytator_video_writer_get_modifier(keyval));
  else if (self->held->len == 0)
    waytator_video_writer_caught(self);
}

//the keyboard went to another window, by a key the compositor keeps for itself. whatever was down comes up over there, and
//waiting for it here would go on taking every key
static void
waytator_video_writer_keyboard_left(GtkEventControllerFocus *controller,
                                    gpointer                 user_data)
{
  WaytatorVideoWriter *self = user_data;

  (void) controller;

  if (!self->listening)
    return;

  g_array_set_size(self->held, 0);
  if (self->caught == NULL)
    waytator_video_writer_show_modifiers(self, 0);
}

static void
waytator_video_writer_keyboard_came(GtkEventControllerFocus *controller,
                                    gpointer                 user_data)
{
  WaytatorVideoWriter *self = user_data;

  (void) controller;

  if (self->listening && self->caught != NULL && self->held->len == 0)
    waytator_video_writer_caught(self);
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
  GtkEventController *listen = gtk_event_controller_key_new();
  GtkEventController *keys = gtk_event_controller_key_new();
  GtkEventController *focus = gtk_event_controller_focus_new();
  GtkEventController *keyboard = gtk_event_controller_focus_new();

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

  //on the popover and ahead of everything in it, the window doesn't hear the keys while it is open
  gtk_event_controller_set_propagation_phase(listen, GTK_PHASE_CAPTURE);
  g_signal_connect(listen, "key-pressed", G_CALLBACK(waytator_video_writer_listen_pressed), self);
  g_signal_connect(listen, "key-released", G_CALLBACK(waytator_video_writer_listen_released), self);
  gtk_widget_add_controller(self->popover, listen);
  g_signal_connect(keys, "key-pressed", G_CALLBACK(waytator_video_writer_key_pressed), self);
  gtk_widget_add_controller(self->popover, keys);
  g_signal_connect(keyboard, "leave", G_CALLBACK(waytator_video_writer_keyboard_left), self);
  g_signal_connect(keyboard, "enter", G_CALLBACK(waytator_video_writer_keyboard_came), self);
  gtk_widget_add_controller(self->content, keyboard);
  g_signal_connect(focus, "enter", G_CALLBACK(waytator_video_writer_entry_focused), self);
  gtk_widget_add_controller(GTK_WIDGET(self->entry), focus);
  g_signal_connect(self->entry, "changed", G_CALLBACK(waytator_video_writer_changed), self);
  g_signal_connect(self->entry, "activate", G_CALLBACK(waytator_video_writer_activated), self);
  g_signal_connect(self->listen_button, "clicked", G_CALLBACK(waytator_video_writer_listen_clicked), self);
  g_signal_connect(self->popover, "closed", G_CALLBACK(waytator_video_writer_closed), self);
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
  waytator_video_writer_set_listening(self, FALSE);
  gtk_accessible_update_property(GTK_ACCESSIBLE(self->entry),
                                 GTK_ACCESSIBLE_PROPERTY_LABEL, keys ? "Shortcut" : "Text",
                                 -1);
  //with the button beside it, still no wider than the narrowest window
  gtk_editable_set_width_chars(self->entry, keys ? 21 : 24);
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
    gtk_editable_select_region(self->entry, 0, -1);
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
  self->listening = FALSE;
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
  self->held = g_array_new(FALSE, FALSE, sizeof(guint));
  g_signal_connect(annotate, "writing-changed", G_CALLBACK(waytator_video_writer_writing_changed), self);
  g_signal_connect(annotate, "area-changed", G_CALLBACK(waytator_video_writer_area_changed), self);
  return self;
}

void
waytator_video_writer_free(WaytatorVideoWriter *self)
{
  //the popover gives up the keyboard as it goes
  self->listening = FALSE;
  g_signal_handlers_disconnect_by_data(self->annotate, self);
  if (self->popover != NULL) {
    g_signal_handlers_disconnect_by_data(self->popover, self);
    g_signal_handlers_disconnect_by_data(self->entry, self);
    gtk_widget_unparent(self->popover);
  }
  g_clear_object(&self->annotate);
  g_array_unref(self->held);
  g_free(self->caught);
  g_free(self->before);
  g_free(self);
}
