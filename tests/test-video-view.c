//the picture of a video as the view puts it on screen, from an edit made here and a frame that is red on its left half
//and blue on its right, drawn on a Broadway display of the test's own
#include "window-test.h"

#include "waytator-video-view.h"

#define TEST_WIDTH 64
#define TEST_HEIGHT 48
#define TEST_RED 0xffff0000
#define TEST_BLUE 0xff0000ff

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
  gtk_window_destroy(GTK_WINDOW(test->window));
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

  waytator_video_view_set_annotating(test.view, TRUE, height / 2);
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_cmpfloat_with_epsilon(place.y, 0.0, 0.001);
  g_assert_cmpfloat_with_epsilon(place.y + place.height, height - height / 2, 0.001);
  g_assert_cmpfloat_with_epsilon(place.x + place.width / 2.0, width / 2.0, 0.001);
  g_assert_cmphex(test_view_pixel(&test, width / 2.0 - 10.0, place.height - 6.0), ==, TEST_RED);
  g_assert_cmphex(test_view_pixel(&test, width / 2.0 - 10.0, place.height + 2.0), ==, 0);

  waytator_video_view_set_annotating(test.view, TRUE, height);
  g_assert_false(waytator_video_view_get_place(test.view, &place));
  waytator_video_view_set_annotating(test.view, FALSE, height);
  g_assert_true(waytator_video_view_get_place(test.view, &place));
  g_assert_cmpfloat_with_epsilon(place.y + place.height / 2.0, height / 2.0, 0.001);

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

static void
test_add_all(void)
{
  g_test_add_func("/video-view/frame-keeps-its-segment", test_frame_keeps_its_segment);
  g_test_add_func("/video-view/frame-of-a-segment-that-is-gone", test_frame_of_a_segment_that_is_gone);
  g_test_add_func("/video-view/position-is-a-step", test_position_is_a_step);
  g_test_add_func("/video-view/annotating-leaves-room", test_annotating_leaves_room);
  g_test_add_func("/video-view/crop-drag-ends-with-the-video", test_crop_drag_ends_with_the_video);
}

int
main(int    argc,
     char **argv)
{
  return window_test_main(argc, argv, test_add_all);
}
