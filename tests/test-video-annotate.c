//drawing on a video and changing what was drawn, with a view in a window on a Broadway display of the test's own. the
//pointer and the fingers are real events, see window-input.h. there is no pen on Broadway, so for one the pointer's
//events are passed off as a pen's, see test_pen
#include "window-input.h"
#include "window-test.h"

#include <dlfcn.h>
#include <math.h>

#include "waytator-annotate.h"
#include "waytator-stroke.h"
#include "waytator-video-annotate.h"

#define TEST_WIDTH 1920
#define TEST_HEIGHT 1080
#define TEST_SECOND WAYTATOR_VIDEO_SECOND

typedef struct {
  WaytatorVideoEdit *edit;
  GtkWidget *window;
  WaytatorVideoView *view;
  WaytatorVideoAnnotate *annotate;
  //what broadwayd calls the window's surface
  gint32 surface;
  //events the window has seen
  guint n_events;
  GdkModifierType state;
  int view_x;
  int view_y;
  //the pointer, on the view
  int x;
  int y;
  int n_pauses;
  int n_selections;
  int n_areas;
  int n_writings;
  gint64 sought;
  //where "pause" finds the playhead, below 0 to leave it
  gint64 pause_at;
  gboolean busy;
} TestVideo;

//--- a pen

//what the pointer presses with while it stands in for a pen, below 0 for a mouse
static double test_pen = -1.0;
static GdkDeviceToolType test_pen_end = GDK_DEVICE_TOOL_TYPE_PEN;

//these two take the place of GDK's for the code under test. a pen's events are those of the pointer with a tool and a
//pressure to them, and that is all the controller asks of them
GdkDeviceTool *
gdk_event_get_device_tool(GdkEvent *event)
{
  static GdkDeviceTool *tools[2];
  GdkDeviceTool **tool = &tools[test_pen_end == GDK_DEVICE_TOOL_TYPE_ERASER];

  (void) event;

  if (test_pen < 0.0)
    return NULL;
  if (*tool == NULL)
    *tool = g_object_new(GDK_TYPE_DEVICE_TOOL,
                         "tool-type", test_pen_end,
                         "axes", GDK_AXIS_FLAG_PRESSURE,
                         NULL);
  return *tool;
}

gboolean
gdk_event_get_axis(GdkEvent  *event,
                   GdkAxisUse axis,
                   double    *value)
{
  static gboolean (*real)(GdkEvent *, GdkAxisUse, double *);

  if (axis == GDK_AXIS_PRESSURE && test_pen >= 0.0) {
    *value = test_pen;
    return TRUE;
  }
  if (real == NULL)
    *(void **) &real = dlsym(RTLD_NEXT, "gdk_event_get_axis");
  return real(event, axis, value);
}

//--- the pointer and the fingers

static gboolean
test_give_up(gpointer user_data)
{
  *(gboolean *) user_data = TRUE;
  return G_SOURCE_REMOVE;
}

//goes round the main loop until the window has seen so many events, FALSE when they don't come
static gboolean
test_wait_events(TestVideo *test,
                 guint      n_events)
{
  gboolean late = FALSE;
  const guint id = g_timeout_add_seconds(5, test_give_up, &late);

  while (test->n_events < n_events && !late)
    g_main_context_iteration(NULL, TRUE);
  if (!late)
    g_source_remove(id);
  //whatever it led to that comes later
  while (g_main_context_iteration(NULL, FALSE))
    continue;
  return !late;
}

//where the view starts on the window's surface, which it keeps while it is hidden
static void
test_find_view(TestVideo *test)
{
  graphene_point_t point;
  double shift_x;
  double shift_y;

  g_assert_true(gtk_widget_compute_point(GTK_WIDGET(test->view), test->window, &GRAPHENE_POINT_INIT(0, 0), &point));
  gtk_native_get_surface_transform(GTK_NATIVE(test->window), &shift_x, &shift_y);
  test->view_x = (int) lround(point.x + shift_x);
  test->view_y = (int) lround(point.y + shift_y);
}

static void
test_pointer(TestVideo *test,
             gint32     type,
             gint32     button)
{
  const guint n_events = test->n_events;
  const int x = test->view_x + test->x;
  const int y = test->view_y + test->y;

  test_wire_send((const gint32[]) { type, 0, test_clock += 10, test->surface, test->surface, x, y, x, y,
                                    (gint32) test->state, button },
                 type == TEST_WIRE_MOVE ? 10 : 11);
  g_assert_true(test_wait_events(test, n_events + 1));
}

static void
test_move(TestVideo *test,
          int        x,
          int        y)
{
  test->x = x;
  test->y = y;
  test_pointer(test, TEST_WIRE_MOVE, 0);
}

static void
test_press(TestVideo *test,
           int        x,
           int        y)
{
  test_move(test, x, y);
  test_pointer(test, TEST_WIRE_PRESS, 1);
  test->state |= GDK_BUTTON1_MASK;
}

static void
test_release(TestVideo *test)
{
  test_pointer(test, TEST_WIRE_RELEASE, 1);
  test->state &= ~GDK_BUTTON1_MASK;
}

static void
test_drag(TestVideo *test,
          int        from_x,
          int        from_y,
          int        to_x,
          int        to_y)
{
  test_press(test, from_x, from_y);
  test_move(test, (from_x + to_x) / 2, (from_y + to_y) / 2);
  test_move(test, to_x, to_y);
  test_release(test);
}

static void
test_press_and_release(TestVideo *test,
                       int        x,
                       int        y)
{
  test_press(test, x, y);
  test_release(test);
}

//phase is 0 for down, 1 for along and 2 for up
static void
test_finger(TestVideo *test,
            int        finger,
            int        phase,
            int        x,
            int        y)
{
  const guint n_events = test->n_events;

  x += test->view_x;
  y += test->view_y;
  test_wire_send((const gint32[]) { TEST_WIRE_TOUCH, 0, test_clock += 10, phase, test->surface, finger,
                                    finger == 1, x, y, x, y, 0 },
                 12);
  g_assert_true(test_wait_events(test, n_events + 1));
}

//--- the video

static gboolean
test_event_seen(GtkEventControllerLegacy *controller,
                GdkEvent                 *event,
                TestVideo                *test)
{
  (void) controller;
  (void) event;

  test->n_events++;
  return FALSE;
}

//tells the view and the controller where the playhead is, in the order the editor does
static void
test_seek(TestVideo *test,
          gint64     time,
          gboolean   playing)
{
  waytator_video_view_set_position(test->view, time);
  waytator_video_annotate_set_playhead(test->annotate, time, playing);
}

static void
test_paused(WaytatorVideoAnnotate *annotate,
            TestVideo             *test)
{
  (void) annotate;

  test->n_pauses++;
  if (test->pause_at >= 0)
    test_seek(test, test->pause_at, FALSE);
}

static void
test_sought(WaytatorVideoAnnotate *annotate,
            gint64                 time,
            TestVideo             *test)
{
  (void) annotate;

  test->sought = time;
  test_seek(test, time, FALSE);
}

static void
test_selection_changed(WaytatorVideoAnnotate *annotate,
                       TestVideo             *test)
{
  guint n_ids;
  const guint *ids = waytator_video_annotate_get_selected(annotate, &n_ids);

  //the rail follows, and its answer comes back while this is still being told
  test->n_selections++;
  waytator_video_annotate_set_selected(annotate, ids, n_ids);
}

static void
test_area_changed(WaytatorVideoAnnotate *annotate,
                  TestVideo             *test)
{
  (void) annotate;

  test->n_areas++;
}

static void
test_writing_changed(WaytatorVideoAnnotate *annotate,
                     TestVideo             *test)
{
  test->n_writings++;
  //a popover that closes says so, whoever closed it
  if (!waytator_video_annotate_get_writing(annotate, NULL, NULL, NULL))
    waytator_video_annotate_finish_writing(annotate, TRUE);
}

static void
test_busy_changed(WaytatorVideoAnnotate *annotate,
                  GParamSpec            *pspec,
                  TestVideo             *test)
{
  (void) pspec;

  g_assert_cmpint(waytator_video_annotate_is_busy(annotate), !=, test->busy);
  test->busy = waytator_video_annotate_is_busy(annotate);
}

static void
test_set_tool(TestVideo   *test,
              WaytatorTool tool)
{
  const WaytatorVideoAnnotateStyle style = {
    .tool = tool,
    .size = tool == WAYTATOR_TOOL_TEXT || tool == WAYTATOR_TOOL_KEYS ? 48.0 : 20.0,
    .color = { 1.0f, 0.5f, 0.25f, 1.0f },
    .fill_color = { 0.0f, 0.0f, 1.0f, 0.0f },
    .blur_type = 1,
  };

  waytator_video_annotate_set_style(test->annotate, &style);
}

//ten seconds at 10 frames a second in full HD, shown at two seconds, 640 units across
static TestVideo *
test_video_new(void)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(100);
  TestVideo *test = g_new0(TestVideo, 1);
  GtkEventController *seen = gtk_event_controller_legacy_new();
  gint32 last_surface;

  test_wire_open();
  last_surface = test_surface;

  for (guint i = 0; i < 100; i++) {
    frames->pts[i] = i * TEST_SECOND / 10;
    frames->keyframe[i] = TRUE;
  }
  frames->duration = 10 * TEST_SECOND;
  frames->rate_num = 10;
  frames->rate_den = 1;

  test->pause_at = -1;
  test->sought = -1;
  test->edit = waytator_video_edit_new(frames, TEST_WIDTH, TEST_HEIGHT, FALSE);
  test->view = WAYTATOR_VIDEO_VIEW(waytator_video_view_new());
  waytator_video_view_set_edit(test->view, test->edit);
  waytator_video_view_set_annotating(test->view, TRUE, 0);
  test->window = gtk_window_new();
  gtk_event_controller_set_propagation_phase(seen, GTK_PHASE_CAPTURE);
  g_signal_connect(seen, "event", G_CALLBACK(test_event_seen), test);
  gtk_widget_add_controller(test->window, seen);
  gtk_window_set_default_size(GTK_WINDOW(test->window), 640, 480);
  gtk_window_set_child(GTK_WINDOW(test->window), GTK_WIDGET(test->view));
  gtk_window_present(GTK_WINDOW(test->window));
  while (!gtk_widget_get_mapped(GTK_WIDGET(test->view)) || gtk_widget_get_width(GTK_WIDGET(test->view)) == 0)
    g_main_context_iteration(NULL, TRUE);

  test->annotate = waytator_video_annotate_new(test->view);
  g_signal_connect(test->annotate, "pause", G_CALLBACK(test_paused), test);
  g_signal_connect(test->annotate, "seek", G_CALLBACK(test_sought), test);
  g_signal_connect(test->annotate, "selection-changed", G_CALLBACK(test_selection_changed), test);
  g_signal_connect(test->annotate, "area-changed", G_CALLBACK(test_area_changed), test);
  g_signal_connect(test->annotate, "writing-changed", G_CALLBACK(test_writing_changed), test);
  g_signal_connect(test->annotate, "notify::busy", G_CALLBACK(test_busy_changed), test);
  waytator_video_annotate_set_edit(test->annotate, test->edit);
  waytator_video_annotate_set_active(test->annotate, TRUE);
  waytator_video_annotate_set_input(test->annotate, GDK_SHIFT_MASK, TRUE);
  test_seek(test, 2 * TEST_SECOND, FALSE);

  while (test_surface == last_surface || g_main_context_iteration(NULL, FALSE))
    g_main_context_iteration(NULL, FALSE);
  test->surface = test_surface;
  test_find_view(test);
  return test;
}

static void
test_video_free(TestVideo *test)
{
  g_assert_finalize_object(test->annotate);
  gtk_window_destroy(GTK_WINDOW(test->window));
  g_clear_object(&test->edit);
  test_pen = -1.0;
  g_free(test);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(TestVideo, test_video_free)

static guint
test_n_objects(TestVideo *test)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(test->edit);

  return waytator_video_state_get_objects(state)->len;
}

//an object of the edit from the bottom, good until the edit changes
static const WaytatorVideoPlacedObject *
test_object(TestVideo *test,
            guint      index)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(test->edit);

  g_assert_cmpuint(index, <, waytator_video_state_get_objects(state)->len);
  return waytator_video_objects_get(waytator_video_state_get_objects(state), index);
}

static const WaytatorStroke *
test_stroke(TestVideo *test,
            guint      index)
{
  return waytator_video_object_get_stroke(test_object(test, index)->object);
}

static WaytatorVideoPlace
test_place(TestVideo *test)
{
  WaytatorVideoPlace place;

  g_assert_true(waytator_video_view_get_place(test->view, &place));
  return place;
}

//that a point of the source is where the view shows x and y, within slack units of the view
static void
test_assert_shown_at(TestVideo *test,
                     double     source_x,
                     double     source_y,
                     double     x,
                     double     y,
                     double     slack)
{
  const WaytatorVideoPlace place = test_place(test);

  waytator_video_place_point_to_target(&place, &source_x, &source_y);
  g_assert_cmpfloat_with_epsilon(source_x, x, slack);
  g_assert_cmpfloat_with_epsilon(source_y, y, slack);
}

static void
test_assert_point(TestVideo *test,
                  guint      object,
                  guint      point,
                  double     x,
                  double     y)
{
  const WaytatorStroke *stroke = test_stroke(test, object);
  const WaytatorPoint *at;

  g_assert_cmpuint(point, <, stroke->points->len);
  at = &g_array_index(stroke->points, WaytatorPoint, point);
  test_assert_shown_at(test, at->x, at->y, x, y, 0.01);
}

//where a handle of an object is on the view
static void
test_get_handle(TestVideo      *test,
                guint           object,
                WaytatorHandle  handle,
                double         *x,
                double         *y)
{
  const WaytatorVideoPlace place = test_place(test);
  const WaytatorSelectMetrics metrics = waytator_annotate_get_metrics(waytator_video_place_get_scale(&place), FALSE);

  g_assert_true(waytator_select_get_handle(test_stroke(test, object), &metrics, handle, x, y));
  waytator_video_place_point_to_target(&place, x, y);
}

static void
test_assert_selected(TestVideo *test,
                     guint      n_expected,
                     ...)
{
  guint n_ids;
  const guint *ids = waytator_video_annotate_get_selected(test->annotate, &n_ids);
  va_list args;

  g_assert_cmpuint(n_ids, ==, n_expected);
  g_assert_true((ids == NULL) == (n_expected == 0));
  va_start(args, n_expected);
  for (guint i = 0; i < n_expected; i++) {
    const guint id = va_arg(args, guint);
    gboolean found = FALSE;

    for (guint j = 0; j < n_ids; j++)
      found = found || ids[j] == id;
    g_assert_true(found);
  }
  va_end(args);
}

//an object put straight into the edit, its points given on the view
static guint
test_add(TestVideo   *test,
         WaytatorTool tool,
         double       from_x,
         double       from_y,
         double       to_x,
         double       to_y,
         gint64       start,
         gint64       end)
{
  const GdkRGBA red = { 1.0f, 0.0f, 0.0f, 1.0f };
  const WaytatorVideoPlace place = test_place(test);
  WaytatorStroke *stroke = waytator_stroke_new(tool, 20.0, &red, NULL, 0);
  g_autoptr(WaytatorVideoObject) object = NULL;

  waytator_video_place_point_to_source(&place, &from_x, &from_y);
  waytator_video_place_point_to_source(&place, &to_x, &to_y);
  waytator_stroke_add_point(stroke, from_x, from_y);
  waytator_stroke_add_point(stroke, to_x, to_y);
  object = waytator_video_object_new(stroke);
  return waytator_video_edit_add_object(test->edit, object, start, end);
}

static guint
test_add_showing(TestVideo   *test,
                 WaytatorTool tool,
                 double       from_x,
                 double       from_y,
                 double       to_x,
                 double       to_y)
{
  return test_add(test, tool, from_x, from_y, to_x, to_y, TEST_SECOND, 5 * TEST_SECOND);
}

