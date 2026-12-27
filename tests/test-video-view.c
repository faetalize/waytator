//the picture of a video as the view puts it on screen, from an edit made here and a frame that is red on its left half
//and blue on its right, drawn on a Broadway display of the test's own
#include "window-test.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>

#include "waytator-annotate.h"
#include "waytator-stroke.h"
#include "waytator-video-overlay.h"
#include "waytator-video-player.h"
#include "waytator-video-view.h"

#define TEST_WIDTH 64
#define TEST_HEIGHT 48
#define TEST_RED 0xffff0000
#define TEST_BLUE 0xff0000ff
#define TEST_GREEN 0xff00ff00
#define TEST_WHITE 0xffffffff

//how many pixels of the screen a unit of the window takes. Broadway only has whole ones, so this answers the view in
//place of GTK, the way a Wayland surface does
static double test_scale = 1.0;

double
gdk_surface_get_scale(GdkSurface *surface)
{
  (void) surface;

  return test_scale;
}

typedef struct {
  WaytatorVideoEdit *edit;
  GtkWidget *window;
  WaytatorVideoView *view;
  GdkTexture *frame;
} TestView;

//ten seconds at 10 frames a second
static WaytatorVideoFrames *
test_frames_new(void)
{
  WaytatorVideoFrames *frames = waytator_video_frames_new(100);

  for (guint i = 0; i < 100; i++) {
    frames->pts[i] = i * WAYTATOR_VIDEO_SECOND / 10;
    frames->keyframe[i] = TRUE;
  }
  frames->duration = 10 * WAYTATOR_VIDEO_SECOND;
  frames->rate_num = 10;
  frames->rate_den = 1;
  return frames;
}

//such a video, shown in a window
static TestView
test_view_new(void)
{
  g_autoptr(WaytatorVideoFrames) frames = test_frames_new();
  g_autoptr(GBytes) pixels = NULL;
  guint32 *data = g_new(guint32, TEST_WIDTH * TEST_HEIGHT);
  TestView test;

  for (int i = 0; i < TEST_WIDTH * TEST_HEIGHT; i++)
    data[i] = i % TEST_WIDTH < TEST_WIDTH / 2 ? TEST_RED : TEST_BLUE;
  pixels = g_bytes_new_take(data, TEST_WIDTH * TEST_HEIGHT * 4);
  test.frame = gdk_memory_texture_new(TEST_WIDTH, TEST_HEIGHT, GDK_MEMORY_DEFAULT, pixels, TEST_WIDTH * 4);

  test.edit = waytator_video_edit_new(frames, TEST_WIDTH, TEST_HEIGHT, FALSE);
  test.view = WAYTATOR_VIDEO_VIEW(waytator_video_view_new());
  waytator_video_view_set_edit(test.view, test.edit);
  test.window = gtk_window_new();
  gtk_window_set_default_size(GTK_WINDOW(test.window), 320, 300);
  gtk_window_set_child(GTK_WINDOW(test.window), GTK_WIDGET(test.view));
  gtk_window_present(GTK_WINDOW(test.window));
  while (!gtk_widget_get_mapped(GTK_WIDGET(test.view)) || gtk_widget_get_width(GTK_WIDGET(test.view)) == 0)
    g_main_context_iteration(NULL, TRUE);
  return test;
}

static void
test_view_clear(TestView *test)
{
  //the view goes with its window, so nothing of it can hold on to it, or its thread would never end
  g_object_add_weak_pointer(G_OBJECT(test->view), (gpointer *) &test->view);
  gtk_window_destroy(GTK_WINDOW(test->window));
  for (int i = 0; i < 100 && test->view != NULL; i++) {
    g_main_context_iteration(NULL, FALSE);
    g_usleep(1000);
  }
  g_assert_null(test->view);
  g_clear_object(&test->edit);
  g_clear_object(&test->frame);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(TestView, test_view_clear)

//what the view draws at a point of it, 0 where it leaves the window showing
static guint32
test_view_pixel(TestView *test,
                double    x,
                double    y)
{
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GskRenderNode) node = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  GtkSnapshot *snapshot = gtk_snapshot_new();
  guint32 pixel;

  GTK_WIDGET_GET_CLASS(test->view)->snapshot(GTK_WIDGET(test->view), snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  if (node == NULL)
    return 0;

  g_assert_true(gsk_renderer_realize_for_display(renderer, gdk_display_get_default(), NULL));
  texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(floor(x), floor(y), 1, 1));
  gdk_texture_download(texture, (guchar *) &pixel, sizeof pixel);
  gsk_renderer_unrealize(renderer);
  return pixel;
}

//the id of the segment at a time
static guint
test_segment(TestView *test,
             gint64    time)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(test->edit);

  return waytator_video_state_get_segment(state, waytator_video_state_segment_at(state, time))->id;
}

//a frame shows with the flips of the segment it is from, also in the moment after a cut, when the segments have moved up
//in the list and the frame for the new edit hasn't come yet
static void
test_frame_keeps_its_segment(void)
{
  g_auto(TestView) test = test_view_new();
  const WaytatorVideoSegment flipped = { .flip_horizontal = TRUE };
  const double x = gtk_widget_get_width(GTK_WIDGET(test.view)) / 2.0 - 40.0;
  const double y = gtk_widget_get_height(GTK_WIDGET(test.view)) / 2.0;

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  g_assert_cmphex(test_view_pixel(&test, x, y), ==, TEST_RED);

  g_assert_true(waytator_video_edit_set(test.edit, 5 * WAYTATOR_VIDEO_SECOND, 10 * WAYTATOR_VIDEO_SECOND, &flipped,
                                        WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL));
  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 5 * WAYTATOR_VIDEO_SECOND));
  g_assert_cmphex(test_view_pixel(&test, x, y), ==, TEST_BLUE);

  g_assert_true(waytator_video_edit_remove(test.edit, 0, 5 * WAYTATOR_VIDEO_SECOND));
  g_assert_cmphex(test_view_pixel(&test, x, y), ==, TEST_BLUE);
}

//a cut can take the segment of the frame away altogether. the next frame is from the one under the playhead, so its flips
//are the ones to go by until that comes
static void
test_frame_of_a_segment_that_is_gone(void)
{
  g_auto(TestView) test = test_view_new();
  const WaytatorVideoSegment flipped = { .flip_horizontal = TRUE };
  const double x = gtk_widget_get_width(GTK_WIDGET(test.view)) / 2.0 - 40.0;
  const double y = gtk_widget_get_height(GTK_WIDGET(test.view)) / 2.0;

  g_assert_true(waytator_video_edit_set(test.edit, 5 * WAYTATOR_VIDEO_SECOND, 10 * WAYTATOR_VIDEO_SECOND, &flipped,
                                        WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL));
  g_assert_true(waytator_video_edit_split(test.edit, 2 * WAYTATOR_VIDEO_SECOND));
  waytator_video_view_set_position(test.view, 3 * WAYTATOR_VIDEO_SECOND);
  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 3 * WAYTATOR_VIDEO_SECOND));
  g_assert_cmphex(test_view_pixel(&test, x, y), ==, TEST_RED);

  g_assert_true(waytator_video_edit_remove(test.edit, 2 * WAYTATOR_VIDEO_SECOND, 5 * WAYTATOR_VIDEO_SECOND));
  g_assert_cmphex(test_view_pixel(&test, x, y), ==, TEST_BLUE);
}

//the objects go by the step the time falls in, never by a moment inside one
static void
test_position_is_a_step(void)
{
  g_auto(TestView) test = test_view_new();

  waytator_video_view_set_position(test.view, WAYTATOR_VIDEO_SECOND + 99000);
  g_assert_cmpint(waytator_video_view_get_position(test.view), ==, WAYTATOR_VIDEO_SECOND);
  waytator_video_view_set_position(test.view, 10 * WAYTATOR_VIDEO_SECOND);
  g_assert_cmpint(waytator_video_view_get_position(test.view), ==, 99 * WAYTATOR_VIDEO_SECOND / 10);
}

//the picture stays clear of the options that float over the bottom while annotating, and its place says so
static void
test_annotating_leaves_room(void)
{
  g_auto(TestView) test = test_view_new();
  const int width = gtk_widget_get_width(GTK_WIDGET(test.view));
  const int height = gtk_widget_get_height(GTK_WIDGET(test.view));
  WaytatorVideoPlace place;

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_cmpfloat_with_epsilon(place.y + place.height / 2.0, height / 2.0, 0.001);

  //in a short view the picture gets all the rest
  waytator_video_view_set_annotating(test.view, TRUE, height - 100);
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_cmpfloat_with_epsilon(place.y, 0.0, 0.001);
  g_assert_cmpfloat_with_epsilon(place.y + place.height, 100.0, 0.001);
  g_assert_cmpfloat_with_epsilon(place.x + place.width / 2.0, width / 2.0, 0.001);
  g_assert_cmphex(test_view_pixel(&test, width / 2.0 - 10.0, place.height - 6.0), ==, TEST_RED);
  g_assert_cmphex(test_view_pixel(&test, width / 2.0 - 10.0, place.height + 2.0), ==, 0);

  //in a higher one too, though the knob of what is selected at its top then doesn't fit
  waytator_video_view_set_annotating(test.view, TRUE, height - 160);
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_cmpfloat_with_epsilon(place.y, 0.0, 0.001);
  g_assert_cmpfloat_with_epsilon(place.height, 160.0, 0.001);
  //height that is left over anyway goes over it first, up to what the knob takes, and then to both sides alike
  gtk_window_set_default_size(GTK_WINDOW(test.window), 320, 500);
  while (gtk_widget_get_height(GTK_WIDGET(test.view)) < height + 100)
    g_main_context_iteration(NULL, TRUE);
  waytator_video_view_set_annotating(test.view, TRUE, 100);
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_cmpfloat(place.y, >, 60.0);
  g_assert_cmpfloat_with_epsilon(place.y + place.height / 2.0,
                                 (gtk_widget_get_height(GTK_WIDGET(test.view)) - 100) / 2.0, 0.001);

  waytator_video_view_set_annotating(test.view, TRUE, 10000);
  g_assert_false(waytator_video_view_get_place(test.view, &place));
  waytator_video_view_set_annotating(test.view, FALSE, 10000);
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_cmpfloat_with_epsilon(place.y + place.height / 2.0, gtk_widget_get_height(GTK_WIDGET(test.view)) / 2.0, 0.001);

  waytator_video_view_set_cropping(test.view, TRUE);
  g_assert_false(waytator_video_view_get_place(test.view, &place));
}

