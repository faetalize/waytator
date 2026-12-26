#include "waytator-video-edit.h"

#define MS(ms) ((gint64) (ms) * 1000)

//ten frames at ten a second, every one of them a keyframe
static WaytatorVideoFrames *
make_frames(void)
{
  WaytatorVideoFrames *frames = waytator_video_frames_new(10);

  for (guint i = 0; i < 10; i++) {
    frames->pts[i] = MS(100 * i);
    frames->keyframe[i] = TRUE;
  }
  frames->duration = MS(1000);
  frames->rate_num = 10;
  frames->rate_den = 1;
  return frames;
}

static WaytatorVideoEdit *
make_edit(void)
{
  g_autoptr(WaytatorVideoFrames) frames = make_frames();

  return waytator_video_edit_new(frames, 1921, 1080, TRUE);
}

static guint
frame_at(WaytatorVideoEdit *edit,
         gint64             time)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  guint frame = G_MAXUINT;

  g_assert_true(waytator_video_state_frame_at(state, time, NULL, &frame));
  return frame;
}

static guint
n_segments(WaytatorVideoEdit *edit)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

  return waytator_video_state_get_n_segments(state);
}

static gint64
duration(WaytatorVideoEdit *edit)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

  return waytator_video_state_get_duration(state);
}

static guint
n_blocks(WaytatorVideoEdit *edit,
         WaytatorVideoRail  rail)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  g_autoptr(GArray) blocks = waytator_video_state_get_rail_blocks(state, rail);

  return blocks->len;
}

//the timeline's grid only goes by the rate and the length, so one frame is enough where no frame is looked at
static WaytatorVideoEdit *
make_long_edit(int    rate,
               gint64 length)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(1);

  frames->keyframe[0] = TRUE;
  frames->duration = length;
  frames->rate_num = rate;
  return waytator_video_edit_new(frames, 640, 480, FALSE);
}

static void
set_speed(WaytatorVideoEdit *edit,
          gint64             start,
          gint64             end,
          double             speed)
{
  const WaytatorVideoSegment values = { .speed = speed };

  g_assert_true(waytator_video_edit_set(edit, start, end, &values, WAYTATOR_VIDEO_FIELD_SPEED));
}

static WaytatorStroke *
make_stroke(WaytatorTool tool,
            double       width)
{
  WaytatorStroke *stroke = g_new0(WaytatorStroke, 1);

  stroke->tool = tool;
  stroke->width = width;
  stroke->points = g_array_new(FALSE, FALSE, sizeof(WaytatorPoint));
  return stroke;
}

static guint
add_object(WaytatorVideoEdit *edit,
           WaytatorTool       tool,
           gint64             start,
           gint64             end)
{
  g_autoptr(WaytatorVideoObject) object = waytator_video_object_new(make_stroke(tool, 5.0));

  return waytator_video_edit_add_object(edit, object, start, end);
}

static guint
n_objects(WaytatorVideoEdit *edit)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

  return waytator_video_state_get_objects(state)->len;
}

#define assert_object(edit, id, expected_start, expected_end) \
  G_STMT_START { \
    const guint id_ = (id); \
    g_autoptr(WaytatorVideoState) state_ = waytator_video_edit_get_state(edit); \
    const WaytatorVideoPlacedObject *placed_ = waytator_video_objects_find(waytator_video_state_get_objects(state_), \
                                                                           id_); \
\
    g_assert_nonnull(placed_); \
    g_assert_cmpint(placed_->start, ==, (expected_start)); \
    g_assert_cmpint(placed_->end, ==, (expected_end)); \
  } G_STMT_END

static void
test_new(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  const WaytatorVideoCrop crop = waytator_video_state_get_crop(state);
  int width;
  int height;

  g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 1);
  g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(1000));
  g_assert_cmpint(waytator_video_state_get_n_steps(state), ==, 10);
  //an odd width loses a column, the encoders need even sizes
  g_assert_cmpint(crop.width, ==, 1920);
  waytator_video_state_get_output_size(state, &width, &height);
  g_assert_cmpint(width, ==, 1920);
  g_assert_cmpint(height, ==, 1080);
  g_assert_false(waytator_video_edit_has_unsaved_changes(edit));
  g_assert_false(waytator_video_edit_can_undo(edit));
  g_assert_cmpuint(frame_at(edit, MS(950)), ==, 9);
  //the very end still shows the last frame
  g_assert_cmpuint(frame_at(edit, MS(1000)), ==, 9);
}

static void
test_split(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  g_autoptr(WaytatorVideoState) state = NULL;

  //the cut lands on the start of the step showing
  g_assert_true(waytator_video_edit_split(edit, MS(350)));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 2);
  g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(300));
  g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(300));
  g_assert_cmpuint(waytator_video_state_get_segment(state, 0)->id,
                   !=,
                   waytator_video_state_get_segment(state, 1)->id);
  //a cut shows on both rails even though nothing else differs
  g_assert_cmpuint(n_blocks(edit, WAYTATOR_VIDEO_RAIL_VIDEO), ==, 2);
  g_assert_cmpuint(n_blocks(edit, WAYTATOR_VIDEO_RAIL_AUDIO), ==, 2);
  g_assert_false(waytator_video_edit_split(edit, MS(300)));
  g_assert_false(waytator_video_edit_split(edit, MS(0)));
  g_assert_false(waytator_video_edit_split(edit, MS(1000)));
  g_assert_true(waytator_video_edit_has_unsaved_changes(edit));
}

//a split joins back up, and pieces set differently keep an edge where the setting changes until it no
//longer does, while pieces that don't carry on from each other in the source can't be joined
static void
test_join(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  WaytatorVideoSegment values = { .speed = 2.0 };

  g_assert_true(waytator_video_edit_split(edit, MS(300)));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_false(waytator_video_state_can_join(state, 0));
    g_assert_true(waytator_video_state_can_join(state, 1));
  }
  g_assert_true(waytator_video_edit_join(edit, 1));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 1);
    g_assert_false(waytator_video_state_can_join(state, 1));
  }
  g_assert_true(waytator_video_edit_undo(edit));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 2);
  }

  g_assert_true(waytator_video_edit_set(edit, MS(300), MS(1000), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  g_assert_true(waytator_video_edit_join(edit, 1));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 2);
    g_assert_true(waytator_video_state_edge_continues(state, 1));
  }
  values.speed = 1.0;
  g_assert_true(waytator_video_edit_set(edit, MS(300), MS(650), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 1);
  }

  //the second half first: its end doesn't lead into the first half's start
  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  g_assert_true(waytator_video_edit_move(edit, 1, 1, 0));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_false(waytator_video_state_can_join(state, 1));
  }
  g_assert_false(waytator_video_edit_join(edit, 1));
}

static void
test_set_range(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  WaytatorVideoSegment values = { .mute = TRUE };

  g_assert_true(waytator_video_edit_split(edit, MS(300)));
  g_assert_true(waytator_video_edit_set(edit, MS(500), MS(700), &values, WAYTATOR_VIDEO_FIELD_MUTE));
  g_assert_cmpuint(n_segments(edit), ==, 4);
  //muting splits the sound, the picture still reads as the two pieces the cut made
  g_assert_cmpuint(n_blocks(edit, WAYTATOR_VIDEO_RAIL_VIDEO), ==, 2);
  g_assert_cmpuint(n_blocks(edit, WAYTATOR_VIDEO_RAIL_AUDIO), ==, 4);
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_false(waytator_video_state_get_segment(state, 1)->mute);
    g_assert_true(waytator_video_state_get_segment(state, 2)->mute);
    g_assert_cmpint(waytator_video_state_get_segment(state, 2)->source_start, ==, MS(500));
    g_assert_cmpint(waytator_video_state_get_segment(state, 2)->source_end, ==, MS(700));
    g_assert_false(waytator_video_state_get_segment(state, 3)->mute);
  }

  //once nothing tells them apart the pieces go back together, but the cut stays
  values.mute = FALSE;
  g_assert_true(waytator_video_edit_set(edit, MS(500), MS(700), &values, WAYTATOR_VIDEO_FIELD_MUTE));
  g_assert_cmpuint(n_segments(edit), ==, 2);

  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_cmpuint(n_segments(edit), ==, 4);
  g_assert_true(waytator_video_edit_redo(edit));
  g_assert_cmpuint(n_segments(edit), ==, 2);

  //setting what is already set changes nothing
  g_assert_false(waytator_video_edit_set(edit, 0, MS(1000), &values, WAYTATOR_VIDEO_FIELD_MUTE));
}

static void
test_split_on_setting_edge(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  const WaytatorVideoSegment values = { .flip_horizontal = TRUE };

  g_assert_true(waytator_video_edit_set(edit, MS(400), MS(1000), &values, WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL));
  g_assert_cmpuint(n_blocks(edit, WAYTATOR_VIDEO_RAIL_AUDIO), ==, 1);
  //a cut where the flip starts makes that edge a cut, so it shows on the sound too
  g_assert_true(waytator_video_edit_split(edit, MS(400)));
  g_assert_cmpuint(n_segments(edit), ==, 2);
  g_assert_cmpuint(n_blocks(edit, WAYTATOR_VIDEO_RAIL_AUDIO), ==, 2);
  g_assert_false(waytator_video_edit_split(edit, MS(400)));
}

static void
test_swap_halves(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();

  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  g_assert_true(waytator_video_edit_move(edit, 1, 1, 0));
  g_assert_cmpuint(frame_at(edit, 0), ==, 5);
  g_assert_cmpuint(frame_at(edit, MS(450)), ==, 9);
  g_assert_cmpuint(frame_at(edit, MS(500)), ==, 0);
  g_assert_cmpint(duration(edit), ==, MS(1000));
  //moving to where it already is changes nothing
  g_assert_false(waytator_video_edit_move(edit, 0, 1, 0));
  g_assert_false(waytator_video_edit_move(edit, 0, 1, 1));
  //moving back puts the halves next to each other again, still as two
  g_assert_true(waytator_video_edit_move(edit, 0, 1, 2));
  g_assert_cmpuint(frame_at(edit, 0), ==, 0);
  g_assert_cmpuint(n_segments(edit), ==, 2);
  g_assert_true(waytator_video_edit_has_unsaved_changes(edit));
}

static void
test_speed(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  WaytatorVideoSegment values = { .speed = 2.0 };
  g_autoptr(WaytatorVideoState) state = NULL;

  g_assert_true(waytator_video_edit_set(edit, 0, MS(1000), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(500));
  g_assert_cmpint(waytator_video_state_get_n_steps(state), ==, 5);
  g_assert_cmpuint(frame_at(edit, MS(100)), ==, 2);
  g_assert_cmpuint(frame_at(edit, MS(450)), ==, 9);
  g_assert_cmpint(waytator_video_state_to_timeline(state, 0, MS(600)), ==, MS(300));

  //half speed on the middle only
  values.speed = 0.5;
  g_assert_true(waytator_video_edit_set(edit, MS(100), MS(200), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  //frames 2 and 3 now take 400 ms
  g_assert_cmpint(duration(edit), ==, MS(100) + MS(400) + MS(300));
  g_assert_cmpuint(frame_at(edit, MS(150)), ==, 2);
  g_assert_cmpuint(frame_at(edit, MS(450)), ==, 3);
  g_assert_cmpuint(frame_at(edit, MS(500)), ==, 4);
  g_assert_cmpuint(frame_at(edit, MS(650)), ==, 7);
}

static void
test_remove(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();

  //takes out frames 2 and 3
  g_assert_true(waytator_video_edit_remove(edit, MS(200), MS(400)));
  g_assert_cmpint(duration(edit), ==, MS(800));
  g_assert_cmpuint(frame_at(edit, MS(150)), ==, 1);
  g_assert_cmpuint(frame_at(edit, MS(200)), ==, 4);
  g_assert_cmpuint(n_blocks(edit, WAYTATOR_VIDEO_RAIL_VIDEO), ==, 2);
  //trimming the end of a recording
  g_assert_true(waytator_video_edit_remove(edit, MS(700), MS(800)));
  g_assert_cmpint(duration(edit), ==, MS(700));
  g_assert_cmpuint(frame_at(edit, MS(699)), ==, 8);
  //all of it would leave nothing to edit
  g_assert_false(waytator_video_edit_remove(edit, 0, MS(700)));
  g_assert_false(waytator_video_edit_remove(edit, MS(300), MS(300)));
}

static void
test_trim(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  g_autoptr(WaytatorVideoState) state = NULL;

  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  //trims land on the nearest step
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(240)));
  g_assert_true(waytator_video_edit_trim_start(edit, 1, MS(860)));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(200));
  g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(900));
  g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(300));
  g_clear_pointer(&state, waytator_video_state_unref);

  //always at least a frame, and never past what the source has
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(-50)));
  g_assert_false(waytator_video_edit_trim_start(edit, 1, MS(5000)));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(100));
  g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(900));
  g_clear_pointer(&state, waytator_video_state_unref);

  //pulled back out, an edge takes in what was trimmed and stops where the piece after starts, which it leaves
  //as it was: the footage never shows twice
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(5000)));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(900));
  g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(900));
  g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(1000));
  g_clear_pointer(&state, waytator_video_state_unref);

  //so the start of the piece after has nothing to take in
  g_assert_false(waytator_video_edit_trim_start(edit, 1, MS(-5000)));
}

//split in three with the middle cut out: either side takes the middle back, the end of the first or the start
//of the last, and stops where the other begins without touching it
static void
test_trim_into_gap(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();

  g_assert_true(waytator_video_edit_split(edit, MS(300)));
  g_assert_true(waytator_video_edit_split(edit, MS(600)));
  g_assert_true(waytator_video_edit_remove(edit, MS(300), MS(600)));

  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(440)));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(400));
    g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(600));
  }

  g_assert_true(waytator_video_edit_trim_start(edit, 1, MS(200)));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(400));
    g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(400));
    g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(1000));
  }

  //from the other side alone, the whole middle comes back and no more
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_true(waytator_video_edit_trim_start(edit, 1, MS(-5000)));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(300));
    g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(300));
  }
}

//footage a piece further along shows stops an edge, there is no cut to move
static void
test_trim_stops_at_used(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();

  g_assert_true(waytator_video_edit_split(edit, MS(300)));
  g_assert_true(waytator_video_edit_split(edit, MS(700)));
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(200)));
  //the end goes between the two: 0-200, 700-1000, 300-700
  g_assert_true(waytator_video_edit_move(edit, 2, 1, 1));
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(900)));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, MS(300));
    g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(700));
    g_assert_cmpint(waytator_video_state_get_segment(state, 2)->source_start, ==, MS(300));
    g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(1000));
  }
}

static void
test_group(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();

  waytator_video_edit_begin_group(edit);
  for (int i = 9; i >= 3; i--)
    waytator_video_edit_trim_end(edit, 0, MS(100 * i));
  waytator_video_edit_end_group(edit);
  g_assert_cmpint(duration(edit), ==, MS(300));

  //the whole drag undoes in one go
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_cmpint(duration(edit), ==, MS(1000));
  g_assert_false(waytator_video_edit_can_undo(edit));
  g_assert_false(waytator_video_edit_has_unsaved_changes(edit));
}

//what could be undone and redone each time the edit told that it changed
typedef struct {
  guint n;
  gboolean can_undo;
  gboolean can_redo;
} Heard;

static void
heard_change(WaytatorVideoEdit *edit,
             Heard             *heard)
{
  heard->n++;
  heard->can_undo = waytator_video_edit_can_undo(edit);
  heard->can_redo = waytator_video_edit_can_redo(edit);
}