//the picture turned and its one segment mirrored: 16 ways it can lie on the view
static void
test_lay(TestVideo *test,
         int        way)
{
  const WaytatorVideoSegment flips = { .flip_horizontal = (way & 4) != 0, .flip_vertical = (way & 8) != 0 };

  waytator_video_edit_set_rotation(test->edit, way % 4);
  waytator_video_edit_set(test->edit,
                          0,
                          10 * TEST_SECOND,
                          &flips,
                          WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
}

static void
test_undo_all(TestVideo *test)
{
  while (waytator_video_edit_undo(test->edit))
    continue;
}

//everything the view draws, its pictures' pixels included. the same bytes are the same picture. it only has a frame for
//as long as this looks, since Broadway takes a tenth of a second to put one on screen, for every event
static GBytes *
test_draw(TestVideo *test)
{
  g_autoptr(GBytes) pixels = g_bytes_new_take(g_malloc0(64 * 36 * 4), 64 * 36 * 4);
  g_autoptr(GdkTexture) frame = gdk_memory_texture_new(64, 36, GDK_MEMORY_DEFAULT, pixels, 64 * 4);
  GtkSnapshot *snapshot = gtk_snapshot_new();
  g_autoptr(GskRenderNode) node = NULL;

  //what is on the video, and not what the pointer would add to it, which goes by where that happens to be
  waytator_video_view_set_nib(test->view, NULL, FALSE, NULL);
  waytator_video_view_set_texture(test->view, frame, 0);
  GTK_WIDGET_GET_CLASS(test->view)->snapshot(GTK_WIDGET(test->view), snapshot);
  waytator_video_view_set_texture(test->view, NULL, 0);
  node = gtk_snapshot_free_to_node(snapshot);
  g_assert_nonnull(node);
  return gsk_render_node_serialize(node);
}

//what the view shows. a thread of its own draws the objects, so it is asked until nothing changes any more
static GBytes *
test_get_picture(TestVideo *test)
{
  GBytes *picture = test_draw(test);

  for (int same = 0; same < 3; same++) {
    GBytes *next;

    g_usleep(10000);
    while (g_main_context_iteration(NULL, FALSE))
      continue;
    next = test_draw(test);
    if (!g_bytes_equal(next, picture))
      same = -1;
    g_bytes_unref(picture);
    picture = next;
  }
  return picture;
}

static GdkCursor *
test_cursor(TestVideo *test)
{
  return gtk_widget_get_cursor(GTK_WIDGET(test->view));
}

static const char *
test_cursor_name(TestVideo *test)
{
  return test_cursor(test) != NULL ? gdk_cursor_get_name(test_cursor(test)) : "default";
}

//--- drawing

//every tool leaves one object where the pointer went, in the options' style, however the picture lies, and one undo takes
//it away
static void
test_draws_with_every_tool(void)
{
  static const WaytatorTool tools[] = {
    WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_MARKER, WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_CIRCLE,
    WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_ARROW, WAYTATOR_TOOL_BLUR,
  };
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    const WaytatorTool tool = tools[way % G_N_ELEMENTS(tools)];
    const WaytatorStroke *stroke;

    test_undo_all(test);
    test_lay(test, way);
    test_set_tool(test, tool);
    test_drag(test, 300, 200, 340, 250);

    g_assert_cmpuint(test_n_objects(test), ==, 1);
    stroke = test_stroke(test, 0);
    g_assert_cmpint(stroke->tool, ==, tool);
    g_assert_cmpfloat(stroke->width, ==, 20.0);
    g_assert_cmpfloat(stroke->g, ==, 0.5);
    g_assert_cmpint(stroke->blur_type, ==, tool == WAYTATOR_TOOL_BLUR ? 1 : 0);
    g_assert_cmpuint(stroke->points->len, ==, waytator_tool_is_shape(tool) ? 2 : 3);
    test_assert_point(test, 0, 0, 300, 200);
    test_assert_point(test, 0, stroke->points->len - 1, 340, 250);
    g_assert_cmpint(test_object(test, 0)->start, ==, 2 * TEST_SECOND);
    g_assert_cmpint(test_object(test, 0)->end, ==, (tool == WAYTATOR_TOOL_BLUR ? 10 : 5) * TEST_SECOND);
    test_assert_selected(test, 1, test_object(test, 0)->id);

    g_assert_true(waytator_video_edit_undo(test->edit));
    g_assert_cmpuint(test_n_objects(test), ==, 0);
    test_assert_selected(test, 0);
  }
}

//a size looks the same on every video, so it takes more pixels of a bigger one
static void
test_size_goes_by_the_video(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(1);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  WaytatorVideoAnnotateStyle style;

  frames->duration = 10 * TEST_SECOND;
  frames->rate_num = 10;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, 2 * TEST_WIDTH, 2 * TEST_HEIGHT, FALSE);
  waytator_video_annotate_set_edit(test->annotate, NULL);
  waytator_video_view_set_edit(test->view, edit);
  waytator_video_annotate_set_edit(test->annotate, edit);
  g_set_object(&test->edit, edit);

  test_set_tool(test, WAYTATOR_TOOL_LINE);
  test_drag(test, 300, 200, 340, 250);
  g_assert_cmpfloat(test_stroke(test, 0)->width, ==, 40.0);
  g_assert_true(waytator_video_annotate_get_selected_style(test->annotate, &style));
  g_assert_cmpfloat(style.size, ==, 20.0);
}

//a click leaves no shape too small to see, and lets go of what is selected. a pen's dot is a dot
static void
test_a_click_is_no_shape(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  test_set_tool(test, WAYTATOR_TOOL_RECTANGLE);
  test_drag(test, 100, 200, 160, 250);
  test_assert_selected(test, 1, test_object(test, 0)->id);
  test_press_and_release(test, 400, 200);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_assert_selected(test, 0);

  //out and back again comes to the same
  test_press(test, 400, 200);
  test_move(test, 450, 220);
  test_move(test, 401, 200);
  test_release(test);
  g_assert_cmpuint(test_n_objects(test), ==, 1);

  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_press_and_release(test, 400, 200);
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  test_assert_point(test, 1, 0, 400, 200);
}

//nothing is drawn outside the picture, and a drag out of it stops at its edge
static void
test_drawing_stays_on_the_picture(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const WaytatorVideoPlace place = test_place(test);

  g_assert_cmpfloat(place.y, >, 20.0);
  test_set_tool(test, WAYTATOR_TOOL_LINE);
  test_drag(test, 200, 10, 200, 200);
  g_assert_cmpuint(test_n_objects(test), ==, 0);
  g_assert_cmpint(test->n_pauses, ==, 0);

  test_drag(test, 200, 200, 230, 10);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_assert_point(test, 0, 1, 230, place.y);
}

//the snap key keeps a line to every 45 degrees and a box as wide as it is tall, on screen too
static void
test_snap_key(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const WaytatorPoint *points;

  test->state = GDK_SHIFT_MASK;
  test_set_tool(test, WAYTATOR_TOOL_LINE);
  test_drag(test, 300, 200, 400, 208);
  points = (const WaytatorPoint *) test_stroke(test, 0)->points->data;
  g_assert_cmpfloat_with_epsilon(points[0].y, points[1].y, 0.001);

  test_set_tool(test, WAYTATOR_TOOL_RECTANGLE);
  test_drag(test, 300, 200, 360, 220);
  points = (const WaytatorPoint *) test_stroke(test, 1)->points->data;
  g_assert_cmpfloat_with_epsilon(points[1].x - points[0].x, points[1].y - points[0].y, 0.001);
  test->state = 0;
}

//an arrow can start inside the box of the last one, but not on it or on its handles
static void
test_the_second_arrow_leaves_the_first(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  test_set_tool(test, WAYTATOR_TOOL_ARROW);
  test_drag(test, 200, 150, 400, 300);
  test_drag(test, 230, 280, 260, 290);
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  test_assert_point(test, 0, 0, 200, 150);

  //the second one is selected now: its middle moves it and its end pulls it
  test_drag(test, 245, 285, 255, 275);
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  test_assert_point(test, 1, 0, 240, 270);
  test_assert_point(test, 1, 1, 270, 280);
  test_drag(test, 270, 280, 300, 250);
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  test_assert_point(test, 1, 0, 240, 270);
  test_assert_point(test, 1, 1, 300, 250);

  //the first one isn't, so a press on it draws
  test_drag(test, 300, 225, 330, 180);
  g_assert_cmpuint(test_n_objects(test), ==, 3);
}

//handwriting crosses itself, so a pen draws wherever it is put down, the last stroke and its handles included
static void
test_a_pen_always_draws(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  double x;
  double y;

  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_drag(test, 200, 200, 300, 200);
  test_drag(test, 250, 200, 250, 260);
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  test_get_handle(test, 1, WAYTATOR_HANDLE_ROTATE, &x, &y);
  test_drag(test, (int) x, (int) y, 260, 150);
  g_assert_cmpuint(test_n_objects(test), ==, 3);
}

//--- the pen and the finger

static void
test_pen_pressure(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const WaytatorStroke *stroke;

  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_pen = 0.25;
  test_press(test, 200, 200);
  test_pen = 0.75;
  test_move(test, 300, 200);
  //the tip has left the tablet by the time its release comes, a little further on
  test_pen = 0.0;
  test_release(test);
  stroke = test_stroke(test, 0);
  g_assert_true(stroke->pressure);
  g_assert_cmpuint(stroke->points->len, ==, 2);
  g_assert_cmpfloat(g_array_index(stroke->points, WaytatorPoint, 0).pressure, ==, 0.25);
  g_assert_cmpfloat(g_array_index(stroke->points, WaytatorPoint, 1).pressure, ==, 0.75);

  //a highlighter is as wide as it was set to, and so is a pen when pressure is turned off
  test_pen = 0.25;
  test_set_tool(test, WAYTATOR_TOOL_MARKER);
  test_drag(test, 200, 250, 300, 250);
  g_assert_false(test_stroke(test, 1)->pressure);
  waytator_video_annotate_set_input(test->annotate, GDK_SHIFT_MASK, FALSE);
  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_drag(test, 200, 270, 300, 270);
  g_assert_false(test_stroke(test, 2)->pressure);

  //turned round it is an eraser, which nobody means to draw with
  test_pen_end = GDK_DEVICE_TOOL_TYPE_ERASER;
  test_drag(test, 200, 290, 300, 290);
  g_assert_cmpuint(test_n_objects(test), ==, 3);
  test_pen_end = GDK_DEVICE_TOOL_TYPE_PEN;
}

static void
test_a_finger_draws(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_finger(test, 1, 0, 200, 200);
  test_finger(test, 1, 1, 250, 220);
  g_assert_true(waytator_video_annotate_is_busy(test->annotate));
  test_finger(test, 1, 1, 300, 200);
  test_finger(test, 1, 2, 300, 200);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpuint(test_stroke(test, 0)->points->len, ==, 3);
  test_assert_point(test, 0, 2, 300, 200);

  //and it reaches further for a handle than a pointer does
  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  waytator_video_edit_undo(test->edit);
  test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
  test_finger(test, 1, 0, 315, 200);
  test_finger(test, 1, 1, 315, 250);
  test_finger(test, 1, 2, 315, 250);
  test_assert_point(test, 0, 0, 200, 200);
  test_assert_point(test, 0, 1, 300, 250);
}

//a second finger calls off what the first one draws, and nothing is drawn until both are up again
static void
test_two_fingers_draw_nothing(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_finger(test, 1, 0, 200, 200);
  test_finger(test, 1, 1, 250, 220);
  test_finger(test, 2, 0, 400, 200);
  g_assert_false(waytator_video_annotate_is_busy(test->annotate));
  test_finger(test, 1, 1, 260, 230);
  test_finger(test, 2, 1, 420, 230);
  g_assert_false(waytator_video_annotate_is_busy(test->annotate));
  test_finger(test, 1, 2, 260, 230);
  test_finger(test, 3, 0, 100, 200);
  test_finger(test, 3, 1, 150, 200);
  test_finger(test, 3, 2, 150, 200);
  test_finger(test, 2, 2, 420, 230);
  g_assert_cmpuint(test_n_objects(test), ==, 0);
  g_assert_false(waytator_video_edit_can_undo(test->edit));

  test_finger(test, 1, 0, 200, 200);
  test_finger(test, 1, 1, 250, 220);
  test_finger(test, 1, 2, 250, 220);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
}

//a palm that rests on the tablet draws nothing while the pen is about, one that drew before the pen came is called off,
//and either way the pen can draw at once
static void
test_palm_rejection(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  WaytatorPalmRejection palm;

  waytator_palm_rejection_init(&palm);
  waytator_video_annotate_set_palm_rejection(test->annotate, &palm);
  test_set_tool(test, WAYTATOR_TOOL_BRUSH);

  test_finger(test, 1, 0, 200, 200);
  test_finger(test, 1, 1, 250, 220);
  g_assert_true(waytator_video_annotate_is_busy(test->annotate));
  g_assert_true(waytator_palm_rejection_pen_in(&palm, g_get_monotonic_time()));
  waytator_video_annotate_call_off_touches(test->annotate);
  g_assert_false(waytator_video_annotate_is_busy(test->annotate));
  test_finger(test, 1, 1, 260, 230);

  test_pen = 0.5;
  test_drag(test, 300, 200, 350, 250);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_finger(test, 1, 2, 260, 230);

  //down while the pen draws
  test_press(test, 400, 200);
  test_finger(test, 4, 0, 200, 200);
  test_finger(test, 4, 1, 250, 220);
  test_move(test, 450, 250);
  test_release(test);
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  test_assert_point(test, 1, 0, 400, 200);
  test_assert_point(test, 1, 1, 450, 250);
  test_finger(test, 4, 2, 250, 220);
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&palm), ==, 0);

  //a pen that comes near leaves the mouse alone
  waytator_palm_rejection_pen_out(&palm, 0);
  test_pen = -1.0;
  test_press(test, 100, 200);
  test_move(test, 150, 250);
  waytator_video_annotate_call_off_touches(test->annotate);
  test_release(test);
  g_assert_cmpuint(test_n_objects(test), ==, 3);

  //turned off with a finger down, whose end never comes by
  test_finger(test, 5, 0, 200, 200);
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&palm), ==, 1);
  waytator_video_annotate_set_active(test->annotate, FALSE);
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&palm), ==, 0);
  waytator_video_annotate_set_palm_rejection(test->annotate, NULL);
  waytator_palm_rejection_clear(&palm);
}

//--- selecting

static void
test_select_takes_the_topmost(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint below = test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  const guint above = test_add_showing(test, WAYTATOR_TOOL_LINE, 250, 150, 250, 250);
  const guint blur = test_add_showing(test, WAYTATOR_TOOL_BLUR, 180, 130, 320, 270);
  const guint later = test_add(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200, 6 * TEST_SECOND, 9 * TEST_SECOND);

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_press_and_release(test, 250, 200);
  test_assert_selected(test, 1, above);
  test_press_and_release(test, 210, 200);
  test_assert_selected(test, 1, below);
  //beneath both of them, though it was added last
  test_press_and_release(test, 200, 240);
  test_assert_selected(test, 1, blur);
  test_press_and_release(test, 500, 200);
  test_assert_selected(test, 0);

  test_seek(test, 7 * TEST_SECOND, FALSE);
  test_press_and_release(test, 250, 200);
  test_assert_selected(test, 1, later);
  g_assert_false(waytator_video_edit_can_redo(test->edit));
  g_assert_cmpuint(test_n_objects(test), ==, 4);
}

//a click on one of several that are selected leaves just that one, while pulling it takes them all along. the strokes of
//a word are one thing here too
static void
test_a_click_picks_one_of_several(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint line = test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 300, 300, 300);
  guint ids[] = { line, 0, 0 };

  ids[1] = test_add(test, WAYTATOR_TOOL_BRUSH, 280, 150, 280, 180, TEST_SECOND, 5 * TEST_SECOND);
  ids[2] = test_add(test, WAYTATOR_TOOL_BRUSH, 300, 150, 300, 180, TEST_SECOND, 5 * TEST_SECOND);
  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  waytator_video_annotate_set_selected(test->annotate, ids, G_N_ELEMENTS(ids));
  test_drag(test, 250, 300, 250, 320);
  test_assert_selected(test, 3, ids[0], ids[1], ids[2]);
  test_assert_point(test, 1, 0, 280, 170);

  test_press_and_release(test, 250, 320);
  test_assert_selected(test, 1, line);
  waytator_video_annotate_set_selected(test->annotate, ids, G_N_ELEMENTS(ids));
  test_press_and_release(test, 280, 190);
  test_assert_selected(test, 2, ids[1], ids[2]);
}