//the gesture that drags the crop, to have it go through a drag without a pointer
static GtkGesture *
test_crop_gesture(TestView *test)
{
  g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(GTK_WIDGET(test->view));

  for (guint i = 0; i < g_list_model_get_n_items(controllers); i++) {
    g_autoptr(GtkEventController) controller = g_list_model_get_item(controllers, i);

    if (GTK_IS_GESTURE_DRAG(controller))
      return GTK_GESTURE(controller);
  }
  g_assert_not_reached();
}

//a drag from the corner of the view, clear of the picture, to its middle, which makes a new crop
static void
test_crop_drag_begin(TestView *test)
{
  g_signal_emit_by_name(test_crop_gesture(test), "drag-begin", 2.0, 2.0);
}

static void
test_crop_drag_move_and_end(TestView *test)
{
  const double x = gtk_widget_get_width(GTK_WIDGET(test->view)) / 2.0 - 2.0;
  const double y = gtk_widget_get_height(GTK_WIDGET(test->view)) / 2.0 - 2.0;

  g_signal_emit_by_name(test_crop_gesture(test), "drag-update", x, y);
  g_signal_emit_by_name(test_crop_gesture(test), "drag-end", x, y);
}

//the crop is the part of the picture that is seen in its box, however the video is turned
static void
test_crop_drag_on_a_turned_video(void)
{
  g_auto(TestView) test = test_view_new();
  const double width = gtk_widget_get_width(GTK_WIDGET(test.view));
  const double height = gtk_widget_get_height(GTK_WIDGET(test.view));

  waytator_video_view_set_cropping(test.view, TRUE);
  for (int rotation = 0; rotation < 4; rotation++) {
    //where the source has what is seen at the top left
    const gboolean at_right = rotation == 2 || rotation == 3;
    const gboolean at_bottom = rotation == 1 || rotation == 2;
    WaytatorVideoCrop drawn;

    g_test_message("rotation %d", rotation);
    waytator_video_edit_set_rotation(test.edit, rotation);
    //from beyond the top left corner to a little past the middle
    g_signal_emit_by_name(test_crop_gesture(&test), "drag-begin", 2.0, 2.0);
    g_signal_emit_by_name(test_crop_gesture(&test), "drag-update", 0.6 * width, 0.6 * height);
    g_signal_emit_by_name(test_crop_gesture(&test), "drag-end", 0.6 * width, 0.6 * height);
    {
      g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(test.edit);

      drawn = waytator_video_state_get_crop(state);
    }
    g_assert_cmpint(drawn.width, >, TEST_WIDTH / 2);
    g_assert_cmpint(drawn.width, <, TEST_WIDTH);
    g_assert_cmpint(drawn.height, >, TEST_HEIGHT / 2);
    g_assert_cmpint(drawn.height, <, TEST_HEIGHT);
    //the edit takes even numbers only
    g_assert_cmpint(ABS(drawn.x - (at_right ? TEST_WIDTH - drawn.width : 0)), <=, 2);
    g_assert_cmpint(ABS(drawn.y - (at_bottom ? TEST_HEIGHT - drawn.height : 0)), <=, 2);

    //then all of it as far down and to the right as it goes, which is the opposite corner
    g_signal_emit_by_name(test_crop_gesture(&test), "drag-begin", 0.4 * width, 0.4 * height);
    g_signal_emit_by_name(test_crop_gesture(&test), "drag-update", width, height);
    g_signal_emit_by_name(test_crop_gesture(&test), "drag-end", width, height);
    {
      g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(test.edit);
      const WaytatorVideoCrop moved = waytator_video_state_get_crop(state);

      g_assert_cmpint(ABS(moved.width - drawn.width), <=, 2);
      g_assert_cmpint(ABS(moved.height - drawn.height), <=, 2);
      g_assert_cmpint(ABS(moved.x - (at_right ? 0 : TEST_WIDTH - drawn.width)), <=, 2);
      g_assert_cmpint(ABS(moved.y - (at_bottom ? 0 : TEST_HEIGHT - drawn.height)), <=, 2);
    }
  }
}

//the video can close while the crop is held: replacing the original opens it again once the export is done, whether or
//not the button is still down. the drag is over with the video then, and doesn't go on in the next one
static void
test_crop_drag_ends_with_the_video(void)
{
  g_auto(TestView) test = test_view_new();
  g_autoptr(WaytatorVideoFrames) frames = test_frames_new();
  g_autoptr(WaytatorVideoEdit) next = waytator_video_edit_new(frames, TEST_WIDTH, TEST_HEIGHT, FALSE);

  waytator_video_view_set_cropping(test.view, TRUE);
  test_crop_drag_begin(&test);
  waytator_video_view_set_edit(test.view, NULL);
  test_crop_drag_move_and_end(&test);
  g_assert_false(waytator_video_edit_can_undo(test.edit));

  waytator_video_view_set_edit(test.view, test.edit);
  test_crop_drag_begin(&test);
  waytator_video_view_set_edit(test.view, next);
  test_crop_drag_move_and_end(&test);
  g_assert_false(waytator_video_edit_can_undo(next));

  //with nothing in the way it crops, as one step
  test_crop_drag_begin(&test);
  test_crop_drag_move_and_end(&test);
  g_assert_true(waytator_video_edit_undo(next));
  g_assert_false(waytator_video_edit_can_undo(next));

  //a key can turn cropping off with the button still down
  test_crop_drag_begin(&test);
  waytator_video_view_set_cropping(test.view, FALSE);
  test_crop_drag_move_and_end(&test);
  g_assert_false(waytator_video_edit_can_undo(next));
}

//----- objects

//how the frame is shown and what is over it at once, before the main loop has run and anything new can have been drawn
static guint32
test_source_pixel(TestView *test,
                  double    x,
                  double    y)
{
  WaytatorVideoPlace place;

  g_assert_true(waytator_video_view_get_place(test->view, &place));
  waytator_video_place_point_to_target(&place, &x, &y);
  return test_view_pixel(test, x, y);
}

static int
test_difference(guint32 first,
                guint32 second)
{
  int difference = 0;

  for (int shift = 0; shift < 32; shift += 8)
    difference = MAX(difference, abs((int) (first >> shift & 0xff) - (int) (second >> shift & 0xff)));
  return difference;
}

//waits for a point of the source to come out in a color
static void
test_wait_pixel(TestView *test,
                double    x,
                double    y,
                guint32   color)
{
  const gint64 end = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;

  while (test_source_pixel(test, x, y) != color) {
    if (g_get_monotonic_time() > end)
      g_assert_cmphex(test_source_pixel(test, x, y), ==, color);
    g_main_context_iteration(NULL, FALSE);
    g_usleep(1000);
  }
}

static void
test_run(guint milliseconds)
{
  const gint64 end = g_get_monotonic_time() + milliseconds * 1000;

  while (g_get_monotonic_time() < end) {
    if (!g_main_context_iteration(NULL, FALSE))
      g_usleep(1000);
  }
}

//a filled rectangle without an outline, so its edges are where its points are
static WaytatorVideoObject *
test_box_new(guint32 color,
             double  left,
             double  top,
             double  right,
             double  bottom)
{
  const GdkRGBA none = { 0, 0, 0, 0 };
  const GdkRGBA fill = { (color >> 16 & 0xff) / 255.0f, (color >> 8 & 0xff) / 255.0f, (color & 0xff) / 255.0f, 1 };
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_RECTANGLE, 1, &none, &fill, 0);

  waytator_stroke_add_point(stroke, left, top);
  waytator_stroke_add_point(stroke, right, bottom);
  return waytator_video_object_new(stroke);
}

static guint
test_add_box(TestView *test,
             gint64    start,
             gint64    end,
             guint32   color,
             double    left,
             double    top,
             double    right,
             double    bottom)
{
  g_autoptr(WaytatorVideoObject) object = test_box_new(color, left, top, right, bottom);
  const guint id = waytator_video_edit_add_object(test->edit, object, start, end);

  g_assert_cmpuint(id, !=, 0);
  return id;
}

