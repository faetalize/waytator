#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

gboolean waytator_save_target_is_document(GFile *current_file,
                                          GFile *file);

//where the first save of an image with no file of its own goes
typedef enum {
  WAYTATOR_FIRST_SAVE_DIALOG,
  //the file --save-path named for a piped image
  WAYTATOR_FIRST_SAVE_TARGET,
  //a capture's new file in the screenshot folder
  WAYTATOR_FIRST_SAVE_FOLDER,
} WaytatorFirstSave;

WaytatorFirstSave waytator_save_first_destination(gboolean has_target,
                                                  gboolean from_capture,
                                                  gboolean has_screenshot_folder);

//what follows a capture taken without a window, once it has been saved and copied as far as that worked
typedef enum {
  WAYTATOR_AFTER_CAPTURE_DONE,
  WAYTATOR_AFTER_CAPTURE_NOTIFY,
  WAYTATOR_AFTER_CAPTURE_EDIT,
} WaytatorAfterCapture;

WaytatorAfterCapture waytator_save_after_capture(gboolean saved,
                                                 gboolean copied,
                                                 gboolean save_failed,
                                                 gboolean notify);

//the Save menu's entry for a place Save goes to without asking
char *waytator_save_menu_label(const char *destination);

//what is asked before something is thrown away, and the two answers
typedef struct {
  const char *heading;
  const char *body;
  const char *keep;
  const char *leave;
} WaytatorLeaveQuestion;

//closing an image window, asked only about edits that aren't in a file. a capture with none closes as it always did
gboolean waytator_save_close_question(gboolean              unsaved_edits,
                                      WaytatorLeaveQuestion *question);
//quitting every window at once, asked when one has something to lose or a capture or recording is still being
//written
gboolean waytator_save_quit_question(guint                  windows_with_progress,
                                     gboolean               background_work,
                                     WaytatorLeaveQuestion *question);

G_END_DECLS