//a word written by hand moves as one, in one step to undo, and keeps its shape
static void
test_a_word_moves_as_one(void)
{
  for (int way = 0; way < 16; way += 5) {
    g_autoptr(TestVideo) test = test_video_new();
    guint ids[3];

    test_lay(test, way);
    for (guint i = 0; i < G_N_ELEMENTS(ids); i++)
      ids[i] = test_add_showing(test, WAYTATOR_TOOL_BRUSH, 280 + i * 20, 150, 280 + i * 20, 180);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    test_drag(test, 300, 165, 330, 285);
    test_assert_selected(test, 3, ids[0], ids[1], ids[2]);
    for (guint i = 0; i < G_N_ELEMENTS(ids); i++) {
      test_assert_point(test, i, 0, 310 + i * 20, 270);
      test_assert_point(test, i, 1, 310 + i * 20, 300);
    }

    //between two of its strokes it is still held
    test_drag(test, 340, 285, 350, 225 + 40);
    test_assert_point(test, 0, 0, 320, 250);
    g_assert_true(waytator_video_edit_undo(test->edit));
    g_assert_true(waytator_video_edit_undo(test->edit));
    test_assert_point(test, 2, 0, 320, 150);
    g_assert_cmpuint(test_n_objects(test), ==, 3);
  }
}

//a corner follows the pointer and the one across from it stays, however the picture lies
static void
test_resizes(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    static const WaytatorTool tools[] = { WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_BLUR, WAYTATOR_TOOL_CIRCLE };
    double x;
    double y;
    double still_x;
    double still_y;
    double at_x;
    double at_y;

    test_undo_all(test);
    test_lay(test, way);
    test_add_showing(test, tools[way % 3], 280, 180, 360, 260);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
    test_get_handle(test, 0, WAYTATOR_HANDLE_BOTTOM_RIGHT, &x, &y);
    test_get_handle(test, 0, WAYTATOR_HANDLE_TOP_LEFT, &still_x, &still_y);
    //out from the middle, so it stays a box and doesn't turn inside out
    test_drag(test, (int) x, (int) y, (int) x + (x > 320 ? 15 : -15), (int) y + (y > 220 ? 25 : -25));
    test_get_handle(test, 0, WAYTATOR_HANDLE_BOTTOM_RIGHT, &at_x, &at_y);
    g_assert_cmpfloat_with_epsilon(at_x, x + (x > 320 ? 15 : -15), 0.01);
    g_assert_cmpfloat_with_epsilon(at_y, y + (y > 220 ? 25 : -25), 0.01);
    test_get_handle(test, 0, WAYTATOR_HANDLE_TOP_LEFT, &at_x, &at_y);
    g_assert_cmpfloat_with_epsilon(at_x, still_x, 0.01);
    g_assert_cmpfloat_with_epsilon(at_y, still_y, 0.01);
  }
}

//the knob goes where the pointer pulls it round to, mirrored or not
static void
test_turns(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    double x;
    double y;

    test_undo_all(test);
    test_lay(test, way);
    test_add_showing(test, WAYTATOR_TOOL_RECTANGLE, 290, 200, 350, 240);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
    test_get_handle(test, 0, WAYTATOR_HANDLE_ROTATE, &x, &y);
    //the opposite side of the middle at 320, 220 and then a quarter back, by a way that isn't half of a turn
    test_press(test, (int) lround(x), (int) lround(y));
    test_move(test, (int) lround(320 - (y - 220)), (int) lround(220 + (x - 320)));
    test_release(test);
    {
      double at_x;
      double at_y;

      test_get_handle(test, 0, WAYTATOR_HANDLE_ROTATE, &at_x, &at_y);
      g_assert_cmpfloat_with_epsilon(at_x, 320 - (y - 220), 1.5);
      g_assert_cmpfloat_with_epsilon(at_y, 220 + (x - 320), 1.5);
    }
  }
}

//a move stops where the object's middle is in the middle of the picture, and only there, unless the snap key is held
static void
test_a_move_catches_the_middle(void)
{
  for (int way = 0; way < 16; way += 3) {
    g_autoptr(TestVideo) test = test_video_new();
    WaytatorVideoPlace place;
    int middle_x;
    int middle_y;

    test_lay(test, way);
    place = test_place(test);
    middle_x = (int) lround(place.x + place.width / 2.0);
    middle_y = (int) lround(place.y + place.height / 2.0);
    test_add_showing(test, WAYTATOR_TOOL_LINE, middle_x - 60, middle_y - 50, middle_x - 20, middle_y - 50);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);

    //4 units short of it across, 20 down
    test_drag(test, middle_x - 40, middle_y - 50, middle_x - 4, middle_y - 20);
    test_assert_point(test, 0, 0, place.x + place.width / 2.0 - 20, middle_y - 20);
    //and past both
    test_drag(test, middle_x, middle_y - 20, middle_x + 3, middle_y + 5);
    test_assert_point(test, 0, 0, place.x + place.width / 2.0 - 20, place.y + place.height / 2.0);

    test->state = GDK_SHIFT_MASK;
    test_drag(test, middle_x, middle_y, middle_x + 5, middle_y + 4);
    test->state = 0;
    test_assert_shown_at(test,
                         g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x,
                         g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).y,
                         place.x + place.width / 2.0 - 15,
                         place.y + place.height / 2.0 + 4,
                         0.01);
  }
}

static gboolean
test_shows_guides(TestVideo *test)
{
  g_autoptr(GBytes) before = test_get_picture(test);
  g_autoptr(GBytes) after = NULL;

  waytator_video_view_set_guides(test->view, FALSE, FALSE);
  after = test_get_picture(test);
  return !g_bytes_equal(before, after);
}

//the picture is the same just before and just after letting go, and the lines through the middle go with the drag
static void
test_letting_go_shows_no_difference(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const WaytatorVideoPlace place = test_place(test);
  const int middle_x = (int) lround(place.x + place.width / 2.0);
  g_autoptr(GBytes) held = NULL;
  g_autoptr(GBytes) let_go = NULL;
  double x;
  double y;

  test_add_showing(test, WAYTATOR_TOOL_RECTANGLE, 200, 200, 300, 240);
  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_press(test, 250, 200);
  test_move(test, 270, 260);
  held = test_get_picture(test);
  test_release(test);
  let_go = test_get_picture(test);
  g_assert_true(g_bytes_equal(held, let_go));
  g_clear_pointer(&held, g_bytes_unref);
  g_clear_pointer(&let_go, g_bytes_unref);

  test_get_handle(test, 0, WAYTATOR_HANDLE_BOTTOM_RIGHT, &x, &y);
  test_press(test, (int) x, (int) y);
  test_move(test, (int) x + 30, (int) y + 20);
  held = test_get_picture(test);
  test_release(test);
  let_go = test_get_picture(test);
  g_assert_true(g_bytes_equal(held, let_go));

  g_assert_false(test_shows_guides(test));
  test_undo_all(test);
  test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  test_press(test, 250, 200);
  test_move(test, middle_x + 2, 200);
  g_assert_true(test_shows_guides(test));
  test_move(test, middle_x + 3, 200);
  test->state |= GDK_SHIFT_MASK;
  test_move(test, middle_x + 2, 200);
  g_assert_false(test_shows_guides(test));
  test->state &= ~GDK_SHIFT_MASK;
  test_move(test, middle_x + 1, 200);
  test_release(test);
  g_assert_false(test_shows_guides(test));

  test_press(test, middle_x, 200);
  test_move(test, middle_x + 2, 230);
  waytator_video_annotate_cancel(test->annotate);
  test_release(test);
  g_assert_false(test_shows_guides(test));
}

//a line follows the pen, and doesn't wait for it to be lifted
static void
test_a_line_follows_the_pen(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  g_autoptr(GBytes) before = NULL;
  g_autoptr(GBytes) after = NULL;

  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_press(test, 200, 200);
  test_move(test, 250, 220);
  before = test_get_picture(test);
  test_move(test, 300, 200);
  after = test_get_picture(test);
  g_assert_false(g_bytes_equal(before, after));
  test_release(test);
}

//what the rail selects is moved with the rest, and an object that isn't showing can't be pressed
static void
test_selection_from_the_rail(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint now = test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  const guint later = test_add(test, WAYTATOR_TOOL_LINE, 200, 280, 300, 280, 6 * TEST_SECOND, 9 * TEST_SECOND);
  const guint ids[] = { later, 999, now, later };
  const guint turned[] = { now, later };
  WaytatorSelectArea area;

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  waytator_video_annotate_set_selected(test->annotate, ids, G_N_ELEMENTS(ids));
  test_assert_selected(test, 2, now, later);
  g_assert_cmpint(test->n_selections, ==, 1);
  waytator_video_annotate_set_selected(test->annotate, turned, G_N_ELEMENTS(turned));
  g_assert_cmpint(test->n_selections, ==, 1);

  test_drag(test, 250, 200, 260, 170);
  test_assert_point(test, 0, 0, 210, 170);
  test_assert_point(test, 1, 0, 210, 250);

  waytator_video_annotate_set_selected(test->annotate, &later, 1);
  g_assert_false(waytator_video_annotate_get_selection_area(test->annotate, &area));
  test_press_and_release(test, 260, 250);
  test_assert_selected(test, 0);

  //one that goes from the edit goes from the selection, and the rest stays
  waytator_video_annotate_set_selected(test->annotate, ids, G_N_ELEMENTS(ids));
  test->n_selections = 0;
  g_assert_true(waytator_video_edit_remove_objects(test->edit, &later, 1));
  g_assert_cmpint(test->n_selections, ==, 1);
  test_assert_selected(test, 1, now);
}

//what was just drawn is selected until the playhead moves on, what was chosen stays
static void
test_just_drawn_is_let_go_of(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  guint id;

  test_set_tool(test, WAYTATOR_TOOL_ARROW);
  test_drag(test, 200, 150, 400, 300);
  id = test_object(test, 0)->id;
  test_assert_selected(test, 1, id);
  //the same step still
  test_seek(test, 2 * TEST_SECOND + 40000, FALSE);
  test_assert_selected(test, 1, id);
  //putting it right doesn't make it any less just drawn
  test_drag(test, 400, 300, 400, 280);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_seek(test, 2 * TEST_SECOND + 100000, FALSE);
  test_assert_selected(test, 0);

  test_drag(test, 100, 150, 100, 300);
  test_assert_selected(test, 1, test_object(test, 1)->id);
  test_seek(test, 2 * TEST_SECOND + 100000, TRUE);
  test_assert_selected(test, 0);
  test_seek(test, 2 * TEST_SECOND, FALSE);

  waytator_video_annotate_set_selected(test->annotate, &id, 1);
  test_seek(test, 8 * TEST_SECOND, FALSE);
  test_assert_selected(test, 1, id);
  test_seek(test, 3 * TEST_SECOND, TRUE);
  test_assert_selected(test, 1, id);
  test_seek(test, 2 * TEST_SECOND, FALSE);

  //drawn, and then chosen by a click on its chip, which gives the selection it already has
  test_drag(test, 500, 150, 500, 300);
  id = test_object(test, 2)->id;
  waytator_video_annotate_set_selected(test->annotate, &id, 1);
  test_seek(test, 8 * TEST_SECOND, FALSE);
  test_assert_selected(test, 1, id);
}

//the next stroke of a word may start anywhere, so nothing is put around the one before it. Select does show what it has
static void
test_handwriting_stays_clear(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  static const WaytatorTool tools[] = { WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_MARKER };

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++) {
    WaytatorSelectArea area;
    g_autoptr(GBytes) drawn = NULL;
    g_autoptr(GBytes) chosen = NULL;
    g_autoptr(GBytes) alone = NULL;

    test_set_tool(test, tools[i]);
    test_drag(test, 200, 150, 400, 300);
    test_assert_selected(test, 1, test_object(test, 0)->id);
    g_assert_false(waytator_video_annotate_get_selection_area(test->annotate, &area));
    drawn = test_get_picture(test);

    test->n_areas = 0;
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    test_assert_selected(test, 1, test_object(test, 0)->id);
    g_assert_true(waytator_video_annotate_get_selection_area(test->annotate, &area));
    g_assert_cmpint(test->n_areas, ==, 1);
    chosen = test_get_picture(test);
    waytator_video_annotate_set_selected(test->annotate, NULL, 0);
    alone = test_get_picture(test);
    g_assert_true(g_bytes_equal(drawn, alone));
    g_assert_false(g_bytes_equal(chosen, alone));
    test_undo_all(test);
  }
}

//playback stops first, and what is there once it has stopped is what the press is on
static void
test_a_press_pauses(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint later = test_add(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200, 4 * TEST_SECOND, 9 * TEST_SECOND);

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_seek(test, 3 * TEST_SECOND, TRUE);
  test->pause_at = 5 * TEST_SECOND;
  test_press(test, 250, 200);
  g_assert_cmpint(test->n_pauses, ==, 1);
  test_assert_selected(test, 1, later);
  test_release(test);

  test_set_tool(test, WAYTATOR_TOOL_LINE);
  test_drag(test, 200, 300, 300, 300);
  g_assert_cmpint(test->n_pauses, ==, 2);
  g_assert_cmpint(test_object(test, 1)->start, ==, 5 * TEST_SECOND);
}

//--- changing what is selected

//right is right on screen, however the picture lies, and a run of nudges is one step to undo
static void
test_nudges(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  g_assert_false(waytator_video_annotate_nudge(test->annotate, 1, 0));
  for (int way = 0; way < 16; way++) {
    const WaytatorPoint *point;
    WaytatorVideoPlace place;
    double x = 300;
    double y = 200;

    test_undo_all(test);
    test_lay(test, way);
    place = test_place(test);
    test_add_showing(test, WAYTATOR_TOOL_LINE, 300, 200, 340, 200);
    waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
    for (int i = 0; i < 6; i++)
      g_assert_true(waytator_video_annotate_nudge(test->annotate, 1, -10));

    x += 6 * waytator_video_place_get_scale(&place);
    y -= 60 * waytator_video_place_get_scale(&place);
    test_assert_point(test, 0, 0, x, y);
    waytator_video_place_point_to_source(&place, &x, &y);
    point = &g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0);
    g_assert_cmpfloat_with_epsilon(point->x, x, 0.001);

    waytator_video_annotate_settle(test->annotate);
    g_assert_true(waytator_video_annotate_nudge(test->annotate, 10, 0));
    waytator_video_annotate_settle(test->annotate);
    g_assert_true(waytator_video_edit_undo(test->edit));
    waytator_video_place_point_to_target(&place, &x, &y);
    test_assert_point(test, 0, 0, x, y);
    g_assert_true(waytator_video_edit_undo(test->edit));
    test_assert_point(test, 0, 0, 300, 200);
    g_assert_cmpuint(test_n_objects(test), ==, 1);
  }
}

static gboolean
test_quit(gpointer user_data)
{
  g_main_loop_quit(user_data);
  return G_SOURCE_REMOVE;
}

//a moment without any ends the run too, and there and back leaves nothing to undo
static void
test_nudges_settle_by_themselves(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);

  test_add_showing(test, WAYTATOR_TOOL_LINE, 300, 200, 340, 200);
  waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
  waytator_video_annotate_nudge(test->annotate, 10, 0);
  g_timeout_add(1200, test_quit, loop);
  g_main_loop_run(loop);
  waytator_video_annotate_nudge(test->annotate, 0, 30);
  waytator_video_annotate_settle(test->annotate);
  waytator_video_annotate_nudge(test->annotate, 10, 0);
  waytator_video_annotate_nudge(test->annotate, 0, 10);
  waytator_video_annotate_nudge(test->annotate, -10, 0);
  waytator_video_annotate_nudge(test->annotate, 0, -10);
  waytator_video_annotate_settle(test->annotate);
  test_assert_selected(test, 1, test_object(test, 0)->id);

  //the second one, the first one, then the object itself
  g_assert_true(waytator_video_edit_undo(test->edit));
  test_assert_point(test, 0, 0, 300 + 10 / 3.0, 200);
  g_assert_true(waytator_video_edit_undo(test->edit));
  test_assert_point(test, 0, 0, 300, 200);
  g_assert_true(waytator_video_edit_undo(test->edit));
  g_assert_false(waytator_video_edit_can_undo(test->edit));

  //an undo in the middle of a run takes all of it back and lets go of the group, so what follows is by itself again
  waytator_video_edit_redo(test->edit);
  waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
  waytator_video_annotate_nudge(test->annotate, 10, 0);
  waytator_video_annotate_nudge(test->annotate, 10, 0);
  g_assert_true(waytator_video_edit_undo(test->edit));
  test_assert_point(test, 0, 0, 300, 200);
  test_add_showing(test, WAYTATOR_TOOL_LINE, 300, 250, 340, 250);
  test_add_showing(test, WAYTATOR_TOOL_LINE, 300, 280, 340, 280);
  g_assert_true(waytator_video_edit_undo(test->edit));
  g_assert_cmpuint(test_n_objects(test), ==, 2);

  //and something else selected begins another run
  waytator_video_annotate_nudge(test->annotate, 30, 0);
  waytator_video_annotate_set_selected(test->annotate, &test_object(test, 1)->id, 1);
  waytator_video_annotate_nudge(test->annotate, 30, 0);
  waytator_video_annotate_settle(test->annotate);
  g_assert_true(waytator_video_edit_undo(test->edit));
  test_assert_point(test, 0, 0, 310, 200);
  test_assert_point(test, 1, 0, 300, 250);
}