//a drag that ends where it began was never there: no step to undo, and what was undone before it can still be redone.
//the undo and redo buttons go by "changed", so that has to come once the history is right again
static void
test_group_came_to_nothing(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  guint line = add_object(edit, WAYTATOR_TOOL_LINE, MS(100), MS(300));
  Heard heard = { 0 };

  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  while (waytator_video_edit_undo(edit));
  g_assert_true(waytator_video_edit_redo(edit));
  g_assert_true(waytator_video_edit_undo(edit));
  g_signal_connect(edit, "changed", G_CALLBACK(heard_change), &heard);

  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(700)));
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(1000)));
  g_assert_false(heard.can_redo);
  g_assert_cmpuint(heard.n, ==, 2);
  waytator_video_edit_end_group(edit);
  g_assert_cmpuint(heard.n, ==, 3);
  g_assert_false(heard.can_undo);
  g_assert_true(heard.can_redo);
  g_assert_true(waytator_video_edit_redo(edit));
  assert_object(edit, line, MS(100), MS(300));
  g_assert_true(waytator_video_edit_redo(edit));
  g_assert_cmpuint(n_segments(edit), ==, 2);
  g_assert_false(waytator_video_edit_can_redo(edit));

  //one that did something has a step, and nothing to redo any more
  g_assert_true(waytator_video_edit_undo(edit));
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(400), MS(600)));
  waytator_video_edit_end_group(edit);
  g_assert_true(waytator_video_edit_can_undo(edit));
  g_assert_false(waytator_video_edit_can_redo(edit));

  //a group inside another says nothing about the outer one, which is still one step
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(500), MS(700)));
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(400), MS(600)));
  waytator_video_edit_end_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(600), MS(800)));
  waytator_video_edit_end_group(edit);
  g_assert_true(waytator_video_edit_undo(edit));
  assert_object(edit, line, MS(400), MS(600));

  //another object just like it is not the same one, whoever goes by ids has to hear of it
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_remove_objects(edit, &line, 1));
  add_object(edit, WAYTATOR_TOOL_LINE, MS(400), MS(600));
  waytator_video_edit_end_group(edit);
  g_assert_true(waytator_video_edit_undo(edit));
  assert_object(edit, line, MS(400), MS(600));
}

static void
test_cancel_group(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  const guint line = add_object(edit, WAYTATOR_TOOL_LINE, MS(100), MS(300));
  g_autoptr(WaytatorVideoState) before = NULL;
  Heard heard = { 0 };

  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  g_assert_true(waytator_video_edit_undo(edit));
  before = waytator_video_edit_get_state(edit);
  g_signal_connect(edit, "changed", G_CALLBACK(heard_change), &heard);

  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(400), MS(600)));
  g_assert_true(waytator_video_edit_remove(edit, MS(400), MS(800)));
  g_assert_cmpuint(n_objects(edit), ==, 0);
  g_assert_true(waytator_video_edit_cancel_group(edit));
  g_assert_cmpuint(heard.n, ==, 3);
  g_assert_true(heard.can_undo);
  g_assert_true(heard.can_redo);
  {
    g_autoptr(WaytatorVideoState) after = waytator_video_edit_get_state(edit);

    g_assert_true(after == before);
  }

  //with nothing done there is nothing to take back, and what was done before it stays
  waytator_video_edit_begin_group(edit);
  g_assert_false(waytator_video_edit_cancel_group(edit));
  assert_object(edit, line, MS(100), MS(300));

  //one inside another leaves it to the outer one
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(400), MS(600)));
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(500), MS(700)));
  g_assert_false(waytator_video_edit_cancel_group(edit));
  assert_object(edit, line, MS(500), MS(700));
  g_assert_true(waytator_video_edit_cancel_group(edit));
  assert_object(edit, line, MS(100), MS(300));
  g_assert_true(waytator_video_edit_can_redo(edit));

  //undone in the middle, what was done is the undo's to give back. the step before the group isn't touched
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(400), MS(600)));
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_false(waytator_video_edit_cancel_group(edit));
  assert_object(edit, line, MS(100), MS(300));
  g_assert_true(waytator_video_edit_redo(edit));
  assert_object(edit, line, MS(400), MS(600));
  g_assert_false(waytator_video_edit_can_redo(edit));

  //an export that started meanwhile writes what is there, so that has to stay
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(500), MS(700)));
  waytator_video_edit_set_locked(edit, TRUE);
  g_assert_false(waytator_video_edit_cancel_group(edit));
  waytator_video_edit_set_locked(edit, FALSE);
  assert_object(edit, line, MS(500), MS(700));
  g_assert_true(waytator_video_edit_undo(edit));
  assert_object(edit, line, MS(400), MS(600));
}

//as many steps as are kept can be undone after a drag was called off as before it
static void
test_cancel_group_full_history(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  guint n = 0;

  for (int i = 1; i <= 250; i++)
    g_assert_true(waytator_video_edit_set_rotation(edit, i));

  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  g_assert_true(waytator_video_edit_cancel_group(edit));
  while (waytator_video_edit_undo(edit))
    n++;
  g_assert_cmpuint(n, ==, 200);

  while (waytator_video_edit_redo(edit));
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  waytator_video_edit_end_group(edit);
  for (n = 0; waytator_video_edit_undo(edit);)
    n++;
  g_assert_cmpuint(n, ==, 200);
}

//a saving export locks the edit, as the editor reopens the video it replaces and a change made meanwhile would
//be lost. every way of changing it is refused, undo and redo too, and works again once it is unlocked
static void
test_locked(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  g_autoptr(WaytatorVideoState) before = NULL;
  g_autoptr(WaytatorVideoState) after = NULL;
  const WaytatorVideoCrop crop = { 100, 50, 800, 402 };
  const WaytatorVideoSegment values = { .speed = 2.0 };
  const guint line = add_object(edit, WAYTATOR_TOOL_LINE, 0, MS(500));
  g_autoptr(WaytatorVideoObject) blur = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_BLUR, 32.0));
  guint copy = 4000;
  guint changes = 0;

  //something to undo and something to redo
  add_object(edit, WAYTATOR_TOOL_ARROW, 0, MS(500));
  g_assert_true(waytator_video_edit_split(edit, MS(500)));
  g_assert_true(waytator_video_edit_split(edit, MS(700)));
  g_assert_true(waytator_video_edit_undo(edit));
  before = waytator_video_edit_get_state(edit);
  g_signal_connect_swapped(edit, "changed", G_CALLBACK(g_atomic_int_inc), &changes);

  waytator_video_edit_set_locked(edit, TRUE);
  g_assert_false(waytator_video_edit_can_undo(edit));
  g_assert_false(waytator_video_edit_can_redo(edit));
  g_assert_false(waytator_video_edit_redo(edit));
  g_assert_false(waytator_video_edit_split(edit, MS(300)));
  g_assert_false(waytator_video_edit_remove(edit, MS(100), MS(200)));
  g_assert_false(waytator_video_edit_move(edit, 0, 1, 2));
  g_assert_false(waytator_video_edit_trim_start(edit, 0, MS(200)));
  g_assert_false(waytator_video_edit_trim_end(edit, 0, MS(300)));
  g_assert_false(waytator_video_edit_join(edit, 1));
  g_assert_false(waytator_video_edit_set(edit, 0, MS(500), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  g_assert_false(waytator_video_edit_set_crop(edit, &crop));
  g_assert_false(waytator_video_edit_set_rotation(edit, 1));
  g_assert_cmpuint(waytator_video_edit_add_object(edit, blur, 0, MS(500)), ==, 0);
  g_assert_false(waytator_video_edit_remove_objects(edit, &line, 1));
  g_assert_false(waytator_video_edit_set_object_times(edit, line, MS(100), MS(200)));
  g_assert_false(waytator_video_edit_set_object(edit, line, blur));
  g_assert_false(waytator_video_edit_raise_objects(edit, &line, 1));
  g_assert_false(waytator_video_edit_duplicate_objects(edit, &line, 1, &copy));
  g_assert_cmpuint(copy, ==, 0);
  g_assert_false(waytator_video_edit_undo(edit));
  after = waytator_video_edit_get_state(edit);
  g_assert_true(after == before);
  g_assert_cmpuint(changes, ==, 0);

  waytator_video_edit_set_locked(edit, FALSE);
  g_assert_true(waytator_video_edit_can_redo(edit));
  g_assert_true(waytator_video_edit_split(edit, MS(300)));
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_cmpuint(changes, ==, 2);
}

//frames at 60 a second land on rounded microseconds, and so does the timeline's grid
static void
test_speed_rounding(void)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(600);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  WaytatorVideoSegment values = { .speed = 2.0 };

  for (guint i = 0; i < 600; i++) {
    frames->pts[i] = (gint64) (i * 1000000.0 / 60.0 + 0.5);
    frames->keyframe[i] = i % 60 == 0;
  }
  frames->duration = MS(10000);
  frames->rate_num = 60;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, 640, 480, FALSE);

  //every step shows the frame it means, not the one before
  state = waytator_video_edit_get_state(edit);
  for (gint64 step = 0; step < 600; step++)
    g_assert_cmpuint(frame_at(edit, waytator_video_state_step_time(state, step)), ==, step);
  g_clear_pointer(&state, waytator_video_state_unref);

  //twice as fast shows every second frame
  g_assert_true(waytator_video_edit_set(edit, 0, MS(10000), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  state = waytator_video_edit_get_state(edit);
  for (gint64 step = 0; step < 300; step++)
    g_assert_cmpuint(frame_at(edit, waytator_video_state_step_time(state, step)), ==, step * 2);
  g_clear_pointer(&state, waytator_video_state_unref);

  values.speed = 3.0;
  g_assert_true(waytator_video_edit_set(edit, 0, MS(10000), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  state = waytator_video_edit_get_state(edit);
  for (gint64 step = 0; step < 200; step++)
    g_assert_cmpuint(frame_at(edit, waytator_video_state_step_time(state, step)), ==, step * 3);
}

//a block played at another speed can end between two steps. taking it out or setting it takes exactly the block, with
//nothing of it left behind up to where it ends
static void
test_block_off_grid(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
  g_autoptr(WaytatorVideoState) before = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  gint64 start;
  gint64 end;

  g_assert_true(waytator_video_edit_split(edit, MS(3000)));
  g_assert_true(waytator_video_edit_split(edit, MS(5000)));
  before = waytator_video_edit_get_state(edit);
  set_speed(edit, MS(3000), MS(5000), 0.7);
  state = waytator_video_edit_get_state(edit);
  start = waytator_video_state_get_segment_start(state, 1);
  end = waytator_video_state_get_segment_end(state, 1);
  g_assert_cmpint(end, ==, 5857143);
  g_clear_pointer(&state, waytator_video_state_unref);

  set_speed(edit, start, end, 1.0);
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 3);
  g_assert_true(waytator_video_state_equal(state, before));
  g_clear_pointer(&state, waytator_video_state_unref);
  g_assert_true(waytator_video_edit_undo(edit));

  g_assert_true(waytator_video_edit_remove(edit, start, end));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpuint(waytator_video_state_get_n_segments(state), ==, 2);
  g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, MS(5000));
  g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(8000));
}

//however far past the end of the video a time is, it means the end
static void
test_all_of_it(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) shown = NULL;

  set_speed(edit, 0, G_MAXINT64, 2.0);
  g_assert_cmpint(duration(edit), ==, MS(500));
  g_assert_cmpuint(frame_at(edit, G_MAXINT64), ==, 9);
  assert_object(edit, add_object(edit, WAYTATOR_TOOL_LINE, MS(200), G_MAXINT64), MS(200), MS(500));
  state = waytator_video_edit_get_state(edit);
  shown = waytator_video_state_objects_at(state, G_MAXINT64);
  g_assert_cmpuint(shown->len, ==, 1);
  g_assert_false(waytator_video_edit_split(edit, G_MAXINT64));
  g_assert_true(waytator_video_edit_remove(edit, MS(300), G_MAXINT64));
  g_assert_cmpint(duration(edit), ==, MS(300));
}

static void
test_move_edge(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  const WaytatorVideoSegment values = { .mute = TRUE };
  g_autoptr(WaytatorVideoState) state = NULL;

  g_assert_true(waytator_video_edit_split(edit, MS(200)));
  g_assert_true(waytator_video_edit_set(edit, MS(500), MS(700), &values, WAYTATOR_VIDEO_FIELD_MUTE));
  state = waytator_video_edit_get_state(edit);
  //a cut is not an edge a setting made
  g_assert_false(waytator_video_state_edge_continues(state, 1));
  g_assert_true(waytator_video_state_edge_continues(state, 2));
  g_assert_false(waytator_video_edit_move_edge(edit, 1, MS(100)));
  g_clear_pointer(&state, waytator_video_state_unref);

  //dragging where the mute starts mutes more without cutting anything
  g_assert_true(waytator_video_edit_move_edge(edit, 2, MS(380)));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpint(waytator_video_state_get_segment(state, 2)->source_start, ==, MS(400));
  g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_end, ==, MS(400));
  g_assert_cmpint(waytator_video_state_get_duration(state), ==, MS(1000));
  g_clear_pointer(&state, waytator_video_state_unref);

  //never past the frame next to the cut
  g_assert_true(waytator_video_edit_move_edge(edit, 2, 0));
  state = waytator_video_edit_get_state(edit);
  g_assert_cmpint(waytator_video_state_get_segment(state, 2)->source_start, ==, MS(300));
}

static void
test_crop_rotation(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  const WaytatorVideoCrop crop = { 101, 51, 801, 403 };
  g_autoptr(WaytatorVideoState) state = NULL;
  WaytatorVideoCrop kept;
  int width;
  int height;

  g_assert_true(waytator_video_edit_set_crop(edit, &crop));
  g_assert_true(waytator_video_edit_set_rotation(edit, -1));
  state = waytator_video_edit_get_state(edit);
  kept = waytator_video_state_get_crop(state);
  g_assert_cmpint(kept.x, ==, 100);
  g_assert_cmpint(kept.y, ==, 50);
  g_assert_cmpint(kept.width, ==, 800);
  g_assert_cmpint(kept.height, ==, 402);
  g_assert_cmpint(waytator_video_state_get_rotation(state), ==, 3);
  waytator_video_state_get_output_size(state, &width, &height);
  g_assert_cmpint(width, ==, 402);
  g_assert_cmpint(height, ==, 800);

  waytator_video_edit_mark_saved(edit);
  g_assert_false(waytator_video_edit_has_unsaved_changes(edit));
}

//a recording that only has frames for the moments the screen changed
static void
test_uneven_frames(void)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(4);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;

  frames->pts[0] = 0;
  frames->pts[1] = MS(17);
  frames->pts[2] = MS(900);
  frames->pts[3] = MS(917);
  frames->keyframe[0] = TRUE;
  frames->duration = MS(2000);
  frames->rate_num = 60;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, 640, 480, FALSE);
  state = waytator_video_edit_get_state(edit);

  g_assert_cmpint(waytator_video_state_get_n_steps(state), ==, 120);
  g_assert_cmpuint(frame_at(edit, waytator_video_state_step_time(state, 30)), ==, 1);
  g_assert_cmpuint(frame_at(edit, waytator_video_state_step_time(state, 54)), ==, 2);
  g_assert_cmpuint(frame_at(edit, waytator_video_state_step_time(state, 119)), ==, 3);
  g_assert_cmpuint(waytator_video_frames_keyframe_before(frames, 3), ==, 0);
  //every step maps back onto itself
  for (gint64 step = 0; step < 120; step++)
    g_assert_cmpint(waytator_video_state_time_step(state, waytator_video_state_step_time(state, step)), ==, step);
}

//edits land on the playhead's step even inside a frame the screen held for a long time, and that frame shows on
//both sides of the edge
static void
test_held_frame(void)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(4);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  const WaytatorVideoSegment values = { .speed = 0.5 };
  gint64 step_30;
  gint64 step_40;

  frames->pts[0] = 0;
  frames->pts[1] = MS(17);
  frames->pts[2] = MS(900);
  frames->pts[3] = MS(917);
  frames->keyframe[0] = TRUE;
  frames->duration = MS(2000);
  frames->rate_num = 60;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, 640, 480, FALSE);
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    step_30 = waytator_video_state_step_time(state, 30);
    step_40 = waytator_video_state_step_time(state, 40);
  }

  //frame 1 shows from 17 ms to 900 ms, the cut still goes where the playhead is
  g_assert_true(waytator_video_edit_split(edit, step_30));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end, ==, step_30);
    g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start, ==, step_30);
  }
  g_assert_cmpuint(frame_at(edit, step_30 - MS(17)), ==, 1);
  g_assert_cmpuint(frame_at(edit, step_30), ==, 1);
  g_assert_false(waytator_video_edit_split(edit, step_30));

  //trimming moves a step at a time, not to where the frame starts or ends
  g_assert_true(waytator_video_edit_trim_end(edit, 0, step_30 - MS(30)));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment(state, 0)->source_end,
                    ==,
                    waytator_video_state_step_time(state, 28));
  }
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_true(waytator_video_edit_trim_start(edit, 1, step_30 + MS(170)));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment(state, 1)->source_start,
                    ==,
                    waytator_video_state_step_time(state, 40));
  }
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_true(waytator_video_edit_undo(edit));

  //taking out part of the hold takes out exactly those steps
  g_assert_true(waytator_video_edit_remove(edit, step_30, step_40));
  g_assert_cmpint(duration(edit), ==, MS(2000) - (step_40 - step_30));
  g_assert_cmpuint(frame_at(edit, step_30), ==, 1);
  g_assert_cmpuint(n_segments(edit), ==, 2);
  g_assert_true(waytator_video_edit_undo(edit));

  //at half speed a step plays half a step of the source, and the cut still lands on the playhead
  g_assert_true(waytator_video_edit_set(edit, 0, MS(2000), &values, WAYTATOR_VIDEO_FIELD_SPEED));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    step_30 = waytator_video_state_step_time(state, 30);
  }
  g_assert_true(waytator_video_edit_split(edit, step_30));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

    g_assert_cmpint(waytator_video_state_get_segment_start(state, 1), >=, step_30 - 50);
    g_assert_cmpint(waytator_video_state_get_segment_start(state, 1), <=, step_30 + 50);
    g_assert_cmpuint(waytator_video_state_segment_at(state, step_30 + 50), ==, 1);
  }
}

