//the shortcuts that go on recordings, in the preferences: a switch, the list, and the dialog one is added and changed in
#include "waytator-window-private.h"

#include <string.h>

#include "waytator-key-catcher.h"
#include "waytator-keys.h"
#include "waytator-shortcut-listener.h"
#include "waytator-shortcut-rules.h"

//how long the typing has to rest before the dialog says what is wrong with it. half a shortcut always has something wrong
#define WAYTATOR_SHORTCUT_COMPLAIN_MS 600

//what the preferences show of the list. it goes with the group, which is in the window
typedef struct {
  WaytatorWindow *window;
  AdwPreferencesGroup *group;
  //the rows of the list, and the one after them that adds to it
  GPtrArray *rows;
  GtkWidget *add_row;
} WaytatorShortcutList;

typedef struct {
  WaytatorShortcutList *list;
  //keeps the list around
  AdwPreferencesGroup *group;
  //the shortcut that is changed as it was, NULL to add one
  char *original;
  AdwDialog *dialog;
  GtkWidget *accept_button;
  AdwEntryRow *keys_row;
  AdwEntryRow *label_row;
  GtkToggleButton *catch_button;
  GtkLabel *hint;
  WaytatorKeyCatcher *catcher;
  //what was written before it listened, for when that ends without a shortcut
  char *before;
  //set while the field is filled, which types nothing
  gboolean filling;
  guint complain_id;
} WaytatorShortcutDialog;

static void waytator_shortcut_list_rebuild(WaytatorShortcutList *list);
static void waytator_shortcut_list_fill_row(GtkWidget  *row,
                                            const char *shortcut);

//the shortcut as it goes in the list, or NULL with what is wrong with it
static char *
waytator_shortcut_dialog_get_text(WaytatorShortcutDialog *self,
                                  GError                **error)
{
  g_autoptr(GArray) keys = waytator_keys_parse(gtk_editable_get_text(GTK_EDITABLE(self->keys_row)));
  g_autofree char *text = waytator_keys_print_with_label(keys, gtk_editable_get_text(GTK_EDITABLE(self->label_row)));
  char **shortcuts = self->list->window->settings.recording_shortcuts;

  if (!waytator_shortcut_listener_check(text != NULL ? text : "", error))
    return NULL;
  if (self->original == NULL && g_strv_length(shortcuts) >= WAYTATOR_SHORTCUT_MAX_SHORTCUTS) {
    g_set_error(error,
                WAYTATOR_SHORTCUT_LISTENER_ERROR,
                WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE,
                "There are %d shortcuts in the list, and no more can be listened for",
                WAYTATOR_SHORTCUT_MAX_SHORTCUTS);
    return NULL;
  }

  for (guint i = 0; shortcuts[i] != NULL; i++) {
    if (g_strcmp0(shortcuts[i], self->original) != 0 && waytator_shortcut_listener_is_same(shortcuts[i], text)) {
      g_set_error_literal(error,
                          WAYTATOR_SHORTCUT_LISTENER_ERROR,
                          WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE,
                          "This shortcut is in the list already");
      return NULL;
    }
  }

  return g_steal_pointer(&text);
}

//the part of the field for the keys that has the keyboard, which is what a screen reader is told about
static GtkAccessible *
waytator_shortcut_dialog_get_field(WaytatorShortcutDialog *self)
{
  return GTK_ACCESSIBLE(gtk_editable_get_delegate(GTK_EDITABLE(self->keys_row)));
}