//each field goes only to what has it, and a size only to what the values are for
static void
test_restyles(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint ids[] = {
    test_add_showing(test, WAYTATOR_TOOL_RECTANGLE, 200, 150, 260, 200),
    test_add_showing(test, WAYTATOR_TOOL_LINE, 300, 150, 360, 200),
    test_add_showing(test, WAYTATOR_TOOL_BLUR, 400, 150, 460, 200),
  };
  const WaytatorVideoAnnotateStyle values = {
    .tool = WAYTATOR_TOOL_LINE,
    .size = 33.0,
    .color = { 0.0f, 1.0f, 0.0f, 0.5f },
    .fill_color = { 0.0f, 0.0f, 1.0f, 0.75f },
    .blur_type = 1,
  };
  WaytatorVideoAnnotateStyle style;

  g_assert_false(waytator_video_annotate_get_selected_style(test->annotate, &style));
  g_assert_false(waytator_video_annotate_restyle(test->annotate, &values, WAYTATOR_VIDEO_ANNOTATE_FIELD_COLOR));
  waytator_video_annotate_set_selected(test->annotate, ids, 3);
  //from the bottom row up: the blur beneath what was there, and the line above the rectangle
  g_assert_true(waytator_video_annotate_get_selected_style(test->annotate, &style));
  g_assert_cmpint(style.tool, ==, WAYTATOR_TOOL_LINE);

  g_assert_true(waytator_video_annotate_restyle(test->annotate, &values, WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE));
  g_assert_cmpfloat(test_stroke(test, 1)->width, ==, 20.0);
  g_assert_cmpfloat(test_stroke(test, 2)->width, ==, 33.0);
  g_assert_cmpfloat(test_stroke(test, 2)->r, ==, 1.0);
  g_assert_cmpfloat(test_stroke(test, 0)->width, ==, 20.0);
  g_assert_false(waytator_video_annotate_restyle(test->annotate, &values, WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE));

  g_assert_true(waytator_video_annotate_restyle(test->annotate, &values, WAYTATOR_VIDEO_ANNOTATE_FIELD_COLOR));
  g_assert_cmpfloat(test_stroke(test, 1)->g, ==, 1.0);
  g_assert_cmpfloat(test_stroke(test, 2)->a, ==, 0.5);
  g_assert_cmpfloat(test_stroke(test, 0)->g, ==, 0.0);
  g_assert_true(waytator_video_annotate_restyle(test->annotate, &values, WAYTATOR_VIDEO_ANNOTATE_FIELD_FILL_COLOR));
  g_assert_cmpfloat(test_stroke(test, 1)->fill_a, ==, 0.75);
  g_assert_cmpfloat(test_stroke(test, 2)->fill_a, ==, 0.0);
  g_assert_true(waytator_video_annotate_restyle(test->annotate, &values, WAYTATOR_VIDEO_ANNOTATE_FIELD_BLUR_TYPE));
  g_assert_cmpint(test_stroke(test, 0)->blur_type, ==, 1);
  g_assert_cmpint(test_stroke(test, 1)->blur_type, ==, 0);

  waytator_video_annotate_set_selected(test->annotate, &ids[1], 1);
  g_assert_true(waytator_video_annotate_get_selected_style(test->annotate, &style));
  g_assert_cmpfloat(style.size, ==, 33.0);
  g_assert_cmpfloat(style.color.alpha, ==, 0.5);
  test_assert_selected(test, 1, ids[1]);
}

//a slider's drag, the way the options do it
static void
test_a_slider_is_one_step(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  WaytatorVideoAnnotateStyle style;

  test_add_showing(test, WAYTATOR_TOOL_LINE, 300, 150, 360, 200);
  waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
  waytator_video_annotate_nudge(test->annotate, 10, 0);
  waytator_video_annotate_get_selected_style(test->annotate, &style);

  waytator_video_annotate_settle(test->annotate);
  waytator_video_edit_begin_group(test->edit);
  for (int i = 0; i < 20; i++) {
    style.size += 1.0;
    g_assert_true(waytator_video_annotate_restyle(test->annotate, &style, WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE));
  }
  waytator_video_edit_end_group(test->edit);
  g_assert_cmpfloat(test_stroke(test, 0)->width, ==, 40.0);
  g_assert_true(waytator_video_edit_undo(test->edit));
  g_assert_cmpfloat(test_stroke(test, 0)->width, ==, 20.0);
  //the nudge from before it is still there
  g_assert_true(waytator_video_edit_undo(test->edit));
  test_assert_point(test, 0, 0, 300, 150);
}

static void
test_deletes_and_duplicates(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint ids[] = {
    test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200),
    test_add_showing(test, WAYTATOR_TOOL_ARROW, 200, 250, 300, 250),
  };
  guint copy;

  g_assert_false(waytator_video_annotate_delete(test->annotate));
  g_assert_false(waytator_video_annotate_duplicate(test->annotate));

  waytator_video_annotate_set_selected(test->annotate, ids, 2);
  g_assert_true(waytator_video_annotate_duplicate(test->annotate));
  g_assert_cmpuint(test_n_objects(test), ==, 4);
  test_assert_selected(test, 2, test_object(test, 1)->id, test_object(test, 3)->id);
  g_assert_cmpint(test_object(test, 1)->start, ==, 5 * TEST_SECOND);
  g_assert_cmpint(test->sought, ==, 5 * TEST_SECOND);

  test->n_selections = 0;
  g_assert_true(waytator_video_annotate_delete(test->annotate));
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  test_assert_selected(test, 0);
  g_assert_cmpint(test->n_selections, ==, 1);
  g_assert_true(waytator_video_edit_undo(test->edit));
  g_assert_cmpuint(test_n_objects(test), ==, 4);

  //the copy of something just drawn is let go of like it, but not for the jump to it
  test_seek(test, 0, FALSE);
  test_set_tool(test, WAYTATOR_TOOL_LINE);
  test_drag(test, 400, 200, 500, 200);
  g_assert_true(waytator_video_annotate_duplicate(test->annotate));
  copy = test_object(test, 5)->id;
  test_assert_selected(test, 1, copy);
  g_assert_cmpint(test->sought, ==, 3 * TEST_SECOND);
  test_seek(test, 4 * TEST_SECOND, FALSE);
  test_assert_selected(test, 0);
}

//--- a text and keys

//the text tool with a fill, which is a plate under the words
static void
test_set_plate(TestVideo *test)
{
  const WaytatorVideoAnnotateStyle style = {
    .tool = WAYTATOR_TOOL_TEXT,
    .size = 48.0,
    .color = { 1.0f, 1.0f, 1.0f, 1.0f },
    .fill_color = { 0.0f, 0.0f, 0.0f, 0.8f },
  };

  waytator_video_annotate_set_style(test->annotate, &style);
}

//a new text is upright and starts where it was clicked, however the picture lies and however long it gets, on a plate
//as well as without
static void
test_writes_a_text(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 32; way++) {
    const WaytatorStroke *stroke;
    WaytatorVideoPlace place;
    cairo_matrix_t matrix;
    GdkRectangle short_area;
    GdkRectangle area;
    WaytatorTool tool;
    const char *text;
    double x;
    double y;

    test_undo_all(test);
    test_lay(test, way % 16);
    place = test_place(test);
    test_set_tool(test, WAYTATOR_TOOL_TEXT);
    if (way >= 16)
      test_set_plate(test);
    test_press_and_release(test, 300, 200);
    g_assert_true(waytator_video_annotate_get_writing(test->annotate, &tool, &text, &area));
    g_assert_cmpint(tool, ==, WAYTATOR_TOOL_TEXT);
    g_assert_cmpstr(text, ==, "");
    g_assert_cmpint(area.x, ==, 300);
    g_assert_cmpint(area.y + area.height, ==, 200);

    test->n_areas = 0;
    waytator_video_annotate_set_text(test->annotate, "He");
    waytator_video_annotate_get_writing(test->annotate, NULL, NULL, &short_area);
    waytator_video_annotate_set_text(test->annotate, "Hello there");
    waytator_video_annotate_get_writing(test->annotate, NULL, &text, &area);
    g_assert_cmpstr(text, ==, "Hello there");
    g_assert_cmpint(test->n_areas, ==, 2);
    g_assert_cmpint(area.width, >, 2 * short_area.width);
    g_assert_cmpint(area.width, >, 2 * area.height);
    g_assert_cmpint(ABS(area.x - short_area.x), <=, 1);
    //nothing of it is in the edit yet
    g_assert_cmpuint(test_n_objects(test), ==, 0);

    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
    g_assert_cmpuint(test_n_objects(test), ==, 1);
    stroke = test_stroke(test, 0);
    g_assert_cmpstr(stroke->text, ==, "Hello there");
    g_assert_cmpfloat(stroke->width, ==, 48.0);
    test_assert_selected(test, 1, test_object(test, 0)->id);
    waytator_video_place_get_anchor(&place, stroke, &x, &y);
    g_assert_cmpfloat_with_epsilon(x, 300, 0.01);
    g_assert_cmpfloat_with_epsilon(y, 200, 0.01);
    //along its line is right on screen, and down from it is down
    matrix = waytator_video_place_get_stroke_matrix(&place, stroke);
    x = cos(stroke->rotation);
    y = sin(stroke->rotation);
    cairo_matrix_transform_distance(&matrix, &x, &y);
    g_assert_cmpfloat(x, >, 0.0);
    g_assert_cmpfloat_with_epsilon(y, 0.0, 0.001);
    x = -sin(stroke->rotation);
    y = cos(stroke->rotation);
    cairo_matrix_transform_distance(&matrix, &x, &y);
    g_assert_cmpfloat(y, >, 0.0);

    //another word and another size leave its start where it is
    {
      const WaytatorVideoAnnotateStyle bigger = { .tool = WAYTATOR_TOOL_TEXT, .size = 80.0 };
      const guint id = test_object(test, 0)->id;

      g_assert_true(waytator_video_annotate_write_object(test->annotate, id));
      waytator_video_annotate_set_text(test->annotate, "Hi");
      waytator_video_annotate_finish_writing(test->annotate, TRUE);
      g_assert_cmpuint(test_object(test, 0)->id, ==, id);
      waytator_video_place_get_anchor(&place, test_stroke(test, 0), &x, &y);
      g_assert_cmpfloat_with_epsilon(x, 300, 0.01);
      g_assert_true(waytator_video_annotate_restyle(test->annotate, &bigger, WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE));
      waytator_video_place_get_anchor(&place, test_stroke(test, 0), &x, &y);
      g_assert_cmpfloat_with_epsilon(x, 300, 0.01);
      g_assert_cmpfloat_with_epsilon(y, 200, 0.01);
    }
    waytator_video_edit_undo(test->edit);
    g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Hi");
    waytator_video_edit_undo(test->edit);
    g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Hello there");
    waytator_video_edit_undo(test->edit);
    g_assert_cmpuint(test_n_objects(test), ==, 0);
  }
}

//no words, no text: a new one never was, and an old one goes. a text left as it was changes nothing
static void
test_empty_and_unchanged_words(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    g_autoptr(WaytatorVideoState) state = NULL;
    gboolean could_undo;
    guint id;

    test_undo_all(test);
    test_lay(test, way);
    could_undo = waytator_video_edit_can_undo(test->edit);
    test_set_tool(test, way % 3 == 0 ? WAYTATOR_TOOL_KEYS : WAYTATOR_TOOL_TEXT);
    test_press_and_release(test, 300, 200);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    test_press_and_release(test, 300, 200);
    waytator_video_annotate_set_text(test->annotate, "  ");
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    test_press_and_release(test, 300, 200);
    waytator_video_annotate_set_text(test->annotate, "Ctrl+A");
    waytator_video_annotate_finish_writing(test->annotate, FALSE);
    g_assert_cmpuint(test_n_objects(test), ==, 0);
    g_assert_cmpint(waytator_video_edit_can_undo(test->edit), ==, could_undo);

    test_press_and_release(test, 300, 200);
    waytator_video_annotate_set_text(test->annotate, "Ctrl+A");
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    id = test_object(test, 0)->id;
    state = waytator_video_edit_get_state(test->edit);

    g_assert_true(waytator_video_annotate_write_object(test->annotate, id));
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_true(waytator_video_annotate_write_object(test->annotate, id));
    waytator_video_annotate_set_text(test->annotate, "Ctrl+B");
    waytator_video_annotate_set_text(test->annotate, "Ctrl+A");
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_true(waytator_video_annotate_write_object(test->annotate, id));
    waytator_video_annotate_set_text(test->annotate, "Ctrl+B");
    waytator_video_annotate_finish_writing(test->annotate, FALSE);
    {
      g_autoptr(WaytatorVideoState) after = waytator_video_edit_get_state(test->edit);

      g_assert_true(after == state);
    }

    g_assert_true(waytator_video_annotate_write_object(test->annotate, id));
    waytator_video_annotate_set_text(test->annotate, "");
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_cmpuint(test_n_objects(test), ==, 0);
    test_assert_selected(test, 0);
    g_assert_true(waytator_video_edit_undo(test->edit));
    g_assert_cmpuint(test_n_objects(test), ==, 1);
  }
}

//Enter after Enter puts a caption in the same place every time: low in the middle first, then where the last one is
static void
test_writes_with_the_keyboard(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way += 3) {
    const WaytatorTool tools[] = { WAYTATOR_TOOL_KEYS, WAYTATOR_TOOL_TEXT };
    const WaytatorTool tool = tools[way % 2];
    g_autoptr(WaytatorVideoEdit) edit = NULL;
    WaytatorVideoPlace place;
    GdkRectangle area;
    GdkRectangle next;

    //a video of its own, where nothing was written yet
    waytator_video_annotate_set_edit(test->annotate, NULL);
    test_undo_all(test);
    waytator_video_annotate_set_edit(test->annotate, test->edit);
    test_lay(test, way);
    place = test_place(test);
    test_set_tool(test, WAYTATOR_TOOL_LINE);
    g_assert_false(waytator_video_annotate_write_new(test->annotate));
    test_set_tool(test, tool);
    g_assert_true(waytator_video_annotate_write_new(test->annotate));
    g_assert_false(waytator_video_annotate_write_new(test->annotate));
    waytator_video_annotate_set_text(test->annotate, "Ctrl+Shift+P");
    waytator_video_annotate_get_writing(test->annotate, NULL, NULL, &area);
    g_assert_cmpfloat_with_epsilon(area.x + area.width / 2.0, place.x + place.width / 2.0, 1.0);
    g_assert_cmpfloat(area.y, >, place.y + place.height * 0.6);
    g_assert_cmpfloat(area.y + area.height, <, place.y + place.height);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);

    //the next one is in the middle too, though it is shorter
    test_seek(test, 5 * TEST_SECOND + TEST_SECOND / 2, FALSE);
    g_assert_true(waytator_video_annotate_write_new(test->annotate));
    waytator_video_annotate_set_text(test->annotate, "A");
    waytator_video_annotate_get_writing(test->annotate, NULL, NULL, &next);
    g_assert_cmpfloat_with_epsilon(next.x + next.width / 2.0, place.x + place.width / 2.0, 1.0);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);

    //and once one is dragged somewhere, that is the place
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    waytator_video_annotate_set_selected(test->annotate, &test_object(test, 1)->id, 1);
    test->state = GDK_SHIFT_MASK;
    test_drag(test, next.x + next.width / 2, next.y + next.height / 2, next.x + next.width / 2 + 30,
              next.y + next.height / 2 - 100);
    test->state = 0;
    test_set_tool(test, tool);
    test_seek(test, TEST_SECOND, FALSE);
    g_assert_true(waytator_video_annotate_write_new(test->annotate));
    waytator_video_annotate_set_text(test->annotate, "A");
    waytator_video_annotate_get_writing(test->annotate, NULL, NULL, &area);
    g_assert_cmpint(ABS(area.x - next.x - 30), <=, 1);
    g_assert_cmpint(ABS(area.y - next.y + 100), <=, 1);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_cmpint(test_object(test, 2)->start, ==, TEST_SECOND);
    test_seek(test, 2 * TEST_SECOND, FALSE);
  }
}