//a list keeps its objects whatever becomes of the list or the caller they came from, and a copy of it is another list
static void
test_object_lists(void)
{
  g_autoptr(GArray) copy = NULL;

  {
    g_autoptr(GArray) objects = waytator_video_objects_new();
    g_autoptr(WaytatorVideoObject) line = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 5.0));
    g_autoptr(WaytatorVideoObject) blur = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_BLUR, 32.0));

    waytator_video_objects_add(objects, 7, MS(100), MS(300), line);
    waytator_video_objects_add(objects, 9, MS(200), MS(500), blur);
    copy = waytator_video_objects_copy(objects);
    g_assert_true(waytator_video_objects_same(objects, copy));

    g_array_remove_index(objects, 0);
    g_assert_cmpuint(copy->len, ==, 2);
    g_assert_false(waytator_video_objects_same(objects, copy));
  }

  g_assert_cmpfloat(waytator_video_object_get_stroke(waytator_video_objects_get(copy, 0)->object)->width, ==, 5.0);
  g_assert_cmpint(waytator_video_objects_find(copy, 9)->start, ==, MS(200));
  g_assert_cmpint(waytator_video_objects_find(copy, 9)->end, ==, MS(500));
  g_assert_true(waytator_video_object_is_blur(waytator_video_objects_find(copy, 9)->object));
  g_assert_false(waytator_video_object_is_blur(waytator_video_objects_find(copy, 7)->object));
  g_assert_null(waytator_video_objects_find(copy, 8));
}

//lists are the same by their objects and the order of them. two objects drawn alike are still two, since what was drawn
//of one is kept by the object it is of
static void
test_object_lists_same(void)
{
  g_autoptr(WaytatorVideoObject) line = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 5.0));
  g_autoptr(WaytatorVideoObject) twin = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 5.0));
  g_autoptr(WaytatorVideoObject) thick = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 6.0));
  g_autoptr(GArray) first = waytator_video_objects_new();
  g_autoptr(GArray) second = waytator_video_objects_new();

  g_assert_true(waytator_video_object_equal(line, twin));
  g_assert_false(waytator_video_object_equal(line, thick));

  g_assert_true(waytator_video_objects_same(NULL, first));
  waytator_video_objects_add(first, 1, 0, MS(100), line);
  g_assert_false(waytator_video_objects_same(NULL, first));
  waytator_video_objects_add(second, 1, MS(50), MS(200), line);
  g_assert_true(waytator_video_objects_same(first, second));

  waytator_video_objects_add(first, 2, 0, MS(100), thick);
  waytator_video_objects_add(second, 2, 0, MS(100), twin);
  g_assert_false(waytator_video_objects_same(first, second));
}

static void
test_object_add(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  guint line;
  guint blur;

  //off the grid they go on the nearest step, and at least a step is left
  line = add_object(edit, WAYTATOR_TOOL_LINE, MS(130), MS(480));
  g_assert_cmpuint(line, !=, 0);
  assert_object(edit, line, MS(100), MS(500));
  blur = add_object(edit, WAYTATOR_TOOL_BLUR, MS(600), MS(610));
  g_assert_cmpuint(blur, !=, line);
  assert_object(edit, blur, MS(600), MS(700));
  assert_object(edit, add_object(edit, WAYTATOR_TOOL_LINE, -MS(500), MS(5000)), 0, MS(1000));
  assert_object(edit, add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(1000)), MS(900), MS(1000));
  g_assert_cmpuint(n_objects(edit), ==, 4);
  g_assert_true(waytator_video_edit_has_unsaved_changes(edit));

  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_cmpuint(n_objects(edit), ==, 3);
  g_assert_true(waytator_video_edit_redo(edit));
  g_assert_cmpuint(n_objects(edit), ==, 4);

  g_assert_false(waytator_video_edit_remove_objects(edit, (guint[]) { 4000 }, 1));
  g_assert_true(waytator_video_edit_remove_objects(edit, (guint[]) { line, 4000, blur }, 3));
  g_assert_cmpuint(n_objects(edit), ==, 2);
  g_assert_true(waytator_video_edit_undo(edit));
  assert_object(edit, line, MS(100), MS(500));

  while (waytator_video_edit_undo(edit));
  g_assert_cmpuint(n_objects(edit), ==, 0);
  g_assert_false(waytator_video_edit_has_unsaved_changes(edit));
}

//a cut after a stretch played at another speed can lie between two steps. an object ending or starting there does so
//exactly, or it would show with a frame from the other side
static void
test_object_add_at_edge(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
  g_autoptr(WaytatorVideoState) state = NULL;
  gint64 edge;
  gint64 end;
  guint first;

  set_speed(edit, MS(3000), MS(5000), 0.7);
  state = waytator_video_edit_get_state(edit);
  edge = waytator_video_state_get_segment_start(state, 2);
  g_assert_cmpint(edge, ==, 5857143);

  first = add_object(edit, WAYTATOR_TOOL_LINE, MS(4000), edge - 40);
  assert_object(edit, first, MS(4000), edge);
  assert_object(edit, add_object(edit, WAYTATOR_TOOL_LINE, edge + 40, MS(7000)), edge, MS(7000));
  //too far from it to be meant for it
  assert_object(edit, add_object(edit, WAYTATOR_TOOL_LINE, edge + 60, MS(7000)), 5866667, MS(7000));

  //the end of the video can lie between two steps as well
  end = waytator_video_state_get_duration(state);
  g_assert_cmpint(waytator_video_state_snap_time(state, end), !=, end);
  assert_object(edit, add_object(edit, WAYTATOR_TOOL_LINE, MS(9000), MS(90000)), MS(9000), end);

  //and so can another object, once moved up against that edge
  g_assert_true(waytator_video_edit_set_object_times(edit, first, edge, edge + edge - MS(4000)));
  assert_object(edit,
                add_object(edit, WAYTATOR_TOOL_LINE, edge + edge - MS(4000) - 40, MS(9000)),
                edge + edge - MS(4000),
                MS(9000));
}

//an object shows with exactly the frames of the stretch it is given, and one up to the end with the last frame too. at
//24 a second this video ends a microsecond after its last frame starts
static void
test_objects_at(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(24, MS(4000));
  g_autoptr(WaytatorVideoState) state = NULL;
  gint64 last;
  gint64 edge;
  guint line;
  guint blur;
  guint after;

  set_speed(edit, 0, 166667, 0.25);
  state = waytator_video_edit_get_state(edit);
  last = waytator_video_state_step_time(state, waytator_video_state_get_n_steps(state) - 1);
  edge = waytator_video_state_get_segment_start(state, 1);
  g_assert_cmpint(waytator_video_state_get_duration(state), ==, last + 1);

  line = add_object(edit, WAYTATOR_TOOL_LINE, MS(250), MS(90000));
  blur = add_object(edit, WAYTATOR_TOOL_BLUR, MS(500), MS(1000));
  after = add_object(edit, WAYTATOR_TOOL_LINE, edge, MS(1000));
  g_clear_pointer(&state, waytator_video_state_unref);
  state = waytator_video_edit_get_state(edit);

  for (gint64 step = 0; step < waytator_video_state_get_n_steps(state); step++) {
    const gint64 time = waytator_video_state_step_time(state, step);
    g_autoptr(GArray) shown = waytator_video_state_objects_at(state, time);
    guint segment;

    g_assert_true(waytator_video_state_frame_at(state, time, &segment, NULL));
    g_assert_cmpint(waytator_video_objects_find(shown, line) != NULL, ==, step >= 6);
    g_assert_cmpint(waytator_video_objects_find(shown, blur) != NULL, ==, step >= 12 && step < 24);
    //with the first frame of its segment, not with the one before
    g_assert_cmpint(waytator_video_objects_find(shown, after) != NULL, ==, segment == 1 && step < 24);
  }

  //the very end shows the last frame, and what is on it. a time before the start is the start
  {
    g_autoptr(GArray) end = waytator_video_state_objects_at(state, last + 1);
    g_autoptr(GArray) before = waytator_video_state_objects_at(state, -MS(400));

    g_assert_cmpuint(end->len, ==, 1);
    g_assert_cmpuint(before->len, ==, 0);
  }

  //the blur lies beneath the lines, also from the top row
  g_assert_true(waytator_video_edit_raise_objects(edit, &blur, 1));
  g_clear_pointer(&state, waytator_video_state_unref);
  state = waytator_video_edit_get_state(edit);
  {
    g_autoptr(GArray) shown = waytator_video_state_objects_at(state, MS(750));

    g_assert_cmpuint(shown->len, ==, 3);
    g_assert_cmpuint(waytator_video_objects_get(shown, 0)->id, ==, blur);
    g_assert_cmpuint(waytator_video_objects_get(shown, 1)->id, ==, line);
    g_assert_cmpuint(waytator_video_objects_get(shown, 2)->id, ==, after);
    g_assert_cmpuint(waytator_video_objects_get(waytator_video_state_get_objects(state), 2)->id, ==, blur);
  }
}

static void
test_objects_between(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  const guint first = add_object(edit, WAYTATOR_TOOL_LINE, MS(100), MS(300));
  const guint second = add_object(edit, WAYTATOR_TOOL_BLUR, MS(500), MS(700));
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  const struct {
    gint64 start;
    gint64 end;
    gboolean first;
    gboolean second;
  } stretches[] = {
    { 0, MS(100), FALSE, FALSE },
    { 0, MS(200), TRUE, FALSE },
    { MS(200), MS(600), TRUE, TRUE },
    { MS(300), MS(500), FALSE, FALSE },
    { MS(300), MS(600), FALSE, TRUE },
    { MS(700), MS(1000), FALSE, FALSE },
    { MS(200), MS(200), FALSE, FALSE },
  };

  for (guint i = 0; i < G_N_ELEMENTS(stretches); i++) {
    g_autoptr(GArray) shown = waytator_video_state_objects_between(state, stretches[i].start, stretches[i].end);

    g_test_message("%u", i);
    g_assert_cmpint(waytator_video_objects_find(shown, first) != NULL, ==, stretches[i].first);
    g_assert_cmpint(waytator_video_objects_find(shown, second) != NULL, ==, stretches[i].second);
    if (shown->len == 2)
      g_assert_cmpuint(waytator_video_objects_get(shown, 0)->id, ==, second);
  }
}

static void
assert_order(WaytatorVideoEdit *edit,
             const guint       *ids,
             guint              n_ids)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  const GArray *objects = waytator_video_state_get_objects(state);

  g_assert_cmpuint(objects->len, ==, n_ids);
  for (guint i = 0; i < n_ids; i++)
    g_assert_cmpuint(waytator_video_objects_get(objects, i)->id, ==, ids[i]);
}

static void
test_duplicate_objects(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  const guint first = add_object(edit, WAYTATOR_TOOL_LINE, MS(100), MS(200));
  const guint middle = add_object(edit, WAYTATOR_TOOL_LINE, 0, MS(1000));
  const guint second = add_object(edit, WAYTATOR_TOOL_LINE, MS(200), MS(400));
  guint copies[3] = { 0 };

  //both keep their place next to each other, and lie just above what they are copies of
  g_assert_true(waytator_video_edit_duplicate_objects(edit, (guint[]) { second, 4000, first }, 3, copies));
  g_assert_cmpuint(copies[1], ==, 0);
  assert_order(edit, (guint[]) { first, copies[2], middle, second, copies[0] }, 5);
  assert_object(edit, first, MS(100), MS(200));
  assert_object(edit, copies[2], MS(400), MS(500));
  assert_object(edit, copies[0], MS(500), MS(700));
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_cmpuint(n_objects(edit), ==, 3);

  //with only 0.3 seconds left of the 0.4 it needs, then with none
  g_assert_true(waytator_video_edit_set_object_times(edit, second, MS(300), MS(700)));
  g_assert_true(waytator_video_edit_duplicate_objects(edit, &second, 1, copies));
  assert_object(edit, copies[0], MS(600), MS(1000));
  g_assert_true(waytator_video_edit_duplicate_objects(edit, &middle, 1, copies));
  assert_object(edit, copies[0], 0, MS(1000));

  g_assert_false(waytator_video_edit_duplicate_objects(edit, (guint[]) { 4000 }, 1, NULL));
  g_assert_true(waytator_video_edit_duplicate_objects(edit, &first, 1, NULL));
}

static void
test_raise_objects(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  guint ids[4];

  for (guint i = 0; i < G_N_ELEMENTS(ids); i++)
    ids[i] = add_object(edit, WAYTATOR_TOOL_LINE, 0, MS(500));

  g_assert_true(waytator_video_edit_raise_objects(edit, (guint[]) { ids[2], ids[0] }, 2));
  assert_order(edit, (guint[]) { ids[1], ids[3], ids[0], ids[2] }, 4);
  g_assert_false(waytator_video_edit_raise_objects(edit, &ids[2], 1));
  g_assert_false(waytator_video_edit_raise_objects(edit, (guint[]) { 4000 }, 1));
}

//sets where the objects are before the edits below, so each of them is on its own like one drag is
static void
settle(WaytatorVideoEdit *edit)
{
  waytator_video_edit_begin_group(edit);
  waytator_video_edit_end_group(edit);
}

static void
test_objects_follow_footage(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(10000));
  const guint before = add_object(edit, WAYTATOR_TOOL_LINE, MS(500), MS(1500));
  const guint across = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(5000));
  const guint inside = add_object(edit, WAYTATOR_TOOL_LINE, MS(2500), MS(3500));
  const guint after = add_object(edit, WAYTATOR_TOOL_LINE, MS(6000), MS(8000));

  //a cut on its own moves nothing
  g_assert_true(waytator_video_edit_split(edit, MS(3000)));
  assert_object(edit, across, MS(1000), MS(5000));
  assert_object(edit, inside, MS(2500), MS(3500));
  settle(edit);

  g_assert_true(waytator_video_edit_remove(edit, MS(2000), MS(4000)));
  g_assert_cmpuint(n_objects(edit), ==, 3);
  assert_object(edit, before, MS(500), MS(1500));
  assert_object(edit, across, MS(1000), MS(3000));
  assert_object(edit, after, MS(4000), MS(6000));
  settle(edit);

  //twice as fast it shows half as long
  set_speed(edit, MS(3000), MS(8000), 2.0);
  assert_object(edit, across, MS(1000), MS(3000));
  assert_object(edit, after, MS(3500), MS(4500));
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_true(waytator_video_edit_undo(edit));
  assert_object(edit, inside, MS(2500), MS(3500));
  assert_object(edit, after, MS(6000), MS(8000));

  //the first three seconds go to the end. most of the object across the cut is after it
  g_assert_true(waytator_video_edit_move(edit, 0, 1, 2));
  assert_object(edit, before, MS(7500), MS(8500));
  assert_object(edit, across, MS(8000), MS(10000));
  assert_object(edit, after, MS(3000), MS(5000));
  //and half of this one either way, so it stays with the footage that comes first in the video
  assert_object(edit, inside, MS(9500), MS(10000));
}

//a block that ends between two steps takes what is over it along when it is removed, down to the last frame
static void
test_object_goes_with_block(void)
{
  static const double speeds[] = { 0.3, 0.7, 0.9, 1.1, 1.75, 3.5, 16.0 };

  for (guint i = 0; i < G_N_ELEMENTS(speeds); i++) {
    g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
    g_autoptr(WaytatorVideoState) state = NULL;
    gint64 start;
    gint64 end;
    guint next;

    set_speed(edit, MS(3000), MS(5000), speeds[i]);
    state = waytator_video_edit_get_state(edit);
    start = waytator_video_state_get_segment_start(state, 1);
    end = waytator_video_state_get_segment_end(state, 1);
    add_object(edit, WAYTATOR_TOOL_LINE, start, end);
    next = add_object(edit, WAYTATOR_TOOL_LINE, end, MS(20000));
    settle(edit);

    g_assert_true(waytator_video_edit_remove(edit, start, end));
    g_assert_cmpuint(n_objects(edit), ==, 1);
    assert_object(edit, next, MS(3000), MS(8000));
  }
}

