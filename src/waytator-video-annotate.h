#pragma once

#include "waytator-palm-rejection.h"
#include "waytator-select.h"
#include "waytator-video-edit.h"
#include "waytator-video-view.h"

G_BEGIN_DECLS

//how something is drawn, as the options show it
typedef struct {
  WaytatorTool tool;
  //the size in the options, not the stroke's own width: that is this times waytator_annotate_get_size_scale
  double size;
  GdkRGBA color;
  GdkRGBA fill_color;
  int blur_type;
} WaytatorVideoAnnotateStyle;

typedef enum {
  WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE = 1 << 0,
  WAYTATOR_VIDEO_ANNOTATE_FIELD_COLOR = 1 << 1,
  WAYTATOR_VIDEO_ANNOTATE_FIELD_FILL_COLOR = 1 << 2,
  WAYTATOR_VIDEO_ANNOTATE_FIELD_BLUR_TYPE = 1 << 3,
} WaytatorVideoAnnotateField;

//drawing on a video and changing what was drawn, with the pointer, a pen, a finger and the keys. it listens on a view,
//shows what is under way there, and puts it into the edit once it is done, so a drag that is called off was never in
//it. it has no widgets of its own: the options, the popover a text or keys are typed in and the buttons beside the
//selection are its owner's, who also passes on the keys.
//
//emits, and notifies "busy" when waytator_video_annotate_is_busy changes:
//  "selection-changed"   other objects are selected, whoever changed that, also when one is gone from the edit
//  "area-changed"        waytator_video_annotate_get_selection_area gives something else, or what is being written is
//                        somewhere else or another size
//  "writing-changed"     a text or keys began to be written, or no longer are, see waytator_video_annotate_get_writing
//  "pressed"             what is selected was pressed on the video, also when it was selected already
//  "pause"               something on the video was pressed, playback has to stop where it is
//  "seek" (gint64 time)  the playhead is wanted there, for something to be seen
//the last two are done by the time the handler returns, with waytator_video_annotate_set_playhead told as always
#define WAYTATOR_TYPE_VIDEO_ANNOTATE (waytator_video_annotate_get_type())
G_DECLARE_FINAL_TYPE(WaytatorVideoAnnotate, waytator_video_annotate, WAYTATOR, VIDEO_ANNOTATE, GObject)

//takes a reference to the view and does nothing on it until it is active
WaytatorVideoAnnotate *waytator_video_annotate_new(WaytatorVideoView *view);
//the edit of the view, which has to have it already: its place and its objects are then up to date whenever this hears
//of a change. NULL when the video closes, before the view lets go of it. calls off whatever is under way
void waytator_video_annotate_set_edit(WaytatorVideoAnnotate *self,
                                      WaytatorVideoEdit     *edit);
//whether presses on the view are for this. turning it off calls off what is under way and lets go of the selection
void waytator_video_annotate_set_active(WaytatorVideoAnnotate *self,
                                        gboolean               active);
gboolean waytator_video_annotate_get_active(WaytatorVideoAnnotate *self);

//the tool, and how the next thing drawn with it looks. a stroke already begun stays as it is. another tool than before
//lets go of the selection, save for Select, so set the tool before the selection
void waytator_video_annotate_set_style(WaytatorVideoAnnotate            *self,
                                       const WaytatorVideoAnnotateStyle *style);
//the keys that hold a shape or a turn to straight ones while they are down, and keep a move from stopping at the middle
//of the picture, 0 for none. and whether a pen draws thicker the harder it presses
void waytator_video_annotate_set_input(WaytatorVideoAnnotate *self,
                                       GdkModifierType        snap_modifiers,
                                       gboolean               pen_pressure);
//which touches count while a pen is about. palm stays the window's, which goes on telling it when the pen comes and
//goes, and has to last until this gets another one or NULL. NULL, as it is at first, lets every touch through
void waytator_video_annotate_set_palm_rejection(WaytatorVideoAnnotate *self,
                                                WaytatorPalmRejection *palm);
//the pen has come near, see waytator_palm_rejection_pen_in: what a finger has under way is called off
void waytator_video_annotate_call_off_touches(WaytatorVideoAnnotate *self);
//where the playhead is, any time as for waytator_video_view_set_position, which has to be told first. what was selected
//for having just been drawn is let go of once this is in another step or playing. an object chosen by hand stays
void waytator_video_annotate_set_playhead(WaytatorVideoAnnotate *self,
                                          gint64                 time,
                                          gboolean               playing);

//the ids of what is selected, in no order. a press with Select takes everything that shares a chip on the rail, see
//waytator_video_lanes_new, so a word written by hand moves as one, while something just drawn is selected by itself. it
//stays valid until "selection-changed", and is NULL for nothing
const guint *waytator_video_annotate_get_selected(WaytatorVideoAnnotate *self,
                                                  guint                 *n_ids);
