#pragma once

#include <glib-object.h>

#include "waytator-video-frames.h"
#include "waytator-video-object.h"

G_BEGIN_DECLS

//a stretch of the opened video and how it plays. the timeline plays the segments one after the other,
//picture and sound together
typedef struct {
  //stays with the segment through edits, a split gives the second piece a new one
  guint id;
  //where the segment starts and ends in the source. edits put these on steps of the timeline's grid rather than
  //where the source's own frames start, so a frame held for a long time can show on both sides of an edge
  gint64 source_start;
  gint64 source_end;
  //1 is normal speed, 2 twice as fast
  double speed;
  //in the picture as it is shown, after the crop and the rotation
  gboolean flip_horizontal;
  gboolean flip_vertical;
  gboolean mute;
  //in decibels, 0 leaves the sound as loud as it was
  double volume;
  //in semitones, on top of whatever the speed does to it
  double pitch;
  //plays faster sound higher, like a tape. off keeps the pitch whatever the speed
  gboolean pitch_follows_speed;
  //the edge before it came from setting part of the timeline rather than from a cut, so where it follows on
  //from the segment before in the source, the two still read as one wherever they look the same
  gboolean continues;
} WaytatorVideoSegment;

typedef enum {
  WAYTATOR_VIDEO_FIELD_SPEED = 1 << 0,
  WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL = 1 << 1,
  WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL = 1 << 2,
  WAYTATOR_VIDEO_FIELD_MUTE = 1 << 3,
  WAYTATOR_VIDEO_FIELD_PITCH = 1 << 4,
  WAYTATOR_VIDEO_FIELD_PITCH_FOLLOWS_SPEED = 1 << 5,
  WAYTATOR_VIDEO_FIELD_VOLUME = 1 << 6,
} WaytatorVideoField;

#define WAYTATOR_VIDEO_FIELDS_VIDEO (WAYTATOR_VIDEO_FIELD_SPEED \
                                     | WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL \
                                     | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL)
#define WAYTATOR_VIDEO_FIELDS_AUDIO (WAYTATOR_VIDEO_FIELD_SPEED \
                                     | WAYTATOR_VIDEO_FIELD_MUTE \
                                     | WAYTATOR_VIDEO_FIELD_VOLUME \
                                     | WAYTATOR_VIDEO_FIELD_PITCH \
                                     | WAYTATOR_VIDEO_FIELD_PITCH_FOLLOWS_SPEED)

#define WAYTATOR_VIDEO_MIN_SPEED 0.1
#define WAYTATOR_VIDEO_MAX_SPEED 16.0
#define WAYTATOR_VIDEO_MAX_PITCH 24.0
//quieter than this is as good as muted, louder only clips
#define WAYTATOR_VIDEO_MIN_VOLUME -30.0
#define WAYTATOR_VIDEO_MAX_VOLUME 12.0

typedef enum {
  WAYTATOR_VIDEO_RAIL_VIDEO,
  WAYTATOR_VIDEO_RAIL_AUDIO,
} WaytatorVideoRail;

//segments a rail draws as one, because nothing it shows differs between them
typedef struct {
  guint first;
  guint last;
  gint64 start;
  gint64 end;
} WaytatorVideoRailBlock;

//the part of the picture that is kept, in pixels of the upright source picture. always even, so the
//result can be encoded in the formats that halve the colour resolution
typedef struct {
  int x;
  int y;
  int width;
  int height;
} WaytatorVideoCrop;

//one version of the edit. nothing in it changes once it is made, so any thread can hold one while the
//editor moves on, and undo keeps a list of them
typedef struct _WaytatorVideoState WaytatorVideoState;

WaytatorVideoState *waytator_video_state_ref(WaytatorVideoState *state);
void waytator_video_state_unref(WaytatorVideoState *state);

const WaytatorVideoFrames *waytator_video_state_get_frames(const WaytatorVideoState *state);
guint waytator_video_state_get_n_segments(const WaytatorVideoState *state);
const WaytatorVideoSegment *waytator_video_state_get_segment(const WaytatorVideoState *state,
                                                            guint                     index);
//-1 when no segment has that id
int waytator_video_state_find_segment(const WaytatorVideoState *state,
                                      guint                     id);
//the source's own size before the crop, and what comes out after the crop and the rotation
int waytator_video_state_get_source_width(const WaytatorVideoState *state);
int waytator_video_state_get_source_height(const WaytatorVideoState *state);
WaytatorVideoCrop waytator_video_state_get_crop(const WaytatorVideoState *state);
//quarter turns clockwise, 0 to 3
int waytator_video_state_get_rotation(const WaytatorVideoState *state);
void waytator_video_state_get_output_size(const WaytatorVideoState *state,
                                          int                      *width,
                                          int                      *height);