//an object shows for exactly the steps it lasts, also while the same frame of the source is held all along
static void
test_objects_come_and_go(void)
{
  g_auto(TestView) test = test_view_new();

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_add_box(&test, WAYTATOR_VIDEO_SECOND, 2 * WAYTATOR_VIDEO_SECOND, TEST_GREEN, 4, 4, 28, 40);
  g_assert_cmphex(test_source_pixel(&test, 16, 20), ==, TEST_RED);

  waytator_video_view_set_position(test.view, WAYTATOR_VIDEO_SECOND);
  test_wait_pixel(&test, 16, 20, TEST_GREEN);
  g_assert_cmphex(test_source_pixel(&test, 30, 20), ==, TEST_RED);
  g_assert_cmphex(test_source_pixel(&test, 48, 20), ==, TEST_BLUE);

  waytator_video_view_set_position(test.view, 2 * WAYTATOR_VIDEO_SECOND - 1000);
  g_assert_cmphex(test_source_pixel(&test, 16, 20), ==, TEST_GREEN);
  waytator_video_view_set_position(test.view, 2 * WAYTATOR_VIDEO_SECOND);
  g_assert_cmphex(test_source_pixel(&test, 16, 20), ==, TEST_RED);
  waytator_video_view_set_position(test.view, WAYTATOR_VIDEO_SECOND - 1000);
  g_assert_cmphex(test_source_pixel(&test, 16, 20), ==, TEST_RED);
}

//slower footage before an object can leave its end inside a step. it goes by the start of the step then, as the frame does
//and as it will in the file, and not by where in the step the clock is
static void
test_objects_go_by_steps(void)
{
  g_auto(TestView) test = test_view_new();
  const WaytatorVideoSegment slower = { .speed = 0.7 };
  const guint id = test_add_box(&test, 3 * WAYTATOR_VIDEO_SECOND, 4 * WAYTATOR_VIDEO_SECOND, TEST_GREEN, 4, 4, 28, 40);
  g_autoptr(WaytatorVideoState) state = NULL;
  gint64 end;
  gint64 step;

  waytator_video_edit_set(test.edit, WAYTATOR_VIDEO_SECOND, 2 * WAYTATOR_VIDEO_SECOND, &slower,
                          WAYTATOR_VIDEO_FIELD_SPEED);
  state = waytator_video_edit_get_state(test.edit);
  end = waytator_video_objects_find(waytator_video_state_get_objects(state), id)->end;
  step = waytator_video_state_snap_time(state, end);
  g_assert_cmpint(end - step, >, 10000);

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, step));
  waytator_video_view_set_position(test.view, step);
  test_wait_pixel(&test, 16, 20, TEST_GREEN);
  waytator_video_view_set_position(test.view, end + 1000);
  g_assert_cmphex(test_source_pixel(&test, 16, 20), ==, TEST_GREEN);
  waytator_video_view_set_position(test.view, step + WAYTATOR_VIDEO_SECOND / 10);
  g_assert_cmphex(test_source_pixel(&test, 16, 20), ==, TEST_RED);
}

static void (*test_snapshot)(GtkWidget *widget, GtkSnapshot *snapshot);
static guint test_n_snapshots;

static void
test_count_snapshot(GtkWidget   *widget,
                    GtkSnapshot *snapshot)
{
  test_n_snapshots++;
  test_snapshot(widget, snapshot);
}

//how often the view was drawn for a new frame of the window. GTK keeps what a widget drew until the widget asks to be
//drawn again, so that is once or not at all
static guint
test_paint(TestView *test)
{
  g_autoptr(GskRenderNode) node = NULL;
  GtkSnapshot *snapshot = gtk_snapshot_new();

  test_n_snapshots = 0;
  gtk_widget_snapshot_child(test->window, GTK_WIDGET(test->view), snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  return test_n_snapshots;
}

//the view draws itself again when an object comes or goes, and not for a playhead that moves over a held frame
static void
test_draws_only_when_needed(void)
{
  g_auto(TestView) test = test_view_new();
  gboolean painted = FALSE;
  gint64 end;

  test_snapshot = GTK_WIDGET_GET_CLASS(test.view)->snapshot;
  GTK_WIDGET_GET_CLASS(test.view)->snapshot = test_count_snapshot;
  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_add_box(&test, 5 * WAYTATOR_VIDEO_SECOND, 6 * WAYTATOR_VIDEO_SECOND, TEST_GREEN, 4, 4, 28, 40);
  g_assert_cmpuint(test_paint(&test), ==, 1);
  for (gint64 time = 0; time < 5 * WAYTATOR_VIDEO_SECOND; time += 40000) {
    waytator_video_view_set_position(test.view, time);
    test_run(1);
    g_assert_cmpuint(test_paint(&test), ==, 0);
  }

  waytator_video_view_set_position(test.view, 5 * WAYTATOR_VIDEO_SECOND);
  g_assert_cmpuint(test_paint(&test), ==, 1);
  waytator_video_view_set_position(test.view, 6 * WAYTATOR_VIDEO_SECOND);
  g_assert_cmpuint(test_paint(&test), ==, 1);

  //and once the worker has drawn what shows
  waytator_video_view_set_position(test.view, 5 * WAYTATOR_VIDEO_SECOND);
  test_add_box(&test, 5 * WAYTATOR_VIDEO_SECOND, 6 * WAYTATOR_VIDEO_SECOND, TEST_WHITE, 4, 4, 28, 40);
  g_assert_cmpuint(test_paint(&test), ==, 1);
  end = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
  while (!painted && g_get_monotonic_time() < end) {
    test_run(1);
    painted = test_paint(&test) > 0;
  }
  g_assert_true(painted);
  g_assert_cmphex(test_source_pixel(&test, 16, 20), ==, TEST_WHITE);
  GTK_WIDGET_GET_CLASS(test.view)->snapshot = test_snapshot;
}

//another video starts at its beginning, wherever the playhead was in the one before
static void
test_another_video_starts_over(void)
{
  g_auto(TestView) test = test_view_new();
  g_autoptr(WaytatorVideoFrames) frames = test_frames_new();
  g_autoptr(WaytatorVideoEdit) next = waytator_video_edit_new(frames, TEST_WIDTH, TEST_HEIGHT, FALSE);

  waytator_video_view_set_position(test.view, 5 * WAYTATOR_VIDEO_SECOND);
  g_assert_cmpint(waytator_video_view_get_position(test.view), ==, 5 * WAYTATOR_VIDEO_SECOND);
  waytator_video_view_set_edit(test.view, NULL);
  waytator_video_view_set_edit(test.view, next);
  g_assert_cmpint(waytator_video_view_get_position(test.view), ==, 0);
}

//an object lies on the same part of the picture however that is cropped, turned and flipped, also while cropping
static void
test_objects_follow_the_picture(void)
{
  static const WaytatorVideoCrop crops[] = { { 0, 0, TEST_WIDTH, TEST_HEIGHT }, { 10, 6, 40, 32 } };

  for (guint i = 0; i < 2 * 4 * 4; i++) {
    const WaytatorVideoCrop crop = crops[i % 2];
    const WaytatorVideoSegment flips = { .flip_horizontal = i / 8 % 2 == 1, .flip_vertical = i / 16 == 1 };
    g_auto(TestView) test = test_view_new();
    WaytatorVideoPlace place;

    waytator_video_edit_set_crop(test.edit, &crop);
    waytator_video_edit_set_rotation(test.edit, i / 2 % 4);
    waytator_video_edit_set(test.edit, 0, 10 * WAYTATOR_VIDEO_SECOND, &flips,
                            WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
    test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 14, 9, 38, 21);
    waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
    test_wait_pixel(&test, 20, 15, TEST_GREEN);

    for (int y = crop.y + 1; y < crop.y + crop.height; y += 3) {
      for (int x = crop.x + 1; x < crop.x + crop.width; x += 3) {
        const gboolean inside = x > 14 && x < 38 && y > 9 && y < 21;

        if (x == 14 || x == 38 || x == 32 || y == 9 || y == 21)
          continue;
        g_assert_cmphex(test_source_pixel(&test, x, y), ==, inside ? TEST_GREEN : x < 32 ? TEST_RED : TEST_BLUE);
      }
    }

    g_assert_true(waytator_video_view_get_place(test.view, &place));
    waytator_video_view_set_cropping(test.view, TRUE);
    {
      const double width = gtk_widget_get_width(GTK_WIDGET(test.view));
      const double height = gtk_widget_get_height(GTK_WIDGET(test.view));
      const gboolean sideways = i / 2 % 2 == 1;
      const double scale = MIN((width - 48) / (sideways ? TEST_HEIGHT : TEST_WIDTH),
                               (height - 48) / (sideways ? TEST_WIDTH : TEST_HEIGHT));
      const gint64 end = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
      g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(test.edit);
      double x = 20;
      double y = 15;

      place = waytator_video_place_new_cropping(state,
                                                (width - (sideways ? TEST_HEIGHT : TEST_WIDTH) * scale) / 2.0,
                                                (height - (sideways ? TEST_WIDTH : TEST_HEIGHT) * scale) / 2.0,
                                                (sideways ? TEST_HEIGHT : TEST_WIDTH) * scale,
                                                (sideways ? TEST_WIDTH : TEST_HEIGHT) * scale);
      waytator_video_place_point_to_target(&place, &x, &y);
      while (test_view_pixel(&test, x, y) != TEST_GREEN && g_get_monotonic_time() < end)
        test_run(5);
      g_assert_cmphex(test_view_pixel(&test, x, y), ==, TEST_GREEN);
    }
  }
}

//what the list says of one object, for set_dragged
static GArray *
test_dragged(guint                id,
             WaytatorVideoObject *object)
{
  GArray *objects = waytator_video_objects_new();

  waytator_video_objects_add(objects, id, 0, 0, object);
  return objects;
}

//a drag shows at once: moved, with the picture there is of the object. it isn't in the edit, goes back when it is called
//off, and stays where it is without a gap when it is kept
static void
test_dragged_objects_move_at_once(void)
{
  g_auto(TestView) test = test_view_new();
  const guint id = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 4, 4, 14, 14);
  const guint later = test_add_box(&test, 5 * WAYTATOR_VIDEO_SECOND, 6 * WAYTATOR_VIDEO_SECOND, TEST_WHITE, 4, 4, 9, 9);
  g_autoptr(WaytatorVideoObject) moved = test_box_new(TEST_GREEN, 44, 24, 54, 34);
  g_autoptr(WaytatorVideoObject) resized = test_box_new(TEST_GREEN, 4, 4, 30, 44);
  g_autoptr(GArray) resizing = NULL;
  g_autoptr(GArray) dragged = test_dragged(id, moved);

  waytator_video_objects_add(dragged, later, 0, 0, moved);
  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_wait_pixel(&test, 9, 9, TEST_GREEN);

  waytator_video_view_set_dragged(test.view, dragged, TRUE);
  g_assert_cmphex(test_source_pixel(&test, 9, 9), ==, TEST_RED);
  g_assert_cmphex(test_source_pixel(&test, 45, 25), ==, TEST_GREEN);
  g_assert_cmphex(test_source_pixel(&test, 53, 33), ==, TEST_GREEN);
  g_assert_cmphex(test_source_pixel(&test, 56, 33), ==, TEST_BLUE);

  waytator_video_view_set_dragged(test.view, NULL, FALSE);
  g_assert_cmphex(test_source_pixel(&test, 9, 9), ==, TEST_GREEN);
  g_assert_cmphex(test_source_pixel(&test, 49, 29), ==, TEST_BLUE);

  //a move right after another kind of drag goes by what the edit has too
  resizing = test_dragged(id, resized);
  waytator_video_view_set_dragged(test.view, resizing, FALSE);
  test_wait_pixel(&test, 28, 40, TEST_GREEN);
  waytator_video_view_set_dragged(test.view, dragged, TRUE);
  g_assert_cmphex(test_source_pixel(&test, 28, 40), ==, TEST_RED);
  g_assert_cmphex(test_source_pixel(&test, 49, 29), ==, TEST_GREEN);

  g_assert_true(waytator_video_edit_set_objects(test.edit, &id, &moved, 1));
  waytator_video_view_set_dragged(test.view, NULL, FALSE);
  g_assert_cmphex(test_source_pixel(&test, 49, 29), ==, TEST_GREEN);
  g_assert_cmphex(test_source_pixel(&test, 9, 9), ==, TEST_RED);
  test_run(100);
  g_assert_cmphex(test_source_pixel(&test, 49, 29), ==, TEST_GREEN);
}