//a cut and the end of an object on the same step can be rounded a microsecond or so apart. that leaves nothing of the
//object on the other side of the cut, and it still reaches it
static void
test_object_beside_cut(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
  g_autoptr(WaytatorVideoEdit) slow = make_long_edit(30, MS(10000));
  guint id;

  //the second step is a microsecond longer than those around it, so moved to the first the object ends after the cut
  id = add_object(edit, WAYTATOR_TOOL_LINE, 33333, 66667);
  g_assert_true(waytator_video_edit_split(edit, 33333));
  g_assert_true(waytator_video_edit_set_object_times(edit, id, 0, 33334));
  assert_object(edit, id, 0, 33334);
  g_assert_true(waytator_video_edit_remove(edit, 0, 33333));
  g_assert_cmpuint(n_objects(edit), ==, 0);
  while (waytator_video_edit_undo(edit));

  //and the first one moved to the second ends before the cut there, but grows when that is pulled out
  id = add_object(edit, WAYTATOR_TOOL_LINE, 0, 33333);
  g_assert_true(waytator_video_edit_split(edit, 33333));
  g_assert_true(waytator_video_edit_trim_end(edit, 1, 66667));
  g_assert_true(waytator_video_edit_set_object_times(edit, id, 33333, 66666));
  assert_object(edit, id, 33333, 66666);
  g_assert_true(waytator_video_edit_trim_end(edit, 1, MS(1000)));
  assert_object(edit, id, 33333, MS(1000));

  //slowed down, a cut can't be on the very step an object ends on, as the source is in whole microseconds too
  set_speed(slow, 0, MS(10000), 0.25);
  for (gint64 step = 3; step < 30; step++) {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(slow);
    const gint64 start = waytator_video_state_step_time(state, step);
    const gint64 end = waytator_video_state_step_time(state, step + 4);

    g_assert_cmpuint(add_object(slow, WAYTATOR_TOOL_LINE, start, end), !=, 0);
    g_assert_true(waytator_video_edit_remove(slow, start, end));
    g_assert_cmpuint(n_objects(slow), ==, 0);
    g_assert_true(waytator_video_edit_undo(slow));
    g_assert_true(waytator_video_edit_undo(slow));
  }
}

//what is cut off an object while an edge is dragged comes back when the edge does, exactly as it was
static void
test_objects_through_drag(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
  g_autoptr(WaytatorVideoState) before = NULL;
  g_autoptr(WaytatorVideoState) after = NULL;
  guint line;
  guint gone;

  set_speed(edit, 0, MS(10000), 0.25);
  line = add_object(edit, WAYTATOR_TOOL_LINE, 33333, MS(39000));
  gone = add_object(edit, WAYTATOR_TOOL_LINE, MS(30000), MS(32000));
  before = waytator_video_edit_get_state(edit);

  waytator_video_edit_begin_group(edit);
  for (gint64 end = MS(9500); end >= MS(1000); end -= MS(500))
    g_assert_true(waytator_video_edit_trim_end(edit, 0, end));
  g_assert_cmpuint(n_objects(edit), ==, 1);
  assert_object(edit, line, 33333, MS(4000));
  for (gint64 end = MS(1500); end <= MS(10000); end += MS(500))
    g_assert_true(waytator_video_edit_trim_end(edit, 0, end));
  waytator_video_edit_end_group(edit);

  after = waytator_video_edit_get_state(edit);
  assert_object(edit, line, 33333, MS(39000));
  assert_object(edit, gone, MS(30000), MS(32000));
  g_assert_true(waytator_video_state_equal(before, after));

  //once the drag is over, what it cut off is gone. the object ends where the footage does, and grows with it
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(5000)));
  settle(edit);
  assert_object(edit, line, 33333, MS(20000));
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(6000)));
  assert_object(edit, line, 33333, MS(24000));
  g_assert_cmpuint(n_objects(edit), ==, 1);

  //a drag starts from what is there, whatever was going on before, and the next edit from what the drag left
  while (waytator_video_edit_undo(edit));
  gone = add_object(edit, WAYTATOR_TOOL_LINE, MS(8000), MS(9000));
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(5000)));
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(10000)));
  g_assert_cmpuint(n_objects(edit), ==, 0);
  waytator_video_edit_end_group(edit);
  while (waytator_video_edit_undo(edit));
  gone = add_object(edit, WAYTATOR_TOOL_LINE, MS(8000), MS(9000));
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(5000)));
  waytator_video_edit_end_group(edit);
  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(10000)));
  g_assert_cmpuint(n_objects(edit), ==, 0);
}

//a speed set and set back in two edits rounds an object by a microsecond, which doesn't make it another video
static void
test_objects_rounded(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
  const guint id = add_object(edit, WAYTATOR_TOOL_LINE, 66667, MS(1000));

  waytator_video_edit_mark_saved(edit);
  set_speed(edit, 0, MS(10000), 3.0);
  settle(edit);
  g_assert_true(waytator_video_edit_has_unsaved_changes(edit));
  set_speed(edit, 0, MS(10000), 1.0);
  assert_object(edit, id, 66666, 999999);
  g_assert_false(waytator_video_edit_has_unsaved_changes(edit));
}

//footage changed in the middle of dragging an object doesn't put the object back
static void
test_objects_mixed_group(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(10000));
  const guint id = add_object(edit, WAYTATOR_TOOL_LINE, MS(2000), MS(3000));

  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_trim_start(edit, 0, MS(1000)));
  assert_object(edit, id, MS(1000), MS(2000));
  g_assert_true(waytator_video_edit_set_object_times(edit, id, MS(6000), MS(7000)));
  g_assert_true(waytator_video_edit_split(edit, MS(6500)));
  assert_object(edit, id, MS(6000), MS(7000));
  g_assert_true(waytator_video_edit_remove(edit, MS(1000), MS(2000)));
  assert_object(edit, id, MS(5000), MS(6000));
  waytator_video_edit_end_group(edit);
  g_assert_true(waytator_video_edit_undo(edit));
  assert_object(edit, id, MS(2000), MS(3000));
}

//footage pulled back in at an edge an object reaches is covered by it, also when the object carries on across the cut
static void
test_objects_grow(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(10000));
  guint across;
  guint first;
  guint second;
  guint clear;

  g_assert_true(waytator_video_edit_remove(edit, MS(3000), MS(5000)));
  across = add_object(edit, WAYTATOR_TOOL_BLUR, MS(2000), MS(4000));
  first = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(3000));
  second = add_object(edit, WAYTATOR_TOOL_LINE, MS(3000), MS(5000));
  clear = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(2900));
  settle(edit);

  g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(4000)));
  assert_object(edit, across, MS(2000), MS(5000));
  assert_object(edit, first, MS(1000), MS(4000));
  assert_object(edit, second, MS(4000), MS(6000));
  assert_object(edit, clear, MS(1000), MS(2900));
  g_assert_true(waytator_video_edit_undo(edit));

  g_assert_true(waytator_video_edit_trim_start(edit, 1, MS(4000)));
  assert_object(edit, across, MS(2000), MS(5000));
  assert_object(edit, first, MS(1000), MS(3000));
  assert_object(edit, second, MS(3000), MS(6000));
  g_assert_cmpuint(n_objects(edit), ==, 4);
}

//footage an edge has just taken in stays with the objects at that edge, whatever is done to the segments next: there is
//no telling from the segments as they are then which edge it came in at
static void
test_objects_grown_then_cut(void)
{
  const WaytatorVideoSegment fast = { .speed = 2.0 };

  for (int then = 0; then < 4; then++) {
    g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
    guint blur;
    guint first;
    guint second;

    g_assert_true(waytator_video_edit_remove(edit, MS(3000), MS(5000)));
    blur = add_object(edit, WAYTATOR_TOOL_BLUR, 0, MS(8000));
    first = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(3000));
    second = add_object(edit, WAYTATOR_TOOL_LINE, MS(3000), MS(5000));

    waytator_video_edit_begin_group(edit);
    g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(4000)));
    assert_object(edit, blur, 0, MS(9000));
    assert_object(edit, first, MS(1000), MS(4000));
    switch (then) {
      case 0:
        //where the edge was
        g_assert_true(waytator_video_edit_split(edit, MS(3000)));
        assert_object(edit, blur, 0, MS(9000));
        assert_object(edit, first, MS(1000), MS(4000));
        assert_object(edit, second, MS(4000), MS(6000));
        //in and out again, and further
        g_assert_true(waytator_video_edit_trim_end(edit, 1, MS(3500)));
        assert_object(edit, first, MS(1000), MS(3500));
        g_assert_true(waytator_video_edit_trim_end(edit, 1, MS(4500)));
        assert_object(edit, blur, 0, MS(9500));
        assert_object(edit, first, MS(1000), MS(4500));
        assert_object(edit, second, MS(4500), MS(6500));
        break;
      case 1:
        g_assert_true(waytator_video_edit_set(edit, MS(3000), MS(4000), &fast, WAYTATOR_VIDEO_FIELD_SPEED));
        assert_object(edit, blur, 0, MS(8500));
        assert_object(edit, first, MS(1000), MS(3500));
        assert_object(edit, second, MS(3500), MS(5500));
        break;
      case 2:
        g_assert_true(waytator_video_edit_remove(edit, MS(2500), MS(3500)));
        assert_object(edit, blur, 0, MS(8000));
        assert_object(edit, first, MS(1000), MS(3000));
        assert_object(edit, second, MS(3000), MS(5000));
        break;
      default:
        //all the way to the other side of the gap, which joins it
        g_assert_true(waytator_video_edit_trim_end(edit, 0, MS(5000)));
        g_assert_true(waytator_video_edit_join(edit, 1));
        g_assert_cmpuint(n_segments(edit), ==, 1);
        assert_object(edit, blur, 0, MS(10000));
        assert_object(edit, first, MS(1000), MS(5000));
        assert_object(edit, second, MS(5000), MS(7000));
        break;
    }
    g_assert_cmpuint(n_objects(edit), ==, 3);

    waytator_video_edit_end_group(edit);
    g_assert_true(waytator_video_edit_undo(edit));
    assert_object(edit, blur, 0, MS(8000));
    assert_object(edit, first, MS(1000), MS(3000));
  }
}

//footage a blur covers stays covered when other footage is moved in between, with a blur on either side
static void
test_blur_comes_apart(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(9000));
  g_autoptr(WaytatorVideoState) apart = NULL;
  g_autoptr(WaytatorVideoState) later = NULL;
  const GArray *objects;
  guint blur;
  guint line;
  guint part;

  g_assert_true(waytator_video_edit_split(edit, MS(3000)));
  g_assert_true(waytator_video_edit_split(edit, MS(6000)));
  blur = add_object(edit, WAYTATOR_TOOL_BLUR, MS(2000), MS(5000));
  line = add_object(edit, WAYTATOR_TOOL_LINE, MS(2000), MS(5000));

  g_assert_true(waytator_video_edit_move(edit, 2, 1, 1));
  assert_object(edit, line, MS(6000), MS(8000));
  assert_object(edit, blur, MS(6000), MS(8000));
  apart = waytator_video_edit_get_state(edit);
  objects = waytator_video_state_get_objects(apart);
  g_assert_cmpuint(objects->len, ==, 3);
  //beside the blur it was part of, on the same row
  part = waytator_video_objects_get(objects, 0)->id;
  g_assert_cmpuint(waytator_video_objects_get(objects, 1)->id, ==, blur);
  g_assert_cmpuint(waytator_video_objects_get(objects, 0)->row, ==, waytator_video_objects_get(objects, 1)->row);
  assert_object(edit, part, MS(2000), MS(3000));
  g_assert_cmpuint(waytator_video_objects_get(objects, 2)->id, ==, line);

  //the next edit leaves it the same object, still selected where it was
  g_assert_true(waytator_video_edit_split(edit, MS(1000)));
  assert_object(edit, part, MS(2000), MS(3000));
  g_assert_cmpuint(n_objects(edit), ==, 3);

  //and with the footage back in place it is one blur again
  g_assert_true(waytator_video_edit_move(edit, 2, 1, 4));
  later = waytator_video_edit_get_state(edit);
  g_assert_cmpuint(waytator_video_state_get_objects(later)->len, ==, 2);
  assert_object(edit, blur, MS(2000), MS(5000));
}

//the source in milliseconds, each looked at in its middle
#define TICK MS(1)

//whether an object covers each tick of the source on a segment, going by nothing but where the tick plays
static void
mark_covered(const WaytatorVideoState        *state,
             guint                            index,
             const WaytatorVideoPlacedObject *placed,
             gboolean                        *covered)
{
  const WaytatorVideoSegment *segment = waytator_video_state_get_segment(state, index);
  const gint64 segment_start = waytator_video_state_get_segment_start(state, index);
  const gint64 segment_end = waytator_video_state_get_segment_end(state, index);
  gint64 start = MAX(placed->start, segment_start);
  gint64 end = MIN(placed->end, segment_end);

  //within a hair of an edge is on it
  if (end - start <= 50)
    return;
  if (start - segment_start <= 50)
    start = segment_start - MS(1);
  if (segment_end - end <= 50)
    end = segment_end + MS(1);

  for (gint64 tick = (segment->source_start + TICK / 2) / TICK; tick * TICK + TICK / 2 < segment->source_end; tick++) {
    const double time = segment_start + (tick * TICK + TICK / 2 - segment->source_start) / segment->speed;

    if (time >= start && time < end)
      covered[tick] = TRUE;
  }
}

//what an object should cover after an edit, tick by tick in the order they play: the footage it covered that is still
//there, and footage that wasn't in the video before from there on up to where some that was starts
static guint
expect_covered(const WaytatorVideoState        *before,
               const WaytatorVideoState        *after,
               const WaytatorVideoPlacedObject *placed,
               guint                            n_ticks,
               gint64                          *ticks,
               guint                           *segments,
               gboolean                        *expected)
{
  g_autofree gboolean *used = g_new0(gboolean, n_ticks);
  g_autofree gboolean *covered = g_new0(gboolean, n_ticks);
  guint n = 0;

  for (guint i = 0; i < waytator_video_state_get_n_segments(before); i++) {
    const WaytatorVideoSegment *segment = waytator_video_state_get_segment(before, i);

    for (gint64 tick = (segment->source_start + TICK / 2) / TICK; tick * TICK + TICK / 2 < segment->source_end; tick++)
      used[tick] = TRUE;
    mark_covered(before, i, placed, covered);
  }

  for (guint i = 0; i < waytator_video_state_get_n_segments(after); i++) {
    const WaytatorVideoSegment *segment = waytator_video_state_get_segment(after, i);
    const gint64 first = (segment->source_start + TICK / 2) / TICK;
    const guint from = n;
    gint64 tick;

    for (tick = first; tick * TICK + TICK / 2 < segment->source_end; tick++, n++) {
      ticks[n] = tick;
      segments[n] = i;
      expected[n] = used[tick] ? covered[tick] : n > from && expected[n - 1];
    }
    for (guint j = n; j-- > from + 1;) {
      if (expected[j] && !used[ticks[j - 1]])
        expected[j - 1] = TRUE;
    }
  }

  return n;
}

//ticks at the ends of what an object covers can go either way by rounding, at 16 times the speed a hair is most of one
static void
check_covered(const WaytatorVideoState        *before,
              const WaytatorVideoState        *after,
              const WaytatorVideoPlacedObject *placed)
{
  const guint n_ticks = (guint) (waytator_video_state_get_frames(after)->duration / TICK) + 1;
  const GArray *objects = waytator_video_state_get_objects(after);
  g_autofree gint64 *ticks = g_new(gint64, n_ticks);
  g_autofree guint *segments = g_new(guint, n_ticks);
  g_autofree gboolean *expected = g_new0(gboolean, n_ticks);
  g_autofree gboolean *covered = g_new0(gboolean, n_ticks);
  const guint n = expect_covered(before, after, placed, n_ticks, ticks, segments, expected);
  const gboolean blur = waytator_video_object_is_blur(placed->object);
  double longest = 0.0;
  double length = 0.0;
  double kept = 0.0;
  guint wrong = 0;
  guint n_parts = 0;

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *part = waytator_video_objects_get(objects, i);

    //the parts of one that came apart share its object, and no two were added with the same one
    if (part->object == placed->object) {
      n_parts++;
      kept += (double) (part->end - part->start);
      for (guint j = 0; j < waytator_video_state_get_n_segments(after); j++)
        mark_covered(after, j, part, covered);
    }
  }
  g_assert_cmpuint(n_parts, <=, blur ? n_ticks : 1);

  for (guint i = 0; i < n; i++) {
    const double speed = waytator_video_state_get_segment(after, segments[i])->speed;

    length = expected[i] ? length + TICK / speed : 0.0;
    longest = MAX(longest, length);
    //a blur covers all of it and nothing else. anything else covers nothing else, and as much as the longest stretch
    wrong = covered[ticks[i]] != expected[i] && (blur || covered[ticks[i]]) ? wrong + 1 : 0;
    g_assert_cmpuint(wrong, <=, 2);
  }

  if (!blur)
    g_assert_cmpfloat(ABS(kept - longest), <=, 3.0 * TICK / WAYTATOR_VIDEO_MIN_SPEED);
}

