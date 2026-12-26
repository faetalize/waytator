#include "waytator-video-edit.h"

#include <math.h>

#define WAYTATOR_VIDEO_HISTORY_LIMIT 200
//edits put their edges on the timeline's grid, and rounding a source time back and forth at a speed leaves an
//edge a few microseconds either side of its step. far less than any step, so an edge this close counts as on it
#define WAYTATOR_VIDEO_EDGE_SLACK 50
#define WAYTATOR_VIDEO_NEW_OBJECT_LENGTH (3 * WAYTATOR_VIDEO_SECOND)

struct _WaytatorVideoState {
  WaytatorVideoFrames *frames;
  int source_width;
  int source_height;
  gboolean has_audio;
  GArray *segments;
  //where each segment starts on the timeline, and one more for the end
  gint64 *starts;
  //never changed once a state has it, so states with the same objects share one list
  GArray *objects;
  WaytatorVideoCrop crop;
  int rotation;
};

struct _WaytatorVideoEdit {
  GObject parent_instance;

  WaytatorVideoState *state;
  WaytatorVideoState *saved_state;
  GQueue *undo_history;
  GQueue *redo_history;
  guint next_id;
  guint group_depth;
  //whether the newest state to undo to is the one from before the group
  gboolean group_recorded;
  //what could be redone before the group changed anything, for when it turns out not to have
  GQueue *group_redo;
  gboolean locked;
  //the state before the first of a run of changes to the footage, which objects are worked out from after each of them.
  //so nothing is lost for good while an edge is dragged back and forth. NULL when no run is going. a run also ends when
  //the segments change after it took footage in, see waytator_video_edit_commit
  WaytatorVideoState *ripple_base;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoEdit, waytator_video_edit, G_TYPE_OBJECT)

enum {
  SIGNAL_CHANGED,
  N_SIGNALS,
};

static guint waytator_video_edit_signals[N_SIGNALS];

static void
waytator_video_state_clear(gpointer data)
{
  WaytatorVideoState *state = data;

  g_clear_pointer(&state->frames, waytator_video_frames_unref);
  g_clear_pointer(&state->segments, g_array_unref);
  g_clear_pointer(&state->starts, g_free);
  g_clear_pointer(&state->objects, g_array_unref);
}

WaytatorVideoState *
waytator_video_state_ref(WaytatorVideoState *state)
{
  return g_atomic_rc_box_acquire(state);
}

void
waytator_video_state_unref(WaytatorVideoState *state)
{
  g_atomic_rc_box_release_full(state, waytator_video_state_clear);
}

gint64
waytator_video_segment_get_length(const WaytatorVideoSegment *segment)
{
  return MAX(1, llround((double) (segment->source_end - segment->source_start) / segment->speed));
}

//an unfinished copy to change, waytator_video_state_finish makes it usable
static WaytatorVideoState *
waytator_video_state_copy(const WaytatorVideoState *state)
{
  WaytatorVideoState *copy = g_atomic_rc_box_new0(WaytatorVideoState);

  copy->frames = waytator_video_frames_ref(state->frames);
  copy->source_width = state->source_width;
  copy->source_height = state->source_height;
  copy->has_audio = state->has_audio;
  copy->segments = g_array_copy(state->segments);
  copy->objects = g_array_ref(state->objects);
  copy->crop = state->crop;
  copy->rotation = state->rotation;
  return copy;
}

//gives an unfinished state other objects, and takes the list over
static void
waytator_video_state_take_objects(WaytatorVideoState *state,
                                  GArray             *objects)
{
  g_array_unref(state->objects);
  state->objects = objects;
}

static WaytatorVideoSegment *
waytator_video_state_segment(WaytatorVideoState *state,
                             guint               index)
{
  return &g_array_index(state->segments, WaytatorVideoSegment, index);
}

static gboolean
waytator_video_segment_follows(const WaytatorVideoSegment *before,
                               const WaytatorVideoSegment *after)
{
  return after->continues && before->source_end == after->source_start;
}

static gboolean
waytator_video_segment_fields_equal(const WaytatorVideoSegment *first,
                                    const WaytatorVideoSegment *second,
                                    WaytatorVideoField          fields)
{
  if ((fields & WAYTATOR_VIDEO_FIELD_SPEED) != 0 && first->speed != second->speed)
    return FALSE;
  if ((fields & WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL) != 0 && first->flip_horizontal != second->flip_horizontal)
    return FALSE;
  if ((fields & WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL) != 0 && first->flip_vertical != second->flip_vertical)
    return FALSE;
  if ((fields & WAYTATOR_VIDEO_FIELD_MUTE) != 0 && first->mute != second->mute)
    return FALSE;
  if ((fields & WAYTATOR_VIDEO_FIELD_VOLUME) != 0 && first->volume != second->volume)
    return FALSE;
  if ((fields & WAYTATOR_VIDEO_FIELD_PITCH) != 0 && first->pitch != second->pitch)
    return FALSE;
  if ((fields & WAYTATOR_VIDEO_FIELD_PITCH_FOLLOWS_SPEED) != 0
      && first->pitch_follows_speed != second->pitch_follows_speed)
    return FALSE;

  return TRUE;
}

#define WAYTATOR_VIDEO_FIELDS_ALL (WAYTATOR_VIDEO_FIELDS_VIDEO | WAYTATOR_VIDEO_FIELDS_AUDIO)

//pieces that only a setting kept apart go back together once the setting no longer tells them apart
static void
waytator_video_state_merge(WaytatorVideoState *state)
{
  guint index = 1;

  while (index < state->segments->len) {
    WaytatorVideoSegment *before = waytator_video_state_segment(state, index - 1);
    const WaytatorVideoSegment *after = waytator_video_state_segment(state, index);

    if (waytator_video_segment_follows(before, after)
        && waytator_video_segment_fields_equal(before, after, WAYTATOR_VIDEO_FIELDS_ALL)) {
      before->source_end = after->source_end;
      g_array_remove_index(state->segments, index);
    } else {
      index++;
    }
  }
}

static void
waytator_video_state_layout(WaytatorVideoState *state)
{
  gint64 time = 0;

  g_free(state->starts);
  state->starts = g_new(gint64, state->segments->len + 1);
  for (guint i = 0; i < state->segments->len; i++) {
    state->starts[i] = time;
    time += waytator_video_segment_get_length(waytator_video_state_segment(state, i));
  }
  state->starts[state->segments->len] = time;
}

static void
waytator_video_state_finish(WaytatorVideoState *state)
{
  waytator_video_state_merge(state);
  waytator_video_state_layout(state);
}

static gboolean
waytator_video_state_footage_equal(const WaytatorVideoState *first,
                                   const WaytatorVideoState *second)
{
  if (first->segments->len != second->segments->len
      || first->rotation != second->rotation
      || memcmp(&first->crop, &second->crop, sizeof first->crop) != 0)
    return FALSE;

  for (guint i = 0; i < first->segments->len; i++) {
    const WaytatorVideoSegment *left = &g_array_index(first->segments, WaytatorVideoSegment, i);
    const WaytatorVideoSegment *right = &g_array_index(second->segments, WaytatorVideoSegment, i);

    if (left->source_start != right->source_start
        || left->source_end != right->source_end
        || !waytator_video_segment_fields_equal(left, right, WAYTATOR_VIDEO_FIELDS_ALL))
      return FALSE;
  }

  return TRUE;
}

//whether two states have the same objects at the same times, give or take the slack. without any they have to be the very
//same ones, on the same rows. which rows they are on doesn't matter to what comes out as long as they are in the same order
static gboolean
waytator_video_state_objects_equal(const WaytatorVideoState *first,
                                   const WaytatorVideoState *second,
                                   gint64                    slack)
{
  if (first->objects == second->objects)
    return TRUE;
  if (first->objects->len != second->objects->len)
    return FALSE;

  for (guint i = 0; i < first->objects->len; i++) {
    const WaytatorVideoPlacedObject *left = waytator_video_objects_get(first->objects, i);
    const WaytatorVideoPlacedObject *right = waytator_video_objects_get(second->objects, i);

    if ((slack == 0 && (left->id != right->id || left->row != right->row))
        || ABS(left->start - right->start) > slack
        || ABS(left->end - right->end) > slack
        || !waytator_video_object_equal(left->object, right->object))
      return FALSE;
  }

  return TRUE;
}

gboolean
waytator_video_state_equal(const WaytatorVideoState *first,
                           const WaytatorVideoState *second)
{
  if (first == second)
    return TRUE;

  //following footage there and back at a speed can move an object by a few microseconds, which shows nowhere
  return waytator_video_state_footage_equal(first, second)
      && waytator_video_state_objects_equal(first, second, WAYTATOR_VIDEO_EDGE_SLACK);
}

//whether two states have the same segments in the same order, wherever their edges are
static gboolean
waytator_video_state_same_segments(const WaytatorVideoState *first,
                                   const WaytatorVideoState *second)
{
  if (first->segments->len != second->segments->len)
    return FALSE;

  for (guint i = 0; i < first->segments->len; i++) {
    const WaytatorVideoSegment *left = &g_array_index(first->segments, WaytatorVideoSegment, i);
    const WaytatorVideoSegment *right = &g_array_index(second->segments, WaytatorVideoSegment, i);

    if (left->id != right->id || left->continues != right->continues)
      return FALSE;
  }

  return TRUE;
}

gboolean
waytator_video_state_same_footage(const WaytatorVideoState *first,
                                  const WaytatorVideoState *second)
{
  return waytator_video_state_footage_equal(first, second) && waytator_video_state_same_segments(first, second);
}

