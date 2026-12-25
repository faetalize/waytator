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

//what a layout has to be whatever is in it: every object on one chip, in order of time, and nothing covered
static void
check_layout(const WaytatorVideoLanes *lanes,
             const GArray             *objects)
{
  guint n_ids = 0;

  g_assert_cmpuint(lanes->n_lanes, >=, 1);
  for (guint i = 0; i < lanes->n_chips; i++) {
    const WaytatorVideoChip *chip = &lanes->chips[i];

    n_ids += chip->n_ids;
    g_assert_cmpuint(chip->lane, <, lanes->n_lanes);
    g_assert_true(chip->object == waytator_video_objects_find(objects, chip->ids[0])->object);
    g_assert_true(i == 0 || (chip - 1)->start < chip->start
                  || ((chip - 1)->start == chip->start && (chip - 1)->ids[0] < chip->ids[0]));
    for (guint j = i + 1; j < lanes->n_chips; j++) {
      const WaytatorVideoChip *other = &lanes->chips[j];

      if (other->lane == chip->lane)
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

//every one of many at once has a lane to itself, and no more lanes than that takes
static void
test_many(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) lanes = NULL;

  for (guint id = 1; id <= 100; id++)
    add(objects, id, WAYTATOR_TOOL_ARROW, MS(10 * id), MS(5000));
  add(objects, 101, WAYTATOR_TOOL_ARROW, MS(5000), MS(6000));
  lanes = waytator_video_lanes_new(objects, NULL);
  check_layout(lanes, objects);

  g_assert_cmpuint(lanes->n_lanes, ==, 100);
  for (guint id = 1; id <= 100; id++)
    g_assert_cmpuint(lane_of(lanes, id), ==, id - 1);
  g_assert_cmpuint(lane_of(lanes, 101), ==, 0);
}

//however they lie, there are just as many lanes as there are chips at the same time where most of them are
static void
test_any(void)
{
  for (int run = 0; run < 2000; run++) {
    const guint n = g_test_rand_int_range(1, 40);
    g_autoptr(GArray) objects = waytator_video_objects_new();
    g_autoptr(WaytatorVideoLanes) lanes = NULL;
    guint most = 1;

    for (guint id = 1; id <= n; id++) {
      const gint64 start = g_test_rand_int_range(0, 60);

      add(objects, id, WAYTATOR_TOOL_ARROW, MS(start), MS(start + g_test_rand_int_range(1, 30)));
    }
    lanes = waytator_video_lanes_new(objects, NULL);
    check_layout(lanes, objects);
    for (int time = 0; time < 90; time++) {
      guint at_once = 0;

      for (guint i = 0; i < lanes->n_chips; i++)
        at_once += lanes->chips[i].start <= MS(time) && lanes->chips[i].end > MS(time);
      most = MAX(most, at_once);
    }
    g_assert_cmpuint(lanes->n_lanes, ==, most);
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

//three lanes just fit the rail as high as it is, and each one more is another 22 to scroll
static void
test_farthest(void)
{
  g_assert_cmpfloat(waytator_video_lanes_get_farthest(1, 64), ==, 0);
  g_assert_cmpfloat(waytator_video_lanes_get_farthest(3, 64), ==, 0);
  g_assert_cmpfloat(waytator_video_lanes_get_farthest(4, 64), ==, 22);
  g_assert_cmpfloat(waytator_video_lanes_get_farthest(20, 64), ==, 17 * 22);
  g_assert_cmpfloat(waytator_video_lanes_get_farthest(2, 20), ==, 22);
  g_assert_cmpfloat(waytator_video_lanes_get_farthest(1, 0), ==, 20);
}

static void
test_scroll_to(void)
{
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(WaytatorVideoLanes) lanes = NULL;
  static const struct {
    guint ids[3];
    double rail_height;
    double scrolled;
    double expected;
  } cases[] = {
    //in view, and just out of it either way
    { { 1 }, 64, 0, 0 },
    { { 3 }, 64, 0, 0 },
    { { 4 }, 64, 0, 22 },
    { { 4 }, 64, 21, 22 },
    { { 4 }, 64, 66, 66 },
    { { 4 }, 64, 67, 66 },
    { { 1 }, 64, 100, 0 },
    { { 10 }, 64, 0, 7 * 22 },
    //on a rail for one, and on one that is lower than that
    { { 5 }, 20, 0, 4 * 22 },
    { { 5 }, 20, 9 * 22, 4 * 22 },
    { { 5 }, 10, 0, 4 * 22 },
    //two that fit together
    { { 5, 7 }, 64, 0, 4 * 22 },
    { { 7, 6 }, 64, 0, 4 * 22 },
    { { 6, 7 }, 64, 8 * 22, 5 * 22 },
    //two that don't: whichever is in view, or the top one
    { { 2, 9 }, 64, 0, 0 },
    { { 2, 9 }, 64, 6 * 22, 6 * 22 },
    { { 9, 5 }, 64, 0, 2 * 22 },
    { { 5, 9, 10 }, 64, 5 * 22 - 1, 4 * 22 },
    //half of one is in view, which isn't enough
    { { 1, 10 }, 64, 10, 0 },
    //nothing there, or not all of it
    { { 77 }, 64, 50, 50 },
    { { 77, 4 }, 64, 0, 22 },
  };

  for (guint id = 1; id <= 10; id++)
    add(objects, id, WAYTATOR_TOOL_ARROW, MS(id), MS(500));
  lanes = waytator_video_lanes_new(objects, NULL);

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    guint n = 0;

    while (n < G_N_ELEMENTS(cases[i].ids) && cases[i].ids[n] != 0)
      n++;
    g_test_message("case %u", i);
    g_assert_cmpfloat(waytator_video_lanes_scroll_to(lanes, cases[i].ids, n, cases[i].rail_height, cases[i].scrolled),
                      ==,
                      cases[i].expected);
  }
  g_assert_cmpfloat(waytator_video_lanes_scroll_to(lanes, NULL, 0, 64, 30), ==, 30);
}

static void
test_thumb(void)
{
  double y;
  double height;

  //all of the track while everything fits
  waytator_video_lanes_get_thumb(3, 64, 0, 60, 16, &y, &height);
  g_assert_cmpfloat(y, ==, 0);
  g_assert_cmpfloat(height, ==, 60);

  //as much of it as the rail shows, from one end to the other
  waytator_video_lanes_get_thumb(6, 64, 0, 60, 16, &y, &height);
  g_assert_cmpfloat(y, ==, 0);
  g_assert_cmpfloat_with_epsilon(height, 60 * 64 / 130.0, 0.001);
  waytator_video_lanes_get_thumb(6, 64, 33, 60, 16, &y, &height);
  g_assert_cmpfloat_with_epsilon(y + height / 2, 30, 0.001);
  waytator_video_lanes_get_thumb(6, 64, 66, 60, 16, &y, &height);
  g_assert_cmpfloat_with_epsilon(y + height, 60, 0.001);

  //never too small to take hold of, nor longer than the track
  waytator_video_lanes_get_thumb(100, 64, 97 * 22, 60, 16, &y, &height);
  g_assert_cmpfloat(height, ==, 16);
  g_assert_cmpfloat_with_epsilon(y, 44, 0.001);
  waytator_video_lanes_get_thumb(100, 20, 0, 12, 16, &y, &height);
  g_assert_cmpfloat(height, ==, 12);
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
  g_test_add_func("/lanes/many", test_many);
  g_test_add_func("/lanes/any", test_any);
  g_test_add_func("/lanes/strokes-share-a-chip", test_strokes_share_a_chip);
  g_test_add_func("/lanes/keep", test_keep);
  g_test_add_func("/lanes/keep-what-comes-and-goes", test_keep_what_comes_and_goes);
  g_test_add_func("/lanes/keep-leaves-room", test_keep_leaves_room);
  g_test_add_func("/lanes/outlives-the-objects", test_outlives_the_objects);
  g_test_add_func("/lanes/farthest", test_farthest);
  g_test_add_func("/lanes/scroll-to", test_scroll_to);
  g_test_add_func("/lanes/thumb", test_thumb);
  g_test_add_func("/lanes/snap", test_snap);
  return g_test_run();
}