//anything but a move shows what was drawn last until the new one is drawn, and never a gap
static void
test_the_old_picture_stands_in(void)
{
  g_auto(TestView) test = test_view_new();
  const guint id = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 4, 4, 14, 14);
  g_autoptr(WaytatorVideoObject) resized = test_box_new(TEST_GREEN, 4, 4, 60, 40);
  g_autoptr(WaytatorVideoObject) recolored = test_box_new(TEST_WHITE, 4, 4, 60, 40);
  g_autoptr(GArray) dragged = test_dragged(id, resized);

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_wait_pixel(&test, 9, 9, TEST_GREEN);

  waytator_video_view_set_dragged(test.view, dragged, FALSE);
  g_assert_cmphex(test_source_pixel(&test, 9, 9), ==, TEST_GREEN);
  g_assert_cmphex(test_source_pixel(&test, 50, 30), ==, TEST_BLUE);
  test_wait_pixel(&test, 50, 30, TEST_GREEN);

  //called off. it is the edit's own look that stands in from then on, also at another place
  waytator_video_view_set_dragged(test.view, NULL, FALSE);
  g_assert_cmphex(test_source_pixel(&test, 50, 30), ==, TEST_BLUE);
  waytator_video_view_set_annotating(test.view, TRUE, 40);
  g_assert_cmphex(test_source_pixel(&test, 9, 9), ==, TEST_GREEN);
  g_assert_cmphex(test_source_pixel(&test, 50, 30), ==, TEST_BLUE);
  waytator_video_view_set_annotating(test.view, FALSE, 0);
  g_assert_true(waytator_video_edit_set_objects(test.edit, &id, &recolored, 1));
  g_assert_cmphex(test_source_pixel(&test, 9, 9), ==, TEST_GREEN);
  test_wait_pixel(&test, 50, 30, TEST_WHITE);

  //stretched to another place, before anything can be drawn for it
  waytator_video_view_set_annotating(test.view, TRUE, gtk_widget_get_height(GTK_WIDGET(test.view)) / 2);
  g_assert_cmphex(test_source_pixel(&test, 6, 6), ==, TEST_WHITE);
  g_assert_cmphex(test_source_pixel(&test, 58, 38), ==, TEST_WHITE);
  g_assert_cmphex(test_source_pixel(&test, 62, 42), ==, TEST_BLUE);
  g_assert_true(waytator_video_edit_set_rotation(test.edit, 1));
  g_assert_cmphex(test_source_pixel(&test, 6, 6), ==, TEST_WHITE);
  g_assert_cmphex(test_source_pixel(&test, 58, 38), ==, TEST_WHITE);
  g_assert_cmphex(test_source_pixel(&test, 62, 42), ==, TEST_BLUE);
}

//where the view starts on the window's surface, which has the window's shadow around it
static graphene_point_t
test_origin(TestView *test)
{
  graphene_point_t origin;
  double x;
  double y;

  g_assert_true(gtk_widget_compute_point(GTK_WIDGET(test->view), test->window, &GRAPHENE_POINT_INIT(0, 0), &origin));
  gtk_native_get_surface_transform(GTK_NATIVE(test->window), &x, &y);
  return GRAPHENE_POINT_INIT(origin.x + x, origin.y + y);
}

//whether the window shows a layer pixel for pixel, moved by whole ones, over a black frame
static gboolean
test_shows_layer(TestView                 *test,
                 const WaytatorVideoLayer *layer,
                 int                       dx,
                 int                       dy)
{
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GskRenderNode) node = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  const int width = cairo_image_surface_get_width(layer->surface);
  const int height = cairo_image_surface_get_height(layer->surface);
  const int stride = cairo_image_surface_get_stride(layer->surface);
  const guint8 *expected = cairo_image_surface_get_data(layer->surface);
  g_autofree guint32 *drawn = g_new(guint32, (gsize) width * height);
  GtkSnapshot *snapshot = gtk_snapshot_new();
  const graphene_point_t origin = test_origin(test);
  int worst = 0;

  gtk_snapshot_scale(snapshot, test_scale, test_scale);
  gtk_snapshot_translate(snapshot, &origin);
  GTK_WIDGET_GET_CLASS(test->view)->snapshot(GTK_WIDGET(test->view), snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  g_assert_true(gsk_renderer_realize_for_display(renderer, gdk_display_get_default(), NULL));
  texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(layer->x + dx, layer->y + dy, width, height));
  gdk_texture_download(texture, (guchar *) drawn, (gsize) width * 4);
  gsk_renderer_unrealize(renderer);

  for (int y = 0; y < height; y++) {
    const guint32 *row = (const guint32 *) (expected + (gsize) y * stride);

    for (int x = 0; x < width; x++)
      worst = MAX(worst, test_difference(drawn[(gsize) y * width + x], row[x] | 0xff000000));
  }
  return worst <= 3;
}

//objects land on whole pixels of the screen whatever its scale and wherever the view is on the window, dragged ones too,
//or their edges would go soft
static void
test_sharp_at_any_scale(void)
{
  static const double scales[] = { 1.0, 1.25, 1.5, 1.75, 2.0 };

  for (guint i = 0; i < G_N_ELEMENTS(scales); i++) {
    g_auto(TestView) test = test_view_new();
    const guint32 black = 0xff000000;
    g_autoptr(GBytes) pixels = g_bytes_new(&black, 4);
    const GdkRGBA white = { 1, 1, 1, 1 };
    g_autoptr(WaytatorStroke) stroke = waytator_stroke_new(WAYTATOR_TOOL_CIRCLE, 0.6, &white, &(GdkRGBA) { 0 }, 0);
    g_autoptr(WaytatorVideoObject) object = NULL;
    g_autoptr(WaytatorVideoObject) moved = NULL;
    g_autoptr(WaytatorVideoLayer) layer = NULL;
    g_autoptr(GArray) dragged = NULL;
    WaytatorVideoPlace place;
    double dx = 3.37;
    double dy = 5.21;
    const int height = gtk_widget_get_height(GTK_WIDGET(test.view));
    guint id;

    test_scale = scales[i];
    gtk_widget_set_margin_top(GTK_WIDGET(test.view), 13);
    gtk_widget_set_margin_start(GTK_WIDGET(test.view), 7);
    waytator_stroke_add_point(stroke, 10.3, 9.1);
    waytator_stroke_add_point(stroke, 37.9, 30.7);
    object = waytator_video_object_new(waytator_stroke_copy(stroke));
    waytator_stroke_move(stroke, dx, dy);
    moved = waytator_video_object_new(waytator_stroke_copy(stroke));
    id = waytator_video_edit_add_object(test.edit, object, 0, WAYTATOR_VIDEO_SECOND);
    g_clear_object(&test.frame);
    test.frame = gdk_memory_texture_new(1, 1, GDK_MEMORY_DEFAULT, pixels, 4);
    waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));

    //the window makes room for the margins when it gets to it, and then the place is another one
    for (gint64 end = g_get_monotonic_time() + 20 * G_USEC_PER_SEC; g_get_monotonic_time() < end;) {
      graphene_point_t origin;

      test_run(5);
      origin = test_origin(&test);
      g_assert_true(waytator_video_view_get_place(test.view, &place));
      place = waytator_video_place_to_pixels(&place, origin.x, origin.y, test_scale);
      g_clear_pointer(&layer, waytator_video_layer_unref);
      layer = waytator_video_layer_new(waytator_video_object_get_stroke(object), &place);
      if (gtk_widget_get_height(GTK_WIDGET(test.view)) != height && test_shows_layer(&test, layer, 0, 0))
        break;
    }
    g_assert_true(test_shows_layer(&test, layer, 0, 0));

    dragged = test_dragged(id, moved);
    waytator_video_view_set_dragged(test.view, dragged, TRUE);
    cairo_matrix_transform_distance(&place.to_target, &dx, &dy);
    g_assert_true(test_shows_layer(&test, layer, (int) round(dx), (int) round(dy)));
    test_scale = 1.0;
  }
}