//whether nothing at all differs, not even the ids
static gboolean
waytator_video_state_identical(const WaytatorVideoState *first,
                               const WaytatorVideoState *second)
{
  return waytator_video_state_same_footage(first, second) && waytator_video_state_objects_equal(first, second, 0);
}

//the time whose segment and objects show at a time. an edge a hair after a step still counts as on it, and the very
//end shows what the last frame does, the way a player stopped at the end does
static gint64
waytator_video_state_shown_time(const WaytatorVideoState *state,
                                gint64                    time)
{
  const gint64 last = waytator_video_state_get_duration(state) - 1;

  return MIN(CLAMP(time, 0, last) + WAYTATOR_VIDEO_EDGE_SLACK, last);
}

const GArray *
waytator_video_state_get_objects(const WaytatorVideoState *state)
{
  return state->objects;
}

//the objects over any of the timeline from first to last, blurs first
static GArray *
waytator_video_state_objects_shown(const WaytatorVideoState *state,
                                   gint64                    first,
                                   gint64                    last)
{
  GArray *shown = waytator_video_objects_new();

  for (int blurs = 1; blurs >= 0; blurs--) {
    for (guint i = 0; i < state->objects->len; i++) {
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(state->objects, i);

      if (placed->start <= last
          && first < placed->end
          && waytator_video_object_is_blur(placed->object) == (blurs == 1))
        waytator_video_objects_add_placed(shown, placed);
    }
  }

  return shown;
}

GArray *
waytator_video_state_objects_at(const WaytatorVideoState *state,
                                gint64                    time)
{
  const gint64 shown = waytator_video_state_shown_time(state, time);

  return waytator_video_state_objects_shown(state, shown, shown);
}

GArray *
waytator_video_state_objects_between(const WaytatorVideoState *state,
                                     gint64                    start,
                                     gint64                    end)
{
  //without the slack, so what starts with the next segment isn't counted to the stretch of the one before
  if (end <= start)
    return waytator_video_objects_new();

  return waytator_video_state_objects_shown(state, start, end - 1);
}

void
waytator_video_state_get_new_object_times(const WaytatorVideoState *state,
                                          WaytatorTool              tool,
                                          gint64                    time,
                                          gint64                   *start,
                                          gint64                   *end)
{
  const gint64 duration = waytator_video_state_get_duration(state);
  const gint64 length = tool == WAYTATOR_TOOL_KEYS ? WAYTATOR_VIDEO_KEYS_LENGTH : WAYTATOR_VIDEO_NEW_OBJECT_LENGTH;
  const gint64 latest = MAX(duration - length, 0);

  *start = waytator_video_state_snap_time(state, MIN(time, latest));
  *end = tool == WAYTATOR_TOOL_BLUR || time >= latest ? duration : *start + length;
}

const WaytatorVideoFrames *
waytator_video_state_get_frames(const WaytatorVideoState *state)
{
  return state->frames;
}

guint
waytator_video_state_get_n_segments(const WaytatorVideoState *state)
{
  return state->segments->len;
}

const WaytatorVideoSegment *
waytator_video_state_get_segment(const WaytatorVideoState *state,
                                 guint                     index)
{
  g_return_val_if_fail(index < state->segments->len, NULL);

  return &g_array_index(state->segments, WaytatorVideoSegment, index);
}

int
waytator_video_state_find_segment(const WaytatorVideoState *state,
                                  guint                     id)
{
  for (guint i = 0; i < state->segments->len; i++) {
    if (g_array_index(state->segments, WaytatorVideoSegment, i).id == id)
      return (int) i;
  }

  return -1;
}

int
waytator_video_state_get_source_width(const WaytatorVideoState *state)
{
  return state->source_width;
}

int
waytator_video_state_get_source_height(const WaytatorVideoState *state)
{
  return state->source_height;
}

WaytatorVideoCrop
waytator_video_state_get_crop(const WaytatorVideoState *state)
{
  return state->crop;
}

int
waytator_video_state_get_rotation(const WaytatorVideoState *state)
{
  return state->rotation;
}

void
waytator_video_state_get_output_size(const WaytatorVideoState *state,
                                     int                      *width,
                                     int                      *height)
{
  const gboolean sideways = state->rotation % 2 == 1;

  if (width != NULL)
    *width = sideways ? state->crop.height : state->crop.width;
  if (height != NULL)
    *height = sideways ? state->crop.width : state->crop.height;
}

gboolean
waytator_video_state_has_audio(const WaytatorVideoState *state)
{
  return state->has_audio;
}

gint64
waytator_video_state_get_duration(const WaytatorVideoState *state)
{
  return state->starts[state->segments->len];
}

gint64
waytator_video_state_get_segment_start(const WaytatorVideoState *state,
                                       guint                     index)
{
  g_return_val_if_fail(index <= state->segments->len, 0);

  return state->starts[index];
}

gint64
waytator_video_state_get_segment_end(const WaytatorVideoState *state,
                                     guint                     index)
{
  g_return_val_if_fail(index < state->segments->len, 0);

  return state->starts[index + 1];
}

guint
waytator_video_state_segment_at(const WaytatorVideoState *state,
                                gint64                    time)
{
  guint low = 0;
  guint high = state->segments->len;

  if (high == 0)
    return 0;

  //the last segment to start at or before the time
  while (high - low > 1) {
    const guint middle = low + (high - low) / 2;

    if (state->starts[middle] <= time)
      low = middle;
    else
      high = middle;
  }

  return low;
}

//the source time a timeline time inside a segment plays, kept inside the segment
static gint64
waytator_video_state_source_in_segment(const WaytatorVideoState *state,
                                       guint                     index,
                                       gint64                    time)
{
  const WaytatorVideoSegment *segment = &g_array_index(state->segments, WaytatorVideoSegment, index);
  const gint64 offset = llround((double) (time - state->starts[index]) * segment->speed);

  return CLAMP(segment->source_start + offset, segment->source_start, segment->source_end - 1);
}

gboolean
waytator_video_state_to_source(const WaytatorVideoState *state,
                               gint64                    time,
                               guint                    *segment_index,
                               gint64                   *source_time)
{
  guint index;

  if (state->segments->len == 0 || time < 0 || time >= waytator_video_state_get_duration(state))
    return FALSE;

  index = waytator_video_state_segment_at(state, time);
  if (segment_index != NULL)
    *segment_index = index;
  if (source_time != NULL)
    *source_time = waytator_video_state_source_in_segment(state, index, time);
  return TRUE;
}

gboolean
waytator_video_state_frame_at(const WaytatorVideoState *state,
                              gint64                    time,
                              guint                    *segment_index,
                              guint                    *frame)
{
  const gint64 duration = waytator_video_state_get_duration(state);
  guint index;
  gint64 source_time;

  if (state->segments->len == 0)
    return FALSE;

  index = waytator_video_state_segment_at(state, waytator_video_state_shown_time(state, time));
  time = CLAMP(time, 0, duration - 1);
  source_time = waytator_video_state_source_in_segment(state, index, time);
  if (segment_index != NULL)
    *segment_index = index;
  if (frame != NULL) {
    const WaytatorVideoSegment *segment = &g_array_index(state->segments, WaytatorVideoSegment, index);
    //the grid and the frames are both rounded to microseconds, and a speed up scales the grid's rounding,
    //which can leave a step a hair short of the frame it means. frames are thousands apart, so this is safe
    const gint64 slack = 1 + (gint64) ceil(segment->speed);

    *frame = waytator_video_frames_find(state->frames, MIN(source_time + slack, segment->source_end - 1));
  }
  return TRUE;
}

gint64
waytator_video_state_to_timeline(const WaytatorVideoState *state,
                                 guint                     segment_index,
                                 gint64                    source_time)
{
  const WaytatorVideoSegment *segment;

  g_return_val_if_fail(segment_index < state->segments->len, 0);

  segment = &g_array_index(state->segments, WaytatorVideoSegment, segment_index);
  source_time = CLAMP(source_time, segment->source_start, segment->source_end);
  return state->starts[segment_index]
       + llround((double) (source_time - segment->source_start) / segment->speed);
}

gint64
waytator_video_state_get_n_steps(const WaytatorVideoState *state)
{
  const gint64 duration = waytator_video_state_get_duration(state);
  gint64 last;

  if (duration <= 0)
    return 0;

  //the steps that start before the end, found from an estimate since the grid is rounded
  last = waytator_video_frames_grid_step(state->frames, duration);
  while (last > 0 && waytator_video_frames_grid_time(state->frames, last) >= duration)
    last--;
  while (waytator_video_frames_grid_time(state->frames, last + 1) < duration)
    last++;

  return last + 1;
}

gint64
waytator_video_state_step_time(const WaytatorVideoState *state,
                               gint64                    step)
{
  const gint64 n_steps = waytator_video_state_get_n_steps(state);

  return waytator_video_frames_grid_time(state->frames, CLAMP(step, 0, MAX(n_steps - 1, 0)));
}

gint64
waytator_video_state_time_step(const WaytatorVideoState *state,
                               gint64                    time)
{
  const gint64 n_steps = waytator_video_state_get_n_steps(state);

  return CLAMP(waytator_video_frames_grid_step(state->frames, time), 0, MAX(n_steps - 1, 0));
}

gint64
waytator_video_state_snap_time(const WaytatorVideoState *state,
                               gint64                    time)
{
  return waytator_video_state_step_time(state, waytator_video_state_time_step(state, time));
}