//selects these and nothing else, showing or not, for the rail. ids the edit doesn't have are passed over. nothing is
//emitted when they already are what is selected, in whatever order, so this and the rail can each follow the other's
//signal without going round in circles. outside of "selection-changed" it still means they were chosen by hand, so what
//had just been drawn stays selected from then on
void waytator_video_annotate_set_selected(WaytatorVideoAnnotate *self,
                                          const guint           *ids,
                                          guint                  n_ids);
//the topmost object showing at a point of the view, as a press with Select would pick it, or 0. also while this isn't
//active, for a click that is to make it so
guint waytator_video_annotate_find_at(WaytatorVideoAnnotate *self,
                                      double                 x,
                                      double                 y);
//selects it with everything that shares its chip, as that press would
void waytator_video_annotate_choose(WaytatorVideoAnnotate *self,
                                    guint                  id);
//how the selection looks, for the options to show. of several it is the topmost one. FALSE when nothing is selected
gboolean waytator_video_annotate_get_selected_style(WaytatorVideoAnnotate      *self,
                                                    WaytatorVideoAnnotateStyle *style);
//gives what is selected the fields picked from values. each only goes to objects that have it, and the size only to
//those of values' tool, since the same number means something else for a text and for a line. a text keeps its start
//where it is. TRUE when that changed something.
//a slider's drag is one step to undo with waytator_video_annotate_settle and waytator_video_edit_begin_group before
//it, and waytator_video_edit_end_group after
gboolean waytator_video_annotate_restyle(WaytatorVideoAnnotate            *self,
                                         const WaytatorVideoAnnotateStyle *values,
                                         WaytatorVideoAnnotateField        fields);
//where the selection is on the view, handles included, for the buttons beside it, see waytator_select_place_actions.
//FALSE when they shouldn't show: nothing selected is showing, it is being dragged, drawn over or written, or a pen or
//highlighter just drew it or it was just typed, and the next stroke or line may start where they would be
gboolean waytator_video_annotate_get_selection_area(WaytatorVideoAnnotate *self,
                                                    WaytatorSelectArea    *area);

//for the keys and the buttons. each gives whether it had anything to do, so a key that found nothing goes on to
//whatever else it is for

//moves what is selected by whole pixels of the source, right and down as it looks on screen. moves that follow each
//other undo as one, until waytator_video_annotate_settle or a moment without any
gboolean waytator_video_annotate_nudge(WaytatorVideoAnnotate *self,
                                       int                    right,
                                       int                    down);
//ends such a run, so what comes next is a step of its own. call it when the key that nudges comes up, and before
//anything else changes the edit, undo included. does nothing when there is none
void waytator_video_annotate_settle(WaytatorVideoAnnotate *self);
gboolean waytator_video_annotate_delete(WaytatorVideoAnnotate *self);
//the copies come right after in time, are selected instead, and the playhead goes to where they start
gboolean waytator_video_annotate_duplicate(WaytatorVideoAnnotate *self);
//one level back: calls off what is being written, drawn or dragged, or else lets go of the selection
gboolean waytator_video_annotate_escape(WaytatorVideoAnnotate *self);
//calls off what is being written, drawn or dragged and keeps the selection, for when the edit is about to be locked. an
//edit changed by someone else, undo included, does the same by itself
void waytator_video_annotate_cancel(WaytatorVideoAnnotate *self);

//a text and keys are typed in a popover of the owner's, and show on the video as they are typed. they are written from
//a press on the video, which with the tool for them changes the one it lands on, or from one of the first two below,
//until the owner finishes it or something calls it off. a press beside it and another tool finish it too, and keep it

//with Text or Keys as the tool, begins a new one where the last one of that tool was put, or low in the middle of the
//picture the first time. one of that tool that is there already and begins at the same moment is changed instead. FALSE
//with any other tool, or when one is already being written
gboolean waytator_video_annotate_write_new(WaytatorVideoAnnotate *self);
//begins changing the words of a text or the shortcut of keys that are in the edit, asking for the playhead first when
//they aren't showing. FALSE for any other object
gboolean waytator_video_annotate_write_object(WaytatorVideoAnnotate *self,
                                              guint                  id);
//what is being written: TEXT or KEYS, what it says so far, and where it is on the view for the popover to point at,
//which grows with it. any can be NULL. FALSE when nothing is, and a popover still open then has to close.
//text stays valid until it next changes
gboolean waytator_video_annotate_get_writing(WaytatorVideoAnnotate *self,
                                             WaytatorTool          *tool,
                                             const char           **text,
                                             GdkRectangle          *area);
//shows it saying this instead, half a shortcut too
void waytator_video_annotate_set_text(WaytatorVideoAnnotate *self,
                                      const char            *text);
//puts it into the edit as one step to undo, or leaves everything as it was when keep is FALSE. kept without a letter or
//a key in it, a new one is dropped and an old one deleted. does nothing when nothing is being written, so a popover can
//call it however it was closed
void waytator_video_annotate_finish_writing(WaytatorVideoAnnotate *self,
                                            gboolean               keep);

//whether something is being drawn or dragged right now
gboolean waytator_video_annotate_is_busy(WaytatorVideoAnnotate *self);

G_END_DECLS