//where one already shows, it is opened instead of another being put on top of it
static void
test_the_keyboard_opens_what_is_there(void)
{
  static const WaytatorTool tools[] = { WAYTATOR_TOOL_KEYS, WAYTATOR_TOOL_TEXT };

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_autoptr(TestVideo) test = test_video_new();
    const char *text;

    test_set_tool(test, tools[i]);
    for (guint known = 0; known < 2; known++) {
      if (known)
        test_press_and_release(test, 200, 200);
      else
        g_assert_true(waytator_video_annotate_write_new(test->annotate));
      waytator_video_annotate_set_text(test->annotate, "A");
      waytator_video_annotate_finish_writing(test->annotate, TRUE);
      waytator_video_annotate_set_selected(test->annotate, NULL, 0);

      g_assert_true(waytator_video_annotate_write_new(test->annotate));
      g_assert_true(waytator_video_annotate_get_writing(test->annotate, NULL, &text, NULL));
      g_assert_cmpstr(text, ==, "A");
      waytator_video_annotate_finish_writing(test->annotate, FALSE);
      g_assert_cmpuint(test_n_objects(test), ==, known + 1);
    }

    //a moment later the next one begins, though the one before still shows
    test_seek(test, 3 * TEST_SECOND, FALSE);
    g_assert_true(waytator_video_annotate_write_new(test->annotate));
    g_assert_true(waytator_video_annotate_get_writing(test->annotate, NULL, &text, NULL));
    g_assert_cmpstr(text, ==, "");
    waytator_video_annotate_finish_writing(test->annotate, FALSE);
  }
}

//the next line of a caption goes close under the one before, where the buttons beside that would be
static void
test_the_next_line_stays_clear(void)
{
  static const WaytatorTool tools[] = { WAYTATOR_TOOL_KEYS, WAYTATOR_TOOL_TEXT };

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_autoptr(TestVideo) test = test_video_new();
    WaytatorSelectArea area;

    test_set_tool(test, tools[i]);
    test_press_and_release(test, 200, 200);
    waytator_video_annotate_set_text(test->annotate, "A");
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    test_assert_selected(test, 1, test_object(test, 0)->id);
    g_assert_false(waytator_video_annotate_get_selection_area(test->annotate, &area));
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    test_assert_selected(test, 1, test_object(test, 0)->id);
    g_assert_true(waytator_video_annotate_get_selection_area(test->annotate, &area));
  }
}

//caps as big as they get still fit
static void
test_big_words_stay_on_the_picture(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const WaytatorVideoAnnotateStyle style = { .tool = WAYTATOR_TOOL_KEYS, .size = 200.0, .color = { 1, 1, 1, 1 } };
  const WaytatorVideoPlace place = test_place(test);
  GdkRectangle area;

  waytator_video_annotate_set_style(test->annotate, &style);
  g_assert_true(waytator_video_annotate_write_new(test->annotate));
  waytator_video_annotate_set_text(test->annotate, "A");
  waytator_video_annotate_get_writing(test->annotate, NULL, NULL, &area);
  g_assert_cmpfloat(area.y + area.height, <=, place.y + place.height);
}

static void
test_keys_are_written_one_way(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  test_set_tool(test, WAYTATOR_TOOL_KEYS);
  test_press_and_release(test, 300, 200);
  waytator_video_annotate_set_text(test->annotate, "control + SHIFT + p ");
  waytator_video_annotate_finish_writing(test->annotate, TRUE);
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Ctrl+Shift+P");
  test_assert_point(test, 0, 0, 300, 200);

  //with what it does, and without a label that says nothing
  test_press_and_release(test, 300, 200);
  g_assert_true(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  waytator_video_annotate_set_text(test->annotate, "super+t:  Open the  terminal ");
  waytator_video_annotate_finish_writing(test->annotate, TRUE);
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Super+T: Open the terminal");
  test_press_and_release(test, 300, 200);
  waytator_video_annotate_set_text(test->annotate, "super+t: ");
  waytator_video_annotate_finish_writing(test->annotate, TRUE);
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Super+T");
  test_assert_point(test, 0, 0, 300, 200);
}

//a double click opens a text to change its words, and with the tool it was written with a single one does
static void
test_clicks_open_words(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  guint text;

  test_set_tool(test, WAYTATOR_TOOL_TEXT);
  test_press_and_release(test, 300, 200);
  waytator_video_annotate_set_text(test->annotate, "Hello");
  waytator_video_annotate_finish_writing(test->annotate, TRUE);
  text = test_object(test, 0)->id;
  test_add_showing(test, WAYTATOR_TOOL_LINE, 100, 250, 200, 250);

  test_press_and_release(test, 310, 196);
  g_assert_true(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  waytator_video_annotate_finish_writing(test->annotate, FALSE);

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_press_and_release(test, 310, 196);
  g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  test_press_and_release(test, 310, 196);
  g_assert_true(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  waytator_video_annotate_finish_writing(test->annotate, FALSE);

  //too slow, something else in between, and something without words
  test_press_and_release(test, 310, 196);
  test_clock += 2000;
  test_press_and_release(test, 310, 196);
  g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  test_press_and_release(test, 150, 250);
  test_press_and_release(test, 150, 250);
  g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  test_press_and_release(test, 310, 196);
  g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  test_assert_selected(test, 1, text);

  test_press_and_release(test, 500, 250);
  test_press_and_release(test, 310, 196);
  g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));

  //one that isn't showing is gone to first
  test_seek(test, 9 * TEST_SECOND, FALSE);
  test->sought = -1;
  g_assert_true(waytator_video_annotate_write_object(test->annotate, text));
  g_assert_cmpint(test->sought, ==, 2 * TEST_SECOND);
  waytator_video_annotate_finish_writing(test->annotate, FALSE);
  g_assert_false(waytator_video_annotate_write_object(test->annotate, test_object(test, 1)->id));
  g_assert_false(waytator_video_annotate_write_object(test->annotate, 999));
}

//a plate is all of the text there is to press and to see, and with it or without the words stay where they are
static void
test_a_plate_is_part_of_the_text(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    const WaytatorVideoAnnotateStyle bare = { .tool = WAYTATOR_TOOL_TEXT };
    WaytatorVideoAnnotateStyle plate;
    g_autoptr(GBytes) with = NULL;
    g_autoptr(GBytes) without = NULL;
    WaytatorVideoPlace place;
    WaytatorSelectArea area;
    GdkRectangle writing;
    double middle_x;
    double middle_y;
    double x;
    double y;

    waytator_video_annotate_set_edit(test->annotate, NULL);
    test_undo_all(test);
    waytator_video_annotate_set_edit(test->annotate, test->edit);
    test_lay(test, way);
    place = test_place(test);
    test_set_plate(test);
    test_press_and_release(test, 300, 200);
    waytator_video_annotate_set_text(test->annotate, "Hey");
    waytator_video_annotate_get_writing(test->annotate, NULL, NULL, &writing);
    //as far to the left as to the right of the words, over and under them
    g_assert_cmpint(writing.x, <, 300 - 5);
    g_assert_cmpint(writing.y + writing.height, >, 200 + 5);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_true(waytator_video_annotate_get_selected_style(test->annotate, &plate));
    g_assert_cmpfloat_with_epsilon(plate.fill_color.alpha, 0.8, 0.001);

    //the box and the buttons go around it
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    g_assert_true(waytator_video_annotate_get_selection_area(test->annotate, &area));
    g_assert_cmpfloat(area.left, <, writing.x);
    g_assert_cmpfloat(area.right, >, writing.x + writing.width);
    g_assert_cmpfloat(area.bottom, >, writing.y + writing.height);

    //a corner of it, clear of any letter, takes hold of it
    waytator_video_annotate_set_selected(test->annotate, NULL, 0);
    with = test_get_picture(test);
    test_press_and_release(test, writing.x + 4, writing.y + writing.height - 4);
    test_assert_selected(test, 1, test_object(test, 0)->id);

    g_assert_true(waytator_video_annotate_restyle(test->annotate, &bare, WAYTATOR_VIDEO_ANNOTATE_FIELD_FILL_COLOR));
    waytator_video_place_get_anchor(&place, test_stroke(test, 0), &x, &y);
    g_assert_cmpfloat_with_epsilon(x, 300, 0.01);
    g_assert_cmpfloat_with_epsilon(y, 200, 0.01);
    waytator_video_annotate_set_selected(test->annotate, NULL, 0);
    without = test_get_picture(test);
    g_assert_false(g_bytes_equal(with, without));
    waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
    g_assert_true(waytator_video_annotate_restyle(test->annotate, &plate, WAYTATOR_VIDEO_ANNOTATE_FIELD_FILL_COLOR));
    waytator_video_place_get_anchor(&place, test_stroke(test, 0), &x, &y);
    g_assert_cmpfloat_with_epsilon(x, 300, 0.01);
    g_assert_cmpfloat_with_epsilon(y, 200, 0.01);

    //pulled by a corner, the one across from it stays and the plate grows with the letters
    test_get_handle(test, 0, WAYTATOR_HANDLE_TOP_LEFT, &middle_x, &middle_y);
    test_get_handle(test, 0, WAYTATOR_HANDLE_BOTTOM_RIGHT, &x, &y);
    test_drag(test, (int) lround(x), (int) lround(y), (int) lround(2 * x - middle_x), (int) lround(2 * y - middle_y));
    g_assert_cmpfloat(test_stroke(test, 0)->width, >, 80.0);
    {
      double still_x;
      double still_y;

      test_get_handle(test, 0, WAYTATOR_HANDLE_TOP_LEFT, &still_x, &still_y);
      g_assert_cmpfloat_with_epsilon(still_x, middle_x, 0.1);
      g_assert_cmpfloat_with_epsilon(still_y, middle_y, 0.1);
    }

    //low in the middle of the picture it is the plate that is centered
    waytator_video_annotate_set_edit(test->annotate, NULL);
    test_undo_all(test);
    waytator_video_annotate_set_edit(test->annotate, test->edit);
    test_lay(test, way);
    place = test_place(test);
    test_set_plate(test);
    g_assert_true(waytator_video_annotate_write_new(test->annotate));
    waytator_video_annotate_set_text(test->annotate, "Hey");
    waytator_video_annotate_get_writing(test->annotate, NULL, NULL, &writing);
    g_assert_cmpfloat_with_epsilon(writing.x + writing.width / 2.0, place.x + place.width / 2.0, 1.0);
    g_assert_cmpfloat(writing.y + writing.height, <, place.y + place.height);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
  }
}

//with the tool for it a text is taken hold of whether it is selected or not, or the new one would end up on top of it.
//another tool draws over it, and so do the keys' over a text
static void
test_a_words_tool_takes_its_own(void)
{
  static const struct {
    WaytatorTool tool;
    const char *first;
    const char *second;
  } kinds[] = { { WAYTATOR_TOOL_TEXT, "One", "Two" }, { WAYTATOR_TOOL_KEYS, "A", "B" } };

  for (guint i = 0; i < G_N_ELEMENTS(kinds); i++) {
    g_autoptr(TestVideo) test = test_video_new();
    const char *text;
    guint first;

    test_set_tool(test, kinds[i].tool);
    test_press_and_release(test, 200, 200);
    waytator_video_annotate_set_text(test->annotate, kinds[i].first);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    first = test_object(test, 0)->id;
    test_press_and_release(test, 400, 200);
    waytator_video_annotate_set_text(test->annotate, kinds[i].second);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    test_assert_selected(test, 1, test_object(test, 1)->id);

    test_move(test, 204, 196);
    g_assert_cmpstr(test_cursor_name(test), ==, "pointer");
    test_press_and_release(test, 204, 196);
    g_assert_true(waytator_video_annotate_get_writing(test->annotate, NULL, &text, NULL));
    g_assert_cmpstr(text, ==, kinds[i].first);
    test_assert_selected(test, 1, first);
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_cmpuint(test_n_objects(test), ==, 2);

    //what is in hand is still the tool for the next one, which begins wherever the playhead goes
    test_seek(test, 3 * TEST_SECOND, FALSE);
    test_assert_selected(test, 0);

    //pulled along instead of clicked it moves
    test_drag(test, 204, 196, 204, 296);
    g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
    g_assert_cmpuint(test_n_objects(test), ==, 2);
    test_assert_point(test, 0, 0, 200, 300);

    test_set_tool(test, kinds[1 - i].tool);
    test_press_and_release(test, 404, 196);
    g_assert_true(waytator_video_annotate_get_writing(test->annotate, NULL, &text, NULL));
    g_assert_cmpstr(text, ==, "");
    waytator_video_annotate_finish_writing(test->annotate, FALSE);
  }
}

//typed words aren't lost to a press beside them or to another tool
static void
test_words_are_kept(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  test_set_tool(test, WAYTATOR_TOOL_TEXT);
  test_press_and_release(test, 200, 200);
  waytator_video_annotate_set_text(test->annotate, "one");
  test_press_and_release(test, 400, 200);
  g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_press_and_release(test, 400, 200);
  waytator_video_annotate_set_text(test->annotate, "two");
  test_set_tool(test, WAYTATOR_TOOL_ARROW);
  g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
  g_assert_cmpuint(test_n_objects(test), ==, 2);
  g_assert_cmpstr(test_stroke(test, 1)->text, ==, "two");
}

//--- staying in reach

//room round the view for ink that is outside it
#define TEST_AROUND 700

//that some of an object's ink shows, 24 units of it or all when it is smaller, and that a press can find it there.
//looks at what is drawn, and knows nothing of how it is kept there
static void
test_assert_in_reach(TestVideo *test,
                     guint      index)
{
  const WaytatorVideoPlace place = test_place(test);
  const guint id = test_object(test, index)->id;
  WaytatorStroke *drawn = waytator_stroke_copy(test_stroke(test, index));
  const int size = 640 + 2 * TEST_AROUND;
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
  cairo_t *cr = cairo_create(surface);
  const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(&place, drawn);
  //left, top, right and bottom of all of the ink, and of what shows of it
  int all[4] = { G_MAXINT, G_MAXINT, -1, -1 };
  int shows[4] = { G_MAXINT, G_MAXINT, -1, -1 };
  gboolean found = FALSE;

  //a blur has no ink of its own, but covers what a filled rectangle would
  if (drawn->tool == WAYTATOR_TOOL_BLUR) {
    drawn->tool = WAYTATOR_TOOL_RECTANGLE;
    drawn->width = 0.0;
    drawn->fill_r = drawn->fill_a = 1.0;
  }
  cairo_translate(cr, TEST_AROUND, TEST_AROUND);
  cairo_transform(cr, &matrix);
  waytator_stroke_render(cr, drawn, NULL);
  cairo_destroy(cr);
  cairo_surface_flush(surface);
  for (int y = 0; y < size; y++) {
    const guint32 *row = (const guint32 *) (cairo_image_surface_get_data(surface) + y * cairo_image_surface_get_stride(surface));

    for (int x = 0; x < size; x++) {
      const double view_x = x - TEST_AROUND + 0.5;
      const double view_y = y - TEST_AROUND + 0.5;

      if (row[x] == 0)
        continue;
      all[0] = MIN(all[0], x);
      all[1] = MIN(all[1], y);
      all[2] = MAX(all[2], x);
      all[3] = MAX(all[3], y);
      if (view_x < place.x || view_x > place.x + place.width || view_y < place.y || view_y > place.y + place.height)
        continue;
      shows[0] = MIN(shows[0], x);
      shows[1] = MIN(shows[1], y);
      shows[2] = MAX(shows[2], x);
      shows[3] = MAX(shows[3], y);
      found = found || waytator_video_annotate_find_at(test->annotate, view_x, view_y) == id;
    }
  }
  cairo_surface_destroy(surface);
  waytator_stroke_free(drawn);

  if (shows[2] < 0)
    g_error("nothing of object %u shows", index);
  //half a unit of softness at each end
  g_assert_cmpint(MAX(shows[2] - shows[0], shows[3] - shows[1]) + 2, >=,
                  MIN(24, MAX(all[2] - all[0], all[3] - all[1])));
  g_assert_true(found);
}