GArray *
waytator_video_state_get_rail_blocks(const WaytatorVideoState *state,
                                     WaytatorVideoRail         rail)
{
  const WaytatorVideoField fields = rail == WAYTATOR_VIDEO_RAIL_VIDEO
                                  ? WAYTATOR_VIDEO_FIELDS_VIDEO
                                  : WAYTATOR_VIDEO_FIELDS_AUDIO;
  GArray *blocks = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoRailBlock));

  for (guint i = 0; i < state->segments->len; i++) {
    const WaytatorVideoSegment *segment = &g_array_index(state->segments, WaytatorVideoSegment, i);
    WaytatorVideoRailBlock *last = blocks->len > 0
                                 ? &g_array_index(blocks, WaytatorVideoRailBlock, blocks->len - 1)
                                 : NULL;

    if (last != NULL) {
      const WaytatorVideoSegment *before = &g_array_index(state->segments, WaytatorVideoSegment, i - 1);

      if (waytator_video_segment_follows(before, segment)
          && waytator_video_segment_fields_equal(before, segment, fields)) {
        last->last = i;
        last->end = state->starts[i + 1];
        continue;
      }
    }

    g_array_append_val(blocks, ((WaytatorVideoRailBlock) {
      .first = i,
      .last = i,
      .start = state->starts[i],
      .end = state->starts[i + 1],
    }));
  }

  return blocks;
}

static void
waytator_video_edit_clear_history(GQueue *history)
{
  g_queue_clear_full(history, (GDestroyNotify) waytator_video_state_unref);
}

static void
waytator_video_edit_finalize(GObject *object)
{
  WaytatorVideoEdit *self = WAYTATOR_VIDEO_EDIT(object);

  g_clear_pointer(&self->state, waytator_video_state_unref);
  g_clear_pointer(&self->saved_state, waytator_video_state_unref);
  g_clear_pointer(&self->ripple_base, waytator_video_state_unref);
  waytator_video_edit_clear_history(self->undo_history);
  waytator_video_edit_clear_history(self->redo_history);
  g_queue_free(self->undo_history);
  waytator_video_edit_clear_history(self->group_redo);
  g_queue_free(self->redo_history);
  g_queue_free(self->group_redo);

  G_OBJECT_CLASS(waytator_video_edit_parent_class)->finalize(object);
}

static void
waytator_video_edit_class_init(WaytatorVideoEditClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);

  object_class->finalize = waytator_video_edit_finalize;

  waytator_video_edit_signals[SIGNAL_CHANGED] = g_signal_new("changed",
                                                            G_TYPE_FROM_CLASS(klass),
                                                            G_SIGNAL_RUN_LAST,
                                                            0,
                                                            NULL,
                                                            NULL,
                                                            NULL,
                                                            G_TYPE_NONE,
                                                            0);
}

static void
waytator_video_edit_init(WaytatorVideoEdit *self)
{
  self->undo_history = g_queue_new();
  self->redo_history = g_queue_new();
  self->group_redo = g_queue_new();
  self->next_id = 1;
}

WaytatorVideoEdit *
waytator_video_edit_new(WaytatorVideoFrames *frames,
                        int                  width,
                        int                  height,
                        gboolean             has_audio)
{
  WaytatorVideoEdit *self;
  WaytatorVideoState *state;

  g_return_val_if_fail(frames != NULL && frames->n_frames > 0, NULL);

  self = g_object_new(WAYTATOR_TYPE_VIDEO_EDIT, NULL);
  state = g_atomic_rc_box_new0(WaytatorVideoState);
  state->frames = waytator_video_frames_ref(frames);
  state->source_width = width;
  state->source_height = height;
  state->has_audio = has_audio;
  state->segments = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoSegment));
  state->objects = waytator_video_objects_new();
  state->crop = (WaytatorVideoCrop) { 0, 0, MAX(2, width & ~1), MAX(2, height & ~1) };
  g_array_append_val(state->segments, ((WaytatorVideoSegment) {
    .id = self->next_id++,
    .source_start = 0,
    .source_end = frames->duration,
    .speed = 1.0,
  }));
  waytator_video_state_finish(state);

  self->state = state;
  self->saved_state = waytator_video_state_ref(state);
  return self;
}

WaytatorVideoState *
waytator_video_edit_get_state(WaytatorVideoEdit *self)
{
  return waytator_video_state_ref(self->state);
}

//where the footage the other segments show ends nearest before a source time, or starts nearest after it. an
//edge growing over footage stops there rather than show it twice
static gint64
waytator_video_state_used_before(const WaytatorVideoState *state,
                                 guint                     index,
                                 gint64                    time)
{
  gint64 limit = 0;

  for (guint i = 0; i < state->segments->len; i++) {
    const WaytatorVideoSegment *other = &g_array_index(state->segments, WaytatorVideoSegment, i);

    if (i != index && other->source_end <= time)
      limit = MAX(limit, other->source_end);
  }

  return limit;
}

static gint64
waytator_video_state_used_after(const WaytatorVideoState *state,
                                guint                     index,
                                gint64                    time)
{
  gint64 limit = state->frames->duration;

  for (guint i = 0; i < state->segments->len; i++) {
    const WaytatorVideoSegment *other = &g_array_index(state->segments, WaytatorVideoSegment, i);

    if (i != index && other->source_start >= time)
      limit = MIN(limit, other->source_start);
  }

  return limit;
}

//whether the footage plays at the same times in two states
static gboolean
waytator_video_state_plays_alike(const WaytatorVideoState *first,
                                 const WaytatorVideoState *second)
{
  if (first->segments->len != second->segments->len)
    return FALSE;

  for (guint i = 0; i < first->segments->len; i++) {
    const WaytatorVideoSegment *left = &g_array_index(first->segments, WaytatorVideoSegment, i);
    const WaytatorVideoSegment *right = &g_array_index(second->segments, WaytatorVideoSegment, i);

    if (left->source_start != right->source_start
        || left->source_end != right->source_end
        || left->speed != right->speed)
      return FALSE;
  }

  return TRUE;
}

//whether a state shows footage that another doesn't
static gboolean
waytator_video_state_shows_more(const WaytatorVideoState *state,
                                const WaytatorVideoState *other)
{
  for (guint i = 0; i < state->segments->len; i++) {
    const WaytatorVideoSegment *segment = &g_array_index(state->segments, WaytatorVideoSegment, i);
    gint64 missing = segment->source_end - segment->source_start;

    //no two segments of a state show the same footage, so none is counted twice
    for (guint j = 0; j < other->segments->len; j++) {
      const WaytatorVideoSegment *shown = &g_array_index(other->segments, WaytatorVideoSegment, j);

      missing -= MAX(0, MIN(segment->source_end, shown->source_end) - MAX(segment->source_start, shown->source_start));
    }
    if (missing > 0)
      return TRUE;
  }

  return FALSE;
}

//objects follow the footage they lie over. each is cut up into the footage it covered before an edit, and that is
//looked for in what the edit left. no two segments show the same footage, so every bit of it is in one place or gone

//footage of an object that one segment shows after the edit. fractions of a microsecond stay in, so an object isn't
//moved by rounding to the source and back
typedef struct {
  guint segment;
  double start;
  double end;
  //too short to say that the object is there. it still joins what plays before and after it: the few microseconds that
  //rounding leaves of fast footage can be a gap longer than that in slow footage
  gboolean sliver;
} WaytatorVideoPiece;

static int
waytator_video_piece_compare(gconstpointer first,
                             gconstpointer second)
{
  const WaytatorVideoPiece *left = first;
  const WaytatorVideoPiece *right = second;

  if (left->segment != right->segment)
    return left->segment < right->segment ? -1 : 1;

  return left->start < right->start ? -1 : left->start > right->start;
}

//whether a length is only there because a cut and the end of an object at the same place were rounded apart. most of
//the object being that short means that the object is
static gboolean
waytator_video_is_sliver(double length,
                         double whole,
                         double speed)
{
  return length / speed <= WAYTATOR_VIDEO_EDGE_SLACK && length * 2 < whole;
}

//adds the pieces of the footage from start up to end that a state shows, which was up against the segment of base at
//index where grows_start and grows_end say so. when that edge has been pulled out since, the footage it took in belongs
//to the object as well, or a blur pulled out with its footage would leave the new part of it uncovered
static void
waytator_video_state_add_pieces(const WaytatorVideoState *base,
                                guint                     index,
                                double                    start,
                                double                    end,
                                gboolean                  grows_start,
                                gboolean                  grows_end,
                                const WaytatorVideoState *state,
                                GArray                   *pieces)
{
  const WaytatorVideoSegment *from = &g_array_index(base->segments, WaytatorVideoSegment, index);

  for (guint i = 0; i < state->segments->len; i++) {
    const WaytatorVideoSegment *segment = &g_array_index(state->segments, WaytatorVideoSegment, i);
    WaytatorVideoPiece piece = { i, MAX(start, segment->source_start), MIN(end, segment->source_end), FALSE };
    double length;

    if (piece.end <= piece.start)
      continue;

    if (grows_start && piece.start == start)
      piece.start = MAX(segment->source_start, waytator_video_state_used_before(base, index, from->source_start));
    if (grows_end && piece.end == end)
      piece.end = MIN(segment->source_end, waytator_video_state_used_after(base, index, from->source_end));
    length = piece.end - piece.start;
    piece.sliver = length < segment->source_end - segment->source_start
                && waytator_video_is_sliver(length, end - start, MAX(from->speed, segment->speed));
    //up against an edge exactly, which is how it is told whether the object carries on in the next segment
    if ((piece.start - segment->source_start) / segment->speed <= WAYTATOR_VIDEO_EDGE_SLACK)
      piece.start = segment->source_start;
    if ((segment->source_end - piece.end) / segment->speed <= WAYTATOR_VIDEO_EDGE_SLACK)
      piece.end = segment->source_end;
    g_array_append_val(pieces, piece);
  }
}