static void
waytator_shortcut_dialog_show_hint(WaytatorShortcutDialog *self,
                                   const char             *complaint)
{
  const gboolean listening = waytator_key_catcher_is_listening(self->catcher);
  GtkAccessible *field = waytator_shortcut_dialog_get_field(self);

  gtk_label_set_text(self->hint, complaint != NULL ? complaint
                                 : listening       ? "Press the shortcut. If your desktop reacts to it, type it instead"
                                                   : "Type it, such as Super+T, or press Record and then the keys");
  if (complaint != NULL) {
    gtk_widget_add_css_class(GTK_WIDGET(self->hint), "error");
    gtk_widget_remove_css_class(GTK_WIDGET(self->hint), "dim-label");
    gtk_widget_add_css_class(GTK_WIDGET(self->keys_row), "error");
    gtk_accessible_update_state(field, GTK_ACCESSIBLE_STATE_INVALID, GTK_ACCESSIBLE_INVALID_TRUE, -1);
    gtk_accessible_update_relation(field, GTK_ACCESSIBLE_RELATION_ERROR_MESSAGE, self->hint, NULL, -1);
    //it comes while the keyboard stays where it is, and nothing else would have it read
    gtk_accessible_announce(field, complaint, GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
  } else {
    gtk_widget_remove_css_class(GTK_WIDGET(self->hint), "error");
    gtk_widget_add_css_class(GTK_WIDGET(self->hint), "dim-label");
    gtk_widget_remove_css_class(GTK_WIDGET(self->keys_row), "error");
    gtk_accessible_update_state(field, GTK_ACCESSIBLE_STATE_INVALID, GTK_ACCESSIBLE_INVALID_FALSE, -1);
    gtk_accessible_reset_relation(field, GTK_ACCESSIBLE_RELATION_ERROR_MESSAGE);
  }
}

//says what is wrong now, if anything
static void
waytator_shortcut_dialog_complain(WaytatorShortcutDialog *self)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *text = waytator_shortcut_dialog_get_text(self, &error);
  const gboolean empty = strspn(gtk_editable_get_text(GTK_EDITABLE(self->keys_row)), " ")
                      == strlen(gtk_editable_get_text(GTK_EDITABLE(self->keys_row)));

  g_clear_handle_id(&self->complain_id, g_source_remove);
  waytator_shortcut_dialog_show_hint(self, text == NULL && !empty ? error->message : NULL);
}

static gboolean
waytator_shortcut_dialog_rested(gpointer user_data)
{
  WaytatorShortcutDialog *self = user_data;

  self->complain_id = 0;
  waytator_shortcut_dialog_complain(self);
  return G_SOURCE_REMOVE;
}

static void
waytator_shortcut_dialog_changed(GtkEditable            *editable,
                                 WaytatorShortcutDialog *self)
{
  g_autofree char *text = NULL;

  (void) editable;

  if (self->filling)
    return;

  text = waytator_shortcut_dialog_get_text(self, NULL);
  gtk_widget_set_sensitive(self->accept_button, text != NULL);
  g_clear_handle_id(&self->complain_id, g_source_remove);
  if (text != NULL)
    waytator_shortcut_dialog_show_hint(self, NULL);
  else
    self->complain_id = g_timeout_add(WAYTATOR_SHORTCUT_COMPLAIN_MS, waytator_shortcut_dialog_rested, self);
}

static void
waytator_shortcut_dialog_fill(WaytatorShortcutDialog *self,
                              const char             *text)
{
  self->filling = TRUE;
  gtk_editable_set_text(GTK_EDITABLE(self->keys_row), text);
  gtk_editable_set_position(GTK_EDITABLE(self->keys_row), -1);
  self->filling = FALSE;
}

//"Super+T: Open terminal" typed or pasted into the field for the keys fills both, and the typing goes on in the one for the
//label
static void
waytator_shortcut_dialog_keys_changed(GtkEditable            *editable,
                                      WaytatorShortcutDialog *self)
{
  g_autofree char *label = NULL;
  g_autoptr(GArray) keys = NULL;

  if (!self->filling)
    keys = waytator_keys_parse_with_label(gtk_editable_get_text(editable), &label);
  if (label != NULL) {
    g_autofree char *text = waytator_keys_print(keys);

    waytator_shortcut_dialog_fill(self, text);
    gtk_editable_set_text(GTK_EDITABLE(self->label_row), label);
    gtk_widget_grab_focus(GTK_WIDGET(self->label_row));
    //not all of it selected, for the next letter to replace
    gtk_editable_set_position(GTK_EDITABLE(self->label_row), -1);
  }

  waytator_shortcut_dialog_changed(editable, self);
}

