#include "waytator-shortcut-listener.h"

#include "waytator-recorded-keys.h"

//the tests have a helper of their own that reads no keyboard
#ifndef WAYTATOR_SHORTCUT_HELPER
#include "waytator-config.h"
#endif

struct _WaytatorShortcutListener {
  //what was pressed so far, see waytator-recorded-keys.h
  GArray *pressed;
};

G_DEFINE_QUARK(waytator-shortcut-listener-error-quark, waytator_shortcut_listener_error)

//nothing can be listened for yet
gboolean
waytator_shortcut_listener_check(const char *shortcut,
                                 GError    **error)
{
  (void) shortcut;

  g_set_error_literal(error,
                      WAYTATOR_SHORTCUT_LISTENER_ERROR,
                      WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE,
                      "Shortcuts can't be listened for yet");
  return FALSE;
}

void
waytator_shortcut_listener_start_async(const char *const  *shortcuts,
                                       GCancellable       *cancellable,
                                       GAsyncReadyCallback callback,
                                       gpointer            user_data)
{
  g_autoptr(GTask) task = g_task_new(NULL, cancellable, callback, user_data);

  (void) shortcuts;

  g_task_set_source_tag(task, waytator_shortcut_listener_start_async);
  g_task_return_new_error(task,
                          WAYTATOR_SHORTCUT_LISTENER_ERROR,
                          WAYTATOR_SHORTCUT_LISTENER_ERROR_FAILED,
                          "Shortcuts can't be listened for yet");
}

WaytatorShortcutListener *
waytator_shortcut_listener_start_finish(GAsyncResult *result,
                                        GError      **error)
{
  g_return_val_if_fail(g_task_is_valid(result, NULL), NULL);

  return g_task_propagate_pointer(G_TASK(result), error);
}

GArray *
waytator_shortcut_listener_stop(WaytatorShortcutListener *listener)
{
  GArray *pressed = listener->pressed;

  listener->pressed = waytator_recorded_keys_new();
  return pressed;
}

void
waytator_shortcut_listener_free(WaytatorShortcutListener *listener)
{
  if (listener == NULL)
    return;

  g_array_unref(listener->pressed);
  g_free(listener);
}
