#include "waytator-video-lanes.h"

#define MS(ms) ((gint64) (ms) * 1000)

static void
add(GArray       *objects,
    guint         id,
    WaytatorTool  tool,
    gint64        start,
    gint64        end)
{
  WaytatorStroke *stroke = g_new0(WaytatorStroke, 1);
  g_autoptr(WaytatorVideoObject) object = NULL;

  stroke->tool = tool;
  stroke->points = g_array_new(FALSE, FALSE, sizeof(WaytatorPoint));
  object = waytator_video_object_new(stroke);
  waytator_video_objects_add(objects, id, start, end, object);
}

//moves an object without touching the others, like a drag on the rail
static void
set_times(GArray *objects,
          guint   id,
          gint64  start,
          gint64  end)
{
  for (guint i = 0; i < objects->len; i++) {
    WaytatorVideoPlacedObject *object = &g_array_index(objects, WaytatorVideoPlacedObject, i);

    if (object->id != id)
      continue;
    object->start = start;
    object->end = end;
    return;
  }
  g_assert_not_reached();
}

static guint
lane_of(const WaytatorVideoLanes *lanes,
        guint                     id)
{
  const WaytatorVideoChip *chip = waytator_video_lanes_find(lanes, id);

  g_assert_nonnull(chip);
  return chip->lane;
}

//what a layout has to be whatever is in it: every object on one chip, and nothing covered save on the last lane
static void
check_layout(const WaytatorVideoLanes *lanes,
             const GArray             *objects)
{
  guint n_ids = 0;

  g_assert_cmpuint(lanes->n_lanes, >=, 1);
  g_assert_cmpuint(lanes->n_lanes, <=, WAYTATOR_VIDEO_MAX_LANES);
  for (guint i = 0; i < lanes->n_chips; i++) {
    const WaytatorVideoChip *chip = &lanes->chips[i];

    n_ids += chip->n_ids;
    g_assert_cmpuint(chip->lane, <, lanes->n_lanes);
    g_assert_true(chip->object == waytator_video_objects_find(objects, chip->ids[0])->object);
    for (guint j = i + 1; j < lanes->n_chips; j++) {
      const WaytatorVideoChip *other = &lanes->chips[j];

      if (other->lane == chip->lane && chip->lane < WAYTATOR_VIDEO_MAX_LANES - 1)
        g_assert_true(other->end <= chip->start || chip->end <= other->start);
    }
  }
  g_assert_cmpuint(n_ids, ==, objects->len);
  for (guint i = 0; i < objects->len; i++)
    g_assert_nonnull(waytator_video_lanes_find(lanes, waytator_video_objects_get(objects, i)->id));
}

static void
test_nothing(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) lanes = waytator_video_lanes_new(objects, NULL);

  g_assert_cmpuint(lanes->n_chips, ==, 0);
  g_assert_cmpuint(lanes->n_lanes, ==, 1);
  g_assert_null(waytator_video_lanes_find(lanes, 1));
}

//side by side on one lane, also when one starts just as another ends
static void
test_first_fit(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) lanes = NULL;

  add(objects, 1, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  add(objects, 2, WAYTATOR_TOOL_TEXT, MS(50), MS(150));
  add(objects, 3, WAYTATOR_TOOL_LINE, MS(100), MS(200));
  add(objects, 4, WAYTATOR_TOOL_TEXT, MS(150), MS(180));
  add(objects, 5, WAYTATOR_TOOL_BLUR, MS(300), MS(400));
  lanes = waytator_video_lanes_new(objects, NULL);
  check_layout(lanes, objects);

  g_assert_cmpuint(lanes->n_chips, ==, 5);
  g_assert_cmpuint(lanes->n_lanes, ==, 2);
  g_assert_cmpuint(lane_of(lanes, 1), ==, 0);
  g_assert_cmpuint(lane_of(lanes, 2), ==, 1);
  g_assert_cmpuint(lane_of(lanes, 3), ==, 0);
  g_assert_cmpuint(lane_of(lanes, 4), ==, 1);
  g_assert_cmpuint(lane_of(lanes, 5), ==, 0);
}