//the field shows what it is listening for, and is what it was again afterwards
static void
waytator_shortcut_dialog_show_listening(WaytatorShortcutDialog *self)
{
  const gboolean listening = waytator_key_catcher_is_listening(self->catcher);

  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->keys_row), listening ? "Press a shortcut" : "Shortcut");
  gtk_toggle_button_set_active(self->catch_button, listening);
}

static void
waytator_shortcut_dialog_stop_listening(WaytatorShortcutDialog *self)
{
  if (!waytator_key_catcher_is_listening(self->catcher))
    return;

  waytator_key_catcher_stop(self->catcher);
  waytator_shortcut_dialog_fill(self, self->before);
  waytator_shortcut_dialog_show_listening(self);
  waytator_shortcut_dialog_changed(NULL, self);
  waytator_shortcut_dialog_complain(self);
}

static void
waytator_shortcut_dialog_caught(const char *text,
                                gboolean    done,
                                gpointer    user_data)
{
  WaytatorShortcutDialog *self = user_data;

  waytator_shortcut_dialog_fill(self, text);
  if (!done)
    return;

  waytator_shortcut_dialog_show_listening(self);
  waytator_shortcut_dialog_changed(NULL, self);
  //it is whole, so what is wrong with it is said right away
  waytator_shortcut_dialog_complain(self);
  gtk_widget_grab_focus(GTK_WIDGET(gtk_widget_get_sensitive(self->accept_button) ? self->label_row : self->keys_row));
}

static void
waytator_shortcut_dialog_catch_toggled(GtkToggleButton        *button,
                                       WaytatorShortcutDialog *self)
{
  if (gtk_toggle_button_get_active(button) == waytator_key_catcher_is_listening(self->catcher))
    return;

  if (!gtk_toggle_button_get_active(button)) {
    waytator_shortcut_dialog_stop_listening(self);
    return;
  }

  g_free(self->before);
  self->before = g_strdup(gtk_editable_get_text(GTK_EDITABLE(self->keys_row)));
  g_clear_handle_id(&self->complain_id, g_source_remove);
  waytator_key_catcher_listen(self->catcher);
  waytator_shortcut_dialog_fill(self, "");
  gtk_widget_set_sensitive(self->accept_button, FALSE);
  waytator_shortcut_dialog_show_listening(self);
  waytator_shortcut_dialog_show_hint(self, NULL);
}

//clicking into either field is for typing
static void
waytator_shortcut_dialog_field_focused(GtkEventControllerFocus *controller,
                                       WaytatorShortcutDialog  *self)
{
  (void) controller;

  waytator_shortcut_dialog_stop_listening(self);
}

//puts text in the place of original, or at the end without one, and takes original out without a text. nothing happens when
//original has gone from the list, which another window can have done
static void
waytator_shortcut_list_replace(WaytatorShortcutList *list,
                               const char           *original,
                               const char           *text)
{
  WaytatorSettings *settings = &list->window->settings;
  g_autoptr(GStrvBuilder) builder = g_strv_builder_new();

  for (guint i = 0; settings->recording_shortcuts[i] != NULL; i++) {
    if (g_strcmp0(settings->recording_shortcuts[i], original) != 0)
      g_strv_builder_add(builder, settings->recording_shortcuts[i]);
    else if (text != NULL)
      g_strv_builder_add(builder, text);
  }
  if (original == NULL)
    g_strv_builder_add(builder, text);

  g_strfreev(settings->recording_shortcuts);
  settings->recording_shortcuts = g_strv_builder_end(builder);
  waytator_window_save_preferences(list->window);

  //a changed one keeps its row, which has the keyboard again once the dialog is gone
  for (guint i = 0; original != NULL && text != NULL && i < list->rows->len; i++) {
    GtkWidget *row = g_ptr_array_index(list->rows, i);

    if (g_strcmp0(g_object_get_data(G_OBJECT(row), "shortcut"), original) == 0) {
      waytator_shortcut_list_fill_row(row, text);
      return;
    }
  }
  waytator_shortcut_list_rebuild(list);
}

