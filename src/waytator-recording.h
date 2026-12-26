#pragma once

#include <gio/gio.h>

#include "waytator-types.h"

G_BEGIN_DECLS

//how a recording was asked for
typedef struct {
  WaytatorCaptureMode mode;
  //a screen to record straight away by connector name, without the overlay, from --screen
  const char *output_name;
  //the countdown the overlay starts out with, from --delay
  guint delay_seconds;
  //saved, copied and announced, with the editor opening only from the notification's Edit
  gboolean notify;
} WaytatorRecordingRequest;

//opens the editor on a finished recording. with copy it goes on the clipboard from there once it is open: it has shortcuts
//in it, which only the editor puts on the picture
typedef void (*WaytatorRecordingEditFunc)(GFile   *file,
                                          gboolean copy,
                                          gpointer user_data);

//starts a recording as asked, or stops the one under way, so one key does both. a recording still waiting
//for the portal or counting down is called off instead. edit is how the result reaches the editor: right
//away without notify, from the notification's Edit with it. NULL without notify only saves and copies it.
//user_data_free runs once the recording is over in every way. main thread
void waytator_recording_toggle(GApplication                   *app,
                               const WaytatorRecordingRequest *request,
                               WaytatorRecordingEditFunc       edit,
                               gpointer                        user_data,
                               GDestroyNotify                  user_data_free);
//ends the one under way the way its bar's stop does: saved once something is recorded, called off before that.
//nothing happens while it is being picked or saved. main thread
void waytator_recording_end(void);
//whether a recording is being picked, waited for, counted down, recorded or saved. one that is saved and is only having its
//shortcuts put on the picture isn't, the next can start meanwhile
gboolean waytator_recording_is_active(void);
//whether a recording is being picked, waited for or counted down, with nothing recorded yet
gboolean waytator_recording_is_starting(void);
//when the one under way started recording, in monotonic time. 0 while nothing is being recorded
gint64 waytator_recording_get_start_time(void);

G_END_DECLS