gboolean waytator_video_state_has_audio(const WaytatorVideoState *state);
//whether two versions of an edit come out the same, however they got there. only means something for the same
//video, it looks at the edits and not at what they were made to
gboolean waytator_video_state_equal(const WaytatorVideoState *first,
                                    const WaytatorVideoState *second);

//whether two versions of an edit differ in nothing but their objects. the segments have to be the very same ones down to
//their ids, so whatever goes by them carries on: playback, the frames being decoded, the footage on the rails
gboolean waytator_video_state_same_footage(const WaytatorVideoState *first,
                                           const WaytatorVideoState *second);

gint64 waytator_video_state_get_duration(const WaytatorVideoState *state);
gint64 waytator_video_state_get_segment_start(const WaytatorVideoState *state,
                                              guint                     index);
gint64 waytator_video_state_get_segment_end(const WaytatorVideoState *state,
                                            guint                     index);
//how long a segment takes to play
gint64 waytator_video_segment_get_length(const WaytatorVideoSegment *segment);
//the segment playing at a timeline time, the last one for the very end
guint waytator_video_state_segment_at(const WaytatorVideoState *state,
                                      gint64                    time);
//where the timeline time is in the source. FALSE when there is nothing left to play there
gboolean waytator_video_state_to_source(const WaytatorVideoState *state,
                                        gint64                    time,
                                        guint                    *segment_index,
                                        gint64                   *source_time);
//the source frame showing at a timeline time
gboolean waytator_video_state_frame_at(const WaytatorVideoState *state,
                                       gint64                    time,
                                       guint                    *segment_index,
                                       guint                    *frame);
gint64 waytator_video_state_to_timeline(const WaytatorVideoState *state,
                                        guint                     segment_index,
                                        gint64                    source_time);

//the frame grid of the edited result, at the source's nominal rate. the playhead always sits on it
gint64 waytator_video_state_get_n_steps(const WaytatorVideoState *state);
gint64 waytator_video_state_step_time(const WaytatorVideoState *state,
                                      gint64                    step);
gint64 waytator_video_state_time_step(const WaytatorVideoState *state,
                                      gint64                    time);
gint64 waytator_video_state_snap_time(const WaytatorVideoState *state,
                                      gint64                    time);

//every object, from the bottom row of the rail up and along each row, see waytator_video_objects_arrange for what holds of
//the rows. it is the order they are drawn in save for the blurs, see waytator_video_state_objects_at. never NULL, and stays
//valid as long as the state does
const GArray *waytator_video_state_get_objects(const WaytatorVideoState *state);
//the objects showing with the frame waytator_video_state_frame_at gives for the same time, in the order they are drawn:
//the blurs, then everything else, each from the bottom row up. so the topmost one under a pointer is the last that it hits. the
//time has to be that of a step or of a frame of the export, not somewhere in between, or the preview and the file can
//be a frame apart at the ends of an object. a list of the caller's own, empty when nothing shows
GArray *waytator_video_state_objects_at(const WaytatorVideoState *state,
                                        gint64                    time);
//the objects showing at any time from start up to end, in the same order, to have them drawn before they are due. the
//segments in between can be flipped differently: ask for each one's stretch by itself and draw it for that one's place
GArray *waytator_video_state_objects_between(const WaytatorVideoState *state,
                                             gint64                    start,
                                             gint64                    end);
//how long keys show, drawn on a video or pressed while it was recorded. shortcuts are read at a glance, and often pressed
//one after the other
#define WAYTATOR_VIDEO_KEYS_LENGTH (WAYTATOR_VIDEO_SECOND * 3 / 2)
//when an object drawn with the playhead at a time shows: for 3 seconds from there, a shortcut for 1.5, or for the last of
//the video when less than that is left. a blur lasts to the end, since ending sooner would uncover what it hides
void waytator_video_state_get_new_object_times(const WaytatorVideoState *state,
                                               WaytatorTool              tool,
                                               gint64                    time,
                                               gint64                   *start,
                                               gint64                   *end);

GArray *waytator_video_state_get_rail_blocks(const WaytatorVideoState *state,
                                             WaytatorVideoRail         rail);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorVideoState, waytator_video_state_unref)

#define WAYTATOR_TYPE_VIDEO_EDIT (waytator_video_edit_get_type())
G_DECLARE_FINAL_TYPE(WaytatorVideoEdit, waytator_video_edit, WAYTATOR, VIDEO_EDIT, GObject)