//whether footage was taken in since before when an edit made other segments of what was there. what objects cover from
//then on goes by where they were just before that edit
static gboolean
cuts_what_grew(const WaytatorVideoState *before,
               const WaytatorVideoState *previous,
               const WaytatorVideoState *after)
{
  const guint n = waytator_video_state_get_n_segments(previous);
  gboolean same = waytator_video_state_get_n_segments(after) == n;

  for (guint i = 0; i < n && same; i++) {
    const WaytatorVideoSegment *was = waytator_video_state_get_segment(previous, i);
    const WaytatorVideoSegment *is = waytator_video_state_get_segment(after, i);

    same = was->id == is->id && was->continues == is->continues;
  }

  for (guint i = 0; i < n && !same; i++) {
    const WaytatorVideoSegment *segment = waytator_video_state_get_segment(previous, i);
    gint64 time = segment->source_start;

    //from one segment that shows the footage to the next, looking through all of them again each time
    for (guint j = 0; j < waytator_video_state_get_n_segments(before); j++) {
      const WaytatorVideoSegment *shown = waytator_video_state_get_segment(before, j);

      if (shown->source_start <= time && time < shown->source_end) {
        time = shown->source_end;
        j = G_MAXUINT;
      }
    }
    if (time < segment->source_end)
      return TRUE;
  }

  return FALSE;
}

static gint64
random_time(GRand  *random,
            gint64  length)
{
  return (gint64) (g_rand_double(random) * (double) length);
}

static gboolean
random_edit(WaytatorVideoEdit *edit,
            GRand             *random)
{
  static const double speeds[] = { 0.25, 0.3, 0.5, 0.7, 0.9, 1.0, 1.0, 1.0, 1.1, 1.75, 2.0, 3.5, 16.0 };
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  const guint n = waytator_video_state_get_n_segments(state);
  const gint64 length = waytator_video_state_get_duration(state);
  const guint index = (guint) g_rand_int_range(random, 0, (gint32) n);
  const WaytatorVideoSegment *segment = waytator_video_state_get_segment(state, index);
  const gint64 by = random_time(random, MS(1000)) - MS(500);
  const WaytatorVideoSegment values = { .speed = speeds[g_rand_int_range(random, 0, G_N_ELEMENTS(speeds))] };
  gint64 start = waytator_video_state_get_segment_start(state, index);
  gint64 end = waytator_video_state_get_segment_end(state, index);

  //whole segments as often as any other stretch
  if (g_rand_boolean(random)) {
    start = random_time(random, length);
    end = MIN(start + random_time(random, length / 3), length);
  }

  switch (g_rand_int_range(random, 0, 8)) {
    case 0:
      return n < 12 && waytator_video_edit_split(edit, start);
    case 1:
      return end - start < length / 2 && waytator_video_edit_remove(edit, start, end);
    case 2:
      return waytator_video_edit_move(edit, index, 1, (guint) g_rand_int_range(random, 0, (gint32) n + 1));
    case 3:
      return waytator_video_edit_trim_start(edit, index, segment->source_start + by);
    case 4:
      return waytator_video_edit_trim_end(edit, index, segment->source_end + by);
    case 5:
      return waytator_video_edit_move_edge(edit, index, segment->source_start + by);
    case 6:
      return n < 12 && waytator_video_edit_set(edit, start, end, &values, WAYTATOR_VIDEO_FIELD_SPEED);
    default:
      return waytator_video_edit_join(edit, index);
  }
}

//where the objects of an edit are, as rows from the top one down: the ids on each from left to right, the strokes of a word
//in the order they were drawn. checks what has to hold of any edit on the way
static char *
describe_rows(WaytatorVideoEdit *edit)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  const GArray *objects = waytator_video_state_get_objects(state);
  const guint n_rows = waytator_video_objects_get_n_rows(objects);
  GString *text = g_string_new(NULL);

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    if (i > 0) {
      const WaytatorVideoPlacedObject *before = waytator_video_objects_get(objects, i - 1);

      //the list goes from the bottom row up, and no row is left out
      g_assert_cmpuint(placed->row, <=, before->row);
      g_assert_cmpuint(before->row - placed->row, <=, 1);
      g_assert_true(placed->row != before->row || placed->start >= before->start);
    }
    for (guint j = 0; j < i; j++) {
      const WaytatorVideoPlacedObject *other = waytator_video_objects_get(objects, j);

      g_assert_cmpuint(other->id, !=, placed->id);
      if (other->row == placed->row && !waytator_video_objects_share_chip(other, placed))
        g_assert_cmpint(MIN(other->end, placed->end) - MAX(other->start, placed->start), <=, 50);
    }
  }
  if (objects->len > 0)
    g_assert_cmpuint(waytator_video_objects_get(objects, objects->len - 1)->row, ==, 0);

  for (guint row = 0; row < n_rows; row++) {
    if (row > 0)
      g_string_append(text, " / ");
    for (guint i = 0, n = 0; i < objects->len; i++) {
      if (waytator_video_objects_get(objects, i)->row == row)
        g_string_append_printf(text, n++ > 0 ? " %u" : "%u", waytator_video_objects_get(objects, i)->id);
    }
  }
  return g_string_free(text, FALSE);
}

#define assert_rows(edit, expected) \
  G_STMT_START { \
    g_autofree char *rows_ = describe_rows(edit); \
\
    g_assert_cmpstr(rows_, ==, expected); \
  } G_STMT_END

//a list as it is after its times were changed under it, with all kinds of overlaps on its rows
static void
test_arrange(void)
{
  static const struct { guint row; gint64 start; gint64 end; WaytatorTool tool; } placed[] = {
    //over the one before it, and over both, and right beside it
    { 9, MS(1000), MS(3000), WAYTATOR_TOOL_LINE },
    { 9, MS(2000), MS(4000), WAYTATOR_TOOL_LINE },
    { 9, MS(2500), MS(3500), WAYTATOR_TOOL_LINE },
    { 9, MS(4000), MS(5000), WAYTATOR_TOOL_LINE },
    //in the way of some of them on the next rows
    { 12, MS(3900), MS(4500), WAYTATOR_TOOL_LINE },
    { 14, 0, MS(2400), WAYTATOR_TOOL_LINE },
    //rounded over each other by a hair, and one that is no longer than that in the middle of another
    { 2, MS(1000), MS(2000) + 30, WAYTATOR_TOOL_LINE },
    { 2, MS(2000) - 10, MS(3000), WAYTATOR_TOOL_LINE },
    { 2, MS(2500), MS(2500) + 40, WAYTATOR_TOOL_LINE },
    //a word that is in the way of another one, which stays whole
    { 5, MS(1000), MS(2000), WAYTATOR_TOOL_BRUSH },
    { 5, MS(1500), MS(2000), WAYTATOR_TOOL_BRUSH },
    { 5, MS(1000), MS(2000), WAYTATOR_TOOL_BRUSH },
    { 5, MS(1500), MS(2000), WAYTATOR_TOOL_BRUSH },
  };
  static const guint order[] = { 2, 6, 11, 13, 3, 5, 1, 4, 10, 12, 9, 7, 8 };
  static const guint rows[] = { 5, 4, 3, 3, 3, 3, 2, 2, 1, 1, 1, 0, 0 };
  g_autoptr(GArray) objects = waytator_video_objects_new();

  for (guint i = 0; i < G_N_ELEMENTS(placed); i++) {
    g_autoptr(WaytatorVideoObject) object = waytator_video_object_new(make_stroke(placed[i].tool, 5.0));

    waytator_video_objects_add(objects, i + 1, placed[i].start, placed[i].end, object);
    g_array_index(objects, WaytatorVideoPlacedObject, i).row = placed[i].row;
  }
  waytator_video_objects_arrange(objects);
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *one = waytator_video_objects_get(objects, i);

    g_test_message("%u on %u", one->id, one->row);
    g_assert_cmpuint(one->id, ==, order[i]);
    g_assert_cmpuint(one->row, ==, rows[i]);
  }
}

//the first segment has the first id, so the first object has the second
static void
test_new_rows(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(20000));

  //the top row while there is room, and a new one above when there isn't
  add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(4000));
  assert_rows(edit, "2");
  add_object(edit, WAYTATOR_TOOL_LINE, MS(4000), MS(7000));
  assert_rows(edit, "2 3");
  add_object(edit, WAYTATOR_TOOL_LINE, MS(6000), MS(9000));
  assert_rows(edit, "4 / 2 3");
  //in front of the first two, and there is room right there
  add_object(edit, WAYTATOR_TOOL_TEXT, MS(2000), MS(5000));
  assert_rows(edit, "5 4 / 2 3");
  add_object(edit, WAYTATOR_TOOL_TEXT, MS(3000), MS(6500));
  assert_rows(edit, "6 / 5 4 / 2 3");

  //a blur is beneath what shows with it and no lower
  add_object(edit, WAYTATOR_TOOL_BLUR, MS(8000), MS(20000));
  assert_rows(edit, "6 / 5 4 / 2 3 7");
  add_object(edit, WAYTATOR_TOOL_BLUR, MS(500), MS(2500));
  assert_rows(edit, "6 / 5 4 / 2 3 7 / 8");
  add_object(edit, WAYTATOR_TOOL_BLUR, 0, MS(500));
  assert_rows(edit, "9 6 / 5 4 / 2 3 7 / 8");

  //a row closes up once nobody is on it, and undo has it back
  g_assert_true(waytator_video_edit_remove_objects(edit, (guint[]) { 5, 4 }, 2));
  assert_rows(edit, "9 6 / 2 3 7 / 8");
  g_assert_true(waytator_video_edit_undo(edit));
  assert_rows(edit, "9 6 / 5 4 / 2 3 7 / 8");
  g_assert_true(waytator_video_edit_redo(edit));
  assert_rows(edit, "9 6 / 2 3 7 / 8");
}

//the strokes of a word are on one row, which others only join from right in front of it
static void
test_word_rows(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(20000));
  guint copies[3];

  for (guint i = 0; i < 3; i++)
    add_object(edit, WAYTATOR_TOOL_BRUSH, MS(1000), MS(4000));
  assert_rows(edit, "2 3 4");
  add_object(edit, WAYTATOR_TOOL_MARKER, MS(1000), MS(4000));
  assert_rows(edit, "5 / 2 3 4");
  add_object(edit, WAYTATOR_TOOL_BRUSH, MS(1000), MS(4000));
  add_object(edit, WAYTATOR_TOOL_BRUSH, MS(1000), MS(4000));
  assert_rows(edit, "6 7 / 5 / 2 3 4");
  //a line is no stroke, and another time is another word
  add_object(edit, WAYTATOR_TOOL_BRUSH, MS(5000), MS(8000));
  add_object(edit, WAYTATOR_TOOL_LINE, MS(5000), MS(8000));
  add_object(edit, WAYTATOR_TOOL_LINE, MS(5000), MS(8000));
  assert_rows(edit, "10 / 9 / 6 7 8 / 5 / 2 3 4");
  g_assert_true(waytator_video_edit_remove_objects(edit, (guint[]) { 8, 9, 10 }, 3));

  //another row above has room at that time, and there is still nothing in front of the word
  add_object(edit, WAYTATOR_TOOL_LINE, 0, MS(2000));
  g_assert_true(waytator_video_edit_set_object_times(edit, 11, MS(8000), MS(10000)));
  assert_rows(edit, "11 / 6 7 / 5 / 2 3 4");
  add_object(edit, WAYTATOR_TOOL_BRUSH, MS(1000), MS(4000));
  assert_rows(edit, "11 / 6 7 12 / 5 / 2 3 4");

  //a copy goes beside it, and once that is taken on a row of its own at the top. all of the word each time
  g_assert_true(waytator_video_edit_duplicate_objects(edit, (guint[]) { 2, 3, 4 }, 3, copies));
  g_assert_cmpuint(copies[2], ==, 15);
  assert_rows(edit, "11 / 6 7 12 / 5 / 2 3 4 13 14 15");
  g_assert_true(waytator_video_edit_duplicate_objects(edit, (guint[]) { 2, 3, 4 }, 3, copies));
  assert_rows(edit, "16 17 18 11 / 6 7 12 / 5 / 2 3 4 13 14 15");

  //with no room after it in time either, it lies over what it is a copy of
  g_assert_true(waytator_video_edit_set_objects_times(edit,
                                                      (WaytatorVideoObjectTimes[]) {
                                                        { 13, MS(17000), MS(20000) },
                                                        { 14, MS(17000), MS(20000) },
                                                        { 15, MS(17000), MS(20000) },
                                                      },
                                                      3));
  g_assert_true(waytator_video_edit_duplicate_objects(edit, (guint[]) { 14, 13, 15 }, 3, copies));
  assert_rows(edit, "16 17 18 11 20 19 21 / 6 7 12 / 5 / 2 3 4 13 14 15");

  //a stroke that gets times of its own leaves the word
  g_assert_true(waytator_video_edit_set_object_times(edit, 3, MS(1000), MS(3000)));
  assert_rows(edit, "16 17 18 11 20 19 21 / 6 7 12 / 5 / 2 4 13 14 15 / 3");
}

//copies of several at once, a blur among them
static void
test_copy_rows(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(20000));

  add_object(edit, WAYTATOR_TOOL_BLUR, MS(1000), MS(4000));
  add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(3000));
  add_object(edit, WAYTATOR_TOOL_TEXT, MS(2000), MS(4000));
  assert_rows(edit, "4 / 3 / 2");
  g_assert_true(waytator_video_edit_duplicate_objects(edit, (guint[]) { 4, 3, 2 }, 3, NULL));
  assert_rows(edit, "4 5 / 3 6 / 2 7");
  assert_object(edit, 5, MS(5000), MS(7000));

  //taken. each goes in front of what is there and of the one it was above, and the blur beneath
  g_assert_true(waytator_video_edit_duplicate_objects(edit, (guint[]) { 4, 3, 2 }, 3, NULL));
  assert_rows(edit, "8 / 9 / 4 5 / 3 6 / 2 7 / 10");
}

//an object that comes over another one on its row goes to the nearest row beneath that is free, or a new one there, and is
//back when the drag that took it there comes back
static void
test_retimed_rows(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(20000));
  g_autoptr(WaytatorVideoState) before = NULL;
  int landing;

  add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(4000));
  add_object(edit, WAYTATOR_TOOL_LINE, MS(5000), MS(8000));
  g_assert_true(waytator_video_edit_set_object_times(edit, 2, MS(1000), MS(6000)));
  assert_rows(edit, "3 / 2");
  g_assert_true(waytator_video_edit_undo(edit));
  assert_rows(edit, "2 3");

  //the row right beneath is taken there, the one after that isn't
  add_object(edit, WAYTATOR_TOOL_BLUR, MS(3000), MS(5000));
  add_object(edit, WAYTATOR_TOOL_BLUR, MS(4000), MS(4500));
  assert_rows(edit, "2 3 / 4 / 5");
  before = waytator_video_edit_get_state(edit);
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_drag_objects(edit, before, &(WaytatorVideoObjectTimes) { 3, MS(3500), MS(8000) }, 1, NULL, &landing));
  assert_rows(edit, "2 / 4 / 5 / 3");
  g_assert_cmpint(landing, ==, 5);
  g_assert_true(waytator_video_edit_drag_objects(edit, before, &(WaytatorVideoObjectTimes) { 3, MS(4500), MS(8000) }, 1, NULL, &landing));
  assert_rows(edit, "2 3 / 4 / 5");
  g_assert_cmpint(landing, ==, 0);
  g_assert_true(waytator_video_edit_drag_objects(edit, before, &(WaytatorVideoObjectTimes) { 2, MS(1000), MS(5500) }, 1, NULL, &landing));
  assert_rows(edit, "3 / 4 / 5 / 2");
  g_assert_true(waytator_video_edit_drag_objects(edit, before, &(WaytatorVideoObjectTimes) { 2, MS(1000), MS(4000) }, 1, NULL, &landing));
  waytator_video_edit_end_group(edit);
  assert_rows(edit, "2 3 / 4 / 5");
  //the adding of the last one, so the drag left no step
  g_assert_true(waytator_video_edit_undo(edit));
  assert_rows(edit, "2 3 / 4");
}