//bringing an object to the front changes the list, but nothing on the rail
static void
test_order_does_not_matter(void)
{
  g_autoptr(GArray) one = waytator_video_objects_new();
  g_autoptr(GArray) other = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) first = NULL;
  g_autoptr(WaytatorVideoLanes) second = NULL;

  add(one, 1, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  add(one, 2, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  add(one, 3, WAYTATOR_TOOL_ARROW, MS(20), MS(60));
  add(other, 3, WAYTATOR_TOOL_ARROW, MS(20), MS(60));
  add(other, 2, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  add(other, 1, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  first = waytator_video_lanes_new(one, NULL);
  second = waytator_video_lanes_new(other, NULL);

  for (guint id = 1; id <= 3; id++) {
    g_assert_cmpuint(lane_of(first, id), ==, id - 1);
    g_assert_cmpuint(lane_of(second, id), ==, id - 1);
  }
}

//nine at once take the six lanes there are, and the rest share the last, the later ones on top
static void
test_too_many(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) lanes = NULL;

  for (guint id = 1; id <= 9; id++)
    add(objects, id, WAYTATOR_TOOL_ARROW, MS(10 * id), MS(500));
  lanes = waytator_video_lanes_new(objects, NULL);
  check_layout(lanes, objects);

  g_assert_cmpuint(lanes->n_lanes, ==, 6);
  for (guint id = 1; id <= 9; id++) {
    g_assert_cmpuint(lane_of(lanes, id), ==, MIN(id - 1, 5));
    g_assert_cmpuint(lanes->chips[id - 1].ids[0], ==, id);
  }
}

static void
test_strokes_share_a_chip(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) lanes = NULL;
  const WaytatorVideoChip *chip;

  //a word of three strokes
  add(objects, 1, WAYTATOR_TOOL_BRUSH, MS(0), MS(100));
  add(objects, 2, WAYTATOR_TOOL_BRUSH, MS(0), MS(100));
  add(objects, 3, WAYTATOR_TOOL_BRUSH, MS(0), MS(100));
  //two for other times, one after something else, and two with another tool
  add(objects, 4, WAYTATOR_TOOL_BRUSH, MS(0), MS(90));
  add(objects, 11, WAYTATOR_TOOL_BRUSH, MS(10), MS(90));
  add(objects, 5, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  add(objects, 6, WAYTATOR_TOOL_BRUSH, MS(0), MS(100));
  add(objects, 7, WAYTATOR_TOOL_MARKER, MS(0), MS(100));
  add(objects, 8, WAYTATOR_TOOL_MARKER, MS(0), MS(100));
  //two arrows are two things
  add(objects, 9, WAYTATOR_TOOL_ARROW, MS(200), MS(300));
  add(objects, 10, WAYTATOR_TOOL_ARROW, MS(200), MS(300));
  lanes = waytator_video_lanes_new(objects, NULL);
  check_layout(lanes, objects);

  g_assert_cmpuint(lanes->n_chips, ==, 8);
  chip = waytator_video_lanes_find(lanes, 2);
  g_assert_cmpuint(chip->n_ids, ==, 3);
  g_assert_cmpuint(chip->ids[0], ==, 1);
  g_assert_cmpuint(chip->ids[1], ==, 2);
  g_assert_cmpuint(chip->ids[2], ==, 3);
  g_assert_cmpuint(waytator_video_lanes_find(lanes, 4)->n_ids, ==, 1);
  g_assert_cmpuint(waytator_video_lanes_find(lanes, 6)->n_ids, ==, 1);
  g_assert_cmpuint(waytator_video_lanes_find(lanes, 7)->n_ids, ==, 2);
  g_assert_cmpuint(waytator_video_lanes_find(lanes, 9)->n_ids, ==, 1);
}

//what is dragged over another chip stays on its lane, and goes on one of its own once it is let go
static void
test_keep(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) before = NULL;
  g_autoptr(WaytatorVideoLanes) dragged = NULL;
  g_autoptr(WaytatorVideoLanes) after = NULL;
  const WaytatorVideoChip *chip;

  add(objects, 1, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  add(objects, 2, WAYTATOR_TOOL_ARROW, MS(200), MS(300));
  add(objects, 3, WAYTATOR_TOOL_BRUSH, MS(400), MS(500));
  add(objects, 4, WAYTATOR_TOOL_BRUSH, MS(600), MS(700));
  before = waytator_video_lanes_new(objects, NULL);
  g_assert_cmpuint(before->n_lanes, ==, 1);

  //the arrow over the other, and the one pen stroke on just the times of the other
  set_times(objects, 1, MS(150), MS(250));
  set_times(objects, 3, MS(600), MS(700));
  dragged = waytator_video_lanes_new(objects, before);
  g_assert_cmpuint(dragged->n_lanes, ==, 1);
  g_assert_cmpuint(dragged->n_chips, ==, 4);
  chip = waytator_video_lanes_find(dragged, 1);
  g_assert_cmpuint(chip->lane, ==, 0);
  g_assert_cmpint(chip->start, ==, MS(150));
  g_assert_cmpint(chip->end, ==, MS(250));
  g_assert_cmpuint(waytator_video_lanes_find(dragged, 3)->n_ids, ==, 1);

  after = waytator_video_lanes_new(objects, NULL);
  check_layout(after, objects);
  g_assert_cmpuint(after->n_lanes, ==, 2);
  g_assert_cmpuint(after->n_chips, ==, 3);
}

//a cut trimmed over objects takes them away and brings them back, and can split a blur in two
static void
test_keep_what_comes_and_goes(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(GArray) fewer = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) before = NULL;
  g_autoptr(WaytatorVideoLanes) without = NULL;
  g_autoptr(WaytatorVideoLanes) back = NULL;
  g_autoptr(WaytatorVideoLanes) apart = NULL;
  const WaytatorVideoChip *chip;

  add(objects, 1, WAYTATOR_TOOL_BLUR, MS(0), MS(1000));
  add(objects, 2, WAYTATOR_TOOL_BRUSH, MS(100), MS(200));
  add(objects, 3, WAYTATOR_TOOL_BRUSH, MS(100), MS(200));
  add(objects, 4, WAYTATOR_TOOL_TEXT, MS(150), MS(250));
  before = waytator_video_lanes_new(objects, NULL);
  g_assert_cmpuint(before->n_lanes, ==, 3);

  //the first stroke of the word and the blur are gone, and there is a blur nobody has seen yet
  add(fewer, 3, WAYTATOR_TOOL_BRUSH, MS(100), MS(200));
  add(fewer, 4, WAYTATOR_TOOL_TEXT, MS(150), MS(250));
  add(fewer, 9, WAYTATOR_TOOL_BLUR, MS(160), MS(900));
  //and one that ends just where that starts
  add(fewer, 10, WAYTATOR_TOOL_BLUR, MS(150), MS(160));
  without = waytator_video_lanes_new(fewer, before);
  check_layout(without, fewer);
  g_assert_cmpuint(without->n_lanes, ==, 3);
  g_assert_cmpuint(lane_of(without, 3), ==, 1);
  g_assert_cmpuint(waytator_video_lanes_find(without, 3)->n_ids, ==, 1);
  g_assert_cmpuint(lane_of(without, 4), ==, 2);
  g_assert_cmpuint(lane_of(without, 9), ==, 0);
  g_assert_cmpuint(lane_of(without, 10), ==, 0);

  back = waytator_video_lanes_new(objects, before);
  for (guint id = 1; id <= 4; id++)
    g_assert_cmpuint(lane_of(back, id), ==, lane_of(before, id));

  //the strokes of the word are still one chip when one of them got other times, as long as all of them together
  set_times(objects, 3, MS(90), MS(260));
  apart = waytator_video_lanes_new(objects, before);
  chip = waytator_video_lanes_find(apart, 2);
  g_assert_cmpuint(chip->n_ids, ==, 2);
  g_assert_cmpint(chip->start, ==, MS(90));
  g_assert_cmpint(chip->end, ==, MS(260));
}

//something new right before a chip that is held on its lane fits beside it
static void
test_keep_leaves_room(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) before = NULL;
  g_autoptr(WaytatorVideoLanes) after = NULL;

  add(objects, 1, WAYTATOR_TOOL_ARROW, MS(100), MS(200));
  before = waytator_video_lanes_new(objects, NULL);
  add(objects, 2, WAYTATOR_TOOL_ARROW, MS(50), MS(100));
  add(objects, 3, WAYTATOR_TOOL_ARROW, MS(200), MS(250));
  after = waytator_video_lanes_new(objects, before);
  check_layout(after, objects);
  g_assert_cmpuint(after->n_lanes, ==, 1);
}