//the edit of one video, from a single segment holding all of it. emits "changed" after anything changes,
//including an undo. objects stay with the footage they lie over: a cut takes the part of an object over it along,
//moved footage carries them, and pulling an edge back out brings back what it had cut off, as long as no object was
//changed, nothing undone, no group begun or ended, and the segments weren't cut or joined after footage was pulled in.
//what doesn't find its footage again is gone, and a blur whose footage is taken apart becomes one blur for each piece.
//objects keep their rows through all of it. should two meet on a row, the later one goes to the nearest row beneath that
//is free, and comes back like everything else that a run of changes did
WaytatorVideoEdit *waytator_video_edit_new(WaytatorVideoFrames *frames,
                                           int                  width,
                                           int                  height,
                                           gboolean             has_audio);

//the same for a video that starts out with objects on it, like the shortcuts of a recording. objects is a list as
//waytator_video_objects_new makes it, bottom first, and stays the caller's. their ends go where
//waytator_video_edit_add_object would put them and they get ids of the edit's own. they are there from the first state on, so
//there is nothing to undo and nothing unsaved, though the opened file itself doesn't show them: only an export does. NULL is
//the same as none
WaytatorVideoEdit *waytator_video_edit_new_with_objects(WaytatorVideoFrames *frames,
                                                        int                  width,
                                                        int                  height,
                                                        gboolean             has_audio,
                                                        const GArray        *objects);

//a reference that stays valid however the edit changes later
WaytatorVideoState *waytator_video_edit_get_state(WaytatorVideoEdit *self);

//a split lands on the start of the timeline step showing at the time, wherever the source's own frames start.
//FALSE when that is already a segment edge
gboolean waytator_video_edit_split(WaytatorVideoEdit *self,
                                   gint64             time);
//takes out everything from start up to end, and what comes after closes the gap
gboolean waytator_video_edit_remove(WaytatorVideoEdit *self,
                                    gint64             start,
                                    gint64             end);
//moves n segments from first so they come before the segment now at before, which can be the number of
//segments to move them to the end
gboolean waytator_video_edit_move(WaytatorVideoEdit *self,
                                  guint              first,
                                  guint              n,
                                  guint              before);
//moves an edge of a segment to the timeline step nearest the source time, leaving at least one step. growing,
//it only takes in footage nothing else shows, and stops where another segment's footage starts, leaving that
//segment as it was
gboolean waytator_video_edit_trim_start(WaytatorVideoEdit *self,
                                        guint              index,
                                        gint64             source_time);
gboolean waytator_video_edit_trim_end(WaytatorVideoEdit *self,
                                      guint              index,
                                      gint64             source_time);
//whether the edge before a segment only marks where a setting changes, with the source carrying on
//across it. dragging such an edge moves where the setting changes instead of cutting anything
gboolean waytator_video_state_edge_continues(const WaytatorVideoState *state,
                                             guint                     index);
//whether the cut before a segment can be joined: the footage carries straight on across it, it is only cut
gboolean waytator_video_state_can_join(const WaytatorVideoState *state,
                                       guint                     index);
//takes the cut before a segment away. where the two sides are set differently an edge stays where the
//setting changes, which goes too once they are set alike
gboolean waytator_video_edit_join(WaytatorVideoEdit *self,
                                  guint              index);
//moves such an edge to the timeline step nearest the source time, leaving a step either side
gboolean waytator_video_edit_move_edge(WaytatorVideoEdit *self,
                                       guint              index,
                                       gint64             source_time);
//sets the fields picked from values on everything from start up to end, splitting at both ends first
gboolean waytator_video_edit_set(WaytatorVideoEdit          *self,
                                 gint64                      start,
                                 gint64                      end,
                                 const WaytatorVideoSegment *values,
                                 WaytatorVideoField          fields);
gboolean waytator_video_edit_set_crop(WaytatorVideoEdit       *self,
                                      const WaytatorVideoCrop *crop);
gboolean waytator_video_edit_set_rotation(WaytatorVideoEdit *self,
                                          int                rotation);

//adds an object and gives its id, or 0 when a locked edit refused it. it goes on the top row, on a new one when that is
//taken at its time, and a blur beneath everything at its time, see waytator_video_objects_add_in_front. the object stays
//the caller's to unref. its ends go on steps of the timeline inside the video, at least one step apart, save that an end
//within a hair of a segment's edge or of another object's end goes exactly there: those can lie between two steps, and
//rounding would have it show a frame too early or too late
guint waytator_video_edit_add_object(WaytatorVideoEdit   *self,
                                     WaytatorVideoObject *object,
                                     gint64               start,
                                     gint64               end);