//what a drag does, one at a time from the same rows each time
static void
test_drag_rows(void)
{
  static const struct {
    guint ids[3];
    int by;
    WaytatorVideoRowAim aim;
    const char *rows;
    int landings[3];
  } cases[] = {
    //stays, and stays on its row as it goes sideways
    { { 2 }, 0, { 0, FALSE, FALSE }, "2 3 / 4 / 5 6 / 7", { 0 } },
    { { 7 }, 9000, { 0, FALSE, FALSE }, "2 3 / 4 / 5 6 / 7", { 6 } },
    //onto a row that is free there, up or down, where the one it leaves has something else on it
    { { 2 }, 0, { 3, FALSE, FALSE }, "3 / 4 / 5 6 / 2 7", { 6 } },
    { { 6 }, 0, { -1, FALSE, FALSE }, "2 3 / 4 6 / 5 / 7", { 2 } },
    //or nothing, and then that row closes up
    { { 7 }, 9000, { -1, FALSE, FALSE }, "2 3 / 4 / 5 7 6", { 4 } },
    { { 4 }, 6000, { 1, FALSE, TRUE }, "2 3 / 5 4 6 / 7", { 4 } },
    //taken there: on the side of it that it points to
    { { 2 }, 0, { 1, FALSE, TRUE }, "3 / 2 / 4 / 5 6 / 7", { 1 } },
    { { 2 }, 0, { 1, FALSE, FALSE }, "3 / 4 / 2 / 5 6 / 7", { 3 } },
    { { 7 }, 0, { -1, FALSE, TRUE }, "2 3 / 4 / 7 / 5 6", { 3 } },
    { { 2 }, 4000, { 0, FALSE, FALSE }, "3 / 2 / 4 / 5 6 / 7", { 1 } },
    { { 2 }, 4000, { 0, FALSE, TRUE }, "2 / 3 / 4 / 5 6 / 7", { -1 } },
    //between two rows, whether there is room on them or not
    { { 2 }, 0, { 3, TRUE, TRUE }, "3 / 4 / 5 6 / 2 / 7", { 5 } },
    { { 6 }, 0, { -1, TRUE, TRUE }, "2 3 / 6 / 4 / 5 / 7", { 1 } },
    { { 6 }, 0, { -1, TRUE, FALSE }, "2 3 / 4 / 6 / 5 / 7", { 3 } },
    //beside a row that it has to itself is that row
    { { 4 }, 0, { 0, TRUE, TRUE }, "2 3 / 4 / 5 6 / 7", { 2 } },
    { { 4 }, 0, { 0, TRUE, FALSE }, "2 3 / 4 / 5 6 / 7", { 2 } },
    { { 4 }, 0, { -1, TRUE, FALSE }, "2 3 / 4 / 5 6 / 7", { 2 } },
    { { 7 }, 0, { 1, FALSE, FALSE }, "2 3 / 4 / 5 6 / 7", { 6 } },
    //and beside one that it shares isn't
    { { 3 }, 0, { 0, TRUE, TRUE }, "3 / 2 / 4 / 5 6 / 7", { -1 } },
    //above the first and below the last
    { { 7 }, 0, { -4, FALSE, FALSE }, "7 / 2 3 / 4 / 5 6", { -1 } },
    { { 7 }, 0, { -3, TRUE, TRUE }, "7 / 2 3 / 4 / 5 6", { -1 } },
    { { 2 }, 0, { 4, FALSE, FALSE }, "3 / 4 / 5 6 / 7 / 2", { 7 } },
    { { 2 }, 0, { 3, TRUE, FALSE }, "3 / 4 / 5 6 / 7 / 2", { 7 } },
    //several, on one row and on neighbouring ones
    { { 5, 6 }, 0, { -1, FALSE, TRUE }, "2 3 / 5 6 / 4 / 7", { 1, 1 } },
    { { 2, 4 }, 7500, { 0, FALSE, FALSE }, "3 2 / 4 / 5 6 / 7", { 0, 2 } },
    { { 2, 4 }, 0, { 1, FALSE, FALSE }, "3 / 2 / 5 6 / 4 / 7", { 2, 5 } },
    { { 4, 2 }, 0, { 1, FALSE, TRUE }, "3 / 2 / 4 / 5 6 / 7", { 3, 2 } },
    //with one that isn't dragged in between, above and below which they stay
    { { 2, 3, 6 }, 0, { 1, FALSE, FALSE }, "4 / 2 3 / 5 / 7 6", { 3, 3, 6 } },
    { { 2, 3, 6 }, 0, { -1, FALSE, FALSE }, "2 3 / 4 6 / 5 / 7", { -1, -1, 2 } },
    { { 2, 3, 6 }, 0, { 0, TRUE, FALSE }, "2 3 / 4 / 5 / 6 / 7", { 1, 1, 5 } },
    //far beyond, still one above the other
    { { 4, 6 }, 0, { 9, FALSE, FALSE }, "2 3 / 5 / 7 / 4 / 6", { 7, 7 } },
    { { 4, 6 }, 0, { -9, FALSE, FALSE }, "4 / 6 / 2 3 / 5 / 7", { -1, -1 } },
  };

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(20000));
    g_autoptr(WaytatorVideoState) before = NULL;
    g_autoptr(WaytatorVideoState) after = NULL;
    WaytatorVideoObjectTimes times[3];
    int landings[3] = { 99, 99, 99 };
    guint n = 0;

    add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(3000));
    add_object(edit, WAYTATOR_TOOL_LINE, MS(5000), MS(8000));
    add_object(edit, WAYTATOR_TOOL_BLUR, MS(500), MS(6000));
    add_object(edit, WAYTATOR_TOOL_BLUR, MS(1000), MS(5000));
    add_object(edit, WAYTATOR_TOOL_LINE, MS(13000), MS(15000));
    g_assert_true(waytator_video_edit_drag_objects(edit,
                                                   (before = waytator_video_edit_get_state(edit)),
                                                   &(WaytatorVideoObjectTimes) { 6, MS(13000), MS(15000) },
                                                   1,
                                                   &(WaytatorVideoRowAim) { 2, FALSE, FALSE },
                                                   NULL));
    add_object(edit, WAYTATOR_TOOL_BLUR, MS(3000), MS(4000));
    assert_rows(edit, "2 3 / 4 / 5 6 / 7");
    g_clear_pointer(&before, waytator_video_state_unref);
    before = waytator_video_edit_get_state(edit);

    while (n < G_N_ELEMENTS(cases[i].ids) && cases[i].ids[n] != 0) {
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(waytator_video_state_get_objects(before),
                                                                            cases[i].ids[n]);

      times[n] = (WaytatorVideoObjectTimes) { placed->id, placed->start + MS(cases[i].by), placed->end + MS(cases[i].by) };
      n++;
    }
    g_test_message("case %u", i);
    waytator_video_edit_begin_group(edit);
    waytator_video_edit_drag_objects(edit, before, times, n, &cases[i].aim, landings);
    assert_rows(edit, cases[i].rows);
    for (guint j = 0; j < n; j++)
      g_assert_cmpint(landings[j], ==, cases[i].landings[j]);
    //the state from before still has the rows it had
    after = waytator_video_edit_get_state(edit);
    g_assert_true(waytator_video_state_same_footage(before, after));
    waytator_video_edit_cancel_group(edit);
    assert_rows(edit, "2 3 / 4 / 5 6 / 7");
  }
}

//what lies higher on the rail covers what is lower, and only the blurs are beneath all of it
static void
test_rows_are_the_stacking(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(20000));
  g_autoptr(WaytatorVideoState) before = NULL;
  const guint first = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(4000));
  const guint second = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(4000));
  const guint blur = add_object(edit, WAYTATOR_TOOL_BLUR, MS(1000), MS(4000));
  const guint orders[][3] = { { blur, first, second }, { blur, second, first }, { blur, second, first } };
  const int rows[] = { 0, 2, -2 };

  before = waytator_video_edit_get_state(edit);
  for (guint i = 0; i < G_N_ELEMENTS(orders); i++) {
    const guint moved = i == 2 ? blur : second;
    g_autoptr(WaytatorVideoState) state = NULL;
    g_autoptr(GArray) shown = NULL;
    g_autoptr(GArray) due = NULL;

    waytator_video_edit_drag_objects(edit,
                                     before,
                                     &(WaytatorVideoObjectTimes) { moved, MS(1000), MS(4000) },
                                     1,
                                     &(WaytatorVideoRowAim) { rows[i], i > 0, FALSE },
                                     NULL);
    if (i == 1) {
      g_clear_pointer(&before, waytator_video_state_unref);
      before = waytator_video_edit_get_state(edit);
    }
    state = waytator_video_edit_get_state(edit);
    shown = waytator_video_state_objects_at(state, MS(2000));
    due = waytator_video_state_objects_between(state, 0, MS(20000));
    for (guint j = 0; j < 3; j++) {
      g_assert_cmpuint(waytator_video_objects_get(shown, j)->id, ==, orders[i][j]);
      g_assert_cmpuint(waytator_video_objects_get(due, j)->id, ==, orders[i][j]);
    }
  }
  assert_rows(edit, "4 / 2 / 3");
}

//footage that is put another way round, or played at another speed, takes objects along on their rows. two that meet on one
//have the later one make way, until the footage is back
static void
test_footage_moves_rows(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(20000));

  add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(6000));
  add_object(edit, WAYTATOR_TOOL_BLUR, MS(3000), MS(10000));
  add_object(edit, WAYTATOR_TOOL_LINE, MS(9000), MS(12000));
  add_object(edit, WAYTATOR_TOOL_LINE, MS(13000), MS(14000));
  assert_rows(edit, "2 4 5 / 3");

  //a cut that takes the one that was in between leaves the others where they are
  g_assert_true(waytator_video_edit_remove(edit, MS(8000), MS(12500)));
  assert_rows(edit, "2 5 / 3");
  g_assert_true(waytator_video_edit_undo(edit));
  set_speed(edit, MS(2000), MS(5000), 0.5);
  assert_rows(edit, "2 4 5 / 3");
  g_assert_true(waytator_video_edit_undo(edit));

  //with everything on the top row gone the other one is that
  g_assert_true(waytator_video_edit_remove_objects(edit, (guint[]) { 4, 5 }, 2));
  g_assert_true(waytator_video_edit_split(edit, MS(6000)));
  settle(edit);
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_trim_start(edit, 0, MS(6000) - MS(100)));
  g_assert_true(waytator_video_edit_remove(edit, 0, MS(100)));
  assert_rows(edit, "3");
  waytator_video_edit_cancel_group(edit);
  assert_rows(edit, "2 / 3");
}

//whether two versions have the same objects at just the same times on the same rows
static gboolean
same_objects(const WaytatorVideoState *first,
             const WaytatorVideoState *second)
{
  const GArray *was = waytator_video_state_get_objects(first);
  const GArray *now = waytator_video_state_get_objects(second);

  if (was->len != now->len)
    return FALSE;
  for (guint i = 0; i < was->len; i++) {
    const WaytatorVideoPlacedObject *one = waytator_video_objects_get(was, i);
    const WaytatorVideoPlacedObject *other = waytator_video_objects_get(now, i);

    if (one->id != other->id || one->start != other->start || one->end != other->end || one->row != other->row
        || one->object != other->object)
      return FALSE;
  }

  return TRUE;
}

//edits of every kind one after another, and what has to hold after each: nobody is on a row at the same time as someone
//else, the order is that of the rows, nobody is lost, those that weren't touched keep to their rows, a drag comes down where
//it said it would, and undo has every version back as it was
static void
test_rows_hold(void)
{
  static const WaytatorTool tools[] = {
    WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_TEXT, WAYTATOR_TOOL_BLUR, WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_MARKER,
  };
  g_autoptr(GRand) random = g_rand_new_with_seed(2205);
  guint n_landed = 0;
  guint n_opened = 0;
  guint n_followed = 0;

  for (guint video = 0; video < 250; video++) {
    g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(8000));
    g_autoptr(GPtrArray) versions = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_video_state_unref);

    for (guint i = 0; i < 40; i++) {
      WaytatorVideoState *before = waytator_video_edit_get_state(edit);
      const GArray *was = waytator_video_state_get_objects(before);
      const int kind = g_rand_int_range(random, -3, was->len > 14 ? 9 : 12);
      const gint64 start = random_time(random, duration(edit));
      guint ids[4];
      guint n = 0;

      g_ptr_array_add(versions, before);
      for (guint j = 0; j < was->len && n < 4; j++) {
        if (g_rand_int_range(random, 0, (gint32) was->len) < 2)
          ids[n++] = waytator_video_objects_get(was, j)->id;
      }

      if (kind <= 0) {
        random_edit(edit, random);
      } else if (kind <= 5 && n > 0) {
        //a drag that wanders about, and ends somewhere or where it began
        const gboolean back = g_rand_int_range(random, 0, 4) == 0;
        const guint n_moves = (guint) g_rand_int_range(random, 1, 5);
        WaytatorVideoRowAim aim = { 0, FALSE, FALSE };
        WaytatorVideoObjectTimes times[4];
        const GArray *now;
        g_autoptr(WaytatorVideoState) after = NULL;
        int landings[4];

        waytator_video_edit_begin_group(edit);
        for (guint j = 0; j < n_moves; j++) {
          const gint64 by = random_time(random, MS(6000)) - MS(3000);
          const gboolean home = back && j + 1 == n_moves;

          aim = home ? (WaytatorVideoRowAim) { 0, FALSE, FALSE }
                     : (WaytatorVideoRowAim) { g_rand_int_range(random, -3, 4), g_rand_boolean(random), g_rand_boolean(random) };
          for (guint k = 0; k < n; k++) {
            const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(was, ids[k]);

            times[k] = (WaytatorVideoObjectTimes) { ids[k], placed->start, placed->end };
            if (!home && kind != 5)
              times[k].start += by;
            if (!home)
              times[k].end += by;
          }
          waytator_video_edit_drag_objects(edit, before, times, n, kind == 5 && !home ? NULL : &aim, landings);
          g_free(describe_rows(edit));
        }
        waytator_video_edit_end_group(edit);
        after = waytator_video_edit_get_state(edit);
        now = waytator_video_state_get_objects(after);
        g_assert_cmpuint(now->len, ==, was->len);
        g_assert_true(!back || same_objects(before, after));

        for (guint j = 0; j < was->len; j++) {
          const WaytatorVideoPlacedObject *one = waytator_video_objects_get(was, j);
          const WaytatorVideoPlacedObject *one_now = waytator_video_objects_find(now, one->id);
          int landing = G_MAXINT;

          g_assert_nonnull(one_now);
          g_assert_true(one_now->object == one->object);
          for (guint k = 0; k < n; k++) {
            if (ids[k] == one->id)
              landing = landings[k];
          }
          for (guint k = 0; k < was->len; k++) {
            const WaytatorVideoPlacedObject *other = waytator_video_objects_get(was, k);
            const WaytatorVideoPlacedObject *other_now = waytator_video_objects_find(now, other->id);
            gboolean dragged = FALSE;

            for (guint l = 0; l < n; l++)
              dragged |= ids[l] == other->id;
            if (dragged)
              continue;

            //nobody else has moved, neither to another row nor past anyone
            if (landing == G_MAXINT) {
              g_assert_cmpint(one_now->start, ==, one->start);
              g_assert_cmpint(one_now->end, ==, one->end);
              g_assert_cmpint(CLAMP((int) one_now->row - (int) other_now->row, -1, 1),
                              ==,
                              CLAMP((int) one->row - (int) other->row, -1, 1));
              continue;
            }
            //what was dragged is above, below or beside each of them as its landing said
            g_assert_cmpint(CLAMP(landing - 2 * (int) other->row, -1, 1),
                            ==,
                            CLAMP((int) one_now->row - (int) other_now->row, -1, 1));
          }
          n_landed += landing != G_MAXINT && landing % 2 == 0;
          n_opened += landing != G_MAXINT && landing % 2 != 0;
        }
      } else if (kind == 6 && n > 0) {
        waytator_video_edit_remove_objects(edit, ids, n);
        g_assert_cmpuint(n_objects(edit), ==, was->len - n);
      } else if (kind == 7 && n > 0) {
        waytator_video_edit_duplicate_objects(edit, ids, n, NULL);
        g_assert_cmpuint(n_objects(edit), ==, was->len + n);
      } else if (kind == 8 && n > 0) {
        waytator_video_edit_raise_objects(edit, ids, n);
        g_assert_cmpuint(n_objects(edit), ==, was->len);
      } else if (kind > 8) {
        const WaytatorTool tool = tools[g_rand_int_range(random, 0, G_N_ELEMENTS(tools))];
        const guint id = add_object(edit, tool, start, start + random_time(random, MS(3000)));
        g_autoptr(WaytatorVideoState) after = waytator_video_edit_get_state(edit);
        const GArray *now = waytator_video_state_get_objects(after);
        const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(now, id);

        //in front of everything at its time, and a blur behind it
        for (guint j = 0; j < now->len; j++) {
          const WaytatorVideoPlacedObject *other = waytator_video_objects_get(now, j);

          if (other == placed || other->start >= placed->end - 50 || placed->start >= other->end - 50)
            continue;
          g_assert_true(waytator_video_objects_share_chip(other, placed)
                        || (tool == WAYTATOR_TOOL_BLUR ? other->row < placed->row : other->row > placed->row));
        }
      }

      {
        g_autoptr(WaytatorVideoState) after = waytator_video_edit_get_state(edit);
        const GArray *now = waytator_video_state_get_objects(after);

        g_free(describe_rows(edit));
        //what is still there after an edit of the footage is where it was, seen from each other. a part of a blur is new
        for (guint j = 0; kind <= 0 && j < was->len; j++) {
          const WaytatorVideoPlacedObject *one = waytator_video_objects_get(was, j);
          const WaytatorVideoPlacedObject *one_now = waytator_video_objects_find(now, one->id);

          for (guint k = 0; one_now != NULL && k < j; k++) {
            const WaytatorVideoPlacedObject *other = waytator_video_objects_get(was, k);
            const WaytatorVideoPlacedObject *other_now = waytator_video_objects_find(now, other->id);

            if (other_now == NULL)
              continue;
            g_assert_cmpint(CLAMP((int) one_now->row - (int) other_now->row, -1, 1),
                            ==,
                            CLAMP((int) one->row - (int) other->row, -1, 1));
            n_followed++;
          }
        }
        if (g_rand_boolean(random))
          settle(edit);
        //without a change there is no step to undo
        if (same_objects(before, after) && waytator_video_state_same_footage(before, after))
          g_ptr_array_remove_index(versions, versions->len - 1);
      }
    }

    //and all the way back, and forth again
    {
      g_autofree char *last = describe_rows(edit);
      g_autofree char *again = NULL;
      guint n_redone = 0;

      for (guint i = versions->len; i-- > 0;) {
        g_autoptr(WaytatorVideoState) state = NULL;

        g_assert_true(waytator_video_edit_undo(edit));
        state = waytator_video_edit_get_state(edit);
        g_assert_true(same_objects(state, g_ptr_array_index(versions, i)));
      }
      g_assert_false(waytator_video_edit_can_undo(edit));
      while (waytator_video_edit_redo(edit))
        n_redone++;
      g_assert_cmpuint(n_redone, ==, versions->len);
      again = describe_rows(edit);
      g_assert_cmpstr(again, ==, last);
    }
  }

  g_test_message("%u landed on rows, %u on new ones, %u pairs went with footage", n_landed, n_opened, n_followed);
  g_assert_cmpuint(n_landed, >, 1000);
  g_assert_cmpuint(n_opened, >, 1000);
  g_assert_cmpuint(n_followed, >, 1000);
}

