//the button and menu entry that move the shown image's file to the trash and close its window. deleting for good is
//only offered where there is no trash, and asked about first. whatever goes wrong leaves the window and its edits
//as they were
#include "waytator-window-private.h"

//what is still being written would put the file back after it was deleted
static gboolean
waytator_window_can_trash(WaytatorWindow *self)
{
  return self->texture != NULL
      && self->current_file != NULL
      && !self->save_in_progress
      && !self->capture_storing;
}

//the button follows the action, so both and the menu entry can only ever be used together
void
waytator_window_update_trash_action(WaytatorWindow *self)
{
  gtk_widget_action_set_enabled(GTK_WIDGET(self), WAYTATOR_TRASH_ACTION, waytator_window_can_trash(self));
}

//error is NULL when the file went. one that was gone already is as good
static void
waytator_window_finish_trash(WaytatorWindow *self,
                             const GError   *error)
{
  g_autofree char *message = NULL;

  if (error != NULL && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
    message = g_strdup_printf("Could not delete %s: %s", self->source_name, error->message);
    waytator_window_show_error(self, message);
    return;
  }

  //the edits go with the file, there is nothing left to ask about them
  self->close_confirmed = TRUE;
  gtk_window_close(GTK_WINDOW(self));
}

static void
waytator_window_delete_response(AdwAlertDialog *dialog,
                                const char     *response,
                                gpointer        user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  g_autoptr(GError) error = NULL;

  (void) dialog;

  //Ctrl+S works while the question is up, and can have started a save since
  if (g_strcmp0(response, WAYTATOR_RESPONSE_LEAVE) != 0 || !waytator_window_can_trash(self))
    return;

  g_file_delete(self->current_file, NULL, &error);
  waytator_window_finish_trash(self, error);
}

static void
waytator_window_trash_action(GtkWidget  *widget,
                             const char *action_name,
                             GVariant   *parameter)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(widget);
  g_autoptr(GError) error = NULL;
  AdwDialog *dialog;

  (void) action_name;
  (void) parameter;

  g_file_trash(self->current_file, NULL, &error);
  if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)) {
    waytator_window_finish_trash(self, error);
    return;
  }

  dialog = waytator_window_new_leave_dialog("Delete permanently?",
                                            "There is no trash where this image is saved, so it can't be restored.",
                                            "_Cancel",
                                            "_Delete");
  g_signal_connect(dialog, "response", G_CALLBACK(waytator_window_delete_response), self);
  adw_dialog_present(dialog, GTK_WIDGET(self));
}

void
waytator_window_install_trash_action(GtkWidgetClass *widget_class)
{
  gtk_widget_class_install_action(widget_class, WAYTATOR_TRASH_ACTION, NULL, waytator_window_trash_action);
}