//what it takes to follow the row that adds while the list above it grows
typedef struct {
  guint n_frames;
  //those of them in a row that had it in view
  guint in_view;
} WaytatorShortcutListFollow;

static gboolean
waytator_shortcut_list_shows_add_row(GtkWidget *add_row,
                                     GtkWidget *viewport)
{
  graphene_rect_t box;

  return gtk_widget_compute_bounds(add_row, viewport, &box)
      && box.origin.y >= 0
      && box.origin.y + box.size.height <= gtk_widget_get_height(viewport);
}

//the row that adds has the keyboard again, further down than it was, and the page scrolls to it. it is where it was for as
//many frames as it takes to lay the longer list out, which on a busy machine are more than one, so it is followed until it
//has been in view for a while
static gboolean
waytator_shortcut_list_show_add_row(GtkWidget     *add_row,
                                    GdkFrameClock *clock,
                                    gpointer       user_data)
{
  WaytatorShortcutListFollow *follow = user_data;
  GtkWidget *viewport = gtk_widget_get_ancestor(add_row, GTK_TYPE_VIEWPORT);

  (void) clock;

  //about a second, or whoever scrolls the page themselves would be held back. in frames, since one can take that long on a
  //machine that is busy enough
  if (viewport == NULL || ++follow->n_frames > 60)
    return G_SOURCE_REMOVE;

  if (waytator_shortcut_list_shows_add_row(add_row, viewport))
    return ++follow->in_view < 10 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;

  follow->in_view = 0;
  gtk_viewport_scroll_to(GTK_VIEWPORT(viewport), add_row, NULL);
  return G_SOURCE_CONTINUE;
}

static void
waytator_shortcut_dialog_accept(WaytatorShortcutDialog *self)
{
  g_autofree char *text = waytator_shortcut_dialog_get_text(self, NULL);

  if (text == NULL)
    return;

  waytator_shortcut_list_replace(self->list, self->original, text);
  //it waits for the page by itself, should that not have been drawn yet
  if (self->original == NULL)
    gtk_widget_add_tick_callback(self->list->add_row,
                                 waytator_shortcut_list_show_add_row,
                                 g_new0(WaytatorShortcutListFollow, 1),
                                 g_free);
  adw_dialog_close(self->dialog);
}

static void
waytator_shortcut_dialog_free(gpointer data)
{
  WaytatorShortcutDialog *self = data;

  g_clear_handle_id(&self->complain_id, g_source_remove);
  g_object_unref(self->group);
  g_free(self->original);
  g_free(self->before);
  g_free(self);
}

static GtkEventController *
waytator_shortcut_dialog_watch_field(WaytatorShortcutDialog *self)
{
  GtkEventController *controller = gtk_event_controller_focus_new();

  g_signal_connect(controller, "enter", G_CALLBACK(waytator_shortcut_dialog_field_focused), self);
  return controller;
}