//what the edge of the picture had cut off comes in with a move
static void
test_a_cut_object_is_drawn_whole(void)
{
  g_auto(TestView) test = test_view_new();
  const guint id = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, -20, 4, 4, 14);
  g_autoptr(WaytatorVideoObject) moved = test_box_new(TEST_GREEN, 36, 4, 60, 14);
  g_autoptr(GArray) dragged = test_dragged(id, moved);

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_wait_pixel(&test, 2, 9, TEST_GREEN);
  waytator_video_view_set_dragged(test.view, dragged, TRUE);
  g_assert_cmphex(test_source_pixel(&test, 58, 9), ==, TEST_GREEN);
  test_wait_pixel(&test, 38, 9, TEST_GREEN);
}

//and so does one that was outside of it altogether, which there was nothing to draw of
static void
test_an_object_from_outside_is_drawn(void)
{
  g_auto(TestView) test = test_view_new();
  const guint shown = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 30, 4, 40, 14);
  const guint id = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, -40, 4, -20, 14);
  g_autoptr(WaytatorVideoObject) moved = test_box_new(TEST_GREEN, 4, 4, 24, 14);
  g_autoptr(GArray) dragged = test_dragged(id, moved);

  g_assert_cmpuint(shown, !=, id);
  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  //once the one that shows is drawn, the other one was looked at too
  test_wait_pixel(&test, 35, 9, TEST_GREEN);
  test_run(100);
  test_view_pixel(&test, 0, 0);
  waytator_video_view_set_dragged(test.view, dragged, TRUE);
  test_wait_pixel(&test, 14, 9, TEST_GREEN);
}

//a shape being pulled out, and then in the edit without blinking out in between
static void
test_draft_of_a_shape(void)
{
  g_auto(TestView) test = test_view_new();
  g_autoptr(WaytatorVideoObject) object = test_box_new(TEST_GREEN, 4, 4, 20, 20);
  g_autoptr(WaytatorVideoObject) kept = waytator_video_object_new(waytator_stroke_copy(waytator_video_object_get_stroke(object)));
  guint id;

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  waytator_video_view_set_draft(test.view, waytator_video_object_get_stroke(object));
  test_wait_pixel(&test, 10, 10, TEST_GREEN);
  g_assert_false(waytator_video_edit_can_undo(test.edit));

  id = waytator_video_edit_add_object(test.edit, kept, 0, WAYTATOR_VIDEO_SECOND);
  waytator_video_view_finish_draft(test.view, id);
  g_assert_cmphex(test_source_pixel(&test, 10, 10), ==, TEST_GREEN);
  test_run(100);
  g_assert_cmphex(test_source_pixel(&test, 10, 10), ==, TEST_GREEN);
  g_assert_true(waytator_video_edit_undo(test.edit));
  g_assert_cmphex(test_source_pixel(&test, 10, 10), ==, TEST_RED);

  //called off, and refused by a locked edit
  waytator_video_view_set_draft(test.view, waytator_video_object_get_stroke(object));
  test_wait_pixel(&test, 10, 10, TEST_GREEN);
  waytator_video_view_set_draft(test.view, NULL);
  g_assert_cmphex(test_source_pixel(&test, 10, 10), ==, TEST_RED);
  waytator_video_view_set_draft(test.view, waytator_video_object_get_stroke(object));
  test_wait_pixel(&test, 10, 10, TEST_GREEN);
  waytator_video_view_finish_draft(test.view, 0);
  g_assert_cmphex(test_source_pixel(&test, 10, 10), ==, TEST_RED);
}

//a pen's and a highlighter's line follows the pen at once, over any number of points, looks as it does once it is in the
//edit also where its parts meet, and doesn't blink on the way there
static void
test_draft_of_a_line(void)
{
  static const WaytatorTool tools[] = { WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_MARKER };

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_auto(TestView) test = test_view_new();
    const GdkRGBA green = { 0, 1, 0, 1 };
    g_autoptr(WaytatorStroke) stroke = waytator_stroke_new(tools[i], 6, &green, &green, 0);
    g_autoptr(WaytatorVideoObject) object = NULL;
    guint32 drawn[28];
    guint id;

    waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
    for (int point = 0; point <= 300; point++) {
      waytator_stroke_add_point(stroke, 4 + point * 56 / 300.0, 24);
      if (point == 100) {
        //the last point can be moved on instead of adding one
        waytator_video_view_set_draft(test.view, stroke);
        waytator_stroke_set_last_point(stroke, 4 + 56 / 3.0, 40);
        waytator_video_view_set_draft(test.view, stroke);
        g_assert_cmphex(test_source_pixel(&test, 4 + 56 / 3.0, 36), !=, TEST_RED);
        waytator_stroke_set_last_point(stroke, 4 + 56 / 3.0, 24);
      }
      waytator_video_view_set_draft(test.view, stroke);
      if (point % 20 == 0 && point > 60)
        g_assert_cmphex(test_source_pixel(&test, 4 + point * 56 / 300.0, 24), !=, point < 150 ? TEST_RED : TEST_BLUE);
    }
    g_assert_cmphex(test_source_pixel(&test, 4 + 56 / 3.0, 36), ==, TEST_RED);
    for (guint n = 0; n < G_N_ELEMENTS(drawn); n++)
      drawn[n] = test_source_pixel(&test, 5 + n * 2, 24);

    object = waytator_video_object_new(waytator_stroke_copy(stroke));
    id = waytator_video_edit_add_object(test.edit, object, 0, WAYTATOR_VIDEO_SECOND);
    waytator_video_view_finish_draft(test.view, id);
    //the next one can begin before that is drawn
    waytator_stroke_move(stroke, 0, 16);
    waytator_video_view_set_draft(test.view, stroke);
    for (guint n = 0; n < G_N_ELEMENTS(drawn); n++) {
      g_assert_cmphex(test_source_pixel(&test, 5 + n * 2, 24), ==, drawn[n]);
      g_assert_cmphex(test_source_pixel(&test, 5 + n * 2, 40), ==, drawn[n]);
    }
    waytator_video_view_set_draft(test.view, NULL);
    test_run(200);
    for (guint n = 0; n < G_N_ELEMENTS(drawn); n++)
      g_assert_cmpint(test_difference(test_source_pixel(&test, 5 + n * 2, 24), drawn[n]), <=, 2);

    //drawn from the edit by now, with nothing left of the draft to stand in for it
    waytator_stroke_move(stroke, 0, -32);
    g_clear_pointer(&object, waytator_video_object_unref);
    object = waytator_video_object_new(waytator_stroke_copy(stroke));
    g_assert_true(waytator_video_edit_set_objects(test.edit, &id, &object, 1));
    g_assert_cmphex(test_source_pixel(&test, 11, 24), ==, TEST_RED);
    g_assert_cmphex(test_source_pixel(&test, 11, 8), !=, TEST_RED);
    g_assert_true(waytator_video_edit_undo(test.edit));
    g_assert_true(waytator_video_edit_undo(test.edit));
    g_assert_cmphex(test_source_pixel(&test, 11, 24), ==, TEST_RED);
  }
}

//the parts of a line join up however far apart its points are
static void
test_draft_has_no_gaps(void)
{
  g_auto(TestView) test = test_view_new();
  const GdkRGBA green = { 0, 1, 0, 1 };

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  for (guint corner = 60; corner < 70; corner++) {
    g_autoptr(WaytatorStroke) stroke = waytator_stroke_new(WAYTATOR_TOOL_BRUSH, 6, &green, &green, 0);

    for (guint i = 0; i < 140; i++)
      waytator_stroke_add_point(stroke, i < corner ? 6 : 58, i % 2 == 0 ? 22 : 26);
    waytator_video_view_set_draft(test.view, stroke);
    g_assert_cmphex(test_source_pixel(&test, 20, 24), ==, TEST_GREEN);
    waytator_video_view_set_draft(test.view, NULL);
  }
}

static WaytatorStroke *
test_blur_new(double left,
              double top,
              double right,
              double bottom)
{
  const GdkRGBA none = { 0, 0, 0, 0 };
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_BLUR, 16, &none, &none, 1);

  waytator_stroke_add_point(stroke, left, top);
  waytator_stroke_add_point(stroke, right, bottom);
  return stroke;
}