//the footage an object of base covers that a state still shows, in the order it plays there
static GArray *
waytator_video_state_find_pieces(const WaytatorVideoState        *base,
                                 const WaytatorVideoPlacedObject *placed,
                                 const WaytatorVideoState        *state)
{
  GArray *pieces = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoPiece));

  for (guint i = waytator_video_state_segment_at(base, placed->start);
       i < base->segments->len && base->starts[i] < placed->end;
       i++) {
    const WaytatorVideoSegment *segment = &g_array_index(base->segments, WaytatorVideoSegment, i);
    const gint64 start = MAX(placed->start, base->starts[i]);
    const gint64 end = MIN(placed->end, base->starts[i + 1]);
    const gboolean from_edge = start - base->starts[i] <= WAYTATOR_VIDEO_EDGE_SLACK;
    const gboolean to_edge = base->starts[i + 1] - end <= WAYTATOR_VIDEO_EDGE_SLACK;

    if (end - start < base->starts[i + 1] - base->starts[i]
        && waytator_video_is_sliver(end - start, placed->end - placed->start, 1.0))
      continue;

    //an edge is where the segment says it is, working it out from its time could miss it by a little
    waytator_video_state_add_pieces(base,
                                    i,
                                    from_edge
                                      ? segment->source_start
                                      : segment->source_start + (start - base->starts[i]) * segment->speed,
                                    to_edge
                                      ? segment->source_end
                                      : segment->source_start + (end - base->starts[i]) * segment->speed,
                                    from_edge,
                                    to_edge,
                                    state,
                                    pieces);
  }

  g_array_sort(pieces, waytator_video_piece_compare);
  return pieces;
}

//pieces that play one right after the other, from the first to the last that isn't a sliver
typedef struct {
  gint64 start;
  gint64 end;
  double source_start;
} WaytatorVideoRun;

static gboolean
waytator_video_state_piece_follows(const WaytatorVideoState *state,
                                   const WaytatorVideoPiece *before,
                                   const WaytatorVideoPiece *after)
{
  if (after->segment == before->segment)
    return after->start <= before->end;

  return after->segment == before->segment + 1
      && before->end >= g_array_index(state->segments, WaytatorVideoSegment, before->segment).source_end
      && after->start <= g_array_index(state->segments, WaytatorVideoSegment, after->segment).source_start;
}

static GArray *
waytator_video_state_find_runs(const WaytatorVideoState *state,
                               const GArray             *pieces)
{
  GArray *runs = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoRun));

  for (guint i = 0; i < pieces->len;) {
    const WaytatorVideoPiece *first = &g_array_index(pieces, WaytatorVideoPiece, i);
    WaytatorVideoPiece reached = *first;
    WaytatorVideoPiece last = *first;
    const WaytatorVideoSegment *segment;
    WaytatorVideoRun run;

    i++;
    if (first->sliver)
      continue;

    for (; i < pieces->len; i++) {
      const WaytatorVideoPiece *next = &g_array_index(pieces, WaytatorVideoPiece, i);

      if (!waytator_video_state_piece_follows(state, &reached, next))
        break;

      reached.end = next->segment == reached.segment ? MAX(reached.end, next->end) : next->end;
      reached.segment = next->segment;
      if (!next->sliver)
        last = reached;
    }

    segment = &g_array_index(state->segments, WaytatorVideoSegment, first->segment);
    run.source_start = first->start;
    run.start = MIN(state->starts[first->segment] + llround((first->start - segment->source_start) / segment->speed),
                    state->starts[first->segment + 1] - 1);
    segment = &g_array_index(state->segments, WaytatorVideoSegment, last.segment);
    run.end = last.end >= segment->source_end
            ? state->starts[last.segment + 1]
            : state->starts[last.segment] + llround((last.end - segment->source_start) / segment->speed);
    run.end = MAX(run.end, run.start + 1);
    g_array_append_val(runs, run);
  }

  return runs;
}

//the run an object goes on as: the longest, and of those as good as equally long the one from earliest in the source
static guint
waytator_video_runs_choose(const GArray *runs)
{
  guint chosen = 0;
  gint64 longest = 0;

  for (guint i = 0; i < runs->len; i++) {
    const WaytatorVideoRun *run = &g_array_index(runs, WaytatorVideoRun, i);

    longest = MAX(longest, run->end - run->start);
  }

  for (guint i = 0; i < runs->len; i++) {
    const WaytatorVideoRun *run = &g_array_index(runs, WaytatorVideoRun, i);
    const WaytatorVideoRun *best = &g_array_index(runs, WaytatorVideoRun, chosen);

    if (run->end - run->start >= longest - WAYTATOR_VIDEO_EDGE_SLACK
        && (best->end - best->start < longest - WAYTATOR_VIDEO_EDGE_SLACK || run->source_start < best->source_start))
      chosen = i;
  }

  return chosen;
}

//the id for another part of a blur that comes apart. parts it already came apart into earlier in the same run of changes
//keep theirs: they have the same object as the blur, and nothing else can have been added since base. taken are the
//objects that have one already
static guint
waytator_video_objects_part_id(const GArray              *current,
                               const GArray              *base,
                               const GArray              *taken,
                               const WaytatorVideoObject *object,
                               guint                     *next_id)
{
  for (guint i = 0; i < current->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(current, i);

    if (placed->object == object
        && waytator_video_objects_find(base, placed->id) == NULL
        && waytator_video_objects_find(taken, placed->id) == NULL)
      return placed->id;
  }

  return (*next_id)++;
}

//the objects of base where the footage they are over plays in a state. nothing is put on the grid or made any longer
//here: a speed up can leave an object shorter than a step, and slowing the footage down again brings it back whole. they
//stay on their rows. should two of them meet on one, the later makes way for as long as that is so. current is what the
//objects were last worked out as from the same base
static GArray *
waytator_video_state_ripple(const WaytatorVideoState *base,
                            const WaytatorVideoState *state,
                            const GArray             *current,
                            guint                    *next_id)
{
  GArray *objects;

  if (waytator_video_state_plays_alike(base, state))
    return g_array_ref(base->objects);

  objects = waytator_video_objects_new();
  for (guint i = 0; i < base->objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(base->objects, i);
    g_autoptr(GArray) pieces = waytator_video_state_find_pieces(base, placed, state);
    g_autoptr(GArray) runs = waytator_video_state_find_runs(state, pieces);
    const guint chosen = waytator_video_runs_choose(runs);

    if (runs->len > 0) {
      const WaytatorVideoRun *run = &g_array_index(runs, WaytatorVideoRun, chosen);
      const WaytatorVideoPlacedObject whole = { placed->id, run->start, run->end, placed->object, placed->row };

      waytator_video_objects_add_placed(objects, &whole);
    }

    //anything else can only be in one place, but footage a blur no longer covers would show what it hides
    for (guint j = 0; j < runs->len && waytator_video_object_is_blur(placed->object); j++) {
      const WaytatorVideoRun *run = &g_array_index(runs, WaytatorVideoRun, j);
      WaytatorVideoPlacedObject part = { 0, run->start, run->end, placed->object, placed->row };

      if (j == chosen)
        continue;
      part.id = waytator_video_objects_part_id(current, base->objects, objects, placed->object, next_id);
      waytator_video_objects_add_placed(objects, &part);
    }
  }

  waytator_video_objects_arrange(objects);
  return objects;
}

static void
waytator_video_edit_limit_history(WaytatorVideoEdit *self)
{
  while (g_queue_get_length(self->undo_history) > WAYTATOR_VIDEO_HISTORY_LIMIT)
    waytator_video_state_unref(g_queue_pop_tail(self->undo_history));
}

static void
waytator_video_edit_swap_queues(GQueue **first,
                                GQueue **second)
{
  GQueue *queue = *first;

  *first = *second;
  *second = queue;
}

//takes the new state, and only keeps it when it changes something and the edit is not locked. it either has other
//objects or changes something else, and then its objects follow the footage
static gboolean
waytator_video_edit_commit(WaytatorVideoEdit  *self,
                           WaytatorVideoState *state)
{
  const gboolean other_objects = state->objects != self->state->objects;
  gboolean new_run;
  gboolean ripples;

  waytator_video_state_finish(state);
  //footage a run has taken in belongs to the objects at the edge it came in at, which the segments only tell for as long
  //as they are the same ones. a cut through it, or a joint with what comes after it, would leave it with none or with
  //the wrong ones, so from there on objects follow from where they are now
  new_run = self->ripple_base == NULL
         || (!waytator_video_state_same_segments(state, self->state)
             && waytator_video_state_shows_more(self->state, self->ripple_base));
  ripples = !other_objects && !waytator_video_state_plays_alike(state, self->state);
  if (ripples)
    waytator_video_state_take_objects(state,
                                      waytator_video_state_ripple(new_run ? self->state : self->ripple_base,
                                                                  state,
                                                                  self->state->objects,
                                                                  &self->next_id));
  if (self->locked || waytator_video_state_identical(state, self->state)) {
    waytator_video_state_unref(state);
    return FALSE;
  }

  if (other_objects || new_run)
    g_clear_pointer(&self->ripple_base, waytator_video_state_unref);
  if (ripples && new_run)
    self->ripple_base = waytator_video_state_ref(self->state);

  //a group keeps only the state from before its first change
  if (self->group_depth == 0 || !self->group_recorded) {
    g_queue_push_head(self->undo_history, self->state);
    self->group_recorded = self->group_depth > 0;
    if (self->group_recorded) {
      //a group that comes to nothing gives this back, and then it can't have cost the oldest step either
      waytator_video_edit_clear_history(self->group_redo);
      waytator_video_edit_swap_queues(&self->redo_history, &self->group_redo);
    } else {
      waytator_video_edit_limit_history(self);
    }
  } else {
    waytator_video_state_unref(self->state);
  }

  waytator_video_edit_clear_history(self->redo_history);
  self->state = state;
  g_signal_emit(self, waytator_video_edit_signals[SIGNAL_CHANGED], 0);
  return TRUE;
}

