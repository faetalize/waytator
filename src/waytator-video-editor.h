#pragma once

#include <gtk/gtk.h>

#include "waytator-palm-rejection.h"
#include "waytator-video-annotate.h"
#include "waytator-video-edit.h"
#include "waytator-video-profile.h"

G_BEGIN_DECLS

//the video editor that takes the window's place while a video is open: the picture, the controls and
//the timeline. emits "changed" whenever the edit changes, for undo and saving to follow.
//
//its strip has the tools for the footage, or while the property "annotating" is TRUE the window's own to draw on the
//video with, see waytator_video_editor_lend_tools. for those it also emits
//  "options-changed"  waytator_video_editor_get_selected_style can give something else
//  "pick-tool" (int)  that WaytatorTool is wanted, done by the time the handler returns
#define WAYTATOR_TYPE_VIDEO_EDITOR (waytator_video_editor_get_type())
G_DECLARE_FINAL_TYPE(WaytatorVideoEditor, waytator_video_editor, WAYTATOR, VIDEO_EDITOR, GtkWidget)

GtkWidget *waytator_video_editor_new(void);

//whether a file looks like a video, from its content type
gboolean waytator_video_editor_handles_file(GFile *file);
//whether the first bytes of a stream look like a video
gboolean waytator_video_editor_handles_data(GBytes *head);

//opens a local video file. whatever was open before goes
void waytator_video_editor_open_async(WaytatorVideoEditor *self,
                                      GFile               *file,
                                      GCancellable        *cancellable,
                                      GAsyncReadyCallback  callback,
                                      gpointer             user_data);
gboolean waytator_video_editor_open_finish(WaytatorVideoEditor *self,
                                           GAsyncResult        *result,
                                           GError             **error);
//a video arriving through a pipe, head being what was already read of it. it goes into the cache folder
//first, a pipe can't go back and an editor jumps around, and the copy goes when the editor closes
void waytator_video_editor_open_stream_async(WaytatorVideoEditor *self,
                                             GInputStream        *stream,
                                             GBytes              *head,
                                             const char          *display_name,
                                             GCancellable        *cancellable,
                                             GAsyncReadyCallback  callback,
                                             gpointer             user_data);
//cancels an export still running, which lasts only as long as the video it was started from
void waytator_video_editor_close(WaytatorVideoEditor *self);

//TRUE from the moment something starts opening, so the window stays a video window while it loads
gboolean waytator_video_editor_is_open(WaytatorVideoEditor *self);
//NULL while nothing is open
WaytatorVideoEdit *waytator_video_editor_get_edit(WaytatorVideoEditor *self);
//NULL for a video that came through a pipe
GFile *waytator_video_editor_get_file(WaytatorVideoEditor *self);
const char *waytator_video_editor_get_display_name(WaytatorVideoEditor *self);
gboolean waytator_video_editor_has_unsaved_changes(WaytatorVideoEditor *self);

//saves the edit through a profile, showing how far it got with a way to cancel. once it is saved the edit
//counts as saved. replaces is the file it takes the place of under another name, whose permissions it keeps
void waytator_video_editor_export_async(WaytatorVideoEditor        *self,
                                        const WaytatorVideoProfile *profile,
                                        GFile                      *file,
                                        GFile                      *replaces,
                                        GAsyncReadyCallback         callback,
                                        gpointer                    user_data);
//the same for a file going on the clipboard, in waytator_video_editor_export_finish too, kept in mind for
//waytator_video_editor_reuse_copy. that file won't last, so the edit doesn't count as saved
void waytator_video_editor_export_copy_async(WaytatorVideoEditor        *self,
                                             const WaytatorVideoProfile *profile,
                                             GFile                      *file,
                                             GAsyncReadyCallback         callback,
                                             gpointer                    user_data);
//the file the last Copy made, when that is what exporting the edit as it is now through profile would make and
//it still exists. NULL when it has to be exported
GFile *waytator_video_editor_reuse_copy(WaytatorVideoEditor        *self,
                                        const WaytatorVideoProfile *profile);
//whether the last Copy has the edit as it is now
gboolean waytator_video_editor_copy_is_current(WaytatorVideoEditor *self);
gboolean waytator_video_editor_export_finish(WaytatorVideoEditor *self,
                                             GAsyncResult        *result,
                                             GError             **error);
gboolean waytator_video_editor_is_exporting(WaytatorVideoEditor *self);

//keeps the picture clear of what floats over the top of the editor, this far down from its top edge
void waytator_video_editor_set_top_inset(WaytatorVideoEditor *self,
                                         int                  inset);

//annotating and cropping exclude each other, so do annotating and having footage selected, and a video being saved over
//refuses it. whatever is selected on the video is selected on the timeline too, and the other way round
void waytator_video_editor_set_annotating(WaytatorVideoEditor *self,
                                          gboolean             annotating);
gboolean waytator_video_editor_get_annotating(WaytatorVideoEditor *self);
gboolean waytator_video_editor_can_annotate(WaytatorVideoEditor *self);
//puts the window's tools into the strip and their options over the bottom of the picture, instead of the ones there. NULL
//for both only takes them out, for the window to have back. the time for it is when "annotating" first turns TRUE
void waytator_video_editor_lend_tools(WaytatorVideoEditor *self,
                                      GtkWidget           *tools,
                                      GtkWidget           *options);
//the tool that is picked and how it draws
void waytator_video_editor_set_style(WaytatorVideoEditor              *self,
                                     const WaytatorVideoAnnotateStyle *style);
//see waytator_video_annotate_set_snap_modifiers and waytator_video_annotate_set_palm_rejection
void waytator_video_editor_set_input(WaytatorVideoEditor   *self,
                                     GdkModifierType        snap_modifiers,
                                     WaytatorPalmRejection *palm);
//the pen has come near
void waytator_video_editor_call_off_touches(WaytatorVideoEditor *self);
//how the selected object looks, FALSE when none is
gboolean waytator_video_editor_get_selected_style(WaytatorVideoEditor        *self,
                                                  WaytatorVideoAnnotateStyle *style);
//changes how the selected objects look, see waytator_video_annotate_restyle. with more_to_come a slider's drag, or a key
//held down, is one step to undo
void waytator_video_editor_restyle(WaytatorVideoEditor              *self,
                                   const WaytatorVideoAnnotateStyle *values,
                                   WaytatorVideoAnnotateField        fields,
                                   gboolean                          more_to_come);
//keeps what is still being typed and ends what counts as one change, before the edit is looked at or left
void waytator_video_editor_settle(WaytatorVideoEditor *self);

void waytator_video_editor_undo(WaytatorVideoEditor *self);
void waytator_video_editor_redo(WaytatorVideoEditor *self);
//the editor's keys, before the window's own shortcuts. TRUE when the key was used
gboolean waytator_video_editor_handle_key(WaytatorVideoEditor *self,
                                          guint                keyval,
                                          GdkModifierType      state);
void waytator_video_editor_release_key(WaytatorVideoEditor *self,
                                       guint                keyval);
//whether the editor has a use of its own for a key, so a tool's shortcut on it does nothing while a video is open
gboolean waytator_video_editor_claims_key(guint           keyval,
                                          GdkModifierType state);

G_END_DECLS
