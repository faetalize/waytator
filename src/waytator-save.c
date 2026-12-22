#include "waytator-save.h"

//only a save into the open file holds the edits. a first save makes its file the open one, a copy leaves it as it was
gboolean
waytator_save_target_is_document(GFile *current_file,
                                 GFile *file)
{
  return current_file == NULL || g_file_equal(current_file, file);
}

//a path the user named beats any folder. a piped image without one is asked about, it was not a screenshot
WaytatorFirstSave
waytator_save_first_destination(gboolean has_target,
                                gboolean from_capture,
                                gboolean has_screenshot_folder)
{
  if (has_target)
    return WAYTATOR_FIRST_SAVE_TARGET;
  if (from_capture && has_screenshot_folder)
    return WAYTATOR_FIRST_SAVE_FOLDER;
  return WAYTATOR_FIRST_SAVE_DIALOG;
}

WaytatorAfterCapture
waytator_save_after_capture(gboolean saved,
                            gboolean copied,
                            gboolean save_failed,
                            gboolean notify)
{
  if (notify || save_failed)
    return WAYTATOR_AFTER_CAPTURE_NOTIFY;
  //the editor is the only place left for it, as when only the clipboard was to have it and wl-copy failed
  return saved || copied ? WAYTATOR_AFTER_CAPTURE_DONE : WAYTATOR_AFTER_CAPTURE_EDIT;
}

//a menu takes _ for the key that picks an entry and hides it, so a path's own underscores are doubled
char *
waytator_save_menu_label(const char *destination)
{
  g_auto(GStrv) parts = g_strsplit(destination, "_", -1);
  g_autofree char *escaped = g_strjoinv("__", parts);

  return g_strdup_printf("Save to %s", escaped);
}

gboolean
waytator_save_close_question(gboolean               unsaved_edits,
                             WaytatorLeaveQuestion *question)
{
  if (!unsaved_edits)
    return FALSE;

  //the same words as an edited video's
  *question = (WaytatorLeaveQuestion) { "Discard the edit?", NULL, "_Keep Editing", "_Discard" };
  return TRUE;
}

gboolean
waytator_save_quit_question(guint                  windows_with_progress,
                            gboolean               background_work,
                            WaytatorLeaveQuestion *question)
{
  const char *body;

  if (windows_with_progress == 0 && !background_work)
    return FALSE;

  if (windows_with_progress > 0 && background_work)
    body = "Unsaved edits will be lost, and a capture or recording that is still being saved will stop.";
  else if (windows_with_progress > 0)
    body = "Unsaved edits will be lost.";
  else
    body = "A capture or recording that is still being saved will stop.";

  *question = (WaytatorLeaveQuestion) { "Quit Waytator?", body, "_Cancel", "_Quit" };
  return TRUE;
}