//the layout is used after the state it came from is gone
static void
test_outlives_the_objects(void)
{
  GArray *objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) lanes = NULL;

  add(objects, 1, WAYTATOR_TOOL_ARROW, MS(0), MS(100));
  lanes = waytator_video_lanes_new(objects, NULL);
  g_array_unref(objects);

  g_assert_cmpint(waytator_video_object_get_stroke(lanes->chips[0].object)->tool, ==, WAYTATOR_TOOL_ARROW);
}

static void
test_rows(void)
{
  double y;
  double height;
  double first_y;
  double first_height;

  //the second and the third lane leave the first as it is
  waytator_video_lanes_get_row(1, 0, 64, &first_y, &first_height);
  g_assert_cmpfloat(first_y, ==, 0);
  g_assert_cmpfloat(first_height, ==, 20);
  for (guint n = 2; n <= 3; n++) {
    waytator_video_lanes_get_row(n, 0, 64, &y, &height);
    g_assert_cmpfloat(y, ==, first_y);
    g_assert_cmpfloat(height, ==, first_height);
  }
  waytator_video_lanes_get_row(3, 2, 64, &y, &height);
  g_assert_cmpfloat(y, ==, 44);
  g_assert_cmpfloat(height, ==, 20);
  //on a lower rail one is as high as each of two, and never without the height for its words while there is room for it
  waytator_video_lanes_get_row(1, 0, 42, &y, &height);
  g_assert_cmpfloat(height, ==, 20);
  for (int rail = 34; rail <= 64; rail++) {
    waytator_video_lanes_get_row(2, 1, rail, &y, &height);
    g_assert_cmpfloat(height, >=, 16);
  }

  //every number of lanes fills the rail and nothing more, on whole pixels, at any height it can be squeezed to
  for (int rail = 16; rail <= 64; rail++) {
    for (guint n = 1; n <= WAYTATOR_VIDEO_MAX_LANES; n++) {
      double bottom = -2;

      for (guint lane = 0; lane < n; lane++) {
        waytator_video_lanes_get_row(n, lane, rail, &y, &height);
        g_assert_cmpfloat(y, ==, bottom + 2);
        g_assert_cmpfloat(height, ==, (int) height);
        g_assert_cmpfloat(height, >=, 1);
        bottom = y + height;
      }
      if (n >= 3)
        g_assert_cmpfloat(bottom, ==, rail);
      else
        g_assert_cmpfloat(bottom, <=, rail);
    }
  }

  //four still have the height for an icon each
  waytator_video_lanes_get_row(4, 3, 64, &y, &height);
  g_assert_cmpfloat(height, >=, 14);
  waytator_video_lanes_get_row(6, 5, 64, &y, &height);
  g_assert_cmpfloat(height, >=, 8);
}