//a few microseconds of footage that change sides at an edge are nothing to see at 8 times the speed and a gap at a
//quarter of it. the object lies over them all the same
static void
test_object_over_moved_edge(void)
{
  for (gint64 by = 0; by <= MS(6); by += MS(1)) {
    g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
    g_autoptr(WaytatorVideoState) before = NULL;
    g_autoptr(WaytatorVideoState) after = NULL;
    guint blur;
    guint line;

    set_speed(edit, 166667, 433333, 0.25);
    before = waytator_video_edit_get_state(edit);
    set_speed(edit,
              waytator_video_state_get_segment_start(before, 2),
              waytator_video_state_get_segment_start(before, 2) + MS(1000),
              8.0);
    blur = add_object(edit, WAYTATOR_TOOL_BLUR, 0, duration(edit));
    line = add_object(edit, WAYTATOR_TOOL_LINE, 0, duration(edit));
    settle(edit);

    g_assert_true(waytator_video_edit_move_edge(edit, 2, 433333 + by));
    after = waytator_video_edit_get_state(edit);
    //microseconds past where it was, or there would be nothing to get wrong
    g_assert_cmpint(waytator_video_state_get_segment(after, 2)->source_start, ==, 433349);
    g_assert_cmpuint(n_objects(edit), ==, 2);
    assert_object(edit, blur, 0, duration(edit));
    assert_object(edit, line, 0, duration(edit));
  }
}

//whatever is done to the footage, an object ends up over the footage it covered and nothing else, whether each edit is
//on its own or several of them follow from the same start. the seed is fixed, so it always tries the same edits
static void
test_objects_cover_their_footage(void)
{
  static const int rates[] = { 10, 24, 30, 50, 60 };
  g_autoptr(GRand) random = g_rand_new_with_seed(152);
  guint n_checked = 0;

  for (guint video = 0; video < 150; video++) {
    const int rate = rates[g_rand_int_range(random, 0, G_N_ELEMENTS(rates))];
    g_autoptr(WaytatorVideoEdit) edit = make_long_edit(rate, MS(2000) + random_time(random, MS(2000)));
    g_autoptr(WaytatorVideoState) before = NULL;
    const gboolean one_run = video % 2 == 1;

    //a gap for the run to take footage in from
    if (one_run) {
      const gint64 start = random_time(random, MS(1000));

      g_assert_true(waytator_video_edit_remove(edit, start, start + MS(200) + random_time(random, MS(600))));
    }

    for (guint i = 0; i < 6; i++) {
      const gint64 start = random_time(random, duration(edit));

      add_object(edit,
                 i % 2 == 0 ? WAYTATOR_TOOL_LINE : WAYTATOR_TOOL_BLUR,
                 start,
                 start + random_time(random, duration(edit)));
    }
    before = waytator_video_edit_get_state(edit);

    for (guint i = 0; i < (one_run ? 6 : 14); i++) {
      g_autoptr(WaytatorVideoState) previous = waytator_video_edit_get_state(edit);
      g_autoptr(WaytatorVideoState) after = NULL;
      const GArray *objects;
      const GArray *now;

      if (!random_edit(edit, random))
        continue;

      after = waytator_video_edit_get_state(edit);
      if (cuts_what_grew(before, previous, after)) {
        g_clear_pointer(&before, waytator_video_state_unref);
        before = waytator_video_state_ref(previous);
      }
      objects = waytator_video_state_get_objects(before);
      now = waytator_video_state_get_objects(after);
      for (guint j = 0; j < now->len; j++) {
        const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(now, j);

        g_assert_cmpint(placed->start, >=, 0);
        g_assert_cmpint(placed->start, <, placed->end);
        g_assert_cmpint(placed->end, <=, waytator_video_state_get_duration(after));
        g_assert_true(waytator_video_objects_find(now, placed->id) == placed);
      }
      for (guint j = 0; j < objects->len; j++) {
        //the parts of a blur share its object, and can't be told apart once they came apart again
        const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, j);
        guint n_alike = 0;

        for (guint k = 0; k < objects->len; k++)
          n_alike += waytator_video_objects_get(objects, k)->object == placed->object;
        if (n_alike == 1) {
          check_covered(before, after, placed);
          n_checked++;
        }
      }

      if (!one_run) {
        settle(edit);
        g_clear_pointer(&before, waytator_video_state_unref);
        before = waytator_video_state_ref(after);
      }
    }
  }

  g_test_message("%u objects followed", n_checked);
  g_assert_cmpuint(n_checked, >, 2000);
}

static void
test_new_object_times(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(8000));
  g_autoptr(WaytatorVideoEdit) brief = make_edit();
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  g_autoptr(WaytatorVideoState) brief_state = waytator_video_edit_get_state(brief);
  gint64 start;
  gint64 end;

  waytator_video_state_get_new_object_times(state, WAYTATOR_TOOL_ARROW, MS(1230), &start, &end);
  g_assert_cmpint(start, ==, MS(1200));
  g_assert_cmpint(end, ==, MS(4200));
  waytator_video_state_get_new_object_times(state, WAYTATOR_TOOL_ARROW, MS(7900), &start, &end);
  g_assert_cmpint(start, ==, MS(5000));
  g_assert_cmpint(end, ==, MS(8000));
  waytator_video_state_get_new_object_times(state, WAYTATOR_TOOL_BLUR, MS(1200), &start, &end);
  g_assert_cmpint(start, ==, MS(1200));
  g_assert_cmpint(end, ==, MS(8000));
  waytator_video_state_get_new_object_times(brief_state, WAYTATOR_TOOL_ARROW, MS(500), &start, &end);
  g_assert_cmpint(start, ==, 0);
  g_assert_cmpint(end, ==, MS(1000));

  //a shortcut is half as long, also at the end of the video and in one that is shorter still
  waytator_video_state_get_new_object_times(state, WAYTATOR_TOOL_KEYS, MS(1230), &start, &end);
  g_assert_cmpint(start, ==, MS(1200));
  g_assert_cmpint(end, ==, MS(2700));
  waytator_video_state_get_new_object_times(state, WAYTATOR_TOOL_KEYS, MS(6400), &start, &end);
  g_assert_cmpint(start, ==, MS(6400));
  g_assert_cmpint(end, ==, MS(7900));
  waytator_video_state_get_new_object_times(state, WAYTATOR_TOOL_KEYS, MS(7900), &start, &end);
  g_assert_cmpint(start, ==, MS(6500));
  g_assert_cmpint(end, ==, MS(8000));
  waytator_video_state_get_new_object_times(brief_state, WAYTATOR_TOOL_KEYS, MS(500), &start, &end);
  g_assert_cmpint(start, ==, 0);
  g_assert_cmpint(end, ==, MS(1000));
  waytator_video_state_get_new_object_times(state, WAYTATOR_TOOL_TEXT, MS(1200), &start, &end);
  g_assert_cmpint(end, ==, MS(4200));
}

static void
test_object_times(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(8000));
  const guint id = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(2000));

  g_assert_true(waytator_video_edit_set_object_times(edit, id, MS(1000), MS(2570)));
  assert_object(edit, id, MS(1000), MS(2600));
  g_assert_false(waytator_video_edit_set_object_times(edit, id, MS(1000), MS(2600)));
  g_assert_false(waytator_video_edit_set_object_times(edit, id + 100, MS(1000), MS(2700)));

  //an end dragged past the other stops a step before it
  g_assert_true(waytator_video_edit_set_object_times(edit, id, MS(4000), MS(2600)));
  assert_object(edit, id, MS(2500), MS(2600));
  g_assert_false(waytator_video_edit_set_object_times(edit, id, MS(2500), 0));
  assert_object(edit, id, MS(2500), MS(2600));
  g_assert_true(waytator_video_edit_set_object_times(edit, id, MS(1000), MS(2600)));

  //moved whole it keeps its length, also against the ends of the video
  g_assert_true(waytator_video_edit_set_object_times(edit, id, MS(1230), MS(2830)));
  assert_object(edit, id, MS(1200), MS(2800));
  g_assert_true(waytator_video_edit_set_object_times(edit, id, MS(7000), MS(8600)));
  assert_object(edit, id, MS(6400), MS(8000));
  g_assert_true(waytator_video_edit_set_object_times(edit, id, -MS(100), MS(1500)));
  assert_object(edit, id, 0, MS(1600));
}

//an object as long as a stretch of footage that ends between two steps keeps that length wherever it is dragged
static void
test_object_times_off_grid(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
  g_autoptr(WaytatorVideoState) state = NULL;
  gint64 edge;
  gint64 length;
  guint id;

  set_speed(edit, MS(3000), MS(5000), 0.7);
  state = waytator_video_edit_get_state(edit);
  edge = waytator_video_state_get_segment_start(state, 2);
  length = edge - MS(3000);
  id = add_object(edit, WAYTATOR_TOOL_LINE, MS(3000), edge);
  assert_object(edit, id, MS(3000), edge);

  for (gint64 by = MS(10); by < MS(2000); by += MS(7)) {
    g_autoptr(WaytatorVideoState) moved = NULL;
    const WaytatorVideoPlacedObject *placed;

    waytator_video_edit_set_object_times(edit, id, MS(3000) + by, edge + by);
    moved = waytator_video_edit_get_state(edit);
    placed = waytator_video_objects_find(waytator_video_state_get_objects(moved), id);
    g_assert_cmpint(placed->end - placed->start, ==, length);
    g_assert_cmpint(ABS(placed->start - MS(3000) - by), <=, 16667);
    g_assert_cmpint(waytator_video_state_snap_time(moved, placed->start), ==, placed->start);
  }

  //its start against the edge, then its end
  g_assert_true(waytator_video_edit_set_object_times(edit, id, edge, edge + length));
  assert_object(edit, id, edge, edge + length);
  g_assert_true(waytator_video_edit_set_object_times(edit, id, MS(3000) + 30, edge + 30));
  assert_object(edit, id, MS(3000), edge);
}

//what lies between two steps can be put back where it was for as long as the drag that took it away goes on, and then
//nothing has changed
static void
test_object_times_there_and_back(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(30, MS(10000));
  const guint line = add_object(edit, WAYTATOR_TOOL_LINE, MS(5000), MS(7000));
  const guint other = add_object(edit, WAYTATOR_TOOL_LINE, MS(8000), MS(9000));
  const gint64 start = 5428571;
  const gint64 end = 7428571;
  g_autoptr(WaytatorVideoState) before = NULL;

  set_speed(edit, MS(1000), MS(2000), 0.7);
  settle(edit);
  assert_object(edit, line, start, end);
  before = waytator_video_edit_get_state(edit);

  for (int part = 0; part < 4; part++) {
    const gint64 start_by = part != 1 ? MS(500) : 0;
    const gint64 end_by = part != 2 ? MS(500) : 0;
    const guint n = part == 3 ? 2 : 1;
    g_autoptr(WaytatorVideoState) after = NULL;

    waytator_video_edit_begin_group(edit);
    for (int away = 1; away >= 0; away--) {
      const WaytatorVideoObjectTimes times[] = {
        { line, start + start_by * away, end + end_by * away },
        { other, 8428571 + start_by * away, 9428571 + end_by * away },
      };

      g_assert_true(waytator_video_edit_set_objects_times(edit, times, n));
    }
    waytator_video_edit_end_group(edit);
    assert_object(edit, line, start, end);
    assert_object(edit, other, 8428571, 9428571);
    after = waytator_video_edit_get_state(edit);
    g_assert_true(waytator_video_state_same_footage(before, after));
    g_assert_true(waytator_video_edit_can_undo(edit));
    g_assert_true(waytator_video_edit_undo(edit));
    //the step before the drag, so the drag left none
    g_assert_cmpint(duration(edit), ==, MS(10000));
    g_assert_true(waytator_video_edit_redo(edit));
  }

  //close is good enough, a step further off isn't
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, start + MS(500), end + MS(500)));
  g_assert_true(waytator_video_edit_set_object_times(edit, line, start - MS(2), end - MS(2)));
  assert_object(edit, line, start, end);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, start + MS(4), end + MS(4)));
  assert_object(edit, line, 5433333, 7433333);
  waytator_video_edit_cancel_group(edit);

  //other footage lies there by then
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_trim_start(edit, 0, MS(500)));
  assert_object(edit, line, start - MS(500), end - MS(500));
  g_assert_true(waytator_video_edit_set_object_times(edit, line, start, end));
  assert_object(edit, line, 5433333, 7433333);
  waytator_video_edit_cancel_group(edit);

  //the next drag only knows where it began itself
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, MS(6000), MS(8000)));
  waytator_video_edit_end_group(edit);
  waytator_video_edit_begin_group(edit);
  g_assert_true(waytator_video_edit_set_object_times(edit, line, start, end));
  waytator_video_edit_end_group(edit);
  assert_object(edit, line, 5433333, 7433333);
}