static guint
test_add_words(TestVideo   *test,
               WaytatorTool tool,
               const char  *text,
               double       x,
               double       y)
{
  const GdkRGBA red = { 1.0f, 0.0f, 0.0f, 1.0f };
  const WaytatorVideoPlace place = test_place(test);
  WaytatorStroke *stroke = waytator_stroke_new(tool, 48.0, &red, NULL, 0);
  g_autoptr(WaytatorVideoObject) object = NULL;

  stroke->text = g_strdup(text);
  stroke->rotation = waytator_video_place_get_upright_rotation(&place);
  waytator_video_place_set_anchor(&place, stroke, x, y);
  object = waytator_video_object_new(stroke);
  return waytator_video_edit_add_object(test->edit, object, TEST_SECOND, 5 * TEST_SECOND);
}

//one of every tool about a point of the view, as wide as 100 units
static guint
test_add_about(TestVideo   *test,
               WaytatorTool tool,
               double       x,
               double       y)
{
  if (tool == WAYTATOR_TOOL_TEXT)
    return test_add_words(test, tool, "Hello", x - 20, y + 5);
  if (tool == WAYTATOR_TOOL_KEYS)
    return test_add_words(test, tool, "Ctrl+P", x, y);
  return test_add_showing(test, tool, x - 50, y - 30, x + 50, y + 30);
}

static const WaytatorTool test_every_tool[] = {
  WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_ARROW, WAYTATOR_TOOL_TEXT, WAYTATOR_TOOL_BRUSH,
  WAYTATOR_TOOL_BLUR, WAYTATOR_TOOL_CIRCLE, WAYTATOR_TOOL_KEYS, WAYTATOR_TOOL_LINE,
};

//every other way the picture lies it is cropped too
static void
test_lay_cropped(TestVideo *test,
                 int        way)
{
  const WaytatorVideoCrop crop = { 310, 190, 1100, 640 };

  test_lay(test, way);
  if (way % 2 == 1)
    waytator_video_edit_set_crop(test->edit, &crop);
}

//pulled off the picture every way there is, a piece of it stays, and it is back under the pointer once that is back
static void
test_moves_stay_in_reach(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 32; way++) {
    const WaytatorTool tool = test_every_tool[(way + way / 16 * 3) % G_N_ELEMENTS(test_every_tool)];
    WaytatorVideoPlace place;
    int x;
    int y;

    test_undo_all(test);
    test_lay_cropped(test, way % 16);
    place = test_place(test);
    x = (int) lround(place.x + place.width / 2.0) + 11;
    y = (int) lround(place.y + place.height / 2.0) + 13;
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    test_add_about(test, tool, x, y);

    for (int to = 0; to < 9; to++) {
      const int across = to % 3 - 1;
      const int down = to / 3 - 1;
      double before_x;
      double before_y;

      //the straight ways for one, the slanted ones for the next, and the other way about the second time round
      if ((across == 0 && down == 0) || (to % 2 == 0) == ((way + way / 16) % 2 == 0))
        continue;
      waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
      test_press(test, x, y);
      test_move(test, x + across * 300, y + down * 300);
      test_move(test, x + across * 600, y + down * 600);
      test_release(test);
      test_assert_in_reach(test, 0);
      g_assert_true(waytator_video_edit_undo(test->edit));

      before_x = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x;
      before_y = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).y;
      waytator_video_place_point_to_target(&place, &before_x, &before_y);
      waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
      test_press(test, x, y);
      test_move(test, x + across * 600, y + down * 600);
      test_move(test, x + 20, y + 25);
      test_release(test);
      test_assert_point(test, 0, 0, before_x + 20, before_y + 25);
      g_assert_true(waytator_video_edit_undo(test->edit));
    }
  }
}

//of several each keeps a piece in the picture, and they stay as far from each other as they were
static void
test_several_stay_in_reach(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    WaytatorVideoPlace place;
    guint ids[3];
    WaytatorPoint before[3];

    test_undo_all(test);
    test_lay_cropped(test, way);
    place = test_place(test);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    ids[0] = test_add_about(test, test_every_tool[way % 8], place.x + place.width * 0.3, place.y + place.height * 0.3);
    ids[1] = test_add_about(test, test_every_tool[(way + 3) % 8], place.x + place.width * 0.7, place.y + place.height * 0.4);
    ids[2] = test_add_about(test, test_every_tool[(way + 5) % 8], place.x + place.width * 0.5, place.y + place.height * 0.7);
    for (int i = 0; i < 3; i++)
      before[i] = g_array_index(test_stroke(test, i)->points, WaytatorPoint, 0);

    for (int to = 0; to < 9; to++) {
      const int x = (int) lround(place.x + place.width * 0.5);
      const int y = (int) lround(place.y + place.height * 0.5);

      if (to == 4 || (to % 2 == 0) == (way % 2 == 0))
        continue;
      waytator_video_annotate_set_selected(test->annotate, ids, 3);
      test_drag(test, x, y, x + (to % 3 - 1) * 700, y + (to / 3 - 1) * 600);
      for (int i = 0; i < 3; i++) {
        const WaytatorPoint after = g_array_index(test_stroke(test, i)->points, WaytatorPoint, 0);
        const WaytatorPoint first = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0);

        test_assert_in_reach(test, i);
        g_assert_cmpfloat_with_epsilon(after.x - first.x, before[i].x - before[0].x, 0.001);
        g_assert_cmpfloat_with_epsilon(after.y - first.y, before[i].y - before[0].y, 0.001);
      }
      g_assert_true(waytator_video_edit_undo(test->edit));
    }
  }
}

static void
test_nudges_stay_in_reach(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    WaytatorVideoPlace place;
    WaytatorPoint before;

    test_undo_all(test);
    test_lay_cropped(test, way);
    place = test_place(test);
    test_add_about(test, test_every_tool[(way * 3) % 8], place.x + place.width / 2.0, place.y + place.height / 2.0);
    before = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0);
    waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
    for (int to = 0; to < 4; to++) {
      static const int directions[4][2] = { { 10, 0 }, { 0, 10 }, { -10, 0 }, { 0, -10 } };

      for (int i = 0; i < 220; i++)
        g_assert_true(waytator_video_annotate_nudge(test->annotate, directions[to][0], directions[to][1]));
      test_assert_in_reach(test, 0);
      waytator_video_annotate_settle(test->annotate);
      g_assert_true(waytator_video_edit_undo(test->edit));
      g_assert_cmpfloat(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, ==, before.x);
    }
  }
}

//one that hangs out of the picture, made smaller or turned out of what is left of it
static void
test_resizing_stays_in_reach(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    static const WaytatorTool tools[] = { WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_BLUR, WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_TEXT };
    static const WaytatorHandle handles[] = {
      WAYTATOR_HANDLE_START, WAYTATOR_HANDLE_END, WAYTATOR_HANDLE_TOP_LEFT, WAYTATOR_HANDLE_TOP_RIGHT,
      WAYTATOR_HANDLE_BOTTOM_LEFT, WAYTATOR_HANDLE_BOTTOM_RIGHT, WAYTATOR_HANDLE_ROTATE,
    };
    const WaytatorTool tool = tools[way / 4 % 2 * 2 + way % 2];
    WaytatorVideoPlace place;
    guint tried = 0;

    test_undo_all(test);
    test_lay_cropped(test, way);
    place = test_place(test);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    if (tool == WAYTATOR_TOOL_TEXT)
      test_add_words(test, tool, "Hello there", place.x - 60, place.y + 120);
    else
      test_add_showing(test, tool, place.x - 80, place.y + 80, place.x + 60, place.y + 120);
    for (guint i = 0; i < G_N_ELEMENTS(handles); i++) {
      const WaytatorSelectMetrics metrics = waytator_annotate_get_metrics(waytator_video_place_get_scale(&place), FALSE);
      double x;
      double y;

      if (!waytator_select_has_handle(test_stroke(test, 0), handles[i]))
        continue;
      g_assert_true(waytator_select_get_handle(test_stroke(test, 0), &metrics, handles[i], &x, &y));
      waytator_video_place_point_to_target(&place, &x, &y);
      if (x < 5 || y < 5 || y > 475)
        continue;
      waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
      test_drag(test, (int) x, (int) y, (int) x - 500, (int) y - 20);
      test_assert_in_reach(test, 0);
      g_assert_true(waytator_video_edit_undo(test->edit));
      g_assert_cmpuint(test_n_objects(test), ==, 1);
      tried++;
    }
    g_assert_cmpuint(tried, >, 0);
  }
}

//what turns goes on turning about its middle where that takes the end that showed out of the picture
static void
test_turning_stays_in_reach(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  guint n_turned = 0;

  for (int way = 0; way < 16; way++) {
    WaytatorVideoPlace place;
    WaytatorStroke *standing;
    double before;
    double x;
    double y;

    test_undo_all(test);
    test_lay_cropped(test, way);
    place = test_place(test);
    //no room beside the picture for the knob
    if (place.y < 40)
      continue;
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    //standing on end with its middle above the picture, so that all of it is above once it lies level
    test_add_words(test, WAYTATOR_TOOL_KEYS, "Ctrl+Shift+P", place.x + 200, place.y - 20);
    standing = waytator_stroke_copy(test_stroke(test, 0));
    before = standing->rotation;
    standing->rotation += G_PI / 2.0;
    {
      const guint id = test_object(test, 0)->id;
      g_autoptr(WaytatorVideoObject) object = waytator_video_object_new(standing);
      WaytatorVideoObject *objects[] = { object };

      g_assert_true(waytator_video_edit_set_objects(test->edit, &id, objects, 1));
      waytator_video_annotate_set_selected(test->annotate, &id, 1);
    }
    test_get_handle(test, 0, WAYTATOR_HANDLE_ROTATE, &x, &y);
    test_press(test, (int) lround(x), (int) lround(y));
    test_move(test, (int) place.x + 230, (int) place.y + 100);
    test_move(test, (int) place.x + 200, (int) place.y + 200);
    test_release(test);
    //level, either way up
    g_assert_cmpfloat_with_epsilon(fabs(remainder(test_stroke(test, 0)->rotation - before, G_PI)), 0.0, 0.05);
    test_assert_in_reach(test, 0);
    n_turned++;
  }
  g_assert_cmpuint(n_turned, >, 2);
}

//two that a crop left on either side of the picture, too far apart for one step to bring both in
static void
test_comes_back_from_both_sides(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const WaytatorVideoCrop crop = { 800, 400, 300, 200 };

  for (int way = 0; way < 16; way += 5) {
    guint ids[2];
    double xs[2] = { 200, 1700 };
    WaytatorVideoPlace place;
    int x;
    int y;

    test_undo_all(test);
    test_lay(test, way);
    place = test_place(test);
    for (int i = 0; i < 2; i++) {
      double at_y = 500;

      waytator_video_place_point_to_target(&place, &xs[i], &at_y);
      ids[i] = test_add_about(test, WAYTATOR_TOOL_RECTANGLE, xs[i], at_y);
    }
    waytator_video_edit_set_crop(test->edit, &crop);
    place = test_place(test);
    x = (int) lround(place.x + place.width / 2.0);
    y = (int) lround(place.y + place.height / 2.0);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    waytator_video_annotate_set_selected(test->annotate, ids, 2);
    test_drag(test, x, y, x + 10, y + 10);
    test_assert_in_reach(test, 0);
    test_assert_in_reach(test, 1);
    g_assert_true(waytator_video_edit_undo(test->edit));

    waytator_video_annotate_set_selected(test->annotate, ids, 2);
    g_assert_true(waytator_video_annotate_nudge(test->annotate, 1, 0));
    test_assert_in_reach(test, 0);
    test_assert_in_reach(test, 1);
  }
}

//words typed at the very edge, and ones that get shorter or smaller while they hang out of the picture
static void
test_words_stay_in_reach(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    const WaytatorVideoAnnotateStyle small = { .tool = WAYTATOR_TOOL_TEXT, .size = 8.0 };
    WaytatorVideoPlace place;
    guint id;

    test_undo_all(test);
    test_lay_cropped(test, way);
    place = test_place(test);
    test_set_tool(test, way % 3 == 0 ? WAYTATOR_TOOL_KEYS : WAYTATOR_TOOL_TEXT);
    test_press_and_release(test,
                           (int) floor(place.x + place.width) - 1,
                           way % 2 == 0 ? (int) ceil(place.y) + 1 : (int) floor(place.y + place.height) - 1);
    waytator_video_annotate_set_text(test->annotate, way % 3 == 0 ? "Ctrl+P" : "Hello there");
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    g_assert_cmpuint(test_n_objects(test), ==, 1);
    test_assert_in_reach(test, 0);

    test_undo_all(test);
    test_lay_cropped(test, way);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    id = test_add_words(test, WAYTATOR_TOOL_TEXT, "Hello there", place.x - 45, place.y + 100);
    test_assert_in_reach(test, 0);
    g_assert_true(waytator_video_annotate_write_object(test->annotate, id));
    waytator_video_annotate_set_text(test->annotate, "He");
    waytator_video_annotate_finish_writing(test->annotate, TRUE);
    test_assert_in_reach(test, 0);
    g_assert_true(waytator_video_edit_undo(test->edit));

    waytator_video_annotate_set_selected(test->annotate, &id, 1);
    g_assert_true(waytator_video_annotate_restyle(test->annotate, &small, WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE));
    test_assert_in_reach(test, 0);
  }
}

//what a crop leaves outside stays where it is until it is taken hold of: dragging anywhere on the picture, a nudge and a
//copy bring it to the edge, a click doesn't
static void
test_comes_back_from_outside(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  for (int way = 0; way < 16; way++) {
    const WaytatorVideoCrop crop = { 900, 500, 900, 500 };
    WaytatorVideoPlace place;
    WaytatorPoint before;
    WaytatorPoint after;
    guint id;
    int x;
    int y;

    test_undo_all(test);
    test_lay(test, way);
    {
      const WaytatorTool tool = test_every_tool[way % 8];
      double at_x = 300;
      double at_y = 250;

      place = test_place(test);
      waytator_video_place_point_to_target(&place, &at_x, &at_y);
      id = test_add_about(test, tool, at_x, at_y);
    }
    before = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0);
    waytator_video_edit_set_crop(test->edit, &crop);
    place = test_place(test);
    x = (int) lround(place.x + place.width / 2.0);
    y = (int) lround(place.y + place.height / 2.0);
    test_set_tool(test, WAYTATOR_TOOL_SELECT);

    waytator_video_annotate_set_selected(test->annotate, &id, 1);
    after = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0);
    g_assert_cmpfloat(after.x, ==, before.x);
    test_press_and_release(test, x, y);
    test_assert_selected(test, 0);
    g_assert_cmpfloat(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, ==, before.x);

    //to the edge at once, whichever way it is dragged, and on from there with the pointer. snapping is off for that
    for (int back = -1; back <= 1; back += 2) {
      double at_x = before.x;
      double at_y = before.y;
      double edge_x;
      double edge_y;

      waytator_video_annotate_set_selected(test->annotate, &id, 1);
      test->state = GDK_SHIFT_MASK;
      test_press(test, x, y);
      test_move(test, x + back * 6, y);
      test_move(test, x, y);
      test_release(test);
      test->state = 0;
      test_assert_in_reach(test, 0);
      test_assert_selected(test, 1, id);
      edge_x = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x;
      edge_y = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).y;
      waytator_video_place_point_to_target(&place, &edge_x, &edge_y);
      g_assert_true(waytator_video_edit_undo(test->edit));

      //which way in from there is
      waytator_video_place_point_to_target(&place, &at_x, &at_y);
      waytator_video_annotate_set_selected(test->annotate, &id, 1);
      test->state = GDK_SHIFT_MASK;
      test_drag(test, x, y, x + (at_x < x ? 40 : -40), y + (at_y < y ? 30 : -30));
      test->state = 0;
      test_assert_point(test, 0, 0, edge_x + (at_x < x ? 40 : -40), edge_y + (at_y < y ? 30 : -30));
      g_assert_true(waytator_video_edit_undo(test->edit));
    }

    waytator_video_annotate_set_selected(test->annotate, &id, 1);
    for (int i = 0; i < 3; i++)
      g_assert_true(waytator_video_annotate_nudge(test->annotate, way % 2 == 0 ? 1 : -1, 0));
    test_assert_in_reach(test, 0);
    waytator_video_annotate_settle(test->annotate);
    g_assert_true(waytator_video_edit_undo(test->edit));
    g_assert_cmpfloat(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, ==, before.x);

    waytator_video_annotate_set_selected(test->annotate, &id, 1);
    g_assert_true(waytator_video_annotate_duplicate(test->annotate));
    test_assert_in_reach(test, 1);
    g_assert_cmpfloat(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, ==, before.x);
    test_seek(test, 2 * TEST_SECOND, FALSE);
    //one step
    g_assert_true(waytator_video_edit_undo(test->edit));
    g_assert_cmpuint(test_n_objects(test), ==, 1);
  }
}