//original is the shortcut to change, or NULL to add one
static void
waytator_shortcut_dialog_open(WaytatorShortcutList *list,
                              const char           *original)
{
  WaytatorShortcutDialog *self = g_new0(WaytatorShortcutDialog, 1);
  GtkWidget *view = adw_toolbar_view_new();
  GtkWidget *header = adw_header_bar_new();
  GtkWidget *cancel_button = gtk_button_new_with_mnemonic("_Cancel");
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  GtkWidget *group = adw_preferences_group_new();

  self->list = list;
  self->group = g_object_ref(list->group);
  self->original = g_strdup(original);
  self->dialog = adw_dialog_new();
  self->accept_button = gtk_button_new_with_mnemonic(original != NULL ? "_Save" : "_Add");
  self->keys_row = ADW_ENTRY_ROW(adw_entry_row_new());
  self->label_row = ADW_ENTRY_ROW(adw_entry_row_new());
  self->catch_button = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("Record"));
  self->hint = GTK_LABEL(gtk_label_new(NULL));
  g_object_set_data_full(G_OBJECT(self->dialog), "shortcut-dialog", self, waytator_shortcut_dialog_free);

  gtk_widget_add_css_class(self->accept_button, "suggested-action");
  gtk_widget_set_sensitive(self->accept_button, FALSE);
  adw_header_bar_set_show_start_title_buttons(ADW_HEADER_BAR(header), FALSE);
  adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(header), FALSE);
  adw_header_bar_pack_start(ADW_HEADER_BAR(header), cancel_button);
  adw_header_bar_pack_end(ADW_HEADER_BAR(header), self->accept_button);

  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->label_row), "Label (optional)");
  adw_entry_row_set_activates_default(self->keys_row, TRUE);
  adw_entry_row_set_activates_default(self->label_row, TRUE);
  gtk_widget_set_valign(GTK_WIDGET(self->catch_button), GTK_ALIGN_CENTER);
  gtk_widget_add_css_class(GTK_WIDGET(self->catch_button), "record-shortcut");
  adw_entry_row_add_suffix(self->keys_row, GTK_WIDGET(self->catch_button));
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), GTK_WIDGET(self->keys_row));
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), GTK_WIDGET(self->label_row));

  //two lines all along, or the dialog would grow and shrink with what it says
  gtk_label_set_wrap(self->hint, TRUE);
  gtk_label_set_xalign(self->hint, 0.0f);
  gtk_label_set_yalign(self->hint, 0.0f);
  gtk_widget_add_css_class(GTK_WIDGET(self->hint), "caption");
  gtk_accessible_update_relation(waytator_shortcut_dialog_get_field(self),
                                 GTK_ACCESSIBLE_RELATION_DESCRIBED_BY, self->hint, NULL,
                                 -1);
  gtk_widget_set_size_request(GTK_WIDGET(self->hint), -1, 34);
  gtk_widget_set_margin_start(GTK_WIDGET(self->hint), 12);
  gtk_widget_set_margin_end(GTK_WIDGET(self->hint), 12);

  gtk_widget_set_margin_top(box, 12);
  gtk_widget_set_margin_bottom(box, 12);
  gtk_widget_set_margin_start(box, 12);
  gtk_widget_set_margin_end(box, 12);
  gtk_box_append(GTK_BOX(box), group);
  gtk_box_append(GTK_BOX(box), GTK_WIDGET(self->hint));
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), box);

  adw_dialog_set_title(self->dialog, original != NULL ? "Change Shortcut" : "Add Shortcut");
  adw_dialog_set_content_width(self->dialog, 360);
  adw_dialog_set_child(self->dialog, view);
  adw_dialog_set_default_widget(self->dialog, self->accept_button);
  adw_dialog_set_focus(self->dialog, GTK_WIDGET(self->keys_row));
  self->catcher = waytator_key_catcher_new(GTK_WIDGET(self->dialog),
                                           GTK_WIDGET(self->catch_button),
                                           waytator_shortcut_dialog_caught,
                                           self);

  if (original != NULL) {
    g_autofree char *label = NULL;
    g_autoptr(GArray) keys = waytator_keys_parse_with_label(original, &label);
    g_autofree char *text = waytator_keys_print(keys);

    waytator_shortcut_dialog_fill(self, text != NULL ? text : "");
    gtk_editable_set_text(GTK_EDITABLE(self->label_row), label != NULL ? label : "");
  }
  waytator_shortcut_dialog_show_listening(self);
  waytator_shortcut_dialog_changed(NULL, self);
  waytator_shortcut_dialog_complain(self);

  g_signal_connect_swapped(cancel_button, "clicked", G_CALLBACK(adw_dialog_close), self->dialog);
  g_signal_connect_swapped(self->accept_button, "clicked", G_CALLBACK(waytator_shortcut_dialog_accept), self);
  g_signal_connect(self->catch_button, "toggled", G_CALLBACK(waytator_shortcut_dialog_catch_toggled), self);
  g_signal_connect(self->keys_row, "changed", G_CALLBACK(waytator_shortcut_dialog_keys_changed), self);
  g_signal_connect(self->label_row, "changed", G_CALLBACK(waytator_shortcut_dialog_changed), self);
  gtk_widget_add_controller(GTK_WIDGET(gtk_editable_get_delegate(GTK_EDITABLE(self->keys_row))),
                            waytator_shortcut_dialog_watch_field(self));
  gtk_widget_add_controller(GTK_WIDGET(gtk_editable_get_delegate(GTK_EDITABLE(self->label_row))),
                            waytator_shortcut_dialog_watch_field(self));
  adw_dialog_present(self->dialog, GTK_WIDGET(list->group));
}