//a blur averages the frame and lies under everything else, whichever is on top in the edit, dragged and as a draft too
static void
test_blurs_lie_under_the_rest(void)
{
  g_auto(TestView) test = test_view_new();
  g_autoptr(WaytatorStroke) draft = test_blur_new(26, 16, 40, 48);
  g_autoptr(WaytatorVideoObject) blur = waytator_video_object_new(test_blur_new(26, 0, 40, 32));
  g_autoptr(WaytatorVideoObject) moved = waytator_video_object_new(test_blur_new(8, 0, 20, 32));
  g_autoptr(GBytes) pixels = NULL;
  g_autoptr(GArray) dragged = NULL;
  guint32 *data = g_new(guint32, TEST_WIDTH * TEST_HEIGHT);
  guint32 gray;
  guint id;

  //stripes of half a cell, which averages them
  for (int i = 0; i < TEST_WIDTH * TEST_HEIGHT; i++)
    data[i] = i % 16 < 8 ? 0xffffffff : 0xff000000;
  pixels = g_bytes_new_take(data, TEST_WIDTH * TEST_HEIGHT * 4);
  g_set_object(&test.frame, NULL);
  test.frame = gdk_memory_texture_new(TEST_WIDTH, TEST_HEIGHT, GDK_MEMORY_DEFAULT, pixels, TEST_WIDTH * 4);

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 28, 2, 38, 12);
  id = waytator_video_edit_add_object(test.edit, blur, 0, WAYTATOR_VIDEO_SECOND);
  gray = test_source_pixel(&test, 33.5, 20.5);
  g_assert_cmpint(test_difference(gray, 0xff808080), <=, 3);
  g_assert_cmpint(test_difference(test_source_pixel(&test, 34.5, 20.5), 0xff808080), <=, 3);
  test_wait_pixel(&test, 33, 6, TEST_GREEN);
  g_assert_cmpint(test_difference(test_source_pixel(&test, 33.5, 40.5), 0xff808080), >, 100);

  waytator_video_view_set_draft(test.view, draft);
  g_assert_cmpint(test_difference(test_source_pixel(&test, 33.5, 40.5), 0xff808080), <=, 3);
  waytator_video_view_set_draft(test.view, NULL);
  g_assert_cmpint(test_difference(test_source_pixel(&test, 33.5, 40.5), 0xff808080), >, 100);

  dragged = test_dragged(id, moved);
  waytator_video_view_set_dragged(test.view, dragged, TRUE);
  g_assert_cmpint(test_difference(test_source_pixel(&test, 33.5, 20.5), 0xff808080), >, 100);
  g_assert_cmpint(test_difference(test_source_pixel(&test, 12.5, 20.5), 0xff808080), <=, 3);
  g_assert_cmphex(test_source_pixel(&test, 33, 6), ==, TEST_GREEN);
}

//what is due soon is there the moment it is due, also under the flips of a segment that isn't showing yet. drawing it
//ahead takes a while, so a slow machine gets several tries at waiting long enough
static void
test_drawn_ahead(void)
{
  const WaytatorVideoSegment flipped = { .flip_horizontal = TRUE };
  gboolean in_time = FALSE;

  for (guint wait = 50; wait < 10000 && !in_time; wait *= 4) {
    g_auto(TestView) test = test_view_new();

    waytator_video_edit_set(test.edit, 2 * WAYTATOR_VIDEO_SECOND, 10 * WAYTATOR_VIDEO_SECOND, &flipped,
                            WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL);
    //one on top of the other, the last to be drawn being the one that shows
    for (guint i = 0; i < 9; i++)
      test_add_box(&test, 3 * WAYTATOR_VIDEO_SECOND / 2, 5 * WAYTATOR_VIDEO_SECOND, i < 8 ? TEST_WHITE : TEST_GREEN,
                   4, 4, 20, 20);
    waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
    waytator_video_view_set_position(test.view, WAYTATOR_VIDEO_SECOND / 2);
    test_run(wait);

    waytator_video_view_set_position(test.view, 3 * WAYTATOR_VIDEO_SECOND / 2);
    in_time = test_source_pixel(&test, 6, 12) == TEST_GREEN && test_source_pixel(&test, 24, 12) == TEST_RED;
    waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 2 * WAYTATOR_VIDEO_SECOND));
    waytator_video_view_set_position(test.view, 2 * WAYTATOR_VIDEO_SECOND);
    in_time = in_time && test_source_pixel(&test, 6, 12) == TEST_GREEN && test_source_pixel(&test, 24, 12) == TEST_RED;
  }
  g_assert_true(in_time);
}

static WaytatorVideoObject *
test_scribble_new(guint seed)
{
  const GdkRGBA green = { 0, 1, 0, 1 };
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_MARKER, 6, &green, &green, 0);

  for (guint i = 0; i < 4000; i++)
    waytator_stroke_add_point(stroke, 32 + 30 * sin(i * 0.13 + seed), 24 + 22 * cos(i * 0.17));
  return waytator_video_object_new(stroke);
}

//the video or the whole window can close while objects are being drawn, and another video open over them
static void
test_closes_while_drawing(void)
{
  for (guint i = 0; i < 6; i++) {
    g_auto(TestView) test = test_view_new();
    g_autoptr(WaytatorVideoFrames) frames = test_frames_new();
    g_autoptr(WaytatorVideoEdit) next = waytator_video_edit_new(frames, TEST_WIDTH, TEST_HEIGHT, FALSE);

    waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
    for (guint n = 0; n < 12; n++) {
      g_autoptr(WaytatorVideoObject) object = test_scribble_new(n);

      waytator_video_edit_add_object(test.edit, object, 0, WAYTATOR_VIDEO_SECOND);
    }
    test_run(i * 4);
    if (i % 2 == 0) {
      waytator_video_view_set_edit(test.view, i % 4 == 0 ? next : NULL);
      test_run(20);
    }
    if (i % 4 == 0) {
      g_clear_object(&test.edit);
      test.edit = g_object_ref(next);
      waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
      g_assert_cmphex(test_source_pixel(&test, 10, 10), ==, TEST_RED);
      test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 4, 4, 20, 20);
      test_wait_pixel(&test, 10, 10, TEST_GREEN);
    }
  }
}

//a drag that goes on faster than it can be drawn ends up showing its last step
static void
test_latest_step_wins(void)
{
  g_auto(TestView) test = test_view_new();
  const guint id = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 4, 4, 6, 6);
  g_autoptr(WaytatorVideoObject) last = test_box_new(TEST_WHITE, 4, 4, 60, 40);
  g_autoptr(GArray) dragged = test_dragged(id, last);

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_wait_pixel(&test, 5, 5, TEST_GREEN);
  for (guint i = 0; i < 40; i++) {
    g_autoptr(WaytatorVideoObject) step = test_scribble_new(i);
    g_autoptr(GArray) steps = test_dragged(id, step);

    waytator_video_view_set_dragged(test.view, steps, FALSE);
    test_run(1);
  }
  waytator_video_view_set_dragged(test.view, dragged, FALSE);
  test_wait_pixel(&test, 58, 38, TEST_WHITE);
  test_run(200);
  g_assert_cmphex(test_source_pixel(&test, 58, 38), ==, TEST_WHITE);
  g_assert_cmphex(test_source_pixel(&test, 62, 24), ==, TEST_BLUE);
}

//whether anything but the frame shows along the lines around a box of the source, a little outside of it
static gboolean
test_is_marked(TestView *test,
               double    left,
               double    top,
               double    right,
               double    bottom)
{
  WaytatorVideoPlace place;
  guint marked = 0;

  g_assert_true(waytator_video_view_get_place(test->view, &place));
  waytator_video_place_point_to_target(&place, &left, &top);
  waytator_video_place_point_to_target(&place, &right, &bottom);
  //dashed, and some way off the ink, so any mark within reach of the top counts
  for (double x = left; x < right; x += 3) {
    for (double y = top - 14; y < top - 1; y++) {
      const guint32 pixel = test_view_pixel(test, x, y);

      marked += pixel != TEST_RED && pixel != TEST_BLUE;
    }
  }
  return marked > 5;
}

//the selection is marked where it shows, with one box around several, and only while annotating
static void
test_selection_is_marked(void)
{
  g_auto(TestView) test = test_view_new();
  const guint first = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 8, 20, 18, 30);
  const guint second = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 40, 20, 50, 30);
  const guint later = test_add_box(&test, 5 * WAYTATOR_VIDEO_SECOND, 6 * WAYTATOR_VIDEO_SECOND, TEST_GREEN, 40, 20, 50, 30);
  const guint both[] = { first, second };
  const guint late[] = { later, 12345 };
  g_autoptr(WaytatorVideoObject) moved = test_box_new(TEST_GREEN, 40, 34, 50, 44);
  g_autoptr(GArray) dragged = test_dragged(first, moved);

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  waytator_video_view_set_selected(test.view, &first, 1);
  g_assert_false(test_is_marked(&test, 8, 20, 18, 30));

  waytator_video_view_set_annotating(test.view, TRUE, 0);
  g_assert_true(test_is_marked(&test, 8, 20, 18, 30));
  g_assert_false(test_is_marked(&test, 40, 20, 50, 30));

  waytator_video_view_set_selected(test.view, both, 2);
  g_assert_true(test_is_marked(&test, 8, 20, 18, 30));
  g_assert_true(test_is_marked(&test, 22, 20, 31, 30));

  waytator_video_view_set_selected(test.view, late, 2);
  g_assert_false(test_is_marked(&test, 40, 20, 50, 30));

  waytator_video_view_set_selected(test.view, &first, 1);
  waytator_video_view_set_dragged(test.view, dragged, TRUE);
  g_assert_false(test_is_marked(&test, 8, 20, 18, 30));
  g_assert_true(test_is_marked(&test, 40, 34, 50, 44));
  waytator_video_view_set_dragged(test.view, NULL, FALSE);

  waytator_video_view_set_position(test.view, 5 * WAYTATOR_VIDEO_SECOND);
  g_assert_false(test_is_marked(&test, 8, 20, 18, 30));
}