//--- cut short

typedef enum {
  TEST_CUT_ESCAPE,
  TEST_CUT_CANCEL,
  TEST_CUT_UNDO,
  TEST_CUT_CHANGE,
  TEST_CUT_LOCK,
  TEST_CUT_CLOSE,
  TEST_CUT_TURN_OFF,
  TEST_CUT_CROP,
  TEST_CUT_HIDE,
  TEST_CUT_TAKE_AWAY,
  TEST_CUT_FREE,
  TEST_N_CUTS,
} TestCut;

typedef enum {
  TEST_UNDER_WAY_LINE,
  TEST_UNDER_WAY_SHAPE,
  TEST_UNDER_WAY_MOVE,
  TEST_UNDER_WAY_TURN,
  TEST_UNDER_WAY_PRESS,
  TEST_UNDER_WAY_NEW_TEXT,
  TEST_UNDER_WAY_OLD_TEXT,
  TEST_N_UNDER_WAY,
} TestUnderWay;

static GtkGesture *
test_find_gesture(TestVideo *test)
{
  g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(GTK_WIDGET(test->view));

  //the last one added comes first, the view's own for cropping after it
  for (guint i = 0; i < g_list_model_get_n_items(controllers); i++) {
    g_autoptr(GtkEventController) controller = g_list_model_get_item(controllers, i);

    if (GTK_IS_GESTURE_DRAG(controller) && gtk_gesture_is_active(GTK_GESTURE(controller)))
      return GTK_GESTURE(controller);
  }
  return NULL;
}

static void
test_begin_under_way(TestVideo   *test,
                     TestUnderWay under_way)
{
  double x;
  double y;

  switch (under_way) {
  case TEST_UNDER_WAY_LINE:
  case TEST_UNDER_WAY_SHAPE:
    test_set_tool(test, under_way == TEST_UNDER_WAY_LINE ? WAYTATOR_TOOL_BRUSH : WAYTATOR_TOOL_RECTANGLE);
    test_press(test, 400, 200);
    test_move(test, 450, 250);
    break;
  case TEST_UNDER_WAY_MOVE:
  case TEST_UNDER_WAY_PRESS:
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    test_press(test, 250, 200);
    if (under_way == TEST_UNDER_WAY_MOVE)
      test_move(test, 280, 240);
    break;
  case TEST_UNDER_WAY_TURN:
    test_set_tool(test, WAYTATOR_TOOL_SELECT);
    waytator_video_annotate_set_selected(test->annotate, &test_object(test, 0)->id, 1);
    test_get_handle(test, 0, WAYTATOR_HANDLE_ROTATE, &x, &y);
    test_press(test, (int) x, (int) y);
    test_move(test, (int) x + 40, (int) y + 20);
    break;
  case TEST_UNDER_WAY_NEW_TEXT:
    test_set_tool(test, WAYTATOR_TOOL_TEXT);
    test_press_and_release(test, 400, 200);
    waytator_video_annotate_set_text(test->annotate, "new");
    break;
  default:
    g_assert_true(waytator_video_annotate_write_object(test->annotate, test_object(test, 1)->id));
    waytator_video_annotate_set_text(test->annotate, "changed");
    break;
  }
}

static void
test_cut_short(TestVideo *test,
               TestCut    cut)
{
  switch (cut) {
  case TEST_CUT_ESCAPE:
    g_assert_true(waytator_video_annotate_escape(test->annotate));
    break;
  case TEST_CUT_CANCEL:
    waytator_video_annotate_cancel(test->annotate);
    break;
  case TEST_CUT_UNDO:
    g_assert_true(waytator_video_edit_undo(test->edit));
    break;
  case TEST_CUT_CHANGE:
    g_assert_true(waytator_video_edit_split(test->edit, 7 * TEST_SECOND));
    break;
  case TEST_CUT_LOCK:
    //without a word to the controller, which it should have had
    waytator_video_edit_set_locked(test->edit, TRUE);
    break;
  case TEST_CUT_CLOSE:
    waytator_video_annotate_set_edit(test->annotate, NULL);
    waytator_video_view_set_edit(test->view, NULL);
    break;
  case TEST_CUT_TURN_OFF:
    waytator_video_annotate_set_active(test->annotate, FALSE);
    break;
  case TEST_CUT_CROP:
    waytator_video_view_set_cropping(test->view, TRUE);
    break;
  case TEST_CUT_HIDE:
    gtk_widget_set_visible(GTK_WIDGET(test->view), FALSE);
    break;
  case TEST_CUT_TAKE_AWAY:
    //what GTK does when the compositor takes a touch for itself or something grabs the pointer
    if (test_find_gesture(test) != NULL)
      gtk_event_controller_reset(GTK_EVENT_CONTROLLER(test_find_gesture(test)));
    break;
  default:
    break;
  }
}

static void
test_mend(TestVideo *test,
          TestCut    cut)
{
  switch (cut) {
  case TEST_CUT_LOCK:
    waytator_video_edit_set_locked(test->edit, FALSE);
    break;
  case TEST_CUT_CLOSE:
    waytator_video_view_set_edit(test->view, test->edit);
    waytator_video_annotate_set_edit(test->annotate, test->edit);
    break;
  case TEST_CUT_TURN_OFF:
    waytator_video_annotate_set_active(test->annotate, TRUE);
    break;
  case TEST_CUT_CROP:
    waytator_video_view_set_cropping(test->view, FALSE);
    break;
  case TEST_CUT_HIDE:
    gtk_widget_set_visible(GTK_WIDGET(test->view), TRUE);
    break;
  default:
    break;
  }
}

//every way something under way can be stopped: nothing of it stays, in the edit or on the view, the rest of the drag does
//nothing, and the next one works again
static void
test_everything_can_be_cut_short(void)
{
  for (int cut = 0; cut < TEST_N_CUTS; cut++) {
    for (int under_way = 0; under_way < TEST_N_UNDER_WAY; under_way++) {
      const gboolean pressed = under_way <= TEST_UNDER_WAY_PRESS;
      g_autoptr(TestVideo) test = test_video_new();
      g_autoptr(WaytatorVideoState) before = NULL;
      g_autoptr(GBytes) picture = NULL;
      const GdkRGBA red = { 1.0f, 0.0f, 0.0f, 1.0f };
      WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_TEXT, 48.0, &red, NULL, 0);
      g_autoptr(WaytatorVideoObject) text = NULL;

      g_test_message("cut %d, under way %d", cut, under_way);
      test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
      waytator_stroke_add_point(stroke, 300.0, 900.0);
      stroke->text = g_strdup("text");
      text = waytator_video_object_new(stroke);
      waytator_video_edit_add_object(test->edit, text, TEST_SECOND, 5 * TEST_SECOND);
      if (cut == TEST_CUT_UNDO)
        waytator_video_edit_split(test->edit, 8 * TEST_SECOND);
      before = waytator_video_edit_get_state(test->edit);
      picture = test_get_picture(test);

      test_begin_under_way(test, under_way);
      {
        g_autoptr(GBytes) now = test_get_picture(test);

        g_assert_false(g_bytes_equal(now, picture));
      }
      {
        g_autoptr(WaytatorVideoState) now = waytator_video_edit_get_state(test->edit);

        g_assert_true(now == before);
      }
      g_assert_cmpint(waytator_video_annotate_is_busy(test->annotate), ==,
                      pressed && under_way != TEST_UNDER_WAY_PRESS);
      if (cut == TEST_CUT_FREE) {
        //with the button still down
        test->state = 0;
        continue;
      }

      test_cut_short(test, cut);
      if (pressed) {
        test_move(test, 330, 260);
        g_assert_false(waytator_video_annotate_is_busy(test->annotate));
        test_release(test);
      } else if (cut == TEST_CUT_LOCK || cut == TEST_CUT_CROP || cut == TEST_CUT_HIDE || cut == TEST_CUT_TAKE_AWAY) {
        //none of these reach a popover, whose words are only thrown away when the owner says so
        waytator_video_annotate_finish_writing(test->annotate, cut == TEST_CUT_LOCK);
      }
      g_assert_false(waytator_video_annotate_get_writing(test->annotate, NULL, NULL, NULL));
      {
        g_autoptr(WaytatorVideoState) after = waytator_video_edit_get_state(test->edit);

        g_assert_true(waytator_video_objects_same(waytator_video_state_get_objects(after),
                                                  waytator_video_state_get_objects(before)));
        if (cut != TEST_CUT_UNDO && cut != TEST_CUT_CHANGE)
          g_assert_true(after == before);
      }

      test_mend(test, cut);
      if (cut == TEST_CUT_HIDE) {
        while (gtk_widget_get_width(GTK_WIDGET(test->view)) == 0 || !gtk_widget_get_mapped(GTK_WIDGET(test->view)))
          g_main_context_iteration(NULL, TRUE);
      }
      test_seek(test, 2 * TEST_SECOND, FALSE);
      waytator_video_annotate_set_selected(test->annotate, NULL, 0);
      {
        g_autoptr(GBytes) now = test_get_picture(test);

        g_assert_true(g_bytes_equal(now, picture));
      }

      test_set_tool(test, WAYTATOR_TOOL_LINE);
      test_drag(test, 400, 150, 500, 170);
      g_assert_cmpuint(test_n_objects(test), ==, 3);
      test_assert_point(test, 2, 1, 500, 170);
    }
  }
}

//another button in the middle of a drag, or a release that got lost, ends it where it is, like in the image editor
static void
test_another_button_ends_a_drag(void)
{
  g_autoptr(TestVideo) test = test_video_new();

  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  test_press(test, 200, 200);
  test_move(test, 250, 220);
  test_pointer(test, TEST_WIRE_PRESS, 3);
  g_assert_false(waytator_video_annotate_is_busy(test->annotate));
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test->state |= GDK_BUTTON3_MASK;
  test_move(test, 300, 260);
  test->state &= ~GDK_BUTTON3_MASK;
  test_pointer(test, TEST_WIRE_RELEASE, 3);
  test_release(test);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_assert_point(test, 0, 1, 250, 220);

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  waytator_video_edit_undo(test->edit);
  test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  test_press(test, 250, 200);
  test_move(test, 260, 240);
  test->state = 0;
  test_move(test, 300, 300);
  g_assert_false(waytator_video_annotate_is_busy(test->annotate));
  test_assert_point(test, 0, 0, 210, 240);
}

//what is dragged is what is selected, so whatever takes the selection away stops the drag. a stroke goes on
static void
test_another_tool_in_the_middle(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint id = test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  const guint other = test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 280, 300, 280);

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_press(test, 250, 200);
  test_move(test, 260, 240);
  test_set_tool(test, WAYTATOR_TOOL_ARROW);
  g_assert_false(waytator_video_annotate_is_busy(test->annotate));
  test_assert_selected(test, 0);
  test_release(test);
  test_assert_point(test, 0, 0, 200, 200);

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_press(test, 250, 200);
  test_move(test, 260, 240);
  waytator_video_annotate_set_selected(test->annotate, &other, 1);
  g_assert_false(waytator_video_annotate_is_busy(test->annotate));
  test_release(test);
  test_assert_point(test, 0, 0, 200, 200);
  test_assert_selected(test, 1, other);

  test_set_tool(test, WAYTATOR_TOOL_LINE);
  test_press(test, 400, 200);
  test_move(test, 450, 200);
  test_set_tool(test, WAYTATOR_TOOL_BLUR);
  g_assert_true(waytator_video_annotate_is_busy(test->annotate));
  test_move(test, 500, 200);
  test_release(test);
  g_assert_cmpuint(test_n_objects(test), ==, 3);
  g_assert_cmpint(test_stroke(test, 2)->tool, ==, WAYTATOR_TOOL_LINE);
  test_assert_point(test, 2, 1, 500, 200);
  g_assert_cmpuint(test_object(test, 0)->id, ==, id);
}

//keys in the middle of a drag stop there, a Delete that went on would cut footage
static void
test_keys_during_a_drag(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  WaytatorSelectArea area;

  test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_press(test, 250, 200);
  g_assert_true(waytator_video_annotate_get_selection_area(test->annotate, &area));
  test_move(test, 260, 240);
  g_assert_false(waytator_video_annotate_get_selection_area(test->annotate, &area));
  g_assert_true(waytator_video_annotate_delete(test->annotate));
  g_assert_true(waytator_video_annotate_nudge(test->annotate, 1, 0));
  g_assert_true(waytator_video_annotate_duplicate(test->annotate));
  g_assert_false(waytator_video_annotate_write_new(test->annotate));
  test_release(test);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_assert_point(test, 0, 0, 210, 240);
  g_assert_true(waytator_video_annotate_get_selection_area(test->annotate, &area));
}

//one level at a time: what is under way, then the selection, then it is someone else's key
static void
test_escape_goes_back_a_step(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  guint id;

  test_set_tool(test, WAYTATOR_TOOL_TEXT);
  test_press_and_release(test, 200, 200);
  waytator_video_annotate_set_text(test->annotate, "one");
  waytator_video_annotate_finish_writing(test->annotate, TRUE);
  id = test_object(test, 0)->id;
  g_assert_true(waytator_video_annotate_write_object(test->annotate, id));
  g_assert_true(waytator_video_annotate_escape(test->annotate));
  test_assert_selected(test, 1, id);

  //a stroke called off gives back what was selected before it
  test_set_tool(test, WAYTATOR_TOOL_LINE);
  waytator_video_annotate_set_selected(test->annotate, &id, 1);
  test_press(test, 400, 200);
  test_move(test, 450, 200);
  g_assert_true(waytator_video_annotate_escape(test->annotate));
  test_release(test);
  test_assert_selected(test, 1, id);
  g_assert_true(waytator_video_annotate_escape(test->annotate));
  test_assert_selected(test, 0);
  g_assert_false(waytator_video_annotate_escape(test->annotate));
  g_assert_cmpuint(test_n_objects(test), ==, 1);
}

//a drag that comes back to where it began leaves nothing to undo
static void
test_there_and_back(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  g_autoptr(WaytatorVideoState) before = NULL;
  g_autoptr(WaytatorVideoState) after = NULL;

  test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  before = waytator_video_edit_get_state(test->edit);
  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test_press(test, 250, 200);
  test_move(test, 260, 240);
  test_move(test, 250, 200);
  test_release(test);
  after = waytator_video_edit_get_state(test->edit);
  g_assert_true(before == after);
}

static void
test_a_locked_edit_refuses(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint id = test_add_showing(test, WAYTATOR_TOOL_TEXT, 200, 200, 300, 200);
  const WaytatorVideoAnnotateStyle values = { .tool = WAYTATOR_TOOL_TEXT };

  test_set_tool(test, WAYTATOR_TOOL_TEXT);
  waytator_video_annotate_set_selected(test->annotate, &id, 1);
  waytator_video_edit_set_locked(test->edit, TRUE);
  test_drag(test, 400, 200, 450, 200);
  g_assert_cmpint(test->n_pauses, ==, 0);
  g_assert_false(waytator_video_annotate_nudge(test->annotate, 1, 0));
  g_assert_false(waytator_video_annotate_delete(test->annotate));
  g_assert_false(waytator_video_annotate_duplicate(test->annotate));
  g_assert_false(waytator_video_annotate_restyle(test->annotate, &values, WAYTATOR_VIDEO_ANNOTATE_FIELD_COLOR));
  g_assert_false(waytator_video_annotate_write_new(test->annotate));
  g_assert_false(waytator_video_annotate_write_object(test->annotate, id));
  test_assert_selected(test, 1, id);
}

//--- around it