//objects dragged together stay as far apart as they were, and are one step to undo
static void
test_objects_times_together(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_long_edit(10, MS(8000));
  const guint first = add_object(edit, WAYTATOR_TOOL_LINE, MS(1000), MS(2000));
  const guint second = add_object(edit, WAYTATOR_TOOL_LINE, MS(4000), MS(6000));
  const guint other = add_object(edit, WAYTATOR_TOOL_LINE, MS(3000), MS(3500));
  guint changes = 0;

  g_signal_connect_swapped(edit, "changed", G_CALLBACK(g_atomic_int_inc), &changes);
  g_assert_true(waytator_video_edit_set_objects_times(edit,
                                                      (WaytatorVideoObjectTimes[]) {
                                                        { first, MS(6000), MS(7000) },
                                                        { 4000, MS(6000), MS(7000) },
                                                        { other, MS(2500), MS(3500) },
                                                        { second, MS(9000), MS(11000) },
                                                      },
                                                      4));
  g_assert_cmpuint(changes, ==, 1);
  assert_object(edit, first, MS(3000), MS(4000));
  assert_object(edit, second, MS(6000), MS(8000));
  assert_object(edit, other, MS(2500), MS(3500));
  g_assert_true(waytator_video_edit_undo(edit));
  assert_object(edit, first, MS(1000), MS(2000));
  assert_object(edit, second, MS(4000), MS(6000));
  assert_object(edit, other, MS(3000), MS(3500));
}

//an object on its own among cuts, other objects and changed speeds, one end of which is dragged about: near and far, and
//way past the other end. that one never moves, not by a microsecond, and what is left shows for a frame at least. the
//seed is fixed, so it always tries the same drags
static void
test_object_other_end_stays(void)
{
  static const int rates[] = { 10, 24, 30, 50, 60, 144 };
  static const double speeds[] = { 0.3, 0.7, 1.1, 3.0 };
  g_autoptr(GRand) random = g_rand_new_with_seed(77);
  guint n_moved = 0;
  guint n_off_grid = 0;

  for (guint video = 0; video < 3000; video++) {
    const int rate = rates[g_rand_int_range(random, 0, G_N_ELEMENTS(rates))];
    //some of them no longer than a few frames
    const gint64 length = video % 3 == 0 ? MS(20) + random_time(random, MS(300)) : MS(1000) + random_time(random, MS(9000));
    const gboolean at_start = g_rand_boolean(random);
    const gboolean grouped = g_rand_boolean(random);
    g_autoptr(WaytatorVideoEdit) edit = make_long_edit(rate, length);
    WaytatorVideoPlacedObject was;
    guint id = 0;

    for (guint i = 0; i < 4; i++) {
      const gint64 start = random_time(random, duration(edit));

      id = add_object(edit, WAYTATOR_TOOL_LINE, start, start + random_time(random, duration(edit) / 2));
    }
    //leaves what comes after it between two steps
    for (guint i = 0; i < 2; i++) {
      const WaytatorVideoSegment values = { .speed = speeds[g_rand_int_range(random, 0, G_N_ELEMENTS(speeds))] };
      const gint64 start = random_time(random, duration(edit));

      waytator_video_edit_set(edit, start, start + random_time(random, duration(edit) / 2), &values, WAYTATOR_VIDEO_FIELD_SPEED);
    }
    settle(edit);
    {
      g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(waytator_video_state_get_objects(state), id);

      g_assert_nonnull(placed);
      was = *placed;
      n_off_grid += ABS(waytator_video_state_snap_time(state, was.start) - was.start) > 50;
    }

    if (grouped)
      waytator_video_edit_begin_group(edit);
    for (guint i = 0; i < 12; i++) {
      const gint64 fixed = at_start ? was.end : was.start;
      const gint64 spread = i % 3 == 0 ? MS(60) : 3 * duration(edit);
      const gint64 to = i % 4 == 0 ? fixed + i : fixed + random_time(random, 2 * spread) - spread;
      g_autoptr(WaytatorVideoState) state = NULL;
      const WaytatorVideoPlacedObject *placed;
      gboolean shows = FALSE;

      n_moved += waytator_video_edit_set_object_times(edit, id, at_start ? to : was.start, at_start ? was.end : to);
      state = waytator_video_edit_get_state(edit);
      placed = waytator_video_objects_find(waytator_video_state_get_objects(state), id);
      g_assert_cmpint(at_start ? placed->end : placed->start, ==, fixed);
      g_assert_cmpint(placed->start, <, placed->end);
      g_assert_cmpint(placed->start, >=, 0);
      g_assert_cmpint(placed->end, <=, duration(edit));
      for (gint64 step = 0; step < waytator_video_state_get_n_steps(state) && !shows; step++) {
        const gint64 time = MIN(waytator_video_state_step_time(state, step) + 50, duration(edit) - 1);

        shows = placed->start <= time && time < placed->end;
      }
      //a speed up can have left it too short to show at all, and against the end of the video there is no room for more
      g_assert_true(shows || was.end - was.start < MS(1000) / rate);
    }
    if (grouped)
      waytator_video_edit_end_group(edit);
  }

  g_test_message("%u changes, %u of the objects off the grid", n_moved, n_off_grid);
  g_assert_cmpuint(n_moved, >, 10000);
  g_assert_cmpuint(n_off_grid, >, 500);
}

static void
test_set_objects(void)
{
  g_autoptr(WaytatorVideoEdit) edit = make_edit();
  const guint first = add_object(edit, WAYTATOR_TOOL_LINE, MS(100), MS(300));
  const guint second = add_object(edit, WAYTATOR_TOOL_LINE, MS(200), MS(400));
  g_autoptr(WaytatorVideoObject) same = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 5.0));
  g_autoptr(WaytatorVideoObject) thick = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 9.0));
  g_autoptr(WaytatorVideoState) before = waytator_video_edit_get_state(edit);
  g_autoptr(WaytatorVideoState) after = NULL;
  const GArray *was = waytator_video_state_get_objects(before);
  const GArray *now;
  guint changes = 0;

  g_signal_connect_swapped(edit, "changed", G_CALLBACK(g_atomic_int_inc), &changes);
  g_assert_false(waytator_video_edit_set_object(edit, first, same));
  g_assert_false(waytator_video_edit_set_object(edit, 4000, thick));
  g_assert_true(waytator_video_edit_set_objects(edit,
                                                (guint[]) { second, 4000, first },
                                                (WaytatorVideoObject *[]) { thick, thick, same },
                                                3));
  g_assert_cmpuint(changes, ==, 1);

  after = waytator_video_edit_get_state(edit);
  now = waytator_video_state_get_objects(after);
  g_assert_cmpuint(waytator_video_objects_get(now, 0)->id, ==, first);
  g_assert_true(waytator_video_objects_get(now, 0)->object == waytator_video_objects_get(was, 0)->object);
  g_assert_true(waytator_video_objects_get(now, 1)->object == thick);
  assert_object(edit, second, MS(200), MS(400));
  //the version from before still has what it had
  g_assert_cmpfloat(waytator_video_object_get_stroke(waytator_video_objects_get(was, 1)->object)->width, ==, 5.0);
  g_assert_true(waytator_video_state_same_footage(before, after));
  g_assert_false(waytator_video_state_equal(before, after));
}

static void
test_blur_cells(void)
{
  const struct {
    double width;
    guint level;
  } sizes[] = { { 1.0, 4 }, { 20.0, 4 }, { 32.0, 5 }, { 56.0, 6 }, { 112.0, 7 }, { 900.0, 7 } };
  int columns;
  int rows;

  for (guint i = 0; i < G_N_ELEMENTS(sizes); i++) {
    g_autoptr(WaytatorStroke) blur = make_stroke(WAYTATOR_TOOL_BLUR, sizes[i].width);

    g_assert_cmpuint(waytator_video_blur_get_level(blur), ==, sizes[i].level);
  }

  waytator_video_blur_get_cells(5, 1920, 1080, &columns, &rows);
  g_assert_cmpint(columns, ==, 60);
  g_assert_cmpint(rows, ==, 33);
  waytator_video_blur_get_cells(7, 200, 60, &columns, &rows);
  g_assert_cmpint(columns, ==, 1);
  g_assert_cmpint(rows, ==, 1);
}

//a video that comes with objects has them from the start: nothing to undo, nothing unsaved, and one more undo than there
//were changes doesn't take them away
static void
test_starts_with_objects(void)
{
  g_autoptr(WaytatorVideoFrames) frames = make_frames();
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoObject) line = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_LINE, 5.0));
  g_autoptr(WaytatorVideoObject) arrow = waytator_video_object_new(make_stroke(WAYTATOR_TOOL_ARROW, 5.0));
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoEdit) added = make_edit();
  g_autoptr(WaytatorVideoState) first = NULL;
  g_autoptr(WaytatorVideoState) now = NULL;
  const GArray *placed;

  //ids of somebody else's, that aren't kept, and one object twice
  waytator_video_objects_add(objects, 7, MS(130), MS(480), line);
  waytator_video_objects_add(objects, 7, MS(480), MS(1700), arrow);
  waytator_video_objects_add(objects, 1, MS(600), MS(610), line);
  edit = waytator_video_edit_new_with_objects(frames, 1921, 1080, TRUE, objects);

  g_assert_false(waytator_video_edit_can_undo(edit));
  g_assert_false(waytator_video_edit_can_redo(edit));
  g_assert_false(waytator_video_edit_undo(edit));
  g_assert_false(waytator_video_edit_has_unsaved_changes(edit));
  first = waytator_video_edit_get_state(edit);
  g_assert_cmpint(waytator_video_state_get_source_width(first), ==, 1921);
  g_assert_true(waytator_video_state_has_audio(first));
  placed = waytator_video_state_get_objects(first);
  g_assert_cmpuint(placed->len, ==, 3);

  //where adding them one by one would put them
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *asked = waytator_video_objects_get(objects, i);
    const WaytatorVideoPlacedObject *object = waytator_video_objects_get(placed, i);
    const guint id = waytator_video_edit_add_object(added, asked->object, asked->start, asked->end);

    assert_object(added, id, object->start, object->end);
    g_assert_true(object->object == asked->object);
    g_assert_cmpuint(object->id, !=, 0);
    g_assert_cmpint(waytator_video_state_find_segment(first, object->id), ==, -1);
    for (guint j = 0; j < i; j++)
      g_assert_cmpuint(object->id, !=, waytator_video_objects_get(placed, j)->id);
  }
  g_assert_cmpint(waytator_video_objects_get(placed, 0)->start, ==, MS(100));
  g_assert_cmpint(waytator_video_objects_get(placed, 1)->end, ==, MS(1000));
  g_assert_cmpint(waytator_video_objects_get(placed, 2)->end, ==, MS(700));

  //one deleted is a change like any other, and comes back
  {
    const guint id = waytator_video_objects_get(placed, 0)->id;

    g_assert_true(waytator_video_edit_remove_objects(edit, &id, 1));
  }
  g_assert_true(waytator_video_edit_has_unsaved_changes(edit));
  g_assert_cmpuint(n_objects(edit), ==, 2);
  g_assert_true(waytator_video_edit_undo(edit));
  g_assert_false(waytator_video_edit_undo(edit));
  now = waytator_video_edit_get_state(edit);
  g_assert_true(waytator_video_state_equal(now, first));
  g_assert_false(waytator_video_edit_has_unsaved_changes(edit));
  //one added gets an id of its own
  g_assert_cmpuint(add_object(edit, WAYTATOR_TOOL_LINE, 0, MS(100)), >, waytator_video_objects_get(placed, 2)->id);

  //without any it is the edit of any video
  {
    g_autoptr(GArray) none = waytator_video_objects_new();
    g_autoptr(WaytatorVideoEdit) empty = waytator_video_edit_new_with_objects(frames, 1921, 1080, TRUE, none);
    g_autoptr(WaytatorVideoEdit) without = waytator_video_edit_new_with_objects(frames, 1921, 1080, TRUE, NULL);

    g_assert_cmpuint(n_objects(empty), ==, 0);
    g_assert_cmpuint(n_objects(without), ==, 0);
    g_assert_cmpuint(n_segments(without), ==, 1);
  }
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/video-edit/new", test_new);
  g_test_add_func("/video-edit/split", test_split);
  g_test_add_func("/video-edit/join", test_join);
  g_test_add_func("/video-edit/set-range", test_set_range);
  g_test_add_func("/video-edit/split-on-setting-edge", test_split_on_setting_edge);
  g_test_add_func("/video-edit/swap-halves", test_swap_halves);
  g_test_add_func("/video-edit/speed", test_speed);
  g_test_add_func("/video-edit/speed-rounding", test_speed_rounding);
  g_test_add_func("/video-edit/remove", test_remove);
  g_test_add_func("/video-edit/trim", test_trim);
  g_test_add_func("/video-edit/trim-into-gap", test_trim_into_gap);
  g_test_add_func("/video-edit/trim-stops-at-used", test_trim_stops_at_used);
  g_test_add_func("/video-edit/group", test_group);
  g_test_add_func("/video-edit/group-came-to-nothing", test_group_came_to_nothing);
  g_test_add_func("/video-edit/cancel-group", test_cancel_group);
  g_test_add_func("/video-edit/cancel-group-full-history", test_cancel_group_full_history);
  g_test_add_func("/video-edit/locked", test_locked);
  g_test_add_func("/video-edit/block-off-grid", test_block_off_grid);
  g_test_add_func("/video-edit/all-of-it", test_all_of_it);
  g_test_add_func("/video-edit/move-edge", test_move_edge);
  g_test_add_func("/video-edit/crop-rotation", test_crop_rotation);
  g_test_add_func("/video-edit/uneven-frames", test_uneven_frames);
  g_test_add_func("/video-edit/held-frame", test_held_frame);
  g_test_add_func("/video-edit/object-lists", test_object_lists);
  g_test_add_func("/video-edit/object-lists-same", test_object_lists_same);
  g_test_add_func("/video-edit/blur-cells", test_blur_cells);
  g_test_add_func("/video-edit/object-add", test_object_add);
  g_test_add_func("/video-edit/object-add-at-edge", test_object_add_at_edge);
  g_test_add_func("/video-edit/objects-at", test_objects_at);
  g_test_add_func("/video-edit/objects-between", test_objects_between);
  g_test_add_func("/video-edit/new-object-times", test_new_object_times);
  g_test_add_func("/video-edit/object-times", test_object_times);
  g_test_add_func("/video-edit/object-times-off-grid", test_object_times_off_grid);
  g_test_add_func("/video-edit/object-times-there-and-back", test_object_times_there_and_back);
  g_test_add_func("/video-edit/objects-times-together", test_objects_times_together);
  g_test_add_func("/video-edit/object-other-end-stays", test_object_other_end_stays);
  g_test_add_func("/video-edit/set-objects", test_set_objects);
  g_test_add_func("/video-edit/duplicate-objects", test_duplicate_objects);
  g_test_add_func("/video-edit/raise-objects", test_raise_objects);
  g_test_add_func("/video-edit/arrange", test_arrange);
  g_test_add_func("/video-edit/new-rows", test_new_rows);
  g_test_add_func("/video-edit/word-rows", test_word_rows);
  g_test_add_func("/video-edit/copy-rows", test_copy_rows);
  g_test_add_func("/video-edit/retimed-rows", test_retimed_rows);
  g_test_add_func("/video-edit/drag-rows", test_drag_rows);
  g_test_add_func("/video-edit/rows-are-the-stacking", test_rows_are_the_stacking);
  g_test_add_func("/video-edit/footage-moves-rows", test_footage_moves_rows);
  g_test_add_func("/video-edit/rows-hold", test_rows_hold);
  g_test_add_func("/video-edit/objects-follow-footage", test_objects_follow_footage);
  g_test_add_func("/video-edit/object-goes-with-block", test_object_goes_with_block);
  g_test_add_func("/video-edit/object-beside-cut", test_object_beside_cut);
  g_test_add_func("/video-edit/objects-through-drag", test_objects_through_drag);
  g_test_add_func("/video-edit/objects-rounded", test_objects_rounded);
  g_test_add_func("/video-edit/objects-mixed-group", test_objects_mixed_group);
  g_test_add_func("/video-edit/objects-grow", test_objects_grow);
  g_test_add_func("/video-edit/objects-grown-then-cut", test_objects_grown_then_cut);
  g_test_add_func("/video-edit/blur-comes-apart", test_blur_comes_apart);
  g_test_add_func("/video-edit/starts-with-objects", test_starts_with_objects);
  g_test_add_func("/video-edit/object-over-moved-edge", test_object_over_moved_edge);
  g_test_add_func("/video-edit/objects-cover-their-footage", test_objects_cover_their_footage);

  return g_test_run();
}
