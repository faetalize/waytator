#include "key-catcher-test.h"

void __wrap_gdk_toplevel_inhibit_system_shortcuts(GdkToplevel *toplevel, GdkEvent *event);
void __wrap_gdk_toplevel_restore_system_shortcuts(GdkToplevel *toplevel);

//Broadway has no compositor to ask. this one says yes at once, to one window at a time, and like GTK on Wayland it can't be
//asked again before the shortcuts were given back
static GdkToplevel *test_holder;
static guint test_n_asked;

void
__wrap_gdk_toplevel_inhibit_system_shortcuts(GdkToplevel *toplevel,
                                             GdkEvent    *event)
{
  (void) event;

  g_assert_true(GDK_IS_TOPLEVEL(toplevel));
  g_assert_null(test_holder);
  test_holder = toplevel;
  test_n_asked++;
}

void
__wrap_gdk_toplevel_restore_system_shortcuts(GdkToplevel *toplevel)
{
  g_assert_true(GDK_IS_TOPLEVEL(toplevel));
  if (test_holder == toplevel)
    test_holder = NULL;
}

gboolean
test_has_system_shortcuts(GtkWindow *window)
{
  //one that is gone has nothing to compare with, and nobody may have them then
  if (window == NULL)
    return test_holder != NULL;
  return test_holder != NULL && GDK_SURFACE(test_holder) == gtk_native_get_surface(GTK_NATIVE(window));
}

guint
test_n_system_shortcuts_asked(void)
{
  return test_n_asked;
}

void
test_listen_key(GtkWidget      *root,
                const char     *signal,
                guint           keyval,
                GdkModifierType state)
{
  g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(root);

  for (guint i = 0; i < g_list_model_get_n_items(controllers); i++) {
    g_autoptr(GtkEventController) controller = g_list_model_get_item(controllers, i);
    gboolean handled = FALSE;

    if (!GTK_IS_EVENT_CONTROLLER_KEY(controller)
        || gtk_event_controller_get_propagation_phase(controller) != GTK_PHASE_CAPTURE)
      continue;
    if (g_str_equal(signal, "key-pressed")) {
      g_signal_emit_by_name(controller, signal, keyval, keyval, state, &handled);
      g_assert_true(handled);
    } else {
      g_signal_emit_by_name(controller, signal, keyval, keyval, state);
    }
    return;
  }
  g_assert_not_reached();
}