//the buttons beside the selection are told when to move, and only then
static void
test_area_changes(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint id = test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  WaytatorSelectArea area;
  WaytatorSelectArea moved;

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  test->n_areas = 0;
  waytator_video_annotate_set_selected(test->annotate, &id, 1);
  g_assert_cmpint(test->n_areas, ==, 1);
  g_assert_true(waytator_video_annotate_get_selection_area(test->annotate, &area));
  g_assert_cmpfloat(area.left, <, 200);
  g_assert_cmpfloat(area.right, >, 300);
  test_seek(test, 3 * TEST_SECOND, FALSE);
  g_assert_cmpint(test->n_areas, ==, 1);
  test_seek(test, 6 * TEST_SECOND, FALSE);
  g_assert_cmpint(test->n_areas, ==, 2);
  g_assert_false(waytator_video_annotate_get_selection_area(test->annotate, &area));
  test_seek(test, 3 * TEST_SECOND, FALSE);
  g_assert_cmpint(test->n_areas, ==, 3);

  //away while it is dragged, and back where it is put
  test_drag(test, 250, 200, 250, 240);
  g_assert_cmpint(test->n_areas, ==, 5);
  g_assert_true(waytator_video_annotate_get_selection_area(test->annotate, &moved));
  g_assert_cmpfloat_with_epsilon(moved.top - area.top, 40.0, 0.01);
}

//the picture gets another size or place under what is selected
static void
test_area_follows_the_place(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  const guint id = test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);

  waytator_video_annotate_set_selected(test->annotate, &id, 1);
  test->n_areas = 0;
  waytator_video_view_set_annotating(test->view, TRUE, 200);
  //said here as well, the view waits for its next layout
  g_signal_emit_by_name(test->view, "place-changed");
  while (g_main_context_iteration(NULL, FALSE))
    continue;
  g_assert_cmpint(test->n_areas, ==, 1);
}

//how much color is on the view, in pixels it covers whole, and the box around it. alpha is the most there is of it anywhere
static double
test_get_ink(TestVideo       *test,
             graphene_rect_t *box,
             double          *alpha)
{
  const int width = gtk_widget_get_width(GTK_WIDGET(test->view));
  const int height = gtk_widget_get_height(GTK_WIDGET(test->view));
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  cairo_t *cr = cairo_create(surface);
  GtkSnapshot *snapshot = gtk_snapshot_new();
  g_autoptr(GskRenderNode) node = NULL;
  int left = width;
  int top = height;
  int right = 0;
  int bottom = 0;
  double ink = 0;

  GTK_WIDGET_GET_CLASS(test->view)->snapshot(GTK_WIDGET(test->view), snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  if (node != NULL)
    gsk_render_node_draw(node, cr);
  cairo_destroy(cr);
  cairo_surface_flush(surface);
  *alpha = 0;
  for (int y = 0; y < height; y++) {
    const guint32 *row = (const guint32 *) (cairo_image_surface_get_data(surface)
                                            + y * cairo_image_surface_get_stride(surface));

    for (int x = 0; x < width; x++) {
      const double here = (row[x] >> 24) / 255.0;

      *alpha = MAX(*alpha, here);
      ink += here;
      if (here > 0.02) {
        left = MIN(left, x);
        top = MIN(top, y);
        right = MAX(right, x + 1);
        bottom = MAX(bottom, y + 1);
      }
    }
  }
  cairo_surface_destroy(surface);
  *box = GRAPHENE_RECT_INIT(left, top, right - left, bottom - top);
  return ink;
}

//a pen and a highlighter show what they would put down where the pointer is, as big and in the color it comes out in, and
//nothing beside the picture or while they draw
static void
test_the_nib_is_what_it_draws(void)
{
  for (int way = 0; way < 16; way += 5) {
    for (int marker = 0; marker < 2; marker++) {
      g_autoptr(TestVideo) test = test_video_new();
      WaytatorVideoAnnotateStyle style = {
        .tool = marker ? WAYTATOR_TOOL_MARKER : WAYTATOR_TOOL_BRUSH,
        .size = 90.0,
        .color = { 1.0f, 0.5f, 0.25f, 1.0f },
      };
      WaytatorVideoPlace place;
      graphene_rect_t box;
      double alpha;

      test_lay(test, way);
      place = test_place(test);
      //both a big one and one much finer than anything that could be drawn around it
      for (int fine = 0; fine < 2; fine++) {
        double size;
        double width;
        double height;

        style.size = fine ? 12.0 : 90.0;
        size = style.size * waytator_annotate_get_size_scale(place.source_width, place.source_height)
             * waytator_video_place_get_scale(&place);
        width = marker && place.rotation % 2 == 0 ? size / 2.0 : size;
        height = marker && place.rotation % 2 == 1 ? size / 2.0 : size;
        waytator_video_annotate_set_style(test->annotate, &style);
        test_move(test, 330, 200);
        g_assert_cmpstr(test_cursor_name(test), ==, "default");
        g_assert_cmpfloat_with_epsilon(test_get_ink(test, &box, &alpha),
                                       marker ? 0.45 * width * height : size * size * G_PI / 4.0,
                                       0.05 * size * size + 0.5);
        g_assert_cmpfloat_with_epsilon(box.size.width, width, 2.0);
        g_assert_cmpfloat_with_epsilon(box.size.height, height, 2.0);
        g_assert_cmpfloat_with_epsilon(box.origin.x + box.size.width / 2.0, 330.0, 1.0);
        g_assert_cmpfloat_with_epsilon(box.origin.y + box.size.height / 2.0, 200.0, 1.0);
        if (!fine)
          g_assert_cmpfloat_with_epsilon(alpha, marker ? 0.45 : 1.0, 0.01);
      }

      test_press(test, 330, 200);
      g_assert_cmpfloat(test_get_ink(test, &box, &alpha), ==, 0);
      test_release(test);
      test_undo_all(test);
      test_move(test, 330, 201);
      g_assert_cmpfloat(test_get_ink(test, &box, &alpha), >, 0);
      test_move(test, 2, 2);
      g_assert_cmpfloat(test_get_ink(test, &box, &alpha), ==, 0);
      test_move(test, 330, 200);
      test_set_tool(test, WAYTATOR_TOOL_ARROW);
      g_assert_cmpfloat(test_get_ink(test, &box, &alpha), ==, 0);
      waytator_video_annotate_set_style(test->annotate, &style);
      g_assert_cmpfloat(test_get_ink(test, &box, &alpha), >, 0);
      waytator_video_annotate_set_active(test->annotate, FALSE);
      g_assert_cmpfloat(test_get_ink(test, &box, &alpha), ==, 0);
    }
  }
}

static void
test_cursors(void)
{
  static const WaytatorTool shapes[] = {
    WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_CIRCLE, WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_ARROW, WAYTATOR_TOOL_BLUR,
    WAYTATOR_TOOL_KEYS,
  };
  g_autoptr(TestVideo) test = test_video_new();
  double x;
  double y;

  test_add_showing(test, WAYTATOR_TOOL_LINE, 200, 200, 300, 200);
  for (guint i = 0; i < G_N_ELEMENTS(shapes); i++) {
    test_set_tool(test, shapes[i]);
    test_move(test, 400, 200 + (int) i);
    g_assert_cmpstr(test_cursor_name(test), ==, "crosshair");
  }
  test_set_tool(test, WAYTATOR_TOOL_TEXT);
  g_assert_cmpstr(test_cursor_name(test), ==, "text");
  //beside the picture nothing would be drawn
  test_move(test, 400, 5);
  g_assert_cmpstr(test_cursor_name(test), ==, "default");

  //a pen in hand has its nib to show under the mouse's arrow, and instead of anything else under a tablet's pen
  test_move(test, 400, 200);
  test_set_tool(test, WAYTATOR_TOOL_BRUSH);
  g_assert_cmpstr(test_cursor_name(test), ==, "default");
  test_pen = 0.0;
  test_move(test, 410, 200);
  g_assert_cmpstr(test_cursor_name(test), ==, "none");
  test_pen = -1.0;
  test_move(test, 411, 200);
  g_assert_cmpstr(test_cursor_name(test), ==, "default");

  test_set_tool(test, WAYTATOR_TOOL_SELECT);
  g_assert_cmpstr(test_cursor_name(test), ==, "default");
  test_move(test, 250, 200);
  g_assert_cmpstr(test_cursor_name(test), ==, "pointer");
  test_press(test, 250, 200);
  g_assert_cmpstr(test_cursor_name(test), ==, "move");
  test_release(test);
  g_assert_cmpstr(test_cursor_name(test), ==, "move");
  test_get_handle(test, 0, WAYTATOR_HANDLE_ROTATE, &x, &y);
  test_move(test, (int) x, (int) y);
  g_assert_cmpstr(test_cursor_name(test), ==, "grab");
  test_press(test, (int) x, (int) y);
  g_assert_cmpstr(test_cursor_name(test), ==, "grabbing");
  test_move(test, (int) x + 100, (int) y + 100);
  g_assert_cmpstr(test_cursor_name(test), ==, "grabbing");
  test_release(test);
  waytator_video_edit_set_locked(test->edit, TRUE);
  test_move(test, 251, 200);
  g_assert_cmpstr(test_cursor_name(test), ==, "default");
  waytator_video_edit_set_locked(test->edit, FALSE);

  //a pen shows the dot where a mouse has a cross, the image editor's own
  test_pen = 0.0;
  test_set_tool(test, WAYTATOR_TOOL_ARROW);
  test_move(test, 400, 200);
  g_assert_null(test_cursor_name(test));
  test_pen = -1.0;
  test_move(test, 401, 200);
  g_assert_cmpstr(test_cursor_name(test), ==, "crosshair");
  waytator_video_annotate_set_active(test->annotate, FALSE);
  g_assert_cmpstr(test_cursor_name(test), ==, "default");
}

//until it is active the view is as it was: nothing is drawn, and nothing stays behind once it is freed
static void
test_deaf_while_inactive(void)
{
  g_autoptr(TestVideo) test = test_video_new();
  g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(GTK_WIDGET(test->view));
  const guint n_controllers = g_list_model_get_n_items(controllers);
  WaytatorVideoAnnotate *second = waytator_video_annotate_new(test->view);

  g_assert_cmpuint(g_list_model_get_n_items(controllers), >, n_controllers);
  g_assert_finalize_object(second);
  g_assert_cmpuint(g_list_model_get_n_items(controllers), ==, n_controllers);

  test_set_tool(test, WAYTATOR_TOOL_ARROW);
  waytator_video_annotate_set_active(test->annotate, FALSE);
  test_drag(test, 200, 200, 300, 200);
  test_finger(test, 1, 0, 200, 200);
  test_finger(test, 1, 1, 300, 200);
  test_finger(test, 1, 2, 300, 200);
  g_assert_cmpuint(test_n_objects(test), ==, 0);
  g_assert_cmpint(test->n_pauses, ==, 0);

  waytator_video_annotate_set_active(test->annotate, TRUE);
  test_drag(test, 200, 200, 300, 200);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  waytator_video_annotate_set_active(test->annotate, FALSE);
  test_assert_selected(test, 0);
}

static void
test_add_all(void)
{
  g_test_add_func("/video-annotate/draws-with-every-tool", test_draws_with_every_tool);
  g_test_add_func("/video-annotate/size-goes-by-the-video", test_size_goes_by_the_video);
  g_test_add_func("/video-annotate/a-click-is-no-shape", test_a_click_is_no_shape);
  g_test_add_func("/video-annotate/drawing-stays-on-the-picture", test_drawing_stays_on_the_picture);
  g_test_add_func("/video-annotate/snap-key", test_snap_key);
  g_test_add_func("/video-annotate/the-second-arrow-leaves-the-first", test_the_second_arrow_leaves_the_first);
  g_test_add_func("/video-annotate/a-pen-always-draws", test_a_pen_always_draws);
  g_test_add_func("/video-annotate/pen-pressure", test_pen_pressure);
  g_test_add_func("/video-annotate/a-finger-draws", test_a_finger_draws);
  g_test_add_func("/video-annotate/two-fingers-draw-nothing", test_two_fingers_draw_nothing);
  g_test_add_func("/video-annotate/palm-rejection", test_palm_rejection);
  g_test_add_func("/video-annotate/select-takes-the-topmost", test_select_takes_the_topmost);
  g_test_add_func("/video-annotate/a-click-picks-one-of-several", test_a_click_picks_one_of_several);
  g_test_add_func("/video-annotate/a-word-moves-as-one", test_a_word_moves_as_one);
  g_test_add_func("/video-annotate/resizes", test_resizes);
  g_test_add_func("/video-annotate/turns", test_turns);
  g_test_add_func("/video-annotate/a-move-catches-the-middle", test_a_move_catches_the_middle);
  g_test_add_func("/video-annotate/letting-go-shows-no-difference", test_letting_go_shows_no_difference);
  g_test_add_func("/video-annotate/a-line-follows-the-pen", test_a_line_follows_the_pen);
  g_test_add_func("/video-annotate/selection-from-the-rail", test_selection_from_the_rail);
  g_test_add_func("/video-annotate/just-drawn-is-let-go-of", test_just_drawn_is_let_go_of);
  g_test_add_func("/video-annotate/handwriting-stays-clear", test_handwriting_stays_clear);
  g_test_add_func("/video-annotate/a-press-pauses", test_a_press_pauses);
  g_test_add_func("/video-annotate/nudges", test_nudges);
  g_test_add_func("/video-annotate/nudges-settle-by-themselves", test_nudges_settle_by_themselves);
  g_test_add_func("/video-annotate/restyles", test_restyles);
  g_test_add_func("/video-annotate/a-slider-is-one-step", test_a_slider_is_one_step);
  g_test_add_func("/video-annotate/deletes-and-duplicates", test_deletes_and_duplicates);
  g_test_add_func("/video-annotate/writes-a-text", test_writes_a_text);
  g_test_add_func("/video-annotate/empty-and-unchanged-words", test_empty_and_unchanged_words);
  g_test_add_func("/video-annotate/writes-with-the-keyboard", test_writes_with_the_keyboard);
  g_test_add_func("/video-annotate/the-keyboard-opens-what-is-there", test_the_keyboard_opens_what_is_there);
  g_test_add_func("/video-annotate/the-next-line-stays-clear", test_the_next_line_stays_clear);
  g_test_add_func("/video-annotate/big-words-stay-on-the-picture", test_big_words_stay_on_the_picture);
  g_test_add_func("/video-annotate/keys-are-written-one-way", test_keys_are_written_one_way);
  g_test_add_func("/video-annotate/clicks-open-words", test_clicks_open_words);
  g_test_add_func("/video-annotate/a-plate-is-part-of-the-text", test_a_plate_is_part_of_the_text);
  g_test_add_func("/video-annotate/a-words-tool-takes-its-own", test_a_words_tool_takes_its_own);
  g_test_add_func("/video-annotate/words-are-kept", test_words_are_kept);
  g_test_add_func("/video-annotate/moves-stay-in-reach", test_moves_stay_in_reach);
  g_test_add_func("/video-annotate/several-stay-in-reach", test_several_stay_in_reach);
  g_test_add_func("/video-annotate/nudges-stay-in-reach", test_nudges_stay_in_reach);
  g_test_add_func("/video-annotate/resizing-stays-in-reach", test_resizing_stays_in_reach);
  g_test_add_func("/video-annotate/turning-stays-in-reach", test_turning_stays_in_reach);
  g_test_add_func("/video-annotate/words-stay-in-reach", test_words_stay_in_reach);
  g_test_add_func("/video-annotate/comes-back-from-both-sides", test_comes_back_from_both_sides);
  g_test_add_func("/video-annotate/comes-back-from-outside", test_comes_back_from_outside);
  g_test_add_func("/video-annotate/everything-can-be-cut-short", test_everything_can_be_cut_short);
  g_test_add_func("/video-annotate/another-button-ends-a-drag", test_another_button_ends_a_drag);
  g_test_add_func("/video-annotate/another-tool-in-the-middle", test_another_tool_in_the_middle);
  g_test_add_func("/video-annotate/keys-during-a-drag", test_keys_during_a_drag);
  g_test_add_func("/video-annotate/escape-goes-back-a-step", test_escape_goes_back_a_step);
  g_test_add_func("/video-annotate/there-and-back", test_there_and_back);
  g_test_add_func("/video-annotate/a-locked-edit-refuses", test_a_locked_edit_refuses);
  g_test_add_func("/video-annotate/area-changes", test_area_changes);
  g_test_add_func("/video-annotate/area-follows-the-place", test_area_follows_the_place);
  g_test_add_func("/video-annotate/the-nib-is-what-it-draws", test_the_nib_is_what_it_draws);
  g_test_add_func("/video-annotate/cursors", test_cursors);
  g_test_add_func("/video-annotate/deaf-while-inactive", test_deaf_while_inactive);
}

int
main(int    argc,
     char **argv)
{
  return window_test_main(argc, argv, test_add_all);
}