static void
waytator_shortcut_list_edit(GtkWidget            *button,
                            WaytatorShortcutList *list)
{
  GtkWidget *row = gtk_widget_get_ancestor(button, ADW_TYPE_ACTION_ROW);

  waytator_shortcut_dialog_open(list, g_object_get_data(G_OBJECT(row), "shortcut"));
}

static void
waytator_shortcut_list_remove(GtkWidget            *button,
                              WaytatorShortcutList *list)
{
  GtkWidget *row = gtk_widget_get_ancestor(button, ADW_TYPE_ACTION_ROW);
  //both go with the row
  g_autofree char *shortcut = g_strdup(g_object_get_data(G_OBJECT(row), "shortcut"));
  guint index = 0;

  g_ptr_array_find(list->rows, row, &index);
  waytator_shortcut_list_replace(list, shortcut, NULL);

  //on to the one that moved up, or the page would jump to its top
  if (index < list->rows->len)
    gtk_widget_grab_focus(g_object_get_data(G_OBJECT(g_ptr_array_index(list->rows, index)), "remove-button"));
  else
    gtk_widget_grab_focus(list->add_row);
}

static GtkWidget *
waytator_shortcut_list_add_button(WaytatorShortcutList *list,
                                  GtkWidget            *row,
                                  const char           *icon_name,
                                  const char           *tooltip,
                                  GCallback             clicked)
{
  GtkWidget *button = gtk_button_new_from_icon_name(icon_name);

  gtk_widget_add_css_class(button, "flat");
  gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
  gtk_widget_set_tooltip_text(button, tooltip);
  g_signal_connect(button, "clicked", clicked, list);
  adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
  return button;
}

//there is one of these in every row, which a screen reader reads without the rest of it
static void
waytator_shortcut_list_name_button(GtkWidget  *button,
                                   const char *title)
{
  g_autofree char *name = g_strdup_printf("%s %s", gtk_widget_get_tooltip_text(button), title);

  gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
}

//what it does with its keys under it, or only the keys
static void
waytator_shortcut_list_fill_row(GtkWidget  *row,
                                const char *shortcut)
{
  g_autofree char *label = NULL;
  g_autoptr(GArray) keys = waytator_keys_parse_with_label(shortcut, &label);
  g_autofree char *text = waytator_keys_print(keys);
  const char *title = label != NULL ? label : text != NULL ? text : shortcut;

  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
  adw_action_row_set_subtitle(ADW_ACTION_ROW(row), label != NULL && text != NULL ? text : "");
  g_object_set_data_full(G_OBJECT(row), "shortcut", g_strdup(shortcut), g_free);
  waytator_shortcut_list_name_button(g_object_get_data(G_OBJECT(row), "change-button"), title);
  waytator_shortcut_list_name_button(g_object_get_data(G_OBJECT(row), "remove-button"), title);
}

