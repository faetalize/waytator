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

//ten seconds at 10 frames a second, shown in a window
static TestView
test_view_new(void)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(100);
  g_autoptr(GBytes) pixels = NULL;
  guint32 *data = g_new(guint32, TEST_WIDTH * TEST_HEIGHT);
  TestView test;

  for (guint i = 0; i < 100; i++) {
    frames->pts[i] = i * WAYTATOR_VIDEO_SECOND / 10;
    frames->keyframe[i] = TRUE;
  }
  frames->duration = 10 * WAYTATOR_VIDEO_SECOND;
  frames->rate_num = 10;
  frames->rate_den = 1;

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

static void
test_add_all(void)
{
  g_test_add_func("/video-view/frame-keeps-its-segment", test_frame_keeps_its_segment);
  g_test_add_func("/video-view/frame-of-a-segment-that-is-gone", test_frame_of_a_segment_that_is_gone);
}

int
main(int    argc,
     char **argv)
{
  return window_test_main(argc, argv, test_add_all);
}