//ids nothing has are passed over, here and below
gboolean waytator_video_edit_remove_objects(WaytatorVideoEdit *self,
                                            const guint       *ids,
                                            guint              n_ids);

typedef struct {
  guint id;
  gint64 start;
  gint64 end;
} WaytatorVideoObjectTimes;

//moves the ends of objects, putting them where waytator_video_edit_add_object would. one change however many there are,
//and an end that is left as it was stays exactly there. when both ends move by the same amount the object keeps its
//length: an end within a hair of an edge goes there, or back where it was before the group when that is as near as a step,
//or else the start goes on a step, and the other end follows. one that would reach out of the video stops at its end
//instead of getting shorter. several objects moved alike are held back together. when only one end changes the other one
//never moves, however far past it that goes. what comes to be on its row at the same time as something else goes to the
//nearest row beneath that is free, or a new one there
gboolean waytator_video_edit_set_objects_times(WaytatorVideoEdit              *self,
                                               const WaytatorVideoObjectTimes *times,
                                               guint                           n_times);
gboolean waytator_video_edit_set_object_times(WaytatorVideoEdit *self,
                                              guint              id,
                                              gint64             start,
                                              gint64             end);
//the same for a drag, which also takes objects to other rows, see waytator_video_objects_drop. before is the state the drag
//began with, which nothing but the drag has changed since: every move of it goes by that, so what it pushed aside on the
//way is back, and a drag that ends where it began has changed nothing. landings are filled in on a locked edit too
gboolean waytator_video_edit_drag_objects(WaytatorVideoEdit              *self,
                                          const WaytatorVideoState       *before,
                                          const WaytatorVideoObjectTimes *times,
                                          guint                           n_times,
                                          const WaytatorVideoRowAim      *aim,
                                          int                            *landings);
//changes what is drawn and leaves the id, the times and the row. nothing changes when it is drawn the same
gboolean waytator_video_edit_set_object(WaytatorVideoEdit   *self,
                                        guint                id,
                                        WaytatorVideoObject *object);
//the same for several, as one change: objects[i] takes the place of what ids[i] has
gboolean waytator_video_edit_set_objects(WaytatorVideoEdit          *self,
                                         const guint                *ids,
                                         WaytatorVideoObject *const *objects,
                                         guint                       n_ids);
//puts a copy of the objects right after them in time, as far apart from each other as they are, or up against the end
//of the video when there isn't room. each copy goes on the row of its original when that is free, and otherwise where
//something new would. new_ids has room for n_ids and gets the copy of each, 0 for an id nothing has, or is NULL
gboolean waytator_video_edit_duplicate_objects(WaytatorVideoEdit *self,
                                               const guint       *ids,
                                               guint              n_ids,
                                               guint             *new_ids);
//brings objects to the front, in the order they are among each other, on the top row or on new ones above it
gboolean waytator_video_edit_raise_objects(WaytatorVideoEdit *self,
                                           const guint       *ids,
                                           guint              n_ids);

//changes made between these two undo as one, for drags that change the edit as they go. a group that ends as it began
//leaves no step to undo, and what could be redone before it can be again. "changed" is emitted for that too, after the
//group has ended, since what can be undone is then different
void waytator_video_edit_begin_group(WaytatorVideoEdit *self);
void waytator_video_edit_end_group(WaytatorVideoEdit *self);
//ends a group in place of waytator_video_edit_end_group and takes back what was done in it, for a drag that is called
//off. TRUE when there was something to take back, and then "changed" is emitted once, after the history is back as it
//was. only ends it when there is nothing of its own to take back: inside another group, on a locked edit, or after an
//undo in the middle of it. whatever drags has to have let go before it calls either of these, since it hears that
//"changed" too
gboolean waytator_video_edit_cancel_group(WaytatorVideoEdit *self);

gboolean waytator_video_edit_can_undo(WaytatorVideoEdit *self);
gboolean waytator_video_edit_can_redo(WaytatorVideoEdit *self);
gboolean waytator_video_edit_undo(WaytatorVideoEdit *self);
gboolean waytator_video_edit_redo(WaytatorVideoEdit *self);

//a locked edit takes no changes, undo and redo included, for while an export is writing the video it was
//opened from and an edit made meanwhile would be thrown away
void waytator_video_edit_set_locked(WaytatorVideoEdit *self,
                                    gboolean           locked);
gboolean waytator_video_edit_is_locked(WaytatorVideoEdit *self);

//whether the edit differs from the video as it was opened or last exported
gboolean waytator_video_edit_has_unsaved_changes(WaytatorVideoEdit *self);
void waytator_video_edit_mark_saved(WaytatorVideoEdit *self);

G_END_DECLS