static void
test_snap(void)
{
  const gint64 snaps[] = { MS(1000), MS(2000), MS(2030) };
  const guint n = G_N_ELEMENTS(snaps);

  //neither end is near anything, or nothing is there to be near to
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(1200), MS(1500), MS(50)), ==, 0);
  g_assert_cmpint(waytator_video_lanes_snap(NULL, 0, MS(1000), MS(2000), MS(50)), ==, 0);
  //the start back to a snap, and forth to one
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(1040), MS(1500), MS(50)), ==, -MS(40));
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(970), MS(1500), MS(50)), ==, MS(30));
  //the end by itself
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(1500), MS(1990), MS(50)), ==, MS(10));
  //both could, the nearer one does
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(1040), MS(2010), MS(50)), ==, -MS(10));
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(1005), MS(2015), MS(50)), ==, -MS(5));
  //two snaps close together
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(2020), MS(2020), MS(50)), ==, MS(10));
  //just within reach, and just not
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(950), MS(1500), MS(50)), ==, MS(50));
  g_assert_cmpint(waytator_video_lanes_snap(snaps, n, MS(949), MS(1500), MS(50)), ==, 0);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/lanes/nothing", test_nothing);
  g_test_add_func("/lanes/first-fit", test_first_fit);
  g_test_add_func("/lanes/order-does-not-matter", test_order_does_not_matter);
  g_test_add_func("/lanes/too-many", test_too_many);
  g_test_add_func("/lanes/strokes-share-a-chip", test_strokes_share_a_chip);
  g_test_add_func("/lanes/keep", test_keep);
  g_test_add_func("/lanes/keep-what-comes-and-goes", test_keep_what_comes_and_goes);
  g_test_add_func("/lanes/keep-leaves-room", test_keep_leaves_room);
  g_test_add_func("/lanes/outlives-the-objects", test_outlives_the_objects);
  g_test_add_func("/lanes/rows", test_rows);
  g_test_add_func("/lanes/snap", test_snap);
  return g_test_run();
}
