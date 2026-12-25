#include "waytator-key-catcher.h"

#include "waytator-keys.h"

struct _WaytatorKeyCatcher {
  GtkWidget *root;
  GtkWidget *focus;
  WaytatorKeyCatcherFunc func;
  gpointer user_data;
  gboolean listening;
  //the whole one, NULL until there is one
  char *caught;
  //the keys that went down while listening, by their keycodes
  GArray *held;
};

static gboolean
waytator_key_catcher_find_held(WaytatorKeyCatcher *catcher,
                               guint               keycode,
                               guint              *index)
{
  for (guint i = 0; i < catcher->held->len; i++) {
    if (g_array_index(catcher->held, guint, i) == keycode) {
      *index = i;
      return TRUE;
    }
  }
  return FALSE;
}

//what a modifier's own key adds to the state, which an event only has from before it, 0 for any other key
static GdkModifierType
waytator_key_catcher_get_modifier(guint keyval)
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
waytator_key_catcher_show_modifiers(WaytatorKeyCatcher *catcher,
                                    GdkModifierType     state)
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
  catcher->func(text->str, FALSE, catcher->user_data);
}

static void
waytator_key_catcher_finish(WaytatorKeyCatcher *catcher)
{
  g_autofree char *caught = g_steal_pointer(&catcher->caught);

  waytator_key_catcher_stop(catcher);
  catcher->func(caught, TRUE, catcher->user_data);
}

static gboolean
waytator_key_catcher_pressed(GtkEventControllerKey *controller,
                             guint                  keyval,
                             guint                  keycode,
                             GdkModifierType        state,
                             gpointer               user_data)
{
  WaytatorKeyCatcher *catcher = user_data;
  GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
  g_autofree GdkKeymapKey *keys = NULL;
  g_autofree guint *keyvals = NULL;
  guint index;
  int n_entries = 0;

  if (!catcher->listening)
    return FALSE;

  if (!waytator_key_catcher_find_held(catcher, keycode, &index))
    g_array_append_val(catcher->held, keycode);
  //the first whole one counts, not what is pressed on top of it
  if (catcher->caught != NULL)
    return TRUE;

  gdk_display_map_keycode(gtk_widget_get_display(catcher->root), keycode, &keys, &keyvals, &n_entries);
  catcher->caught = waytator_keys_from_press(keyval,
                                             state,
                                             event != NULL ? (int) gdk_key_event_get_layout(event) : 0,
                                             keys,
                                             keyvals,
                                             n_entries);
  if (catcher->caught != NULL)
    catcher->func(catcher->caught, FALSE, catcher->user_data);
  else
    waytator_key_catcher_show_modifiers(catcher, state | waytator_key_catcher_get_modifier(keyval));
  return TRUE;
}

static void
waytator_key_catcher_released(GtkEventControllerKey *controller,
                              guint                  keyval,
                              guint                  keycode,
                              GdkModifierType        state,
                              gpointer               user_data)
{
  WaytatorKeyCatcher *catcher = user_data;
  guint index;

  (void) controller;

  //one that was down before, like the Enter that began this, comes up without having gone down here
  if (!catcher->listening || !waytator_key_catcher_find_held(catcher, keycode, &index))
    return;

  g_array_remove_index(catcher->held, index);
  if (catcher->caught == NULL)
    waytator_key_catcher_show_modifiers(catcher, state & ~waytator_key_catcher_get_modifier(keyval));
  else if (catcher->held->len == 0)
    waytator_key_catcher_finish(catcher);
}

//the keyboard went to another window, by a key the compositor keeps for itself. whatever was down comes up over there, and
//waiting for it here would go on taking every key
static void
waytator_key_catcher_keyboard_left(GtkEventControllerFocus *controller,
                                   gpointer                 user_data)
{
  WaytatorKeyCatcher *catcher = user_data;

  (void) controller;

  if (!catcher->listening)
    return;

  g_array_set_size(catcher->held, 0);
  if (catcher->caught == NULL)
    waytator_key_catcher_show_modifiers(catcher, 0);
}

static void
waytator_key_catcher_keyboard_came(GtkEventControllerFocus *controller,
                                   gpointer                 user_data)
{
  WaytatorKeyCatcher *catcher = user_data;

  (void) controller;

  if (catcher->listening && catcher->caught != NULL && catcher->held->len == 0)
    waytator_key_catcher_finish(catcher);
}

static void
waytator_key_catcher_free(gpointer data)
{
  WaytatorKeyCatcher *catcher = data;

  g_free(catcher->caught);
  g_array_unref(catcher->held);
  g_free(catcher);
}

WaytatorKeyCatcher *
waytator_key_catcher_new(GtkWidget             *root,
                         GtkWidget             *focus,
                         WaytatorKeyCatcherFunc func,
                         gpointer               user_data)
{
  WaytatorKeyCatcher *catcher = g_new0(WaytatorKeyCatcher, 1);
  GtkEventController *keys = gtk_event_controller_key_new();
  GtkEventController *keyboard = gtk_event_controller_focus_new();

  catcher->root = root;
  catcher->focus = focus;
  catcher->func = func;
  catcher->user_data = user_data;
  catcher->held = g_array_new(FALSE, FALSE, sizeof(guint));
  g_object_set_data_full(G_OBJECT(root), "waytator-key-catcher", catcher, waytator_key_catcher_free);

  gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
  g_signal_connect(keys, "key-pressed", G_CALLBACK(waytator_key_catcher_pressed), catcher);
  g_signal_connect(keys, "key-released", G_CALLBACK(waytator_key_catcher_released), catcher);
  gtk_widget_add_controller(root, keys);
  g_signal_connect(keyboard, "leave", G_CALLBACK(waytator_key_catcher_keyboard_left), catcher);
  g_signal_connect(keyboard, "enter", G_CALLBACK(waytator_key_catcher_keyboard_came), catcher);
  gtk_widget_add_controller(focus, keyboard);
  return catcher;
}

void
waytator_key_catcher_listen(WaytatorKeyCatcher *catcher)
{
  waytator_key_catcher_stop(catcher);
  gtk_widget_grab_focus(catcher->focus);
  catcher->listening = TRUE;
}

void
waytator_key_catcher_stop(WaytatorKeyCatcher *catcher)
{
  catcher->listening = FALSE;
  g_clear_pointer(&catcher->caught, g_free);
  g_array_set_size(catcher->held, 0);
}

gboolean
waytator_key_catcher_is_listening(const WaytatorKeyCatcher *catcher)
{
  return catcher->listening;
}

gboolean
waytator_key_catcher_has_caught(const WaytatorKeyCatcher *catcher)
{
  return catcher->caught != NULL;
}