static GtkWidget *
waytator_shortcut_list_new_row(WaytatorShortcutList *list,
                               const char           *shortcut)
{
  GtkWidget *row = adw_action_row_new();

  //a label is anybody's text, and an & in it is no markup
  adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
  g_object_set_data(G_OBJECT(row), "change-button",
                    waytator_shortcut_list_add_button(list, row, "waytator-pencil-symbolic", "Change",
                                                      G_CALLBACK(waytator_shortcut_list_edit)));
  g_object_set_data(G_OBJECT(row), "remove-button",
                    waytator_shortcut_list_add_button(list, row, "user-trash-symbolic", "Remove",
                                                      G_CALLBACK(waytator_shortcut_list_remove)));
  waytator_shortcut_list_fill_row(row, shortcut);
  return row;
}

static void
waytator_shortcut_list_rebuild(WaytatorShortcutList *list)
{
  char **shortcuts = list->window->settings.recording_shortcuts;
  //the group itself only adds at the end, and the row that is there would lose the keyboard if it was taken out
  GtkListBox *box = GTK_LIST_BOX(gtk_widget_get_ancestor(list->add_row, GTK_TYPE_LIST_BOX));

  for (guint i = 0; i < list->rows->len; i++)
    adw_preferences_group_remove(list->group, g_ptr_array_index(list->rows, i));
  g_ptr_array_set_size(list->rows, 0);

  for (guint i = 0; shortcuts[i] != NULL; i++) {
    GtkWidget *row = waytator_shortcut_list_new_row(list, shortcuts[i]);

    g_ptr_array_add(list->rows, row);
    gtk_list_box_insert(box, row, gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(list->add_row)));
  }
}

static void
waytator_shortcut_list_add(AdwButtonRow         *row,
                           WaytatorShortcutList *list)
{
  (void) row;

  waytator_shortcut_dialog_open(list, NULL);
}

static void
waytator_shortcut_list_show_changed(AdwSwitchRow         *row,
                                    GParamSpec           *pspec,
                                    WaytatorShortcutList *list)
{
  (void) pspec;

  list->window->settings.recording_show_shortcuts = adw_switch_row_get_active(row);
  waytator_window_save_preferences(list->window);
}

static void
waytator_shortcut_list_free(gpointer data)
{
  WaytatorShortcutList *list = data;

  g_ptr_array_unref(list->rows);
  g_free(list);
}

AdwPreferencesGroup *
waytator_window_new_recorded_shortcuts_group(WaytatorWindow *self)
{
  WaytatorShortcutList *list = g_new0(WaytatorShortcutList, 1);
  AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
  GtkWidget *show_row = adw_switch_row_new();

  list->window = self;
  list->group = group;
  list->rows = g_ptr_array_new();
  list->add_row = adw_button_row_new();
  g_object_set_data_full(G_OBJECT(group), "shortcut-list", list, waytator_shortcut_list_free);

  //not to be taken for the page of the shortcuts of waytator itself
  adw_preferences_group_set_title(group, "Shortcuts on the video");
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(show_row), "Show shortcuts");
  adw_action_row_set_subtitle(ADW_ACTION_ROW(show_row),
                              "Puts the shortcuts below on the video when you press them. Asks for your password when a "
                              "recording starts");
  adw_switch_row_set_active(ADW_SWITCH_ROW(show_row), self->settings.recording_show_shortcuts);
  g_signal_connect(show_row, "notify::active", G_CALLBACK(waytator_shortcut_list_show_changed), list);
  adw_preferences_group_add(group, show_row);

  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(list->add_row), "Add shortcut");
  adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(list->add_row), "list-add-symbolic");
  g_signal_connect(list->add_row, "activated", G_CALLBACK(waytator_shortcut_list_add), list);
  adw_preferences_group_add(group, list->add_row);
  waytator_shortcut_list_rebuild(list);
  return group;
}