//every edit puts its edges on the timeline's grid, the steps the playhead takes, and never on where the source's
//own frames start. a recording only has a new frame when its screen changes, so one frame can show for many
//steps, and an edge put on where it starts would land well before the playhead. the frame showing on either
//side of the edge just carries on. these work on a laid out state

//where a step starts, counting back before zero too, for an edge pulled out past the start of the timeline
static gint64
waytator_video_state_grid_time(const WaytatorVideoState *state,
                               gint64                    step)
{
  return step < 0 ? -waytator_video_frames_grid_time(state->frames, -step)
                  : waytator_video_frames_grid_time(state->frames, step);
}

//the step starting nearest a timeline time
static gint64
waytator_video_state_nearest_step(const WaytatorVideoState *state,
                                  gint64                    time)
{
  const gint64 scale = (gint64) state->frames->rate_den * WAYTATOR_VIDEO_SECOND;
  const gint64 step = (ABS(time) * state->frames->rate_num + scale / 2) / scale;

  return time < 0 ? -step : step;
}

//the first and last steps a segment shows
static gint64
waytator_video_state_first_step(const WaytatorVideoState *state,
                                guint                     index)
{
  const gint64 start = state->starts[index] - WAYTATOR_VIDEO_EDGE_SLACK;
  gint64 step;

  if (start <= 0)
    return 0;

  step = waytator_video_frames_grid_step(state->frames, start);
  return waytator_video_frames_grid_time(state->frames, step) < start ? step + 1 : step;
}

static gint64
waytator_video_state_last_step(const WaytatorVideoState *state,
                               guint                     index)
{
  return waytator_video_frames_grid_step(state->frames,
                                         MAX(state->starts[index + 1] - WAYTATOR_VIDEO_EDGE_SLACK - 1, 0));
}

//the source time a segment would play at a timeline time, and the other way, carried on past its ends
static gint64
waytator_video_state_source_of(const WaytatorVideoState *state,
                               guint                     index,
                               gint64                    time)
{
  const WaytatorVideoSegment *segment = &g_array_index(state->segments, WaytatorVideoSegment, index);

  return segment->source_start + llround((double) (time - state->starts[index]) * segment->speed);
}

static gint64
waytator_video_state_time_of(const WaytatorVideoState *state,
                             guint                     index,
                             gint64                    source_time)
{
  const WaytatorVideoSegment *segment = &g_array_index(state->segments, WaytatorVideoSegment, index);

  return state->starts[index] + llround((double) (source_time - segment->source_start) / segment->speed);
}

//the source time a segment plays at the start of a step
static gint64
waytator_video_state_step_source(const WaytatorVideoState *state,
                                 guint                     index,
                                 gint64                    step)
{
  return waytator_video_state_source_of(state, index, waytator_video_state_grid_time(state, step));
}

//where an edge dragged to a source time in a segment lands, on the step nearest it
static gint64
waytator_video_state_snap_edge(const WaytatorVideoState *state,
                               guint                     index,
                               gint64                    source_time)
{
  const gint64 time = waytator_video_state_time_of(state, index, source_time);

  return waytator_video_state_step_source(state, index, waytator_video_state_nearest_step(state, time));
}

//makes sure a segment starts at the step showing at the time and gives its index, the number of
//segments for the very end. a new piece reads as the same segment when continues says the cut only
//marks where a setting starts
static guint
waytator_video_state_edge_at(WaytatorVideoState *state,
                             gint64              time,
                             gboolean            continues,
                             guint              *next_id,
                             gboolean           *changed)
{
  const gint64 duration = waytator_video_state_get_duration(state);
  WaytatorVideoSegment *segment;
  WaytatorVideoSegment piece;
  guint index;
  gint64 cut;

  if (time >= duration - WAYTATOR_VIDEO_EDGE_SLACK)
    return state->segments->len;

  //an edge can lie between two steps. a time on one is taken as it is, since the step it falls in starts in the segment
  //before, and a piece of that segment would be cut off
  index = waytator_video_state_segment_at(state, time + WAYTATOR_VIDEO_EDGE_SLACK);
  if (time - state->starts[index] > WAYTATOR_VIDEO_EDGE_SLACK) {
    time = waytator_video_state_snap_time(state, time);
    index = waytator_video_state_segment_at(state, time + WAYTATOR_VIDEO_EDGE_SLACK);
  }
  if (index == 0 && time <= WAYTATOR_VIDEO_EDGE_SLACK)
    return 0;

  segment = waytator_video_state_segment(state, index);
  if (time - state->starts[index] <= WAYTATOR_VIDEO_EDGE_SLACK) {
    //a real cut where a setting already split it turns that edge into a cut
    if (!continues && segment->continues) {
      segment->continues = FALSE;
      *changed = TRUE;
    }

    return index;
  }

  cut = waytator_video_state_source_of(state, index, time);
  piece = *segment;
  piece.id = (*next_id)++;
  piece.source_start = cut;
  piece.continues = continues;
  segment->source_end = cut;
  g_array_insert_val(state->segments, index + 1, piece);
  //laid out again without merging, which would put the pieces straight back together
  waytator_video_state_layout(state);
  *changed = TRUE;
  return index + 1;
}

gboolean
waytator_video_edit_split(WaytatorVideoEdit *self,
                          gint64             time)
{
  WaytatorVideoState *state = waytator_video_state_copy(self->state);
  gboolean changed = FALSE;

  waytator_video_state_layout(state);
  waytator_video_state_edge_at(state, time, FALSE, &self->next_id, &changed);
  if (!changed) {
    waytator_video_state_unref(state);
    return FALSE;
  }

  return waytator_video_edit_commit(self, state);
}

//the segments from start up to end, once both ends are cut. the step showing at end is left out
static gboolean
waytator_video_state_cut_range(WaytatorVideoState *state,
                               gint64              start,
                               gint64              end,
                               guint              *next_id,
                               guint              *first,
                               guint              *n)
{
  gboolean changed = FALSE;
  guint after;

  if (end <= start)
    return FALSE;

  *first = waytator_video_state_edge_at(state, start, TRUE, next_id, &changed);
  after = waytator_video_state_edge_at(state, end, TRUE, next_id, &changed);
  if (after <= *first)
    return FALSE;

  *n = after - *first;
  return TRUE;
}

