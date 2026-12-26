#pragma once

#include <adwaita.h>

#include "waytator-capture.h"
#include "waytator-types.h"

G_BEGIN_DECLS

#define WAYTATOR_TYPE_WINDOW (waytator_window_get_type())

G_DECLARE_FINAL_TYPE(WaytatorWindow, waytator_window, WAYTATOR, WINDOW, AdwApplicationWindow)

WaytatorWindow *waytator_window_new(AdwApplication *app);
gboolean waytator_window_open_file(WaytatorWindow *self,
                                   GFile          *file,
                                   GError        **error);
//save_target is where its first save goes without asking, or NULL to ask
gboolean waytator_window_open_bytes(WaytatorWindow *self,
                                    GBytes         *bytes,
                                    const char     *display_name,
                                    GFile          *save_target,
                                    GError        **error);
//a video coming through a pipe, head being what was already read of it to tell it apart from an image
void waytator_window_open_video_stream(WaytatorWindow *self,
                                       GInputStream   *stream,
                                       GBytes         *head,
                                       const char     *display_name);
void waytator_window_open_capture(WaytatorWindow *self,
                                  GdkTexture     *texture,
                                  const char     *display_name,
                                  gboolean        to_folder);
//for the video that is on its way in this window: it is copied as soon as it is there, the way Copy does it but staying open
void waytator_window_copy_video_once_open(WaytatorWindow *self);
//shows a finished recording in self, which comes from waytator_window_for_new_image, and has it copied once it is open with
//copy, see WaytatorRecordingEditFunc. a window made just for a file that can't be opened goes again
gboolean waytator_window_show_recording(WaytatorWindow *self,
                                        GFile          *file,
                                        gboolean        copy,
                                        GError        **error);
gboolean waytator_window_is_empty(WaytatorWindow *self);
WaytatorWindow *waytator_window_for_new_image(GtkApplication *app);
//takes early, which may be NULL, and lets it go if the capture has to wait for something after all
void waytator_window_start_capture(WaytatorWindow       *self,
                                   WaytatorCaptureMode   mode,
                                   const char           *output_name,
                                   guint                 delay_seconds,
                                   WaytatorCaptureEarly *early);
gboolean waytator_window_hide_all(GtkApplication *app,
                                  GPtrArray      *hidden);
gboolean waytator_window_restore_all(GPtrArray *hidden);
gboolean waytator_window_any_visible(GtkApplication *app);
//whether a screenshot or a recording is still being picked, waited for or counted down anywhere,
//so that another one would stack on top of it
gboolean waytator_window_capture_busy(GtkApplication *app);
//how many windows have something a quit would lose: edits, a picture or video that exists nowhere else, or a save
//or export under way
guint waytator_window_count_with_progress(GtkApplication *app);
//brings every window's record button up to date with the recording under way, or the lack of one
void waytator_window_update_recording_all(GtkApplication *app);
//shows or hides the banner that says a newer waytator was installed, and whether it offers a restart
void waytator_window_update_out_of_date_all(GtkApplication *app);
//asks before something is thrown away, Enter and Escape keep it. going ahead responds with WAYTATOR_RESPONSE_LEAVE
#define WAYTATOR_RESPONSE_LEAVE "leave"
AdwDialog *waytator_window_new_leave_dialog(const char *heading,
                                            const char *body,
                                            const char *keep,
                                            const char *leave);
void waytator_window_destroy_settled(GtkWindow *const *windows,
                                     guint             n_windows);
gboolean waytator_window_shortcut_is_valid(const char *shortcut);
void waytator_window_ensure_css_loaded(void);
void waytator_window_reload_preferences(GtkApplication *app,
                                        WaytatorWindow *except);
void waytator_window_clear_overrides(WaytatorWindow *self);
void waytator_window_set_close_on_copy_override(WaytatorWindow *self,
                                                gboolean        close_on_copy);
gboolean waytator_window_set_shortcut_override(WaytatorWindow *self,
                                               const char     *name,
                                               const char     *shortcut);

G_END_DECLS