//what is selected at the very top of a picture has the knob that turns it, whole and in reach, once the picture leaves the
//height for it
static void
test_knob_stays_on_the_view(void)
{
  g_auto(TestView) test = test_view_new();
  const guint id = test_add_box(&test, 0, WAYTATOR_VIDEO_SECOND, TEST_GREEN, 24, 0, 40, 10);
  g_autoptr(WaytatorVideoObject) same = test_box_new(TEST_GREEN, 24, 0, 40, 10);
  const int width = gtk_widget_get_width(GTK_WIDGET(test.view));
  int output_width;
  int output_height;
  double natural;
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(test.edit);
  WaytatorVideoPlace place;
  WaytatorSelectArea area;

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  waytator_video_view_set_selected(test.view, &id, 1);
  //as wide as the window, with a little less than twice the knob's height to spare: in the middle it would be cut off
  waytator_video_state_get_output_size(state, &output_width, &output_height);
  natural = (double) output_height * width / output_width;
  gtk_window_set_default_size(GTK_WINDOW(test.window), width, 500);
  while (gtk_widget_get_height(GTK_WIDGET(test.view)) < natural + 60)
    g_main_context_iteration(NULL, TRUE);
  waytator_video_view_set_annotating(test.view, TRUE, gtk_widget_get_height(GTK_WIDGET(test.view)) - (int) natural - 50);
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_true(waytator_annotate_get_selection_area(waytator_video_object_get_stroke(same),
                                                     &place.to_target, &area));
  g_assert_cmpfloat(area.top, >=, 0.0);
  g_assert_cmpfloat(area.top, <, place.y - 30.0);
  //a little under its edge, where it is white
  g_assert_cmpint(test_difference(test_view_pixel(&test, (area.left + area.right) / 2.0 + 5.0, area.top + 7.0),
                                  TEST_WHITE), <, 60);
}

static void
test_guides_cross_the_middle(void)
{
  g_auto(TestView) test = test_view_new();
  const double x = gtk_widget_get_width(GTK_WIDGET(test.view)) / 2.0;
  WaytatorVideoPlace place;

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  waytator_video_view_set_guides(test.view, TRUE, FALSE);
  g_assert_cmpint(test_difference(test_view_pixel(&test, x, place.y + 10), TEST_WHITE), <, 30);
  g_assert_cmphex(test_source_pixel(&test, 10, 24), ==, TEST_RED);
  waytator_video_view_set_guides(test.view, FALSE, TRUE);
  g_assert_cmphex(test_source_pixel(&test, 10, 24), !=, TEST_RED);
  g_assert_cmphex(test_source_pixel(&test, 10, 10), ==, TEST_RED);
  waytator_video_view_set_guides(test.view, FALSE, FALSE);
  g_assert_cmphex(test_source_pixel(&test, 10, 24), ==, TEST_RED);
}

//----- the place

typedef struct {
  guint count;
  gboolean has_place;
  WaytatorVideoPlace place;
} TestPlace;

static void
test_place_changed(WaytatorVideoView *view,
                   gpointer           user_data)
{
  TestPlace *told = user_data;

  told->count++;
  told->has_place = waytator_video_view_get_place(view, &told->place);
  //a handler can move other widgets, which GTK warns about in the middle of a layout
  gtk_widget_queue_resize(GTK_WIDGET(view));
}

//whoever puts something beside the picture hears of every other place, once, and of no more than that
static void
test_place_is_told(void)
{
  g_auto(TestView) test = test_view_new();
  const WaytatorVideoCrop crop = { 8, 8, 32, 32 };
  const WaytatorVideoSegment flipped = { .flip_horizontal = TRUE };
  const WaytatorVideoSegment louder = { .volume = 3 };
  TestPlace told = { 0 };
  gint64 end;

  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  test_run(50);
  g_signal_connect(test.view, "place-changed", G_CALLBACK(test_place_changed), &told);
  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 0));
  waytator_video_view_set_position(test.view, WAYTATOR_VIDEO_SECOND);
  waytator_video_edit_set(test.edit, 0, WAYTATOR_VIDEO_SECOND, &louder, WAYTATOR_VIDEO_FIELD_VOLUME);
  g_assert_cmpuint(told.count, ==, 0);

  waytator_video_edit_set_crop(test.edit, &crop);
  g_assert_cmpuint(told.count, ==, 1);
  waytator_video_edit_set_rotation(test.edit, 1);
  g_assert_cmpuint(told.count, ==, 2);
  g_assert_cmpint(told.place.rotation, ==, 1);

  //only once a frame of that segment shows
  waytator_video_edit_set(test.edit, 5 * WAYTATOR_VIDEO_SECOND, 10 * WAYTATOR_VIDEO_SECOND, &flipped,
                          WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL);
  g_assert_cmpuint(told.count, ==, 2);
  waytator_video_view_set_texture(test.view, test.frame, test_segment(&test, 6 * WAYTATOR_VIDEO_SECOND));
  g_assert_cmpuint(told.count, ==, 3);
  g_assert_true(told.place.flip_horizontal);

  waytator_video_view_set_cropping(test.view, TRUE);
  g_assert_cmpuint(told.count, ==, 4);
  g_assert_false(told.has_place);
  waytator_video_view_set_cropping(test.view, FALSE);
  g_assert_cmpuint(told.count, ==, 5);
  g_assert_true(told.has_place);

  gtk_window_set_default_size(GTK_WINDOW(test.window), 500, 420);
  end = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
  while (told.count == 5 && g_get_monotonic_time() < end) {
    //Broadway doesn't lay out a window by itself with no browser to show it
    gtk_widget_allocate(GTK_WIDGET(test.view), 500, 420, -1, NULL);
    g_assert_cmpuint(told.count, ==, 5);
    test_run(5);
  }
  g_assert_cmpuint(told.count, ==, 6);
  g_assert_cmpfloat_with_epsilon(told.place.x + told.place.width / 2.0, 250, 0.001);

  waytator_video_view_set_edit(test.view, NULL);
  g_assert_cmpuint(told.count, ==, 7);
  g_assert_false(told.has_place);
}

//what is around the view has to give way before it is gone, with the room for the options on top
static void
test_keeps_a_height(void)
{
  g_auto(TestView) test = test_view_new();
  int minimum;

  gtk_widget_measure(GTK_WIDGET(test.view), GTK_ORIENTATION_VERTICAL, -1, &minimum, NULL, NULL, NULL);
  g_assert_cmpint(minimum, ==, WAYTATOR_VIDEO_VIEW_MIN_HEIGHT);
  waytator_video_view_set_annotating(test.view, TRUE, 58);
  gtk_widget_measure(GTK_WIDGET(test.view), GTK_ORIENTATION_VERTICAL, -1, &minimum, NULL, NULL, NULL);
  g_assert_cmpint(minimum, ==, WAYTATOR_VIDEO_VIEW_MIN_HEIGHT + 58);
  waytator_video_view_set_annotating(test.view, FALSE, 58);
  gtk_widget_measure(GTK_WIDGET(test.view), GTK_ORIENTATION_VERTICAL, -1, &minimum, NULL, NULL, NULL);
  g_assert_cmpint(minimum, ==, WAYTATOR_VIDEO_VIEW_MIN_HEIGHT);

  //a window with an image has the view in it too, and can be as small as ever
  waytator_video_view_set_edit(test.view, NULL);
  gtk_widget_measure(GTK_WIDGET(test.view), GTK_ORIENTATION_VERTICAL, -1, &minimum, NULL, NULL, NULL);
  g_assert_cmpint(minimum, ==, 0);
}

//----- playback

static void
test_count(gpointer data)
{
  guint *count = data;

  (*count)++;
}

static void
test_encode(AVFormatContext *format,
            AVCodecContext  *codec,
            AVFrame         *frame)
{
  AVPacket *packet = av_packet_alloc();

  g_assert_cmpint(avcodec_send_frame(codec, frame), ==, 0);
  while (avcodec_receive_packet(codec, packet) == 0) {
    av_packet_rescale_ts(packet, codec->time_base, format->streams[0]->time_base);
    g_assert_cmpint(av_interleaved_write_frame(format, packet), ==, 0);
  }
  av_packet_free(&packet);
}

