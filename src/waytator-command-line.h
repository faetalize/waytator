#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

gboolean waytator_command_line_captures_in_background(gboolean screenshot,
                                                      gboolean notify,
                                                      gboolean screenshot_opens_editor);

//what a command line does to the recording, decided before anything else in it is read
typedef enum {
  //nothing, the command line is read as usual, which is how --record starts one
  WAYTATOR_RECORDING_COMMAND_NONE,
  //ends the one under way
  WAYTATOR_RECORDING_COMMAND_STOP,
  //--stop-recording with no recording under way, which exits with 1
  WAYTATOR_RECORDING_COMMAND_NOTHING_TO_STOP,
  //--stop-recording with something else on the line
  WAYTATOR_RECORDING_COMMAND_INVALID,
} WaytatorRecordingCommand;

//arguments as the command line gives them, the program's name first
WaytatorRecordingCommand waytator_command_line_recording_command(const char *const *arguments,
                                                                 int                argc,
                                                                 gboolean           recording);

//the rest of a command that has --save-path, to tell whether it fits
typedef struct {
  gboolean name;
  //--save-path's value and the image to open, as they were typed. file_arg is NULL without one
  const char *save_arg;
  const char *file_arg;
  gboolean screenshot;
  gboolean record;
  gboolean stdin_given;
  gboolean stdin_piped;
} WaytatorSavePathUse;

//NULL when --save-path fits the rest of the command, otherwise what to tell the user. it only names the file a
//piped image saves to, so a pipe with no - or --stdin is read all the same, see read_stdin
char *waytator_command_line_save_path_problem(const WaytatorSavePathUse *use,
                                              gboolean                  *read_stdin);

//the file --save-path names, arg as it was typed, cwd the folder the command was run in
GFile *waytator_command_line_save_path_file(const char *arg,
                                            const char *cwd,
                                            const char *home);

char *waytator_command_line_save_path_unusable(const char *arg,
                                               GFile      *file);

G_END_DECLS