gboolean
waytator_video_edit_remove(WaytatorVideoEdit *self,
                           gint64             start,
                           gint64             end)
{
  WaytatorVideoState *state = waytator_video_state_copy(self->state);
  guint first;
  guint n;

  waytator_video_state_layout(state);
  if (!waytator_video_state_cut_range(state, start, end, &self->next_id, &first, &n)
      || n >= state->segments->len) {
    //nothing to take out, or all of it, which would leave nothing to edit
    waytator_video_state_unref(state);
    return FALSE;
  }

  g_array_remove_range(state->segments, first, n);
  if (first < state->segments->len)
    waytator_video_state_segment(state, first)->continues = FALSE;

  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_edit_move(WaytatorVideoEdit *self,
                         guint              first,
                         guint              n,
                         guint              before)
{
  WaytatorVideoState *state;
  g_autoptr(GArray) moved = NULL;
  guint destination;

  if (n == 0
      || first + n > self->state->segments->len
      || before > self->state->segments->len
      || (before >= first && before <= first + n))
    return FALSE;

  state = waytator_video_state_copy(self->state);
  moved = g_array_sized_new(FALSE, FALSE, sizeof(WaytatorVideoSegment), n);
  g_array_append_vals(moved, &g_array_index(state->segments, WaytatorVideoSegment, first), n);
  g_array_remove_range(state->segments, first, n);

  //moving cuts the edges it leaves and the edges it lands between
  if (first < state->segments->len)
    waytator_video_state_segment(state, first)->continues = FALSE;
  destination = before > first ? before - n : before;
  g_array_index(moved, WaytatorVideoSegment, 0).continues = FALSE;
  g_array_insert_vals(state->segments, destination, moved->data, n);
  if (destination + n < state->segments->len)
    waytator_video_state_segment(state, destination + n)->continues = FALSE;

  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_edit_trim_start(WaytatorVideoEdit *self,
                               guint              index,
                               gint64             source_time)
{
  WaytatorVideoState *state;
  WaytatorVideoSegment *segment;
  gint64 last;
  gint64 start;

  if (index >= self->state->segments->len)
    return FALSE;

  //the steps are worked out on the state as it is, which is laid out
  state = waytator_video_state_copy(self->state);
  segment = waytator_video_state_segment(state, index);
  //a step is always left
  last = waytator_video_state_step_source(self->state, index, waytator_video_state_last_step(self->state, index));
  start = MAX(waytator_video_state_snap_edge(self->state, index, MAX(source_time, 0)), 0);
  if (start < segment->source_start)
    start = MAX(start, waytator_video_state_used_before(state, index, segment->source_start));
  segment->source_start = MIN(start, MAX(last, segment->source_start));
  segment->continues = FALSE;

  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_edit_trim_end(WaytatorVideoEdit *self,
                             guint              index,
                             gint64             source_time)
{
  WaytatorVideoState *state;
  WaytatorVideoSegment *segment;
  gint64 first;
  gint64 end;

  if (index >= self->state->segments->len)
    return FALSE;

  state = waytator_video_state_copy(self->state);
  segment = waytator_video_state_segment(state, index);
  //a step is always left
  first = waytator_video_state_step_source(self->state, index, waytator_video_state_first_step(self->state, index) + 1);
  end = MIN(waytator_video_state_snap_edge(self->state, index, MIN(source_time, state->frames->duration)),
            state->frames->duration);
  if (end > segment->source_end)
    end = MIN(end, waytator_video_state_used_after(state, index, segment->source_end));
  segment->source_end = MAX(end, MIN(first, segment->source_end));
  if (index + 1 < state->segments->len)
    waytator_video_state_segment(state, index + 1)->continues = FALSE;

  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_state_edge_continues(const WaytatorVideoState *state,
                                    guint                     index)
{
  if (index == 0 || index >= state->segments->len)
    return FALSE;

  return waytator_video_segment_follows(&g_array_index(state->segments, WaytatorVideoSegment, index - 1),
                                        &g_array_index(state->segments, WaytatorVideoSegment, index));
}

gboolean
waytator_video_state_can_join(const WaytatorVideoState *state,
                              guint                     index)
{
  const WaytatorVideoSegment *before;
  const WaytatorVideoSegment *after;

  if (index == 0 || index >= state->segments->len)
    return FALSE;

  before = &g_array_index(state->segments, WaytatorVideoSegment, index - 1);
  after = &g_array_index(state->segments, WaytatorVideoSegment, index);
  return !after->continues && before->source_end == after->source_start;
}

gboolean
waytator_video_edit_join(WaytatorVideoEdit *self,
                         guint              index)
{
  WaytatorVideoState *state;

  if (!waytator_video_state_can_join(self->state, index))
    return FALSE;

  state = waytator_video_state_copy(self->state);
  waytator_video_state_segment(state, index)->continues = TRUE;
  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_edit_move_edge(WaytatorVideoEdit *self,
                              guint              index,
                              gint64             source_time)
{
  WaytatorVideoState *state;
  WaytatorVideoSegment *before;
  WaytatorVideoSegment *after;
  gint64 lowest;
  gint64 highest;
  gint64 edge;

  if (!waytator_video_state_edge_continues(self->state, index))
    return FALSE;

  //a step stays on either side
  lowest = waytator_video_state_step_source(self->state, index - 1,
                                            waytator_video_state_first_step(self->state, index - 1) + 1);
  highest = waytator_video_state_step_source(self->state, index, waytator_video_state_last_step(self->state, index));
  if (lowest > highest)
    return FALSE;

  state = waytator_video_state_copy(self->state);
  before = waytator_video_state_segment(state, index - 1);
  after = waytator_video_state_segment(state, index);
  //the footage carries straight on across the edge, so the time is measured in whichever side it falls in
  edge = waytator_video_state_snap_edge(self->state, source_time < after->source_start ? index - 1 : index, source_time);
  edge = CLAMP(edge, lowest, highest);
  before->source_end = edge;
  after->source_start = edge;

  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_edit_set(WaytatorVideoEdit          *self,
                        gint64                      start,
                        gint64                      end,
                        const WaytatorVideoSegment *values,
                        WaytatorVideoField          fields)
{
  WaytatorVideoState *state = waytator_video_state_copy(self->state);
  guint first;
  guint n;

  waytator_video_state_layout(state);
  if (!waytator_video_state_cut_range(state, start, end, &self->next_id, &first, &n)) {
    waytator_video_state_unref(state);
    return FALSE;
  }

  for (guint i = first; i < first + n; i++) {
    WaytatorVideoSegment *segment = waytator_video_state_segment(state, i);

    if ((fields & WAYTATOR_VIDEO_FIELD_SPEED) != 0)
      segment->speed = CLAMP(values->speed, WAYTATOR_VIDEO_MIN_SPEED, WAYTATOR_VIDEO_MAX_SPEED);
    if ((fields & WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL) != 0)
      segment->flip_horizontal = values->flip_horizontal;
    if ((fields & WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL) != 0)
      segment->flip_vertical = values->flip_vertical;
    if ((fields & WAYTATOR_VIDEO_FIELD_MUTE) != 0)
      segment->mute = values->mute;
    if ((fields & WAYTATOR_VIDEO_FIELD_VOLUME) != 0)
      segment->volume = CLAMP(values->volume, WAYTATOR_VIDEO_MIN_VOLUME, WAYTATOR_VIDEO_MAX_VOLUME);
    if ((fields & WAYTATOR_VIDEO_FIELD_PITCH) != 0)
      segment->pitch = CLAMP(values->pitch, -WAYTATOR_VIDEO_MAX_PITCH, WAYTATOR_VIDEO_MAX_PITCH);
    if ((fields & WAYTATOR_VIDEO_FIELD_PITCH_FOLLOWS_SPEED) != 0)
      segment->pitch_follows_speed = values->pitch_follows_speed;
  }

  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_edit_set_crop(WaytatorVideoEdit       *self,
                             const WaytatorVideoCrop *crop)
{
  const int width = self->state->source_width & ~1;
  const int height = self->state->source_height & ~1;
  WaytatorVideoState *state = waytator_video_state_copy(self->state);
  WaytatorVideoCrop even;

  even.x = CLAMP(crop->x & ~1, 0, width - 2);
  even.y = CLAMP(crop->y & ~1, 0, height - 2);
  even.width = CLAMP(crop->width & ~1, 2, width - even.x);
  even.height = CLAMP(crop->height & ~1, 2, height - even.y);
  state->crop = even;

  return waytator_video_edit_commit(self, state);
}

gboolean
waytator_video_edit_set_rotation(WaytatorVideoEdit *self,
                                 int                rotation)
{
  WaytatorVideoState *state = waytator_video_state_copy(self->state);

  state->rotation = ((rotation % 4) + 4) % 4;
  return waytator_video_edit_commit(self, state);
}

static WaytatorVideoPlacedObject *
waytator_video_objects_entry(GArray *objects,
                             guint   index)
{
  return &g_array_index(objects, WaytatorVideoPlacedObject, index);
}

//-1 when no object has that id
static int
waytator_video_objects_index(const GArray *objects,
                             guint         id)
{
  const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(objects, id);

  return placed != NULL ? (int) (placed - waytator_video_objects_get(objects, 0)) : -1;
}

static gboolean
waytator_video_ids_have(const guint *ids,
                        guint        n_ids,
                        guint        id)
{
  for (guint i = 0; i < n_ids; i++) {
    if (ids[i] == id)
      return TRUE;
  }

  return FALSE;
}

//takes the list over
static gboolean
waytator_video_edit_commit_objects(WaytatorVideoEdit *self,
                                   GArray            *objects)
{
  WaytatorVideoState *state = waytator_video_state_copy(self->state);

  waytator_video_state_take_objects(state, objects);
  return waytator_video_edit_commit(self, state);
}

//the times an object's end goes to exactly when it comes within a hair of them: the edges of the segments and the ends
//of every object but the ones being moved
static GArray *
waytator_video_state_get_edges(const WaytatorVideoState       *state,
                               const WaytatorVideoObjectTimes *moved,
                               guint                           n_moved)
{
  GArray *edges = g_array_new(FALSE, FALSE, sizeof(gint64));

  g_array_append_vals(edges, state->starts, state->segments->len + 1);
  for (guint i = 0; i < state->objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(state->objects, i);
    gboolean moves = FALSE;

    for (guint j = 0; j < n_moved && !moves; j++)
      moves = moved[j].id == placed->id;
    if (!moves) {
      g_array_append_val(edges, placed->start);
      g_array_append_val(edges, placed->end);
    }
  }

  return edges;
}

//moves a time to the edge nearest it, FALSE when there is none within a hair
static gboolean
waytator_video_edges_catch(const GArray *edges,
                           gint64       *time)
{
  gint64 nearest = *time;
  gint64 distance = WAYTATOR_VIDEO_EDGE_SLACK + 1;

  for (guint i = 0; i < edges->len; i++) {
    const gint64 edge = g_array_index(edges, gint64, i);

    if (ABS(edge - *time) < distance) {
      nearest = edge;
      distance = ABS(edge - *time);
    }
  }

  *time = nearest;
  return distance <= WAYTATOR_VIDEO_EDGE_SLACK;
}

//the objects as they were before the group that is going on, or as they are when that changed nothing yet. NULL when the
//footage has changed since and they were somewhere else in it
static const GArray *
waytator_video_edit_get_homes(WaytatorVideoEdit *self)
{
  const WaytatorVideoState *before = self->group_recorded ? g_queue_peek_head(self->undo_history) : self->state;

  return waytator_video_state_plays_alike(before, self->state) ? before->objects : NULL;
}

//the step nearest a time, or home where that is as near, so that a drag that comes back to where it began changes
//nothing. a speed set before an object can leave it between two steps
static gint64
waytator_video_state_step_or_home(const WaytatorVideoState *state,
                                  gint64                    time,
                                  gint64                    home)
{
  const gint64 step = waytator_video_state_grid_time(state, waytator_video_state_nearest_step(state, time));

  return ABS(home - time) <= ABS(step - time) ? home : step;
}

//where an end of an object asked to be at a time goes. home is where it was before, or -1
static gint64
waytator_video_state_place_end(const WaytatorVideoState *state,
                               const GArray             *edges,
                               gint64                    home,
                               gint64                    time)
{
  const gint64 duration = waytator_video_state_get_duration(state);

  time = CLAMP(time, 0, duration);
  if (waytator_video_edges_catch(edges, &time))
    return time;

  time = MIN(waytator_video_state_step_or_home(state, time, home), duration);
  waytator_video_edges_catch(edges, &time);
  return time;
}

//the nearest an end of an object can come to the other one, at a time, and still leave a step between them. at the ends of
//the video there may be less
static gint64
waytator_video_state_nearest_end(const WaytatorVideoState *state,
                                 const GArray             *edges,
                                 gboolean                  is_start,
                                 gint64                    other)
{
  const gint64 shortest = waytator_video_frames_grid_time(state->frames, 1) - WAYTATOR_VIDEO_EDGE_SLACK;
  gint64 time;

  if (is_start) {
    //the last step to start early enough
    time = waytator_video_frames_grid_time(state->frames,
                                           waytator_video_frames_grid_step(state->frames, MAX(other - shortest, 0)));
  } else {
    const gint64 step = waytator_video_frames_grid_step(state->frames, other + shortest);

    //the first step to start late enough
    time = waytator_video_frames_grid_time(state->frames, step);
    if (time < other + shortest)
      time = waytator_video_frames_grid_time(state->frames, step + 1);
    time = MIN(time, waytator_video_state_get_duration(state));
  }

  waytator_video_edges_catch(edges, &time);
  return time;
}

//keeps the ends of an object that is new, or changed at both of them, a step apart by moving its end. where the video ends
//too soon for that the start gives way
static void
waytator_video_state_keep_step(const WaytatorVideoState *state,
                               const GArray             *edges,
                               gint64                   *start,
                               gint64                   *end)
{
  *end = MAX(*end, waytator_video_state_nearest_end(state, edges, FALSE, *start));
  *start = MIN(*start, waytator_video_state_nearest_end(state, edges, TRUE, *end));
}

static void
waytator_video_state_place_ends(const WaytatorVideoState *state,
                                const GArray             *edges,
                                gint64                   *start,
                                gint64                   *end)
{
  *start = waytator_video_state_place_end(state, edges, -1, *start);
  *end = waytator_video_state_place_end(state, edges, -1, *end);
  waytator_video_state_keep_step(state, edges, start, end);
}

WaytatorVideoEdit *
waytator_video_edit_new_with_objects(WaytatorVideoFrames *frames,
                                     int                  width,
                                     int                  height,
                                     gboolean             has_audio,
                                     const GArray        *objects)
{
  WaytatorVideoEdit *self = waytator_video_edit_new(frames, width, height, has_audio);
  g_autoptr(GArray) edges = NULL;
  GArray *placed;
  gint64 latest = 0;

  if (self == NULL || objects == NULL || objects->len == 0)
    return self;

  edges = waytator_video_state_get_edges(self->state, NULL, 0);
  placed = waytator_video_objects_new();
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *object = waytator_video_objects_get(objects, i);
    gint64 start = object->start;
    gint64 end = object->end;

    waytator_video_state_place_ends(self->state, edges, &start, &end);
    //a file can have thousands that follow each other, which there is no need to look for a row for
    if (start >= latest)
      waytator_video_objects_add(placed, self->next_id++, start, end, object->object);
    else
      waytator_video_objects_add_in_front(placed, self->next_id++, start, end, object->object);
    latest = MAX(latest, end);
    g_array_append_val(edges, start);
    g_array_append_val(edges, end);
  }

  waytator_video_objects_arrange(placed);
  //nobody else has the first state yet, which is also the saved one
  waytator_video_state_take_objects(self->state, placed);
  return self;
}

guint
waytator_video_edit_add_object(WaytatorVideoEdit   *self,
                               WaytatorVideoObject *object,
                               gint64               start,
                               gint64               end)
{
  g_autoptr(GArray) edges = NULL;
  GArray *objects;
  guint id;

  g_return_val_if_fail(object != NULL, 0);

  edges = waytator_video_state_get_edges(self->state, NULL, 0);
  waytator_video_state_place_ends(self->state, edges, &start, &end);

  id = self->next_id++;
  objects = waytator_video_objects_copy(self->state->objects);
  waytator_video_objects_add_in_front(objects, id, start, end, object);
  return waytator_video_edit_commit_objects(self, objects) ? id : 0;
}

gboolean
waytator_video_edit_remove_objects(WaytatorVideoEdit *self,
                                   const guint       *ids,
                                   guint              n_ids)
{
  GArray *objects = waytator_video_objects_new();

  for (guint i = 0; i < self->state->objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(self->state->objects, i);

    if (!waytator_video_ids_have(ids, n_ids, placed->id))
      waytator_video_objects_add_placed(objects, placed);
  }

  waytator_video_objects_arrange(objects);
  return waytator_video_edit_commit_objects(self, objects);
}

//how far the object has to move to get to its times, or 0 when it isn't just moved
static gint64
waytator_video_object_times_get_shift(const WaytatorVideoObjectTimes  *times,
                                      const WaytatorVideoPlacedObject *placed)
{
  return times->end - times->start == placed->end - placed->start ? times->start - placed->start : 0;
}

//how far the objects asked to move as far as the one at first really do. they all move by the same, or what was drawn
//together would come apart by a step here and there. home is where the one at first started before, or -1
static gint64
waytator_video_state_place_shift(const WaytatorVideoState       *state,
                                 const GArray                   *edges,
                                 const WaytatorVideoObjectTimes *times,
                                 const int                      *indexes,
                                 guint                           n_times,
                                 guint                           first,
                                 gint64                          home)
{
  const WaytatorVideoPlacedObject *leading = waytator_video_objects_get(state->objects, (guint) indexes[first]);
  const gint64 asked = waytator_video_object_times_get_shift(&times[first], leading);
  gint64 lowest = -leading->start;
  gint64 highest = waytator_video_state_get_duration(state) - leading->end;
  gint64 shift;

  for (guint i = first + 1; i < n_times; i++) {
    if (indexes[i] >= 0) {
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(state->objects, (guint) indexes[i]);

      if (waytator_video_object_times_get_shift(&times[i], placed) == asked) {
        lowest = MAX(lowest, -placed->start);
        highest = MIN(highest, waytator_video_state_get_duration(state) - placed->end);
      }
    }
  }

  shift = CLAMP(asked, lowest, highest);
  if (shift != asked)
    return shift;

  for (int attempt = 0; attempt < 2; attempt++) {
    for (guint i = first; i < n_times; i++) {
      const WaytatorVideoPlacedObject *placed = indexes[i] >= 0
                                              ? waytator_video_objects_get(state->objects, (guint) indexes[i])
                                              : NULL;
      gint64 start;
      gint64 end;

      if (placed == NULL || waytator_video_object_times_get_shift(&times[i], placed) != asked)
        continue;

      start = placed->start + shift;
      if (waytator_video_edges_catch(edges, &start))
        return CLAMP(start - placed->start, lowest, highest);
      end = placed->end + shift;
      if (waytator_video_edges_catch(edges, &end))
        return CLAMP(end - placed->end, lowest, highest);
    }

    //on a step an end can come close to an edge, which is what the second look is for
    shift = waytator_video_state_step_or_home(state, leading->start + shift, home) - leading->start;
    shift = CLAMP(shift, lowest, highest);
  }

  return shift;
}

//the objects of a state with other times, still on their rows. homes are the objects from before, or NULL
static GArray *
waytator_video_state_with_times(const WaytatorVideoState       *state,
                                const GArray                   *homes,
                                const WaytatorVideoObjectTimes *times,
                                guint                           n_times)
{
  g_autoptr(GArray) edges = waytator_video_state_get_edges(state, times, n_times);
  g_autofree int *indexes = g_new(int, n_times);
  GArray *objects = waytator_video_objects_copy(state->objects);

  for (guint i = 0; i < n_times; i++)
    indexes[i] = waytator_video_objects_index(state->objects, times[i].id);

  for (guint i = 0; i < n_times; i++) {
    const WaytatorVideoPlacedObject *home;
    const WaytatorVideoPlacedObject *was;
    WaytatorVideoPlacedObject *placed;
    gint64 asked;

    if (indexes[i] < 0)
      continue;

    home = homes != NULL ? waytator_video_objects_find(homes, times[i].id) : NULL;
    was = waytator_video_objects_get(state->objects, (guint) indexes[i]);
    placed = waytator_video_objects_entry(objects, (guint) indexes[i]);
    asked = waytator_video_object_times_get_shift(&times[i], was);
    if (asked != 0) {
      gboolean seen = FALSE;
      gint64 shift;

      //the first of the objects that move alike takes the others along
      for (guint j = 0; j < i && !seen; j++)
        seen = indexes[j] >= 0
            && waytator_video_object_times_get_shift(&times[j],
                                                     waytator_video_objects_get(state->objects, (guint) indexes[j]))
               == asked;
      if (seen)
        continue;

      shift = waytator_video_state_place_shift(state,
                                               edges,
                                               times,
                                               indexes,
                                               n_times,
                                               i,
                                               home != NULL ? home->start : -1);
      for (guint j = i; j < n_times; j++) {
        if (indexes[j] >= 0) {
          was = waytator_video_objects_get(state->objects, (guint) indexes[j]);
          if (waytator_video_object_times_get_shift(&times[j], was) == asked) {
            placed = waytator_video_objects_entry(objects, (guint) indexes[j]);
            placed->start = was->start + shift;
            placed->end = was->end + shift;
          }
        }
      }
    } else if (times[i].start != was->start || times[i].end != was->end) {
      const gint64 start = home != NULL && home->end == was->end ? home->start : was->start;
      const gint64 end = home != NULL && home->start == was->start ? home->end : was->end;

      if (times[i].start != was->start)
        placed->start = waytator_video_state_place_end(state, edges, home != NULL ? home->start : -1, times[i].start);
      if (times[i].end != was->end)
        placed->end = waytator_video_state_place_end(state, edges, home != NULL ? home->end : -1, times[i].end);
      //the end that is left alone never gives way, however far the other one is taken past it. one that a speed up has
      //left closer than a step stays that close
      if (times[i].end == was->end)
        placed->start = MIN(placed->start,
                            MAX(waytator_video_state_nearest_end(state, edges, TRUE, was->end), start));
      else if (times[i].start == was->start)
        placed->end = MAX(placed->end,
                          MIN(waytator_video_state_nearest_end(state, edges, FALSE, was->start), end));
      else
        waytator_video_state_keep_step(state, edges, &placed->start, &placed->end);
    }
  }

  return objects;
}

//the ids of the objects that have other times in the second list
static GArray *
waytator_video_objects_get_changed(const GArray *before,
                                   const GArray *after)
{
  GArray *ids = g_array_new(FALSE, FALSE, sizeof(guint));

  for (guint i = 0; i < before->len; i++) {
    const WaytatorVideoPlacedObject *was = waytator_video_objects_get(before, i);
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(after, i);

    if (was->start != placed->start || was->end != placed->end)
      g_array_append_val(ids, placed->id);
  }

  return ids;
}

gboolean
waytator_video_edit_set_objects_times(WaytatorVideoEdit              *self,
                                      const WaytatorVideoObjectTimes *times,
                                      guint                           n_times)
{
  GArray *objects = waytator_video_state_with_times(self->state, waytator_video_edit_get_homes(self), times, n_times);
  g_autoptr(GArray) changed = waytator_video_objects_get_changed(self->state->objects, objects);

  waytator_video_objects_drop(objects, (const guint *) changed->data, changed->len, NULL, NULL);
  return waytator_video_edit_commit_objects(self, objects);
}

gboolean
waytator_video_edit_drag_objects(WaytatorVideoEdit              *self,
                                 const WaytatorVideoState       *before,
                                 const WaytatorVideoObjectTimes *times,
                                 guint                           n_times,
                                 const WaytatorVideoRowAim      *aim,
                                 int                            *landings)
{
  g_autofree guint *ids = g_new(guint, n_times);
  GArray *objects = waytator_video_state_with_times(before, before->objects, times, n_times);

  for (guint i = 0; i < n_times; i++)
    ids[i] = times[i].id;
  waytator_video_objects_drop(objects, ids, n_times, aim, landings);
  return waytator_video_edit_commit_objects(self, objects);
}

gboolean
waytator_video_edit_set_object_times(WaytatorVideoEdit *self,
                                     guint              id,
                                     gint64             start,
                                     gint64             end)
{
  return waytator_video_edit_set_objects_times(self, &(WaytatorVideoObjectTimes) { id, start, end }, 1);
}

gboolean
waytator_video_edit_set_object(WaytatorVideoEdit   *self,
                               guint                id,
                               WaytatorVideoObject *object)
{
  return waytator_video_edit_set_objects(self, &id, &object, 1);
}

gboolean
waytator_video_edit_set_objects(WaytatorVideoEdit          *self,
                                const guint                *ids,
                                WaytatorVideoObject *const *objects,
                                guint                       n_ids)
{
  GArray *changed = waytator_video_objects_copy(self->state->objects);

  for (guint i = 0; i < n_ids; i++) {
    const int index = waytator_video_objects_index(changed, ids[i]);
    WaytatorVideoPlacedObject *placed;

    if (index < 0)
      continue;

    placed = waytator_video_objects_entry(changed, (guint) index);
    //one drawn the same stays the very same object, what was drawn of it is still good
    if (!waytator_video_object_equal(placed->object, objects[i])) {
      waytator_video_object_unref(placed->object);
      placed->object = waytator_video_object_ref(objects[i]);
    }
  }

  //strokes that are no longer drawn with the same tool are no longer one word
  waytator_video_objects_arrange(changed);
  return waytator_video_edit_commit_objects(self, changed);
}

gboolean
waytator_video_edit_duplicate_objects(WaytatorVideoEdit *self,
                                      const guint       *ids,
                                      guint              n_ids,
                                      guint             *new_ids)
{
  const GArray *was = self->state->objects;
  g_autofree guint *copies = g_new0(guint, n_ids);
  GArray *objects;
  gint64 first = G_MAXINT64;
  gint64 last = 0;

  for (guint i = 0; i < was->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(was, i);

    if (waytator_video_ids_have(ids, n_ids, placed->id)) {
      first = MIN(first, placed->start);
      last = MAX(last, placed->end);
    }
  }
  for (guint i = 0; i < n_ids; i++) {
    if (waytator_video_objects_find(was, ids[i]) != NULL)
      copies[i] = self->next_id++;
    if (new_ids != NULL)
      new_ids[i] = self->locked ? 0 : copies[i];
  }

  objects = waytator_video_objects_copy(was);
  waytator_video_objects_add_copies(objects,
                                    ids,
                                    copies,
                                    n_ids,
                                    MIN(last - first, waytator_video_state_get_duration(self->state) - last));
  return waytator_video_edit_commit_objects(self, objects);
}

gboolean
waytator_video_edit_raise_objects(WaytatorVideoEdit *self,
                                  const guint       *ids,
                                  guint              n_ids)
{
  GArray *objects = waytator_video_objects_copy(self->state->objects);

  waytator_video_objects_raise(objects, ids, n_ids);
  return waytator_video_edit_commit_objects(self, objects);
}

void
waytator_video_edit_begin_group(WaytatorVideoEdit *self)
{
  if (self->group_depth++ > 0)
    return;

  self->group_recorded = FALSE;
  g_clear_pointer(&self->ripple_base, waytator_video_state_unref);
}

//leaves the group, and once that was the outermost settles what can be redone: with a step of its own to undo there is
//nothing left to redo, and without one it is what it was before the group
static void
waytator_video_edit_leave_group(WaytatorVideoEdit *self,
                                gboolean           has_step)
{
  self->group_depth--;
  if (self->group_depth > 0)
    return;

  g_clear_pointer(&self->ripple_base, waytator_video_state_unref);
  if (has_step) {
    waytator_video_edit_clear_history(self->group_redo);
    waytator_video_edit_limit_history(self);
  } else {
    waytator_video_edit_clear_history(self->redo_history);
    waytator_video_edit_swap_queues(&self->redo_history, &self->group_redo);
  }
  self->group_recorded = FALSE;
}

void
waytator_video_edit_end_group(WaytatorVideoEdit *self)
{
  gboolean nothing;

  g_return_if_fail(self->group_depth > 0);

  nothing = self->group_depth == 1
         && self->group_recorded
         && waytator_video_state_identical(self->state, g_queue_peek_head(self->undo_history));
  if (nothing)
    waytator_video_state_unref(g_queue_pop_head(self->undo_history));
  waytator_video_edit_leave_group(self, !nothing);
  if (nothing)
    g_signal_emit(self, waytator_video_edit_signals[SIGNAL_CHANGED], 0);
}

gboolean
waytator_video_edit_cancel_group(WaytatorVideoEdit *self)
{
  g_return_val_if_fail(self->group_depth > 0, FALSE);

  if (self->group_depth > 1 || !self->group_recorded || self->locked) {
    waytator_video_edit_end_group(self);
    return FALSE;
  }

  waytator_video_state_unref(self->state);
  self->state = g_queue_pop_head(self->undo_history);
  waytator_video_edit_leave_group(self, FALSE);
  g_signal_emit(self, waytator_video_edit_signals[SIGNAL_CHANGED], 0);
  return TRUE;
}

gboolean
waytator_video_edit_can_undo(WaytatorVideoEdit *self)
{
  return !self->locked && !g_queue_is_empty(self->undo_history);
}

gboolean
waytator_video_edit_can_redo(WaytatorVideoEdit *self)
{
  return !self->locked && !g_queue_is_empty(self->redo_history);
}

gboolean
waytator_video_edit_undo(WaytatorVideoEdit *self)
{
  if (self->locked || g_queue_is_empty(self->undo_history))
    return FALSE;

  g_queue_push_head(self->redo_history, self->state);
  self->state = g_queue_pop_head(self->undo_history);
  self->group_recorded = FALSE;
  g_clear_pointer(&self->ripple_base, waytator_video_state_unref);
  g_signal_emit(self, waytator_video_edit_signals[SIGNAL_CHANGED], 0);
  return TRUE;
}

gboolean
waytator_video_edit_redo(WaytatorVideoEdit *self)
{
  if (self->locked || g_queue_is_empty(self->redo_history))
    return FALSE;

  g_queue_push_head(self->undo_history, self->state);
  self->state = g_queue_pop_head(self->redo_history);
  self->group_recorded = FALSE;
  g_clear_pointer(&self->ripple_base, waytator_video_state_unref);
  g_signal_emit(self, waytator_video_edit_signals[SIGNAL_CHANGED], 0);
  return TRUE;
}

void
waytator_video_edit_set_locked(WaytatorVideoEdit *self,
                               gboolean           locked)
{
  self->locked = locked;
}

gboolean
waytator_video_edit_is_locked(WaytatorVideoEdit *self)
{
  return self->locked;
}

gboolean
waytator_video_edit_has_unsaved_changes(WaytatorVideoEdit *self)
{
  return !waytator_video_state_equal(self->state, self->saved_state);
}

void
waytator_video_edit_mark_saved(WaytatorVideoEdit *self)
{
  g_clear_pointer(&self->saved_state, waytator_video_state_unref);
  self->saved_state = waytator_video_state_ref(self->state);
}