//ten seconds at 10 frames a second without sound
static WaytatorVideoSource *
test_source_new(void)
{
  g_autofree char *path = g_build_filename(g_get_user_data_dir(), "view.mkv", NULL);
  g_autoptr(GError) error = NULL;
  const AVCodec *encoder = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
  AVFormatContext *format = NULL;
  AVCodecContext *codec = avcodec_alloc_context3(encoder);
  AVFrame *frame = av_frame_alloc();
  AVStream *stream;
  WaytatorVideoSource *source;

  codec->width = frame->width = 64;
  codec->height = frame->height = 48;
  codec->pix_fmt = AV_PIX_FMT_YUV420P;
  codec->time_base = (AVRational) { 1, 10 };
  codec->framerate = (AVRational) { 10, 1 };
  codec->gop_size = 10;
  g_assert_cmpint(avformat_alloc_output_context2(&format, NULL, NULL, path), >=, 0);
  if ((format->oformat->flags & AVFMT_GLOBALHEADER) != 0)
    codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  g_assert_cmpint(avcodec_open2(codec, encoder, NULL), ==, 0);
  stream = avformat_new_stream(format, NULL);
  stream->time_base = codec->time_base;
  stream->avg_frame_rate = codec->framerate;
  g_assert_cmpint(avcodec_parameters_from_context(stream->codecpar, codec), >=, 0);
  g_assert_cmpint(avio_open(&format->pb, path, AVIO_FLAG_WRITE), >=, 0);
  g_assert_cmpint(avformat_write_header(format, NULL), >=, 0);

  frame->format = codec->pix_fmt;
  g_assert_cmpint(av_frame_get_buffer(frame, 0), ==, 0);
  for (int i = 0; i < 100; i++) {
    g_assert_cmpint(av_frame_make_writable(frame), ==, 0);
    for (int y = 0; y < 48; y++) {
      memset(frame->data[0] + y * frame->linesize[0], 16 + i * 2, 64);
      memset(frame->data[1] + y / 2 * frame->linesize[1], 128, 32);
      memset(frame->data[2] + y / 2 * frame->linesize[2], 128, 32);
    }
    frame->pts = i;
    test_encode(format, codec, frame);
  }
  test_encode(format, codec, NULL);
  av_write_trailer(format);
  avio_closep(&format->pb);
  avformat_free_context(format);
  avcodec_free_context(&codec);
  av_frame_free(&frame);

  source = waytator_video_source_open(path, NULL, &error);
  g_assert_no_error(error);
  return source;
}

//drawing on a video that plays doesn't hold it up. starting playback over loses the time since the last frame, so with
//the objects changing all the time it would hardly get on at all. a change to the footage does start it over, here by
//cutting out what is playing
static void
test_objects_leave_playback_alone(void)
{
  g_auto(TestView) test = test_view_new();
  g_autoptr(WaytatorVideoSource) source = test_source_new();
  g_autoptr(WaytatorVideoEdit) edit = waytator_video_edit_new(waytator_video_source_get_frames(source), 64, 48, FALSE);
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  g_autoptr(WaytatorVideoPlayer) player = waytator_video_player_new(source, state);
  g_autoptr(WaytatorVideoObject) object = test_box_new(TEST_GREEN, 4, 4, 20, 20);
  const guint id = waytator_video_edit_add_object(edit, object, 0, WAYTATOR_VIDEO_SECOND);
  guint n_frames = 0;
  gint64 started;
  gint64 position;
  gint64 passed;

  g_signal_connect_swapped(player, "frame", G_CALLBACK(test_count), &n_frames);
  waytator_video_player_attach(player, GTK_WIDGET(test.view));
  waytator_video_player_play(player);
  started = g_get_monotonic_time();
  for (guint i = 0; g_get_monotonic_time() < started + 1500000; i++) {
    g_autoptr(WaytatorVideoState) now = waytator_video_edit_get_state(edit);
    g_autoptr(WaytatorVideoState) next = NULL;

    waytator_video_edit_drag_objects(edit,
                                     now,
                                     &(WaytatorVideoObjectTimes) { id, 0, (1 + i % 5) * WAYTATOR_VIDEO_SECOND },
                                     1,
                                     NULL,
                                     NULL);
    next = waytator_video_edit_get_state(edit);
    waytator_video_player_set_state(player, next);
    test_run(1);
    //the screen's beat, which Broadway leaves out for seconds with no browser to show the window. every tenth change
    if (i % 10 == 0)
      g_signal_emit_by_name(gtk_widget_get_frame_clock(GTK_WIDGET(test.view)), "update");
  }
  passed = g_get_monotonic_time() - started;
  position = waytator_video_player_get_position(player);
  g_test_message("played %.2f s in %.2f s, %u frames", position / 1e6, passed / 1e6, n_frames);
  g_assert_true(waytator_video_player_get_playing(player));
  g_assert_cmpint(position, >, passed * 8 / 10);
  g_assert_cmpuint(n_frames, >=, 10);
  waytator_video_player_pause(player);

  waytator_video_edit_remove(edit, WAYTATOR_VIDEO_SECOND, 10 * WAYTATOR_VIDEO_SECOND);
  g_clear_pointer(&state, waytator_video_state_unref);
  state = waytator_video_edit_get_state(edit);
  waytator_video_player_set_state(player, state);
  g_assert_cmpint(waytator_video_player_get_position(player), <, WAYTATOR_VIDEO_SECOND);

  //frames on their way keep the player until they are here, which can be after the count is gone
  g_signal_handlers_disconnect_by_data(player, &n_frames);
}

//the decoder keeps frames it may need again, but not what GTK made of the ones that no longer show, which is most of the
//memory they would take
static void
test_a_frame_shown_lets_go_of_its_texture(void)
{
  g_autoptr(WaytatorVideoSource) source = test_source_new();
  g_autoptr(WaytatorVideoEdit) edit = waytator_video_edit_new(waytator_video_source_get_frames(source), 64, 48, FALSE);
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  g_autoptr(WaytatorVideoPlayer) player = waytator_video_player_new(source, state);
  g_autoptr(GdkTexture) again = NULL;
  GdkTexture *first = NULL;
  guint n_frames = 0;

  g_signal_connect_swapped(player, "frame", G_CALLBACK(test_count), &n_frames);
  waytator_video_player_seek(player, 0, FALSE);
  for (guint i = 0; i < 1000 && n_frames == 0; i++)
    test_run(5);
  g_assert_cmpuint(n_frames, >, 0);
  g_set_weak_pointer(&first, waytator_video_player_get_texture(player, NULL));
  g_assert_nonnull(first);

  n_frames = 0;
  waytator_video_player_step(player, 1);
  for (guint i = 0; i < 1000 && n_frames == 0; i++)
    test_run(5);
  g_assert_null(first);

  //and going back to it shows it as before
  n_frames = 0;
  waytator_video_player_step(player, -1);
  for (guint i = 0; i < 1000 && n_frames == 0; i++)
    test_run(5);
  g_set_object(&again, waytator_video_player_get_texture(player, NULL));
  g_assert_cmpint(gdk_texture_get_width(again), ==, 64);

  //the player can outlive the count, as above
  g_signal_handlers_disconnect_by_data(player, &n_frames);
}

static void
test_add_all(void)
{
  g_test_add_func("/video-view/frame-keeps-its-segment", test_frame_keeps_its_segment);
  g_test_add_func("/video-view/frame-of-a-segment-that-is-gone", test_frame_of_a_segment_that_is_gone);
  g_test_add_func("/video-view/position-is-a-step", test_position_is_a_step);
  g_test_add_func("/video-view/annotating-leaves-room", test_annotating_leaves_room);
  g_test_add_func("/video-view/crop-drag-on-a-turned-video", test_crop_drag_on_a_turned_video);
  g_test_add_func("/video-view/crop-drag-ends-with-the-video", test_crop_drag_ends_with_the_video);
  g_test_add_func("/video-view/objects-come-and-go", test_objects_come_and_go);
  g_test_add_func("/video-view/objects-go-by-steps", test_objects_go_by_steps);
  g_test_add_func("/video-view/draws-only-when-needed", test_draws_only_when_needed);
  g_test_add_func("/video-view/another-video-starts-over", test_another_video_starts_over);
  g_test_add_func("/video-view/objects-follow-the-picture", test_objects_follow_the_picture);
  g_test_add_func("/video-view/dragged-objects-move-at-once", test_dragged_objects_move_at_once);
  g_test_add_func("/video-view/the-old-picture-stands-in", test_the_old_picture_stands_in);
  g_test_add_func("/video-view/sharp-at-any-scale", test_sharp_at_any_scale);
  g_test_add_func("/video-view/a-cut-object-is-drawn-whole", test_a_cut_object_is_drawn_whole);
  g_test_add_func("/video-view/an-object-from-outside-is-drawn", test_an_object_from_outside_is_drawn);
  g_test_add_func("/video-view/draft-of-a-shape", test_draft_of_a_shape);
  g_test_add_func("/video-view/draft-of-a-line", test_draft_of_a_line);
  g_test_add_func("/video-view/draft-has-no-gaps", test_draft_has_no_gaps);
  g_test_add_func("/video-view/blurs-lie-under-the-rest", test_blurs_lie_under_the_rest);
  g_test_add_func("/video-view/drawn-ahead", test_drawn_ahead);
  g_test_add_func("/video-view/closes-while-drawing", test_closes_while_drawing);
  g_test_add_func("/video-view/latest-step-wins", test_latest_step_wins);
  g_test_add_func("/video-view/selection-is-marked", test_selection_is_marked);
  g_test_add_func("/video-view/knob-stays-on-the-view", test_knob_stays_on_the_view);
  g_test_add_func("/video-view/guides-cross-the-middle", test_guides_cross_the_middle);
  g_test_add_func("/video-view/place-is-told", test_place_is_told);
  g_test_add_func("/video-view/keeps-a-height", test_keeps_a_height);
  g_test_add_func("/video-view/objects-leave-playback-alone", test_objects_leave_playback_alone);
  g_test_add_func("/video-view/a-frame-shown-lets-go-of-its-texture", test_a_frame_shown_lets_go_of_its_texture);
}

int
main(int    argc,
     char **argv)
{
  return window_test_main(argc, argv, test_add_all);
}
