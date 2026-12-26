//a video open in a window on a Broadway display of the test's own, annotated the way someone would: with the tools the
//image editor lends it, the pointer and the keyboard. both send real events, see window-input.h
#include "key-catcher-test.h"
#include "window-input.h"
#include "window-test.h"

#include <glib/gstdio.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <math.h>

#include "waytator-last-tool.h"
#include "waytator-recorded-keys.h"
#include "waytator-stroke.h"
#include "waytator-video-editor.h"
#include "waytator-video-export.h"
#include "waytator-video-timeline.h"
#include "waytator-video-view.h"

#define TEST_WIDTH 320
#define TEST_HEIGHT 180
#define TEST_RATE 10
#define TEST_FRAMES 100

typedef struct {
  WaytatorWindow *window;
  WaytatorVideoEditor *editor;
  //what broadwayd calls the window's surface
  gint32 surface;
  //the time of the event the window is yet to see, 0 once it has. they are told apart by it: a window gets others too,
  //like the pointer coming in, whenever broadwayd has them
  guint32 awaited;
  GdkModifierType state;
  //the pointer, on that surface
  int x;
  int y;
} TestEditor;

//how far the times of the events are from the ones they are sent with
static gboolean test_clock_known;
static guint32 test_clock_off;

//what the video says was pressed while it was recorded, NULL for one that wasn't
static const char *test_recorded;

//ten seconds of gray, a little lighter in every frame
static char *
test_write_video(void)
{
  g_autofree char *path = g_build_filename(g_getenv("XDG_RUNTIME_DIR"), "test.mkv", NULL);
  const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
  AVCodecContext *encoder = avcodec_alloc_context3(codec);
  AVFormatContext *output = NULL;
  AVPacket *packet = av_packet_alloc();
  AVFrame *frame = av_frame_alloc();
  AVStream *stream;

  if (g_file_test(path, G_FILE_TEST_EXISTS))
    g_unlink(path);
  g_assert_nonnull(codec);
  encoder->width = frame->width = TEST_WIDTH;
  encoder->height = frame->height = TEST_HEIGHT;
  encoder->pix_fmt = AV_PIX_FMT_YUV420P;
  frame->format = AV_PIX_FMT_YUV420P;
  encoder->time_base = (AVRational) { 1, TEST_RATE };
  encoder->framerate = (AVRational) { TEST_RATE, 1 };
  encoder->gop_size = 10;
  g_assert_cmpint(avformat_alloc_output_context2(&output, NULL, "matroska", path), >=, 0);
  encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  g_assert_cmpint(avcodec_open2(encoder, codec, NULL), >=, 0);
  stream = avformat_new_stream(output, NULL);
  stream->time_base = encoder->time_base;
  g_assert_cmpint(avcodec_parameters_from_context(stream->codecpar, encoder), >=, 0);
  if (test_recorded != NULL)
    av_dict_set(&output->metadata, WAYTATOR_RECORDED_KEYS_TAG, test_recorded, 0);
  g_assert_cmpint(avio_open(&output->pb, path, AVIO_FLAG_WRITE), >=, 0);
  g_assert_cmpint(avformat_write_header(output, NULL), >=, 0);
  g_assert_cmpint(av_frame_get_buffer(frame, 0), >=, 0);

  for (int i = 0; i <= TEST_FRAMES; i++) {
    if (i < TEST_FRAMES) {
      g_assert_cmpint(av_frame_make_writable(frame), >=, 0);
      memset(frame->data[0], 60 + i, (gsize) frame->linesize[0] * TEST_HEIGHT);
      memset(frame->data[1], 128, (gsize) frame->linesize[1] * TEST_HEIGHT / 2);
      memset(frame->data[2], 128, (gsize) frame->linesize[2] * TEST_HEIGHT / 2);
      frame->pts = i;
    }
    g_assert_cmpint(avcodec_send_frame(encoder, i < TEST_FRAMES ? frame : NULL), >=, 0);
    while (avcodec_receive_packet(encoder, packet) == 0) {
      av_packet_rescale_ts(packet, encoder->time_base, stream->time_base);
      packet->duration = av_rescale_q(1, encoder->time_base, stream->time_base);
      g_assert_cmpint(av_interleaved_write_frame(output, packet), >=, 0);
    }
  }
  g_assert_cmpint(av_write_trailer(output), >=, 0);
  avio_closep(&output->pb);
  avformat_free_context(output);
  avcodec_free_context(&encoder);
  av_packet_free(&packet);
  av_frame_free(&frame);
  return g_steal_pointer(&path);
}

//how often the letters of a shortcut were measured where the window waits for it
static guint test_n_measured;

gboolean __real_waytator_keycaps_get_bounds(const WaytatorStroke *stroke, double *left, double *top, double *right, double *bottom);
gboolean __wrap_waytator_keycaps_get_bounds(const WaytatorStroke *stroke, double *left, double *top, double *right, double *bottom);

gboolean
__wrap_waytator_keycaps_get_bounds(const WaytatorStroke *stroke,
                                   double               *left,
                                   double               *top,
                                   double               *right,
                                   double               *bottom)
{
  if (g_main_context_is_owner(g_main_context_default()))
    test_n_measured++;
  return __real_waytator_keycaps_get_bounds(stroke, left, top, right, bottom);
}

static gboolean
test_give_up(gpointer user_data)
{
  *(gboolean *) user_data = TRUE;
  return G_SOURCE_REMOVE;
}

//goes round the main loop until something is so, and fails when it doesn't get to be
#define test_wait(condition) \
  G_STMT_START { \
    gboolean late = FALSE; \
    const guint id = g_timeout_add_seconds(10, test_give_up, &late); \
    while (!(condition) && !late) \
      g_main_context_iteration(NULL, TRUE); \
    if (late) \
      g_error("%s:%d: %s never came true", __FILE__, __LINE__, #condition); \
    g_source_remove(id); \
  } G_STMT_END

static void
test_settle(void)
{
  while (g_main_context_iteration(NULL, FALSE))
    continue;
}

static gboolean
test_count_frame(GtkWidget     *widget,
                 GdkFrameClock *clock,
                 gpointer       user_data)
{
  (void) widget;
  (void) clock;

  *(int *) user_data += 1;
  return G_SOURCE_CONTINUE;
}

//where everything in a widget is, as one number
static guint
test_sum_places(GtkWidget *widget,
                GtkWidget *window)
{
  graphene_rect_t bounds;
  guint sum = 0;

  if (!gtk_widget_get_mapped(widget) || !gtk_widget_compute_bounds(widget, window, &bounds))
    return 0;
  sum = (guint) (int) bounds.origin.x * 31 + (guint) (int) bounds.origin.y * 1009
      + (guint) (int) bounds.size.width * 7919 + (guint) (int) bounds.size.height;
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child))
    sum = sum * 33 + test_sum_places(child, window);
  return sum;
}

//until everything that changed has its place, and the next press lands where it is. the controls fold in an idle after
//the frame that sizes them, and are then sized again, so it takes a few frames of nothing moving to be sure
static void
test_lay_out(WaytatorWindow *window)
{
  GtkWidget *widget = GTK_WIDGET(window);
  int n_frames = 0;
  const guint id = gtk_widget_add_tick_callback(widget, test_count_frame, &n_frames, NULL);
  guint sum = 0;

  test_settle();
  for (int still = 0; still < 5; still++) {
    const int n_before = n_frames;
    const guint before = sum;

    test_wait(n_frames > n_before);
    test_settle();
    sum = test_sum_places(widget, widget);
    if (sum != before)
      still = 0;
  }
  gtk_widget_remove_tick_callback(widget, id);
}

static gboolean
test_event_seen(GtkEventControllerLegacy *controller,
                GdkEvent                 *event,
                TestEditor               *test)
{
  (void) controller;

  //broadwayd sets the browser's clock right by the first event it gets, which here is always the pointer moving
  if (!test_clock_known && test->awaited != 0 && gdk_event_get_event_type(event) == GDK_MOTION_NOTIFY) {
    test_clock_known = TRUE;
    test_clock_off = gdk_event_get_time(event) - test->awaited;
  }
  if (test_clock_known && gdk_event_get_time(event) == test->awaited + test_clock_off) {
    test->awaited = 0;
    return FALSE;
  }

  //GTK makes up a motion where the pointer rests when something moved under it. on Broadway it says that no button is
  //down, which looks like a release that got lost and ends a drag
  if (gdk_event_get_event_type(event) == GDK_MOTION_NOTIFY)
    return TRUE;
  return FALSE;
}

static void
test_open_video(TestEditor *test)
{
  g_autofree char *path = test_write_video();
  g_autoptr(GFile) file = g_file_new_for_path(path);

  g_assert_true(waytator_window_open_video(test->window, file));
  test_wait(waytator_video_editor_get_edit(test->editor) != NULL);
}

//a window with a video, shown at that size
static TestEditor *
test_editor_new(WaytatorWindow *window,
                int             width,
                int             height)
{
  TestEditor *test = g_new0(TestEditor, 1);
  GtkEventController *seen = gtk_event_controller_legacy_new();
  gint32 last_surface;

  test_wire_open();
  last_surface = test_surface;
  test->window = window != NULL ? window : waytator_window_new(test_app);
  test->editor = WAYTATOR_VIDEO_EDITOR(test->window->video_editor);
  gtk_event_controller_set_propagation_phase(seen, GTK_PHASE_CAPTURE);
  g_signal_connect(seen, "event", G_CALLBACK(test_event_seen), test);
  gtk_widget_add_controller(GTK_WIDGET(test->window), seen);
  test_open_video(test);
  gtk_window_set_default_size(GTK_WINDOW(test->window), width, height);
  gtk_window_present(GTK_WINDOW(test->window));
  test_wait(gtk_widget_get_mapped(GTK_WIDGET(test->editor)) && gtk_widget_get_width(GTK_WIDGET(test->editor)) > 0
            && test_surface != last_surface);
  test->surface = test_surface;
  //keys go to the active window, and to none until broadwayd has made it that
  test_wait(gtk_window_is_active(GTK_WINDOW(test->window)));
  test_lay_out(test->window);
  return test;
}

static void
test_editor_free(TestEditor *test)
{
  waytator_video_editor_close(test->editor);
  gtk_window_destroy(GTK_WINDOW(test->window));
  test_settle();
  g_free(test);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(TestEditor, test_editor_free)

//a widget of the editor's own by the id it has in the template
static GtkWidget *
test_child(TestEditor *test,
           const char *id)
{
  GtkWidget *child = GTK_WIDGET(gtk_widget_get_template_child(GTK_WIDGET(test->editor), WAYTATOR_TYPE_VIDEO_EDITOR, id));

  g_assert_nonnull(child);
  return child;
}

static void
test_send(TestEditor   *test,
          const gint32 *values,
          guint         n_values)
{
  test->awaited = (guint32) values[2];
  test_wire_send(values, n_values);
  test_wait(test->awaited == 0);
  test_settle();
}

static void
test_pointer(TestEditor *test,
             gint32      type,
             GtkWidget  *widget,
             double      across,
             double      down)
{
  graphene_rect_t bounds;
  double shift_x;
  double shift_y;

  g_assert_true(gtk_widget_compute_bounds(widget, GTK_WIDGET(test->window), &bounds));
  gtk_native_get_surface_transform(GTK_NATIVE(test->window), &shift_x, &shift_y);
  test->x = (int) lround(bounds.origin.x + shift_x + across);
  test->y = (int) lround(bounds.origin.y + shift_y + down);
  test_send(test,
            (const gint32[]) { type, 0, test_clock += 20, test->surface, test->surface,
                               test->x, test->y, test->x, test->y, (gint32) test->state, 1 },
            type == TEST_WIRE_MOVE ? 10 : 11);
  if (type == TEST_WIRE_PRESS)
    test->state |= GDK_BUTTON1_MASK;
  else if (type == TEST_WIRE_RELEASE)
    test->state &= ~GDK_BUTTON1_MASK;
}

static void
test_click_at(TestEditor *test,
              GtkWidget  *widget,
              double      across,
              double      down)
{
  test_lay_out(test->window);
  test_pointer(test, TEST_WIRE_MOVE, widget, across, down);
  test_pointer(test, TEST_WIRE_PRESS, widget, across, down);
  test_pointer(test, TEST_WIRE_RELEASE, widget, across, down);
  //a second click close by isn't the second half of a double click
  test_clock += 1000;
}

static void
test_click_on(TestEditor *test,
              GtkWidget  *widget)
{
  g_assert_true(gtk_widget_get_mapped(widget));
  test_click_at(test, widget, gtk_widget_get_width(widget) / 2.0, gtk_widget_get_height(widget) / 2.0);
}

//a key as it comes from the keyboard, to whichever of the window's surfaces has it. for one that opens a popover, which
//takes what comes after it for itself
static void
test_send_key(guint           keyval,
              GdkModifierType state)
{
  test_wire_send((const gint32[]) { TEST_WIRE_KEY_PRESS, 0, test_clock += 20, (gint32) keyval, (gint32) state }, 5);
  test_wire_send((const gint32[]) { TEST_WIRE_KEY_RELEASE, 0, test_clock += 20, (gint32) keyval, (gint32) state }, 5);
}

//the same, and waits for the window to be done with it
static void
test_press_key(TestEditor     *test,
               guint           keyval,
               GdkModifierType state)
{
  test_send_key(keyval, state);
  //broadwayd passes them on in order, so the key has come once the pointer has moved
  test_send(test,
            (const gint32[]) { TEST_WIRE_MOVE, 0, test_clock += 20, test->surface, test->surface,
                               test->x, test->y, test->x, test->y, (gint32) test->state },
            10);
}

//a point on the picture, as parts of it
static void
test_get_point(TestEditor *test,
               double      across,
               double      down,
               double     *x,
               double     *y)
{
  WaytatorVideoPlace place;

  g_assert_true(waytator_video_view_get_place(WAYTATOR_VIDEO_VIEW(test_child(test, "view")), &place));
  *x = place.x + place.width * across;
  *y = place.y + place.height * down;
}

static void
test_drag(TestEditor *test,
          double      from_across,
          double      from_down,
          double      to_across,
          double      to_down)
{
  GtkWidget *view = test_child(test, "view");
  double from_x;
  double from_y;
  double to_x;
  double to_y;

  test_lay_out(test->window);
  test_get_point(test, from_across, from_down, &from_x, &from_y);
  test_get_point(test, to_across, to_down, &to_x, &to_y);
  test_pointer(test, TEST_WIRE_MOVE, view, from_x, from_y);
  test_pointer(test, TEST_WIRE_PRESS, view, from_x, from_y);
  test_pointer(test, TEST_WIRE_MOVE, view, (from_x + to_x) / 2, (from_y + to_y) / 2);
  test_pointer(test, TEST_WIRE_MOVE, view, to_x, to_y);
  test_pointer(test, TEST_WIRE_RELEASE, view, to_x, to_y);
  test_clock += 1000;
}

static guint
test_n_objects(TestEditor *test)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(waytator_video_editor_get_edit(test->editor));

  return waytator_video_state_get_objects(state)->len;
}

//what the edit keeps, it lasts until the edit changes
static const WaytatorVideoPlacedObject *
test_object(TestEditor *test,
            guint       index)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(waytator_video_editor_get_edit(test->editor));

  g_assert_cmpuint(index, <, waytator_video_state_get_objects(state)->len);
  return waytator_video_objects_get(waytator_video_state_get_objects(state), index);
}

static const WaytatorStroke *
test_stroke(TestEditor *test,
            guint       index)
{
  return waytator_video_object_get_stroke(test_object(test, index)->object);
}

static gint64
test_duration(TestEditor *test)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(waytator_video_editor_get_edit(test->editor));

  return waytator_video_state_get_duration(state);
}

static guint
test_n_selected(TestEditor *test)
{
  guint n;

  waytator_video_timeline_get_selected_objects(WAYTATOR_VIDEO_TIMELINE(test_child(test, "timeline")), &n);
  return n;
}

static const char *
test_scope(TestEditor *test)
{
  return gtk_label_get_text(GTK_LABEL(test_child(test, "scope_label")));
}

//the field a text or a shortcut is typed in, NULL while none is
static GtkWidget *
test_find_entry(TestEditor *test)
{
  for (GtkWidget *child = gtk_widget_get_first_child(test_child(test, "view")); child != NULL;
       child = gtk_widget_get_next_sibling(child)) {
    if (GTK_IS_POPOVER(child) && gtk_widget_get_mapped(child))
      return gtk_widget_get_first_child(gtk_widget_get_first_child(gtk_popover_get_child(GTK_POPOVER(child))));
  }
  return NULL;
}

//what a shortcut does, in a field of its own under the one for the keys
static GtkWidget *
test_find_label(TestEditor *test)
{
  return gtk_widget_get_next_sibling(gtk_widget_get_parent(test_find_entry(test)));
}

static gboolean
test_has_keyboard(TestEditor *test,
                  GtkWidget  *widget)
{
  GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(test->window));

  return focus != NULL && gtk_widget_is_ancestor(focus, widget);
}

//--- the strip

//the tools of the footage and those to annotate with take each other's place, with the button, a tool's key and Escape
static void
test_strip_swaps(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorWindow *window = test->window;
  GtkWidget *annotate = test_child(test, "annotate_button");
  GtkWidget *footage = test_child(test, "footage_tools");

  //nothing of it is there before it is asked for
  g_assert_null(window->keys_tool_button);
  g_assert_false(window->tools_lent);
  g_assert_true(gtk_widget_get_mapped(footage));

  test_click_on(test, annotate);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_false(gtk_widget_get_mapped(footage));
  g_assert_true(gtk_widget_is_ancestor(window->tool_group, test_child(test, "tools_group")));
  g_assert_true(gtk_widget_get_mapped(window->tool_group));
  g_assert_true(gtk_widget_get_mapped(window->settings_group));
  g_assert_true(gtk_widget_is_ancestor(window->settings_group, GTK_WIDGET(test->editor)));

  //the ones a video has nothing to do for are gone, and Keys is there
  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    GtkToggleButton *button = waytator_window_tool_button(window, tool);

    if (button == NULL || waytator_tool_is_shape(tool))
      continue;
    g_assert_cmpint(gtk_widget_get_mapped(GTK_WIDGET(button)), ==,
                    tool == WAYTATOR_TOOL_SELECT || tool == WAYTATOR_TOOL_BRUSH || tool == WAYTATOR_TOOL_MARKER
                      || tool == WAYTATOR_TOOL_TEXT || tool == WAYTATOR_TOOL_BLUR || tool == WAYTATOR_TOOL_KEYS);
  }

  //Space is the video's, also right after a click on the button it would otherwise press again
  test_press_key(test, GDK_KEY_space, 0);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpstr(gtk_button_get_icon_name(GTK_BUTTON(test_child(test, "play_button"))), ==,
                  "media-playback-pause-symbolic");
  test_press_key(test, GDK_KEY_space, 0);

  //and after a menu
  gtk_menu_button_popup(window->shapes_tool_button);
  test_wait(gtk_widget_get_mapped(GTK_WIDGET(window->shapes_popover)));
  gtk_menu_button_popdown(window->shapes_tool_button);
  test_wait(gtk_root_get_focus(GTK_ROOT(window)) == test_child(test, "view"));

  test_press_key(test, GDK_KEY_Escape, 0);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  g_assert_true(gtk_widget_get_mapped(footage));
  g_assert_false(gtk_widget_get_mapped(window->tool_group));
  g_assert_false(gtk_widget_get_mapped(window->settings_group));

  test_press_key(test, GDK_KEY_y, 0);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_KEYS);
  g_assert_true(gtk_toggle_button_get_active(window->keys_tool_button));

  //the eraser's and Pan's keys do nothing, whatever is picked
  test_press_key(test, GDK_KEY_e, 0);
  test_press_key(test, GDK_KEY_p, 0);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_KEYS);

  //working on the footage brings its tools back: marking it, cropping
  test_press_key(test, GDK_KEY_i, 0);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpstr(test_scope(test), !=, "");
  test_press_key(test, GDK_KEY_b, 0);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpuint(waytator_video_timeline_get_n_ranges(WAYTATOR_VIDEO_TIMELINE(test_child(test, "timeline"))), ==, 0);
  test_press_key(test, GDK_KEY_c, 0);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  g_assert_true(waytator_video_view_get_cropping(WAYTATOR_VIDEO_VIEW(test_child(test, "view"))));
  test_press_key(test, GDK_KEY_b, 0);
  g_assert_false(waytator_video_view_get_cropping(WAYTATOR_VIDEO_VIEW(test_child(test, "view"))));
}

//a tool can be picked with Tab and Space too. the keys after that are the video's, not the button's
static void
test_a_tool_gives_the_keyboard_back(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorWindow *window = test->window;
  GtkWidget *view = test_child(test, "view");

  test_press_key(test, GDK_KEY_b, 0);
  for (int again = 0; again < 2; again++) {
    gtk_widget_grab_focus(GTK_WIDGET(window->text_tool_button));
    g_assert_true(gtk_root_get_focus(GTK_ROOT(window)) == GTK_WIDGET(window->text_tool_button));
    gtk_widget_activate(GTK_WIDGET(window->text_tool_button));
    test_wait(window->active_tool == WAYTATOR_TOOL_TEXT);
    test_wait(gtk_root_get_focus(GTK_ROOT(window)) == view);
  }
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
}

//all of what is worked on: the footage, or while annotating every annotation of the video
static void
test_selects_all(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorVideoTimeline *timeline = WAYTATOR_VIDEO_TIMELINE(test_child(test, "timeline"));

  //without any there is nothing to do, and it doesn't turn to the footage for that
  test_press_key(test, GDK_KEY_b, 0);
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpuint(waytator_video_timeline_get_n_ranges(timeline), ==, 0);
  g_assert_cmpint(test->window->active_tool, ==, WAYTATOR_TOOL_BRUSH);

  test_drag(test, 0.2, 0.2, 0.4, 0.4);
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  g_assert_cmpint(test->window->active_tool, ==, WAYTATOR_TOOL_SELECT);
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  for (int i = 0; i < 4; i++)
    test_press_key(test, GDK_KEY_Right, GDK_SHIFT_MASK);
  test_press_key(test, GDK_KEY_r, 0);
  test_drag(test, 0.6, 0.2, 0.8, 0.4);
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpuint(test_n_selected(test), ==, 2);
  g_assert_cmpuint(waytator_video_timeline_get_n_ranges(timeline), ==, 0);
  //any other tool would let go of them
  g_assert_cmpint(test->window->active_tool, ==, WAYTATOR_TOOL_SELECT);
  test_press_key(test, GDK_KEY_Delete, 0);
  g_assert_cmpuint(test_n_objects(test), ==, 0);
  g_assert_cmpint(test_duration(test), ==, 10 * WAYTATOR_VIDEO_SECOND);

  test_press_key(test, GDK_KEY_Escape, 0);
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpuint(waytator_video_timeline_get_n_ranges(timeline), ==, 1);
}

static int
test_natural_width(GtkWidget *widget)
{
  int width;

  gtk_widget_measure(widget, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &width, NULL, NULL);
  return width;
}

//every part of the strip fits next to the others at every width, and playback stays where it is when the tools change
static void
test_strip_fits(void)
{
  static const int widths[] = { 1120, 1050, 1000, 900, 640, 400, 367 };

  //once more in a short window, which folds it further
  for (guint i = 0; i < 2 * G_N_ELEMENTS(widths); i++) {
    const int window_width = widths[i % G_N_ELEMENTS(widths)];
    g_autoptr(TestEditor) test = test_editor_new(NULL, window_width, i < G_N_ELEMENTS(widths) ? 760 : 480);
    GtkWidget *transport = test_child(test, "transport_group");
    GtkWidget *tools = test_child(test, "tools_group");
    GtkWidget *zoom = test_child(test, "zoom_group");
    GtkWidget *panel = test_child(test, "panel");
    graphene_rect_t before;

    test_lay_out(test->window);
    g_assert_true(gtk_widget_compute_bounds(transport, panel, &before));
    //once more each way, for what is left of the time before
    for (int round = 0; round < 4; round++) {
      graphene_rect_t bounds[3];

      test_lay_out(test->window);
      g_assert_true(gtk_widget_compute_bounds(transport, GTK_WIDGET(test->editor), &bounds[0]));
      g_assert_true(gtk_widget_compute_bounds(tools, GTK_WIDGET(test->editor), &bounds[1]));
      g_assert_true(gtk_widget_compute_bounds(zoom, GTK_WIDGET(test->editor), &bounds[2]));
      g_assert_cmpfloat(bounds[0].origin.x, >=, 16);
      //the window is wider than it was asked to be with a wide font
      g_assert_cmpfloat(bounds[0].origin.x + test_natural_width(transport),
                        <=,
                        gtk_widget_get_width(GTK_WIDGET(test->editor)) - 16);
      g_assert_cmpfloat(bounds[1].origin.x + test_natural_width(tools), <=, bounds[2].origin.x);
      for (int j = 1; j < 3; j++)
        g_assert_false(graphene_rect_intersection(&bounds[0], &bounds[j], NULL));
      //in the panel, which gets taller for the annotations
      g_assert_true(gtk_widget_compute_bounds(transport, panel, &bounds[0]));
      g_assert_true(graphene_rect_equal(&bounds[0], &before));
      if (waytator_video_editor_get_annotating(test->editor))
        g_assert_cmpint(gtk_box_get_spacing(GTK_BOX(test->window->tool_group)), ==, gtk_box_get_spacing(GTK_BOX(tools)));
      waytator_video_editor_set_annotating(test->editor, round % 2 == 0);
    }
  }
}

//every key shown in a widget lies inside the button it is for. gives how many there are
static guint
test_assert_keys_inside(GtkWidget *widget,
                        GtkWidget *button)
{
  guint n = 0;

  if (!gtk_widget_get_mapped(widget))
    return 0;
  if (GTK_IS_BUTTON(widget))
    button = widget;
  if (gtk_widget_has_css_class(widget, "tool-shortcut-hint")) {
    graphene_rect_t bounds;
    graphene_rect_t room;

    g_assert_nonnull(button);
    g_assert_true(gtk_widget_compute_bounds(widget, button, &bounds));
    g_assert_true(gtk_widget_compute_bounds(button, button, &room));
    g_test_message("%s: %.1f from the right and %.1f from the bottom of %.0f by %.0f",
                   gtk_widget_get_tooltip_text(button) != NULL ? gtk_widget_get_tooltip_text(button) : "a menu",
                   room.origin.x + room.size.width - bounds.origin.x - bounds.size.width,
                   room.origin.y + room.size.height - bounds.origin.y - bounds.size.height,
                   room.size.width,
                   room.size.height);
    g_assert_true(graphene_rect_contains_rect(&room, &bounds));
    //in the corner, not over the icon in the middle
    g_assert_cmpfloat(bounds.origin.x, >, room.origin.x + room.size.width / 2.0f);
    g_assert_cmpfloat(bounds.origin.y, >, room.origin.y + room.size.height / 2.0f);
    return 1;
  }
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child))
    n += test_assert_keys_inside(child, button);
  return n;
}

//in the strip, its menu of shapes and the options, however far the strip is closed up. none makes a tool any bigger
static void
test_keys_sit_in_their_buttons(void)
{
  static const int widths[] = { 1120, 700, 367 };

  for (guint i = 0; i < G_N_ELEMENTS(widths); i++) {
    g_autoptr(TestEditor) test = test_editor_new(NULL, widths[i], 760);
    WaytatorWindow *window = test->window;
    GtkWidget *tools = test_child(test, "tools_group");
    int height;

    gtk_widget_measure(tools, GTK_ORIENTATION_VERTICAL, -1, NULL, &height, NULL, NULL);
    g_assert_cmpint(height, ==, 40);
    //sound, split and crop
    g_assert_cmpuint(test_assert_keys_inside(tools, NULL), ==, 3);

    test_press_key(test, GDK_KEY_b, 0);
    test_lay_out(window);
    gtk_widget_measure(tools, GTK_ORIENTATION_VERTICAL, -1, NULL, &height, NULL, NULL);
    g_assert_cmpint(height, ==, 40);
    g_assert_cmpuint(test_assert_keys_inside(tools, NULL), ==, 6);
    g_assert_cmpuint(test_assert_keys_inside(window->settings_group, NULL), >, 0);

    //O and L are the video's own, so two of the four have none
    gtk_menu_button_popup(window->shapes_tool_button);
    test_wait(gtk_widget_get_mapped(GTK_WIDGET(window->shapes_popover)));
    test_lay_out(window);
    g_assert_cmpuint(test_assert_keys_inside(GTK_WIDGET(window->shapes_popover), NULL), ==, 2);
    gtk_menu_button_popdown(window->shapes_tool_button);
    test_wait(!gtk_widget_get_mapped(GTK_WIDGET(window->shapes_popover)));
  }
}

static guint
test_n_segments(TestEditor *test)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(waytator_video_editor_get_edit(test->editor));

  return waytator_video_state_get_n_segments(state);
}

//a key in the corner of a footage tool does what the button does, also once the button is another one
static void
test_footage_keys_do_what_their_buttons_do(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorVideoTimeline *timeline = WAYTATOR_VIDEO_TIMELINE(test_child(test, "timeline"));
  GtkWidget *split = test_child(test, "split_button");
  GtkWidget *view = test_child(test, "view");
  const gint64 bounds[] = { 0, 2 * WAYTATOR_VIDEO_SECOND, 2 * WAYTATOR_VIDEO_SECOND, 10 * WAYTATOR_VIDEO_SECOND };
  const gint64 apart[] = { 0, 2 * WAYTATOR_VIDEO_SECOND, 2 * WAYTATOR_VIDEO_SECOND, 7 * WAYTATOR_VIDEO_SECOND };

  for (int i = 0; i < 2; i++)
    test_press_key(test, GDK_KEY_Right, GDK_SHIFT_MASK);
  g_assert_cmpstr(gtk_widget_get_tooltip_text(split), ==, "Split at the playhead (S)");
  test_press_key(test, GDK_KEY_s, 0);
  g_assert_cmpuint(test_n_segments(test), ==, 2);

  //two pieces side by side
  waytator_video_timeline_set_ranges(timeline, bounds, 2, WAYTATOR_VIDEO_RAIL_VIDEO);
  test_lay_out(test->window);
  g_assert_cmpstr(gtk_widget_get_tooltip_text(split), ==, "Join the two pieces (S)");
  g_assert_cmpuint(test_assert_keys_inside(split, NULL), ==, 1);
  test_press_key(test, GDK_KEY_s, 0);
  g_assert_cmpuint(test_n_segments(test), ==, 1);

  //two that can't be joined: the button can do nothing with them, and its key goes on splitting
  test_press_key(test, GDK_KEY_s, 0);
  g_assert_true(waytator_video_edit_remove(waytator_video_editor_get_edit(test->editor),
                                           2 * WAYTATOR_VIDEO_SECOND,
                                           5 * WAYTATOR_VIDEO_SECOND));
  waytator_video_timeline_set_ranges(timeline, apart, 2, WAYTATOR_VIDEO_RAIL_VIDEO);
  test_press_key(test, GDK_KEY_Right, GDK_SHIFT_MASK);
  test_lay_out(test->window);
  g_assert_false(gtk_widget_get_sensitive(split));
  g_assert_cmpuint(test_assert_keys_inside(split, NULL), ==, 0);
  test_press_key(test, GDK_KEY_s, 0);
  g_assert_cmpuint(test_n_segments(test), ==, 3);

  test_press_key(test, GDK_KEY_c, 0);
  g_assert_true(waytator_video_view_get_cropping(WAYTATOR_VIDEO_VIEW(view)));
  g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(test_child(test, "transform_button"))));
}

//a short window has room for a picture to draw on, and drawing on it never changes its size
static void
test_short_windows_leave_a_picture(void)
{
  //the last is as wide as the whole strip needs, and too low for the options to have a row of their own
  static const int sizes[][2] = { { 700, 480 }, { 900, 500 }, { 1024, 400 } };

  for (guint i = 0; i < G_N_ELEMENTS(sizes); i++) {
    g_autoptr(TestEditor) test = test_editor_new(NULL, sizes[i][0], sizes[i][1]);
    GtkWidget *view = test_child(test, "view");
    GtkWidget *transport = test_child(test, "transport_group");
    GtkWidget *tools = test_child(test, "tools_group");
    GtkWidget *settings = test->window->settings_group;
    WaytatorVideoPlace place;
    WaytatorVideoPlace after;
    graphene_rect_t bounds;
    graphene_rect_t picture;
    graphene_rect_t strip;

    test_lay_out(test->window);
    test_press_key(test, GDK_KEY_b, 0);
    test_lay_out(test->window);
    g_assert_cmpint(gtk_widget_get_height(GTK_WIDGET(test->window)), ==, sizes[i][1]);
    g_assert_true(waytator_video_view_get_place(WAYTATOR_VIDEO_VIEW(view), &place));
    g_test_message("%d by %d: a picture %.0f wide", sizes[i][0], sizes[i][1], place.width);
    g_assert_cmpfloat(place.width, >=, 220);

    //playback is in the strip, and the options are clear of the picture
    g_assert_true(gtk_widget_compute_bounds(transport, GTK_WIDGET(test->editor), &bounds));
    g_assert_true(gtk_widget_compute_bounds(tools, GTK_WIDGET(test->editor), &strip));
    g_assert_cmpfloat(bounds.origin.y, >=, strip.origin.y - 1);
    g_assert_cmpfloat(bounds.origin.x, >=, strip.origin.x + strip.size.width);
    g_assert_true(gtk_widget_compute_bounds(settings, view, &bounds));
    graphene_rect_init(&picture, (float) place.x, (float) place.y, (float) place.width, (float) place.height);
    g_assert_false(graphene_rect_intersection(&bounds, &picture, NULL));
    g_assert_cmpfloat(bounds.origin.x + bounds.size.width, <=, gtk_widget_get_width(view));
    g_assert_cmpfloat(bounds.origin.y + bounds.size.height, <=, gtk_widget_get_height(view));

    //what is selected is still told, without a row for it
    g_assert_false(gtk_widget_get_mapped(test_child(test, "footer")));
    g_assert_false(gtk_widget_get_mapped(test_child(test, "scope_pill")));
    test_drag(test, 0.2, 0.2, 0.4, 0.4);
    test_lay_out(test->window);
    g_assert_true(gtk_widget_get_mapped(test_child(test, "scope_pill")));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(test_child(test, "scope_pill"))), ==, test_scope(test));
    g_assert_true(waytator_video_view_get_place(WAYTATOR_VIDEO_VIEW(view), &after));
    g_assert_true(waytator_video_place_equal(&place, &after));

    //cropping says its size there and has the way back to the whole picture
    test_press_key(test, GDK_KEY_c, 0);
    test_lay_out(test->window);
    g_assert_true(gtk_widget_get_mapped(test_child(test, "crop_status")));
  }
}

//--- drawing

static void
test_draws_and_undoes(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorVideoEdit *edit = waytator_video_editor_get_edit(test->editor);

  test_press_key(test, GDK_KEY_a, 0);
  test_drag(test, 0.2, 0.3, 0.6, 0.7);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpint(test_stroke(test, 0)->tool, ==, WAYTATOR_TOOL_ARROW);
  g_assert_cmpint(test_object(test, 0)->end, ==, 3 * WAYTATOR_VIDEO_SECOND);
  //8 on a full HD video, scaled to this small one
  g_assert_cmpfloat_with_epsilon(test_stroke(test, 0)->width, 8.0 * TEST_HEIGHT / 1080, 0.001);
  g_assert_cmpstr(test_scope(test), ==, "Arrow, 3.00 s, 0:00.00 to 0:03.00");
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  g_assert_true(waytator_video_editor_has_unsaved_changes(test->editor));
  g_assert_true(gtk_widget_get_sensitive(GTK_WIDGET(test->window->undo_button)));

  test_click_on(test, GTK_WIDGET(test->window->undo_button));
  g_assert_cmpuint(test_n_objects(test), ==, 0);
  g_assert_cmpstr(test_scope(test), ==, "");
  g_assert_false(waytator_video_edit_can_undo(edit));
  test_click_on(test, GTK_WIDGET(test->window->redo_button));
  g_assert_cmpuint(test_n_objects(test), ==, 1);

  //what was just drawn is let go of once the playhead is somewhere else, and the arrows moved only that
  test_drag(test, 0.2, 0.7, 0.4, 0.9);
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  test_press_key(test, GDK_KEY_Right, 0);
  g_assert_cmpuint(test_n_selected(test), ==, 0);
}

//with the tools for the footage in the strip a click on something drawn is for that too
static void
test_a_click_takes_up_an_object(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorVideoEdit *edit = waytator_video_editor_get_edit(test->editor);
  GtkWidget *view = test_child(test, "view");
  guint text;
  double x;
  double y;

  test_press_key(test, GDK_KEY_r, 0);
  test_drag(test, 0.2, 0.3, 0.4, 0.5);
  test_press_key(test, GDK_KEY_t, 0);
  test_get_point(test, 0.5, 0.9, &x, &y);
  test_click_at(test, view, x, y);
  test_wait(test_find_entry(test) != NULL);
  gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "One");
  g_signal_emit_by_name(test_find_entry(test), "activate");
  test_wait(test_find_entry(test) == NULL);
  text = test_object(test, 1)->id;
  waytator_video_editor_set_annotating(test->editor, FALSE);

  //beside everything, and where something only shows later, nothing happens
  test_get_point(test, 0.8, 0.2, &x, &y);
  test_click_at(test, view, x, y);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  test_press_key(test, GDK_KEY_End, 0);
  test_get_point(test, 0.3, 0.3, &x, &y);
  test_click_at(test, view, x, y);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  test_press_key(test, GDK_KEY_Home, 0);
  //nor for a drag that ends on it
  test_drag(test, 0.6, 0.2, 0.3, 0.3);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));

  test_get_point(test, 0.3, 0.3, &x, &y);
  test_pointer(test, TEST_WIRE_MOVE, view, x, y);
  g_assert_cmpstr(gdk_cursor_get_name(gtk_widget_get_cursor(view)), ==, "pointer");
  test_press_key(test, GDK_KEY_space, 0);
  test_click_at(test, view, x, y);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpstr(gtk_button_get_icon_name(GTK_BUTTON(test_child(test, "play_button"))), ==,
                  "media-playback-start-symbolic");
  g_assert_cmpint(test->window->active_tool, ==, WAYTATOR_TOOL_SELECT);
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  g_assert_cmpstr(test_scope(test), ==, "Rectangle, 3.00 s, 0:00.00 to 0:03.00");

  //the second half of a double click counts for what the first was on, though the picture is another size by then
  test_press_key(test, GDK_KEY_Home, 0);
  waytator_video_editor_set_annotating(test->editor, FALSE);
  test_lay_out(test->window);
  test_get_point(test, 0.52, 0.89, &x, &y);
  for (int i = 0; i < 2; i++) {
    test_pointer(test, TEST_WIRE_MOVE, view, x, y);
    test_pointer(test, TEST_WIRE_PRESS, view, x, y);
    if (i == 0)
      test_pointer(test, TEST_WIRE_RELEASE, view, x, y);
    else
      test_wire_send((const gint32[]) { TEST_WIRE_RELEASE, 0, test_clock += 20, test->surface, test->surface,
                                        test->x, test->y, test->x, test->y, GDK_BUTTON1_MASK, 1 }, 11);
    if (i == 0)
      g_assert_cmpuint(waytator_video_timeline_get_selected_objects(WAYTATOR_VIDEO_TIMELINE(test_child(test, "timeline")),
                                                                    NULL)[0], ==, text);
  }
  test->state = 0;
  test_wait(test_find_entry(test) != NULL);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(test_find_entry(test))), ==, "One");
  gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(test_find_entry(test), GTK_TYPE_POPOVER)));

  //cropping has the picture to itself, and what is being saved can't be changed
  test_press_key(test, GDK_KEY_c, 0);
  test_lay_out(test->window);
  test_click_at(test, view, gtk_widget_get_width(view) * 0.5, gtk_widget_get_height(view) * 0.5);
  g_assert_true(waytator_video_view_get_cropping(WAYTATOR_VIDEO_VIEW(view)));
  test_press_key(test, GDK_KEY_Escape, 0);
  waytator_video_edit_set_locked(edit, TRUE);
  test_lay_out(test->window);
  test_get_point(test, 0.3, 0.3, &x, &y);
  test_click_at(test, view, x, y);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  waytator_video_edit_set_locked(edit, FALSE);
}

//in the middle of a drag or a stroke undo is about that, and not about the step before it
static void
test_undo_calls_off_a_drag(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *view = test_child(test, "view");
  double x;
  double y;

  test_press_key(test, GDK_KEY_r, 0);
  test_drag(test, 0.2, 0.3, 0.4, 0.5);
  for (int drawing = 0; drawing < 2; drawing++) {
    g_autoptr(WaytatorStroke) before = waytator_stroke_copy(test_stroke(test, 0));

    //the outline, and beside it
    test_get_point(test, drawing ? 0.6 : 0.3, 0.3, &x, &y);
    test_pointer(test, TEST_WIRE_MOVE, view, x, y);
    test_pointer(test, TEST_WIRE_PRESS, view, x, y);
    test_pointer(test, TEST_WIRE_MOVE, view, x + 40, y + 20);
    gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
    test_pointer(test, TEST_WIRE_MOVE, view, x + 60, y + 30);
    test_pointer(test, TEST_WIRE_RELEASE, view, x + 60, y + 30);
    g_assert_cmpuint(test_n_objects(test), ==, 1);
    g_assert_true(waytator_stroke_equal(before, test_stroke(test, 0)));
    g_assert_false(gtk_widget_get_sensitive(GTK_WIDGET(test->window->redo_button)));
    test_clock += 1000;
  }
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  g_assert_cmpuint(test_n_objects(test), ==, 0);
}

//a button beside what is selected copies it to right after, where the playhead goes to show it
//the last of the buttons beside what is selected: Edit, which a rectangle has no use for, Duplicate and Delete
static GtkWidget *
test_find_delete_button(TestEditor *test)
{
  GtkWidget *delete = NULL;
  GtkWidget *overlay = test_child(test, "picture_overlay");

  for (GtkWidget *child = gtk_widget_get_first_child(overlay); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    if (gtk_widget_has_css_class(child, "overlay-action-group"))
      delete = gtk_widget_get_last_child(child);
  }
  g_assert_nonnull(delete);
  return delete;
}

static void
test_duplicates(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);

  test_press_key(test, GDK_KEY_r, 0);
  test_drag(test, 0.2, 0.3, 0.4, 0.5);
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.redo", NULL);
  waytator_window_select_tool(test->window, WAYTATOR_TOOL_SELECT);
  test_drag(test, 0.2, 0.3, 0.3, 0.3);
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  {
    GtkWidget *delete = test_find_delete_button(test);

    test_wait(gtk_widget_get_mapped(delete));
    g_assert_false(gtk_widget_get_mapped(gtk_widget_get_first_child(gtk_widget_get_parent(delete))));
    test_click_on(test, gtk_widget_get_prev_sibling(delete));
    g_assert_cmpuint(test_n_objects(test), ==, 2);
    g_assert_cmpstr(test_scope(test), ==, "Rectangle, 3.00 s, 0:03.00 to 0:06.00");
    g_assert_cmpint(waytator_video_view_get_position(WAYTATOR_VIDEO_VIEW(test_child(test, "view"))), ==,
                    3 * WAYTATOR_VIDEO_SECOND);
    test_wait(gtk_widget_get_mapped(delete));
    test_click_on(test, delete);
    g_assert_cmpuint(test_n_objects(test), ==, 1);
  }
}

//--- the options

static void
test_assert_shows_color(TestEditor *test,
                        guint       pinned)
{
  WaytatorVideoAnnotateStyle options;

  waytator_window_get_options(test->window, &options);
  g_assert_true(waytator_window_same_color(&options.color, &test->window->palette_colors[pinned]));
}

static gboolean
test_is_color(const WaytatorStroke *stroke,
              const GdkRGBA        *color)
{
  const GdkRGBA own = { (float) stroke->r, (float) stroke->g, (float) stroke->b, 1.0f };

  return waytator_window_same_color(&own, color);
}

//the options are those of what is selected, wherever it was selected, and change it. without a selection they are the
//tool's
static void
test_options_follow_the_selection(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorWindow *window = test->window;
  WaytatorVideoTimeline *timeline = WAYTATOR_VIDEO_TIMELINE(test_child(test, "timeline"));
  guint line;
  guint text;

  test_press_key(test, GDK_KEY_b, 0);
  test_press_key(test, GDK_KEY_2, 0);
  test_drag(test, 0.1, 0.1, 0.3, 0.2);
  line = test_object(test, 0)->id;
  g_assert_true(test_is_color(test_stroke(test, 0), &window->palette_colors[1]));

  //the one that was just drawn, and the next with it
  test_press_key(test, GDK_KEY_3, 0);
  g_assert_true(test_is_color(test_stroke(test, 0), &window->palette_colors[2]));
  test_drag(test, 0.1, 0.4, 0.3, 0.5);
  g_assert_true(test_is_color(test_stroke(test, 1), &window->palette_colors[2]));

  {
    const GdkRGBA red = window->palette_colors[0];
    WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_TEXT, 10.0, &red, &red, 0);
    g_autoptr(WaytatorVideoObject) object = NULL;

    waytator_stroke_add_point(stroke, 200.0, 100.0);
    stroke->text = g_strdup("Hello");
    object = waytator_video_object_new(stroke);
    text = waytator_video_edit_add_object(waytator_video_editor_get_edit(test->editor), object,
                                          5 * WAYTATOR_VIDEO_SECOND, 8 * WAYTATOR_VIDEO_SECOND);
  }

  //picked on the rail the text takes Select along, and shows its own size and color, which are not the tool's
  waytator_video_timeline_set_selected_objects(timeline, &text, 1);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_SELECT);
  test_assert_shows_color(test, 0);
  g_assert_true(gtk_widget_get_visible(GTK_WIDGET(window->text_size_spin)));
  g_assert_false(gtk_widget_get_visible(window->size_presets));
  g_assert_cmpfloat(gtk_spin_button_get_value(window->text_size_spin), ==, 60.0);
  test_click_on(test, window->palette_buttons[1]);
  g_assert_true(test_is_color(test_stroke(test, 2), &window->palette_colors[1]));
  g_assert_true(test_is_color(test_stroke(test, 1), &window->palette_colors[2]));
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &window->palette_colors[2]));
  g_assert_false(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_TEXT], &window->palette_colors[1]));
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  test_assert_shows_color(test, 0);

  waytator_video_timeline_set_selected_objects(timeline, &line, 1);
  test_assert_shows_color(test, 2);
  g_assert_true(gtk_widget_get_visible(window->size_presets));
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  g_assert_false(gtk_widget_get_visible(window->settings_group));

  test_press_key(test, GDK_KEY_t, 0);
  g_assert_cmpfloat(gtk_spin_button_get_value(window->text_size_spin), ==, 48.0);
}

//a text on a video is a caption, white on a dark plate, whose colors are its own: nobody wants one in the red of the last
//arrow, or a box filled with the last caption's plate
static void
test_captions_have_their_own_colors(void)
{
  g_autofree char *path = waytator_settings_path();
  g_autofree char *folder = g_path_get_dirname(path);
  const GdkRGBA yellow = { 1.0f, 1.0f, 0.0f, 0.5f };
  const GdkRGBA blue = { 0.0f, 0.0f, 1.0f, 0.5f };

  g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
  g_assert_true(g_file_set_contents(path, "[preferences]\nremember_last_tool=true\n", -1, NULL));
  for (int again = 0; again < 2; again++) {
    g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
    WaytatorWindow *window = test->window;
    const WaytatorStroke *stroke;

    test_press_key(test, GDK_KEY_b, 0);
    test_press_key(test, GDK_KEY_2, 0);
    test_press_key(test, GDK_KEY_t, 0);
    g_assert_true(gtk_widget_get_mapped(GTK_WIDGET(window->fill_color_button)));
    test_send_key(GDK_KEY_Return, 0);
    test_wait(test_find_entry(test) != NULL);
    gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "One");
    g_signal_emit_by_name(test_find_entry(test), "activate");
    test_wait(test_find_entry(test) == NULL);
    stroke = test_stroke(test, 0);
    if (again) {
      g_assert_true(test_is_color(stroke, &window->palette_colors[2]));
      g_assert_cmpfloat_with_epsilon(stroke->fill_r, 1.0, 0.01);
      g_assert_cmpfloat_with_epsilon(stroke->fill_a, 0.5, 0.01);
      break;
    }
    g_assert_cmpfloat(MIN(stroke->r, MIN(stroke->g, stroke->b)), ==, 1.0);
    g_assert_cmpfloat(MAX(stroke->fill_r, MAX(stroke->fill_g, stroke->fill_b)), <, 0.2);
    g_assert_cmpfloat(stroke->fill_a, >, 0.7);
    g_assert_cmpfloat(stroke->fill_a, <, 1.0);

    //what the caption is given changes it and the next one, and nothing that is drawn
    gtk_color_dialog_button_set_rgba(window->fill_color_button, &yellow);
    test_press_key(test, GDK_KEY_3, 0);
    stroke = test_stroke(test, 0);
    g_assert_cmpfloat(stroke->fill_r, ==, 1.0);
    g_assert_true(test_is_color(stroke, &window->palette_colors[2]));
    test_press_key(test, GDK_KEY_r, 0);
    test_assert_shows_color(test, 1);
    g_assert_cmpfloat(gtk_color_dialog_button_get_rgba(window->fill_color_button)->alpha, ==, 0.0);
    gtk_color_dialog_button_set_rgba(window->fill_color_button, &blue);
    g_assert_true(gdk_rgba_equal(&window->tool_fill_colors[WAYTATOR_TOOL_CIRCLE], &blue));
    test_press_key(test, GDK_KEY_t, 0);
    test_assert_shows_color(test, 2);
    g_assert_true(gdk_rgba_equal(gtk_color_dialog_button_get_rgba(window->fill_color_button), &yellow));
  }
  g_unlink(path);
}

//a slider goes through many sizes on the way to one, and undo goes back to where it began. a preset is a step by itself
static void
test_a_slider_is_one_step(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorWindow *window = test->window;
  GtkWidget *scale = GTK_WIDGET(window->width_scale);
  double width;

  test_press_key(test, GDK_KEY_a, 0);
  test_drag(test, 0.2, 0.3, 0.6, 0.7);
  width = test_stroke(test, 0)->width;
  gtk_toggle_button_set_active(window->size_drawer_button, TRUE);
  test_wait(gtk_revealer_get_child_revealed(window->size_drawer));
  test_lay_out(window);

  test_pointer(test, TEST_WIRE_MOVE, scale, 40, gtk_widget_get_height(scale) / 2.0);
  test_pointer(test, TEST_WIRE_PRESS, scale, 40, gtk_widget_get_height(scale) / 2.0);
  for (int i = 0; i < 5; i++)
    test_pointer(test, TEST_WIRE_MOVE, scale, 60 + 20 * i, gtk_widget_get_height(scale) / 2.0);
  test_pointer(test, TEST_WIRE_RELEASE, scale, 140, gtk_widget_get_height(scale) / 2.0);
  g_assert_cmpfloat(test_stroke(test, 0)->width, >, width);
  g_assert_cmpfloat_with_epsilon(window->tool_widths[WAYTATOR_TOOL_ARROW] * TEST_HEIGHT / 1080,
                                 test_stroke(test, 0)->width, 0.001);
  //and the arrow keys are the playhead's again
  test_wait(gtk_root_get_focus(GTK_ROOT(window)) == test_child(test, "view"));

  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(test_stroke(test, 0)->width, width, 0.001);
  g_assert_cmpfloat_with_epsilon(gtk_range_get_value(GTK_RANGE(window->width_scale)), 8.0, 0.001);

  test_click_on(test, window->size_preset_buttons[2]);
  test_click_on(test, window->size_preset_buttons[0]);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat(test_stroke(test, 0)->width, >, width);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(test_stroke(test, 0)->width, width, 0.001);
}

static void
test_wait_for(guint milliseconds)
{
  gboolean done = FALSE;

  g_timeout_add(milliseconds, test_give_up, &done);
  while (!done)
    g_main_context_iteration(NULL, TRUE);
}

//clicks on + and - go through sizes on the way to one as well, by steps that can be seen on a video
static void
test_size_clicks_are_one_step(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorWindow *window = test->window;
  GtkWidget *plus;

  test_press_key(test, GDK_KEY_t, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "One");
  g_signal_emit_by_name(test_find_entry(test), "activate");
  test_wait(test_find_entry(test) == NULL);

  plus = gtk_widget_get_last_child(GTK_WIDGET(window->text_size_spin));
  g_assert_true(GTK_IS_BUTTON(plus));
  for (int i = 0; i < 3; i++)
    test_click_on(test, plus);
  g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(window->text_size_spin), 60.0, 0.001);
  //the keys go to the video meanwhile
  g_assert_true(gtk_root_get_focus(GTK_ROOT(window)) == test_child(test, "view"));
  g_assert_cmpfloat_with_epsilon(test_stroke(test, 0)->width, 60.0 * TEST_HEIGHT / 1080, 0.001);
  test_wait_for(800);
  test_click_on(test, plus);
  test_click_on(test, gtk_widget_get_prev_sibling(plus));
  test_click_on(test, gtk_widget_get_prev_sibling(plus));
  g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(window->text_size_spin), 56.0, 0.001);

  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(window->text_size_spin), 60.0, 0.001);

  //a color is a change of its own, right after them too
  test_click_on(test, plus);
  test_click_on(test, window->palette_buttons[1]);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(window->text_size_spin), 64.0, 0.001);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(window->text_size_spin), 60.0, 0.001);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(window->text_size_spin), 48.0, 0.001);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
}

//the options go away under a slider that is still held, and never hear that it was let go
static void
test_a_slider_lost_is_let_go(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorWindow *window = test->window;
  GtkWidget *scale = GTK_WIDGET(window->width_scale);
  double width;

  test_press_key(test, GDK_KEY_a, 0);
  test_drag(test, 0.2, 0.3, 0.6, 0.7);
  gtk_toggle_button_set_active(window->size_drawer_button, TRUE);
  test_wait(gtk_revealer_get_child_revealed(window->size_drawer));
  test_lay_out(window);
  test_pointer(test, TEST_WIRE_MOVE, scale, 40, gtk_widget_get_height(scale) / 2.0);
  test_pointer(test, TEST_WIRE_PRESS, scale, 40, gtk_widget_get_height(scale) / 2.0);
  for (int i = 0; i < 3; i++)
    test_press_key(test, GDK_KEY_Escape, 0);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  test_pointer(test, TEST_WIRE_RELEASE, test_child(test, "view"), 5, 5);

  test_press_key(test, GDK_KEY_v, 0);
  test_drag(test, 0.4, 0.5, 0.5, 0.5);
  test_press_key(test, GDK_KEY_bracketright, 0);
  width = test_stroke(test, 0)->width;
  //longer than sizes that follow each other are one change for
  test_wait_for(700);
  test_press_key(test, GDK_KEY_bracketright, 0);
  g_assert_cmpfloat(test_stroke(test, 0)->width, >, width);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(test_stroke(test, 0)->width, width, 0.001);
}

//--- the selection

static void
test_escape_goes_back_one_level_at_a_time(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *view = test_child(test, "view");
  double x;
  double y;

  test_press_key(test, GDK_KEY_b, 0);
  test_drag(test, 0.2, 0.2, 0.4, 0.4);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  test_get_point(test, 0.6, 0.6, &x, &y);
  test_pointer(test, TEST_WIRE_MOVE, view, x, y);
  test_pointer(test, TEST_WIRE_PRESS, view, x, y);
  test_pointer(test, TEST_WIRE_MOVE, view, x + 40, y + 20);
  g_assert_cmpuint(test_n_selected(test), ==, 1);

  //the line under way, what is selected, annotating, and only then the window's own meaning of it
  test_press_key(test, GDK_KEY_Escape, 0);
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  test_pointer(test, TEST_WIRE_RELEASE, view, x + 40, y + 20);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_press_key(test, GDK_KEY_Escape, 0);
  g_assert_cmpuint(test_n_selected(test), ==, 0);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  test_press_key(test, GDK_KEY_Escape, 0);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  g_assert_false(waytator_video_editor_handle_key(test->editor, GDK_KEY_Escape, 0));

  //the footage's selection goes the same way
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  g_assert_true(waytator_video_editor_handle_key(test->editor, GDK_KEY_Escape, 0));
  g_assert_cmpstr(test_scope(test), ==, "");
}

//a click on one of the three lanes the rail shows
static void
test_click_lane(TestEditor *test,
                guint       shown)
{
  GtkWidget *timeline = test_child(test, "timeline");

  test_click_at(test, timeline, 48 + 30, gtk_widget_get_height(timeline) - 10 - 64 + shown * 22 + 10);
}

static void
test_delete_leaves_the_footage(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *view = test_child(test, "view");
  double x;
  double y;

  //footage that was picked before is let go of, or it would be what goes
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  test_press_key(test, GDK_KEY_b, 0);
  test_press_key(test, GDK_KEY_Delete, 0);
  g_assert_cmpint(test_duration(test), ==, 10 * WAYTATOR_VIDEO_SECOND);

  test_drag(test, 0.2, 0.2, 0.4, 0.4);
  test_drag(test, 0.6, 0.2, 0.8, 0.4);
  test_press_key(test, GDK_KEY_Delete, 0);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpint(test_duration(test), ==, 10 * WAYTATOR_VIDEO_SECOND);
  test_press_key(test, GDK_KEY_BackSpace, 0);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpint(test_duration(test), ==, 10 * WAYTATOR_VIDEO_SECOND);

  //neither is it in the middle of a line
  test_get_point(test, 0.6, 0.6, &x, &y);
  test_pointer(test, TEST_WIRE_MOVE, view, x, y);
  test_pointer(test, TEST_WIRE_PRESS, view, x, y);
  test_pointer(test, TEST_WIRE_MOVE, view, x + 40, y + 20);
  test_press_key(test, GDK_KEY_Delete, 0);
  test_pointer(test, TEST_WIRE_RELEASE, view, x + 40, y + 20);
  g_assert_cmpint(test_duration(test), ==, 10 * WAYTATOR_VIDEO_SECOND);

  //and a chip is picked with a click, from the tools for the footage too
  waytator_video_editor_set_annotating(test->editor, FALSE);
  g_assert_cmpuint(test_n_selected(test), ==, 0);
  test_lay_out(test->window);
  test_click_lane(test, 0);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpint(test->window->active_tool, ==, WAYTATOR_TOOL_SELECT);
  {
    //lines drawn at the same time share a chip
    const guint n = test_n_objects(test) - test_n_selected(test);

    g_assert_cmpuint(test_n_selected(test), >, 0);
    test_press_key(test, GDK_KEY_Delete, 0);
    g_assert_cmpuint(test_n_objects(test), ==, n);
  }
  g_assert_cmpint(test_duration(test), ==, 10 * WAYTATOR_VIDEO_SECOND);
}

//in a short window the tools for annotations take room from the timeline. the chip that brings them is let go of first, or
//it would move out from under the pointer: dragged sideways onto another row, and clicked twice onto the footage
static void
test_a_chip_holds_still_in_a_short_window(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 700, 480);
  GtkWidget *timeline = test_child(test, "timeline");
  const WaytatorVideoPlacedObject *placed;
  graphene_rect_t before;
  double y;
  gint64 start;

  test_press_key(test, GDK_KEY_t, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "One");
  g_signal_emit_by_name(test_find_entry(test), "activate");
  test_wait(test_find_entry(test) == NULL);
  waytator_video_editor_set_annotating(test->editor, FALSE);
  test_lay_out(test->window);
  test_clock += 1000;

  y = gtk_widget_get_height(timeline) - 10 - 64 + 10;
  start = test_object(test, 0)->start;
  g_assert_true(gtk_widget_compute_bounds(timeline, GTK_WIDGET(test->window), &before));
  test_pointer(test, TEST_WIRE_MOVE, timeline, 60, y);
  test_pointer(test, TEST_WIRE_PRESS, timeline, 60, y);
  for (int i = 1; i <= 6; i++) {
    graphene_rect_t now;

    test_pointer(test, TEST_WIRE_MOVE, timeline, 60 + i * 5, y);
    test_lay_out(test->window);
    g_assert_true(gtk_widget_compute_bounds(timeline, GTK_WIDGET(test->window), &now));
    g_assert_true(graphene_rect_equal(&now, &before));
  }
  placed = test_object(test, 0);
  g_assert_cmpint(placed->start, >, start);
  g_assert_cmpuint(placed->row, ==, 0);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  test_pointer(test, TEST_WIRE_RELEASE, timeline, 90, y);
  g_assert_true(waytator_video_editor_get_annotating(test->editor));
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  test_lay_out(test->window);
  g_assert_true(gtk_widget_compute_bounds(timeline, GTK_WIDGET(test->window), &before));

  //the second click lands where the chip was
  waytator_video_editor_set_annotating(test->editor, FALSE);
  test_lay_out(test->window);
  test_clock += 1000;
  test_pointer(test, TEST_WIRE_MOVE, timeline, 95, y);
  for (int i = 0; i < 2; i++) {
    if (i == 1) {
      test_lay_out(test->window);
      g_assert_true(waytator_video_editor_get_annotating(test->editor));
    }
    test_send(test, (const gint32[]) { TEST_WIRE_PRESS, 0, test_clock += 20, test->surface, test->surface,
                                       test->x, test->y, test->x, test->y, 0, 1 }, 11);
    test_send(test, (const gint32[]) { TEST_WIRE_RELEASE, 0, test_clock += 20, test->surface, test->surface,
                                       test->x, test->y, test->x, test->y, GDK_BUTTON1_MASK, 1 }, 11);
  }
  test_wait(test_find_entry(test) != NULL);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(test_find_entry(test))), ==, "One");
  g_assert_cmpuint(test_n_selected(test), ==, 1);
}

//a video can close while one of its chips is on its way, and the next one opens without the tools
static void
test_closes_with_a_chip_held(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 700, 480);
  GtkWidget *timeline = test_child(test, "timeline");
  double y;

  test_press_key(test, GDK_KEY_t, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "One");
  g_signal_emit_by_name(test_find_entry(test), "activate");
  test_wait(test_find_entry(test) == NULL);
  waytator_video_editor_set_annotating(test->editor, FALSE);
  test_lay_out(test->window);
  test_clock += 1000;

  y = gtk_widget_get_height(timeline) - 10 - 64 + 10;
  test_pointer(test, TEST_WIRE_MOVE, timeline, 60, y);
  test_pointer(test, TEST_WIRE_PRESS, timeline, 60, y);
  for (int i = 1; i <= 6; i++)
    test_pointer(test, TEST_WIRE_MOVE, timeline, 60 + i * 5, y);
  g_assert_true(waytator_video_timeline_is_dragging_objects(WAYTATOR_VIDEO_TIMELINE(timeline)));
  waytator_video_editor_close(test->editor);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
}

static guint
test_selected(TestEditor *test)
{
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  return waytator_video_timeline_get_selected_objects(WAYTATOR_VIDEO_TIMELINE(test_child(test, "timeline")), NULL)[0];
}

//toward the user, or away from them when turns is below 0
static void
test_turn_wheel(TestEditor *test,
                GtkWidget  *widget,
                double      across,
                double      down,
                int         turns)
{
  test_pointer(test, TEST_WIRE_MOVE, widget, across, down);
  for (int i = 0; i < ABS(turns); i++)
    test_send(test,
              (const gint32[]) { TEST_WIRE_SCROLL, 0, test_clock += 20, test->surface, test->surface,
                                 test->x, test->y, test->x, test->y, 0, turns > 0 ? 1 : 0 }, 11);
}

//phase is 0 for down, 1 for along and 2 for up
static void
test_touch(TestEditor *test,
           GtkWidget  *widget,
           int         phase,
           double      across,
           double      down)
{
  graphene_rect_t bounds;
  double shift_x;
  double shift_y;
  int x;
  int y;

  g_assert_true(gtk_widget_compute_bounds(widget, GTK_WIDGET(test->window), &bounds));
  gtk_native_get_surface_transform(GTK_NATIVE(test->window), &shift_x, &shift_y);
  x = (int) lround(bounds.origin.x + shift_x + across);
  y = (int) lround(bounds.origin.y + shift_y + down);
  test_send(test,
            (const gint32[]) { TEST_WIRE_TOUCH, 0, test_clock += 20, phase, test->surface, 1, TRUE, x, y, x, y, 0 },
            12);
}

//more at the same time than the rail shows: the wheel gets to the others, and so does whatever selects one
static void
test_many_at_once(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *timeline = test_child(test, "timeline");
  GtkWidget *view = test_child(test, "view");
  //by the lane each is on, the last one drawn on the first
  guint ids[6];
  double chips_y;
  double x;
  double y;

  test_press_key(test, GDK_KEY_r, 0);
  for (guint i = 0; i < 6; i++) {
    test_drag(test, 0.05 + 0.15 * i, 0.3, 0.15 + 0.15 * i, 0.5);
    g_assert_cmpuint(test_n_objects(test), ==, i + 1);
    ids[5 - i] = test_object(test, i)->id;
  }
  test_lay_out(test->window);
  chips_y = gtk_widget_get_height(timeline) - 10 - 32;

  test_click_lane(test, 0);
  g_assert_cmpuint(test_selected(test), ==, ids[0]);
  test_click_lane(test, 2);
  g_assert_cmpuint(test_selected(test), ==, ids[2]);
  test_turn_wheel(test, timeline, 100, chips_y, 2);
  test_click_lane(test, 2);
  g_assert_cmpuint(test_selected(test), ==, ids[4]);
  test_turn_wheel(test, timeline, 100, chips_y, 5);
  test_click_lane(test, 2);
  g_assert_cmpuint(test_selected(test), ==, ids[5]);

  //pressed on the video, another one and one that is selected already but was scrolled away from
  test_get_point(test, 0.05 + 0.15 * 4, 0.4, &x, &y);
  test_click_at(test, view, x, y);
  g_assert_cmpuint(test_selected(test), ==, ids[1]);
  test_click_lane(test, 1);
  g_assert_cmpuint(test_selected(test), ==, ids[2]);
  test_turn_wheel(test, timeline, 100, chips_y, 5);
  test_get_point(test, 0.05 + 0.15 * 3, 0.4, &x, &y);
  test_click_at(test, view, x, y);
  g_assert_cmpuint(test_selected(test), ==, ids[2]);
  test_click_lane(test, 1);
  g_assert_cmpuint(test_selected(test), ==, ids[3]);
  //and a finger takes them along, up by two lanes
  test_turn_wheel(test, timeline, 100, chips_y, -5);
  test_touch(test, timeline, 0, 300, chips_y + 20);
  for (int up = 10; up <= 50; up += 10)
    test_touch(test, timeline, 1, 300, chips_y + 20 - up);
  test_touch(test, timeline, 2, 300, chips_y + 20 - 44);
  test_click_lane(test, 0);
  g_assert_cmpuint(test_selected(test), ==, ids[2]);
}

//a crop leaves annotations where they are and says so, and one that is picked on the rail can be pulled back in
static void
test_comes_back_from_outside(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorVideoEdit *edit = waytator_video_editor_get_edit(test->editor);
  const WaytatorVideoCrop crop = { 160, 90, 160, 90 };
  GtkWidget *view = test_child(test, "view");
  double at_x;
  double at_y;
  double x;

  test_press_key(test, GDK_KEY_r, 0);
  test_drag(test, 0.1, 0.1, 0.2, 0.2);
  x = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x;
  test_press_key(test, GDK_KEY_Escape, 0);
  test_press_key(test, GDK_KEY_Escape, 0);
  waytator_video_edit_set_crop(edit, &crop);
  test_lay_out(test->window);
  g_assert_cmpfloat(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, ==, x);

  test_click_lane(test, 0);
  g_assert_cmpstr(test_scope(test), ==, "Rectangle outside the picture, 3.00 s, 0:00.00 to 0:03.00");
  //it says so as soon as it is, and Escape leaves it where it was
  test_get_point(test, 0.3, 0.3, &at_x, &at_y);
  test_lay_out(test->window);
  test_pointer(test, TEST_WIRE_MOVE, view, at_x, at_y);
  test_pointer(test, TEST_WIRE_PRESS, view, at_x, at_y);
  g_assert_cmpstr(test_scope(test), ==, "Rectangle outside the picture, 3.00 s, 0:00.00 to 0:03.00");
  test_pointer(test, TEST_WIRE_MOVE, view, at_x + 20, at_y);
  g_assert_cmpstr(test_scope(test), ==, "Rectangle, 3.00 s, 0:00.00 to 0:03.00");
  test_press_key(test, GDK_KEY_Escape, 0);
  test_pointer(test, TEST_WIRE_RELEASE, view, at_x + 20, at_y);
  g_assert_cmpstr(test_scope(test), ==, "Rectangle outside the picture, 3.00 s, 0:00.00 to 0:03.00");
  test_clock += 1000;
  test_drag(test, 0.3, 0.3, 0.33, 0.33);
  g_assert_cmpfloat(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, >, x);
  g_assert_cmpstr(test_scope(test), ==, "Rectangle, 3.00 s, 0:00.00 to 0:03.00");

  //and with the keys
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  g_assert_cmpfloat(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, ==, x);
  test_click_lane(test, 0);
  test_press_key(test, GDK_KEY_Right, GDK_ALT_MASK);
  g_assert_cmpstr(test_scope(test), ==, "Rectangle, 3.00 s, 0:00.00 to 0:03.00");

  //a copy comes to where it can be seen, the one it was made from stays outside
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  test_click_lane(test, 0);
  test_wait(gtk_widget_get_mapped(test_find_delete_button(test)));
  test_click_on(test, gtk_widget_get_prev_sibling(test_find_delete_button(test)));
  g_assert_cmpstr(test_scope(test), ==, "Rectangle, 3.00 s, 0:03.00 to 0:06.00");
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  g_assert_cmpstr(test_scope(test), ==, "2 annotations, 1 outside the picture, 6.00 s, 0:00.00 to 0:06.00");
}

static void
test_nudges(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  double x;

  test_press_key(test, GDK_KEY_r, 0);
  test_drag(test, 0.2, 0.2, 0.4, 0.4);
  x = g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x;
  test_press_key(test, GDK_KEY_Right, GDK_ALT_MASK);
  test_press_key(test, GDK_KEY_Right, GDK_ALT_MASK | GDK_SHIFT_MASK);
  g_assert_cmpfloat_with_epsilon(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, x + 11, 0.001);
  //undone in one, though the keys had only just been pressed
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  g_assert_cmpfloat_with_epsilon(g_array_index(test_stroke(test, 0)->points, WaytatorPoint, 0).x, x, 0.001);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
}

//--- words

static void
test_writes_a_text(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *entry;

  test_press_key(test, GDK_KEY_t, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  entry = test_find_entry(test);
  gtk_editable_set_text(GTK_EDITABLE(entry), "One");
  g_signal_emit_by_name(entry, "activate");
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "One");
  test_wait(test_find_entry(test) == NULL);
  g_assert_true(gtk_root_get_focus(GTK_ROOT(test->window)) == test_child(test, "view"));

  //what is selected is what Enter opens, and once the playhead has gone on, and that is let go of, it begins the next one
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(test_find_entry(test))), ==, "One");
  g_signal_emit_by_name(test_find_entry(test), "activate");
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  test_wait(test_find_entry(test) == NULL);
  test_press_key(test, GDK_KEY_Right, 0);

  //clicking away keeps what was typed, and so does whatever else closes it
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(test_find_entry(test))), ==, "");
  gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "Two");
  gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(test_find_entry(test), GTK_TYPE_POPOVER)));
  g_assert_cmpuint(test_n_objects(test), ==, 2);

  //leaving the window counts what is still being typed among what would be lost
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  g_assert_false(waytator_video_editor_has_unsaved_changes(test->editor));
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "Three");
  g_assert_true(waytator_window_video_close_request(test->window));
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Three");
}

static gboolean
test_is_listening(GtkWidget *entry)
{
  return g_strcmp0(gtk_entry_get_placeholder_text(GTK_ENTRY(entry)), "Press a shortcut") == 0;
}

//the popover for a shortcut listens until a whole one was pressed and let go of, and then asks what it does
static void
test_records_a_shortcut(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *entry;
  GtkWidget *popover;
  GtkWidget *again;

  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  entry = test_find_entry(test);
  popover = gtk_widget_get_ancestor(entry, GTK_TYPE_POPOVER);
  again = gtk_widget_get_next_sibling(entry);
  g_assert_true(test_is_listening(entry));

  test_listen_key(popover, "key-pressed", GDK_KEY_Control_L, 0);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, "Ctrl+");
  test_listen_key(popover, "key-pressed", GDK_KEY_q, GDK_CONTROL_MASK);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, "Ctrl+Q");
  //held down it comes again, and one more on top of it is one too many
  test_listen_key(popover, "key-pressed", GDK_KEY_q, GDK_CONTROL_MASK);
  test_listen_key(popover, "key-pressed", GDK_KEY_w, GDK_CONTROL_MASK);
  test_listen_key(popover, "key-released", GDK_KEY_w, GDK_CONTROL_MASK);
  test_listen_key(popover, "key-released", GDK_KEY_q, GDK_CONTROL_MASK);
  g_assert_true(test_is_listening(entry));
  test_listen_key(popover, "key-released", GDK_KEY_Control_L, GDK_CONTROL_MASK);
  g_assert_false(test_is_listening(entry));
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, "Ctrl+Q");
  g_assert_true(test_has_keyboard(test, test_find_label(test)));
  g_assert_cmpuint(test_n_objects(test), ==, 0);

  //again, and off before there was one: the first is still there
  test_click(again);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, "");
  test_listen_key(popover, "key-pressed", GDK_KEY_Shift_L, 0);
  gtk_popover_popdown(GTK_POPOVER(popover));
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Ctrl+Q");
  g_assert_cmpint(test_stroke(test, 0)->tool, ==, WAYTATOR_TOOL_KEYS);
  g_assert_cmpint(test_object(test, 0)->end - test_object(test, 0)->start, ==, 3 * WAYTATOR_VIDEO_SECOND / 2);

  //a new one without any is none
  test_press_key(test, GDK_KEY_Right, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  test_listen_key(popover, "key-pressed", GDK_KEY_Shift_L, 0);
  gtk_popover_popdown(GTK_POPOVER(popover));
  g_assert_cmpuint(test_n_objects(test), ==, 1);
}

//pressing another shortcut changes the keys and leaves what is said about them
static void
test_records_again_with_a_label(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkEditable *entry;
  GtkEditable *label;
  GtkWidget *popover;

  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  entry = GTK_EDITABLE(test_find_entry(test));
  popover = gtk_widget_get_ancestor(GTK_WIDGET(entry), GTK_TYPE_POPOVER);
  label = GTK_EDITABLE(test_find_label(test));
  gtk_widget_grab_focus(GTK_WIDGET(entry));
  gtk_editable_set_text(entry, "Super+T");
  gtk_editable_set_text(label, "Open: terminal");

  test_click(gtk_widget_get_next_sibling(GTK_WIDGET(entry)));
  g_assert_cmpstr(gtk_editable_get_text(entry), ==, "");
  test_listen_key(popover, "key-pressed", GDK_KEY_Control_L, 0);
  g_assert_cmpstr(gtk_editable_get_text(entry), ==, "Ctrl+");
  test_listen_key(popover, "key-pressed", GDK_KEY_colon, GDK_CONTROL_MASK);
  test_listen_key(popover, "key-released", GDK_KEY_colon, GDK_CONTROL_MASK);
  test_listen_key(popover, "key-released", GDK_KEY_Control_L, GDK_CONTROL_MASK);
  g_assert_cmpstr(gtk_editable_get_text(entry), ==, "Ctrl+:");
  g_assert_cmpstr(gtk_editable_get_text(label), ==, "Open: terminal");
  g_signal_emit_by_name(label, "activate");
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Ctrl+:: Open: terminal");
}

//a label alone is no shortcut. Enter goes to what is missing rather than throwing the label away
static void
test_a_label_needs_its_keys(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *entry;
  GtkWidget *label;

  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  entry = test_find_entry(test);
  label = test_find_label(test);

  //clicking into it is for typing too
  gtk_widget_grab_focus(label);
  g_assert_false(test_is_listening(entry));
  gtk_editable_set_text(GTK_EDITABLE(label), "Open terminal");
  g_signal_emit_by_name(label, "activate");
  g_assert_true(test_find_entry(test) == entry);
  g_assert_true(test_has_keyboard(test, entry));
  g_assert_cmpuint(test_n_objects(test), ==, 0);

  gtk_editable_set_text(GTK_EDITABLE(entry), "Super+T");
  g_signal_emit_by_name(entry, "activate");
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Super+T: Open terminal");

  //the next one starts without it, and a text has none
  test_wait(test_find_entry(test) == NULL);
  test_press_key(test, GDK_KEY_Right, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(label)), ==, "");
  gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(entry, GTK_TYPE_POPOVER)));
  test_press_key(test, GDK_KEY_t, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_false(gtk_widget_get_visible(label));
  gtk_editable_set_text(GTK_EDITABLE(entry), "Super+T: words");
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, "Super+T: words");
}

//the button takes a click at any time, also while it listens already. one that wasn't sensitive then would miss the next
//click of a pointer that rests on it: GTK gives a button that was no clicks until the pointer moves
static void
test_records_again_and_again(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkEditable *entry;
  GtkWidget *popover;
  GtkWidget *again;

  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  entry = GTK_EDITABLE(test_find_entry(test));
  popover = gtk_widget_get_ancestor(GTK_WIDGET(entry), GTK_TYPE_POPOVER);
  again = gtk_widget_get_next_sibling(GTK_WIDGET(entry));

  test_listen_key(popover, "key-pressed", GDK_KEY_c, 0);
  test_listen_key(popover, "key-released", GDK_KEY_c, 0);
  g_assert_cmpstr(gtk_editable_get_text(entry), ==, "C");
  test_click(again);
  g_assert_true(test_is_listening(GTK_WIDGET(entry)));
  g_assert_true(gtk_widget_is_sensitive(again));

  //a whole one counts before it was let go of
  test_listen_key(popover, "key-pressed", GDK_KEY_d, 0);
  test_click(again);
  g_assert_cmpstr(gtk_editable_get_text(entry), ==, "");

  //what is half pressed is forgotten
  test_listen_key(popover, "key-pressed", GDK_KEY_Control_L, 0);
  g_assert_cmpstr(gtk_editable_get_text(entry), ==, "Ctrl+");
  test_click(again);
  g_assert_cmpstr(gtk_editable_get_text(entry), ==, "");
  g_assert_true(test_is_listening(GTK_WIDGET(entry)));
  //and without another whole one, the last whole one is there again
  gtk_popover_popdown(GTK_POPOVER(popover));
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "D");
}

//a compositor can take the keyboard while a key is down, and that it came up is never heard. it listens on as if it had
static void
test_a_lost_key_is_let_go(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *entry;
  GtkWidget *popover;

  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  entry = test_find_entry(test);
  popover = gtk_widget_get_ancestor(entry, GTK_TYPE_POPOVER);

  for (int whole = 0; whole < 2; whole++) {
    GtkWidget *other = gtk_window_new();

    test_listen_key(popover, "key-pressed", GDK_KEY_Alt_L, 0);
    if (whole)
      test_listen_key(popover, "key-pressed", GDK_KEY_x, GDK_ALT_MASK);
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, whole ? "Alt+X" : "Alt+");
    gtk_window_present(GTK_WINDOW(other));
    test_wait(!gtk_window_is_active(GTK_WINDOW(test->window)));
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, whole ? "Alt+X" : "");
    gtk_window_destroy(GTK_WINDOW(other));
    gtk_window_present(GTK_WINDOW(test->window));
    test_wait(gtk_window_is_active(GTK_WINDOW(test->window)));

    if (!whole) {
      g_assert_true(test_is_listening(entry));
      test_listen_key(popover, "key-pressed", GDK_KEY_p, 0);
      test_listen_key(popover, "key-released", GDK_KEY_p, 0);
    }
    g_assert_false(test_is_listening(entry));
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, whole ? "Alt+X" : "P");
    if (!whole)
      test_click(gtk_widget_get_next_sibling(entry));
  }
}

//while it listens the desktop's own shortcuts come here, and it has them back however that ends
static void
test_borrows_the_desktops_shortcuts(void)
{
  g_autoptr(TestEditor) test = NULL;
  GtkWindow *window;
  GtkWidget *entry;
  GtkWidget *popover;
  GtkWidget *again;

  g_setenv("XDG_CURRENT_DESKTOP", "niri", TRUE);
  test = test_editor_new(NULL, 1120, 760);
  window = GTK_WINDOW(test->window);
  test_press_key(test, GDK_KEY_y, 0);
  g_assert_false(test_has_system_shortcuts(window));
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  entry = test_find_entry(test);
  popover = gtk_widget_get_ancestor(entry, GTK_TYPE_POPOVER);
  again = gtk_widget_get_next_sibling(entry);
  g_assert_true(test_is_listening(entry));
  g_assert_true(test_has_system_shortcuts(window));

  //until all of it is let go of, or the desktop would hear the rest
  test_listen_key(popover, "key-pressed", GDK_KEY_Super_L, 0);
  test_listen_key(popover, "key-pressed", GDK_KEY_t, GDK_SUPER_MASK);
  test_listen_key(popover, "key-released", GDK_KEY_t, GDK_SUPER_MASK);
  g_assert_true(test_has_system_shortcuts(window));
  test_listen_key(popover, "key-released", GDK_KEY_Super_L, GDK_SUPER_MASK);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, "Super+T");
  g_assert_false(test_has_system_shortcuts(window));

  //starting over keeps them, since a desktop may ask whoever sits there every time
  test_click(again);
  g_assert_true(test_has_system_shortcuts(window));
  {
    const guint n_asked = test_n_system_shortcuts_asked();

    test_click(again);
    g_assert_true(test_has_system_shortcuts(window));
    g_assert_cmpuint(test_n_system_shortcuts_asked(), ==, n_asked);
  }

  //typing instead
  gtk_widget_grab_focus(entry);
  g_assert_false(test_is_listening(entry));
  g_assert_false(test_has_system_shortcuts(window));

  //a click beside it
  test_click(again);
  g_assert_true(test_has_system_shortcuts(window));
  gtk_popover_popdown(GTK_POPOVER(popover));
  g_assert_false(test_has_system_shortcuts(window));

  //the next one listens again, and the window goes meanwhile
  test_press_key(test, GDK_KEY_Right, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_true(test_has_system_shortcuts(window));
  g_clear_pointer(&test, test_editor_free);
  g_assert_false(test_has_system_shortcuts(NULL));
  g_unsetenv("XDG_CURRENT_DESKTOP");
}

//GNOME asks whoever sits there, and that takes the keyboard from the popover, which gets everything on GNOME as it is
static void
test_leaves_gnome_alone(void)
{
  g_autoptr(TestEditor) test = NULL;
  const guint n_asked = test_n_system_shortcuts_asked();

  g_setenv("XDG_CURRENT_DESKTOP", "ubuntu:GNOME", TRUE);
  test = test_editor_new(NULL, 1120, 760);
  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_true(test_is_listening(test_find_entry(test)));
  g_assert_cmpuint(test_n_system_shortcuts_asked(), ==, n_asked);
  g_unsetenv("XDG_CURRENT_DESKTOP");
}

//--- names

static void
test_assert_named(gpointer    widget,
                  const char *name)
{
  gtk_test_accessible_assert_property(GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE_PROPERTY_LABEL, name);
}

//what a screen reader calls the fields that have no label or tooltip of their own
static void
test_fields_have_names(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);

  test_press_key(test, GDK_KEY_t, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  test_assert_named(test_find_entry(test), "Text");
  gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(test_find_entry(test), GTK_TYPE_POPOVER)));
  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  test_assert_named(test_find_entry(test), "Shortcut");
  test_assert_named(test_find_label(test), "Label");

  test_assert_named(test->window->width_scale, "Size");
  test_assert_named(test->window->text_size_spin, "Size");
  test_assert_named(test->window->size_value_entry, "Size");
}

//--- shortcuts

static void
test_set_shortcut(WaytatorWindow  *window,
                  WaytatorShortcut shortcut,
                  const char      *accelerator)
{
  g_free(window->shortcut_accels[shortcut]);
  window->shortcut_accels[shortcut] = g_strdup(accelerator);
}

//a badge says what a key does here: nothing for one the video editor has a use for, and one that only the image's tools
//hold is free
static void
test_badges_go_by_the_video(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorWindow *window = test->window;
  const WaytatorShortcut first = WAYTATOR_SHORTCUT_TOOL_FIRST;

  test_press_key(test, GDK_KEY_b, 0);
  g_assert_cmpstr(gtk_widget_get_tooltip_text(GTK_WIDGET(window->brush_tool_button)), ==, "Brush (B)");
  g_assert_cmpstr(gtk_widget_get_tooltip_text(GTK_WIDGET(window->keys_tool_button)), ==, "Keys (Y)");
  g_assert_cmpstr(gtk_widget_get_tooltip_text(GTK_WIDGET(window->circle_tool_button)), ==, "Circle");
  g_assert_cmpstr(gtk_widget_get_tooltip_text(GTK_WIDGET(window->line_tool_button)), ==, "Line");
  g_assert_false(gtk_widget_get_visible(window->tool_shortcut_hints[WAYTATOR_TOOL_LINE]));

  //Pan has P in images only, so Text can have it here
  test_set_shortcut(window, first + WAYTATOR_TOOL_TEXT, "p");
  g_assert_cmpint(waytator_window_shortcut_conflict(window, first + WAYTATOR_TOOL_TEXT, TRUE), ==, -1);
  g_assert_cmpint(waytator_window_shortcut_conflict(window, first + WAYTATOR_TOOL_TEXT, FALSE), ==,
                  first + WAYTATOR_TOOL_PAN);
  waytator_window_update_tool_shortcut_hints(window);
  g_assert_cmpstr(gtk_widget_get_tooltip_text(GTK_WIDGET(window->text_tool_button)), ==, "Text (P)");
  test_press_key(test, GDK_KEY_p, 0);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_TEXT);
  //the two never meet
  test_set_shortcut(window, first + WAYTATOR_TOOL_KEYS, "e");
  g_assert_cmpint(waytator_window_shortcut_conflict(window, first + WAYTATOR_TOOL_KEYS, FALSE), ==, -1);
}

static GtkWidget *
test_find_row(GtkWidget  *widget,
              const char *title)
{
  if (ADW_IS_ACTION_ROW(widget) && g_strcmp0(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(widget)), title) == 0)
    return widget;
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    GtkWidget *found = test_find_row(child, title);

    if (found != NULL)
      return found;
  }
  return NULL;
}

static void
test_preferences_say_where_keys_work(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *dialog;

  test_set_shortcut(test->window, WAYTATOR_SHORTCUT_TOOL_FIRST + WAYTATOR_TOOL_TEXT, "p");
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.preferences", NULL);
  dialog = GTK_WIDGET(adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(test->window)));
  g_assert_cmpstr(adw_action_row_get_subtitle(ADW_ACTION_ROW(test_find_row(dialog, "Line"))), ==,
                  "In videos this key does something else");
  g_assert_cmpstr(adw_action_row_get_subtitle(ADW_ACTION_ROW(test_find_row(dialog, "Text"))), ==,
                  "Already used by Pan in images");
  g_assert_cmpstr(adw_action_row_get_subtitle(ADW_ACTION_ROW(test_find_row(dialog, "Brush"))), ==, "");
  g_assert_cmpstr(adw_action_row_get_subtitle(ADW_ACTION_ROW(test_find_row(dialog, "Keys"))), ==, "Only in videos");
}

//--- images

//what of the tools someone can see or feel, as text
static char *
test_describe_tools(WaytatorWindow *window)
{
  GString *text = g_string_new(NULL);

  for (GtkWidget *child = gtk_widget_get_first_child(window->dock_box); child != NULL; child = gtk_widget_get_next_sibling(child))
    g_string_append_printf(text, "%s ", child == window->tool_group ? "tools" : child == window->options_row ? "options" : "?");
  g_string_append_printf(text, "\npill %d, tight %d, spacing %d, sensitive %d %d, options %d",
                         gtk_widget_has_css_class(window->tool_group, "overlay-pill"),
                         gtk_widget_has_css_class(window->tool_group, "tight"),
                         gtk_box_get_spacing(GTK_BOX(window->tool_group)),
                         gtk_widget_get_sensitive(window->tool_group),
                         gtk_widget_get_sensitive(window->settings_group),
                         gtk_widget_get_visible(window->settings_group));
  g_string_append_printf(text, "\nactive %d, blur %d, shapes icon %s", window->active_tool, window->blur_type,
                         gtk_menu_button_get_icon_name(window->shapes_tool_button));
  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    GtkToggleButton *button = tool == WAYTATOR_TOOL_KEYS ? NULL : waytator_window_tool_button(window, tool);
    g_autofree char *color = gdk_rgba_to_string(&window->tool_colors[tool]);
    g_autofree char *fill = gdk_rgba_to_string(&window->tool_fill_colors[tool]);

    g_string_append_printf(text, "\n%d: %g %s %s", tool, window->tool_widths[tool], color, fill);
    if (button != NULL) {
      int width;
      int height;

      gtk_widget_get_size_request(GTK_WIDGET(button), &width, &height);
      g_string_append_printf(text, " %d %d %d %d \"%s\"",
                             gtk_widget_get_visible(GTK_WIDGET(button)),
                             gtk_toggle_button_get_active(button),
                             gtk_widget_get_focus_on_click(GTK_WIDGET(button)),
                             width,
                             gtk_widget_get_tooltip_text(GTK_WIDGET(button)));
    }
  }
  return g_string_free(text, FALSE);
}

//a window that goes from an image to a video and back is the one it was: the tools are in their dock, set the way they
//were for the image, and a video's sizes and colors stay with videos
static void
test_an_image_gets_its_tools_back(void)
{
  WaytatorWindow *window = test_window_open(0);
  g_autoptr(TestEditor) test = NULL;
  g_autofree char *before = NULL;
  g_autofree char *after = NULL;

  test_wire_open();
  test_show(window);
  waytator_window_select_tool(window, WAYTATOR_TOOL_CIRCLE);
  waytator_window_apply_palette_color(window, 1);
  waytator_window_step_tool_size(window, 1);
  test_begin_stroke(window);
  window->drawing = FALSE;
  window->current_stroke = NULL;
  waytator_window_update_chrome_layout(window);
  before = test_describe_tools(window);

  test = test_editor_new(window, 1120, 760);
  test_press_key(test, GDK_KEY_t, 0);
  g_assert_cmpfloat(window->tool_widths[WAYTATOR_TOOL_TEXT], ==, 48.0);
  g_assert_cmpfloat(window->tool_widths[WAYTATOR_TOOL_CIRCLE], ==, 8.0);
  test_press_key(test, GDK_KEY_3, 0);
  test_press_key(test, GDK_KEY_bracketright, 0);
  test_press_key(test, GDK_KEY_u, 0);
  gtk_drop_down_set_selected(window->blur_type_dropdown, 1);
  g_assert_cmpint(window->blur_type, ==, 1);
  g_assert_cmpfloat(window->tool_widths[WAYTATOR_TOOL_TEXT], >, 48.0);

  waytator_video_editor_close(test->editor);
  waytator_window_sync_state(window);
  test_settle();
  after = test_describe_tools(window);
  g_assert_cmpstr(before, ==, after);
  g_assert_false(gtk_widget_get_visible(GTK_WIDGET(window->keys_tool_button)));
  g_assert_cmpint(gtk_drop_down_get_selected(window->blur_type_dropdown), ==, 1);
  g_assert_cmpuint(waytator_window_strokes(window)->len, ==, 1);
  g_assert_false(waytator_document_can_undo(window->document));
  test_wait(gtk_widget_get_mapped(window->tool_group));

  //Keys' key does nothing, and the next video finds its own again
  test_press_key(test, GDK_KEY_y, 0);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_CIRCLE);
  test_open_video(test);
  waytator_window_sync_state(window);
  test_click_on(test, test_child(test, "annotate_button"));
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_BLUR);
  g_assert_cmpint(window->blur_type, ==, 1);
  g_assert_cmpfloat(window->tool_widths[WAYTATOR_TOOL_TEXT], >, 48.0);
}

//what is still being done to the image waits for it: another tool would have made the Color tool's sliders part of the
//image, and Escape and Delete are for what the window shows
static void
test_an_image_is_left_alone(void)
{
  WaytatorWindow *window = test_window_open(0xff808080);
  g_autoptr(TestEditor) test = NULL;

  test_wire_open();
  test_show(window);
  g_free(window->shortcut_accels[WAYTATOR_SHORTCUT_CLOSE_WINDOW]);
  window->shortcut_accels[WAYTATOR_SHORTCUT_CLOSE_WINDOW] = g_strdup("");
  waytator_window_select_tool(window, WAYTATOR_TOOL_COLOR);
  test_turn_dial(window, 0, 10);
  g_assert_true(waytator_window_color_pending(window));

  test = test_editor_new(window, 1120, 760);
  test_press_key(test, GDK_KEY_b, 0);
  test_drag(test, 0.2, 0.2, 0.4, 0.4);
  test_press_key(test, GDK_KEY_t, 0);
  for (int i = 0; i < 3; i++)
    test_press_key(test, GDK_KEY_Escape, 0);
  test_press_key(test, GDK_KEY_Delete, 0);
  test_press_key(test, GDK_KEY_z, GDK_CONTROL_MASK);

  waytator_video_editor_close(test->editor);
  waytator_window_sync_state(window);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_COLOR);
  g_assert_true(waytator_window_color_pending(window));
  g_assert_false(waytator_document_can_undo(window->document));
}

//with Remember last tool on, a video's tools are kept apart from an image's
static void
test_remembers_the_tools_of_videos(void)
{
  g_autofree char *path = waytator_settings_path();
  g_autofree char *folder = g_path_get_dirname(path);
  g_autoptr(GKeyFile) settings = g_key_file_new();

  g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
  g_assert_true(g_file_set_contents(path, "[preferences]\nremember_last_tool=true\n", -1, NULL));
  {
    g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);

    test_press_key(test, GDK_KEY_y, 0);
    test_press_key(test, GDK_KEY_bracketright, 0);
  }
  g_assert_true(g_key_file_load_from_file(settings, path, G_KEY_FILE_NONE, NULL));
  g_assert_false(g_key_file_has_group(settings, WAYTATOR_LAST_TOOL_GROUP));
  {
    g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);

    g_assert_cmpint(test->window->active_tool, ==, WAYTATOR_TOOL_BRUSH);
    test_click_on(test, test_child(test, "annotate_button"));
    g_assert_cmpint(test->window->active_tool, ==, WAYTATOR_TOOL_KEYS);
    g_assert_cmpfloat(test->window->tool_widths[WAYTATOR_TOOL_KEYS], ==, 53.0);
  }
  g_unlink(path);
}

//--- the rest of the editor

//a saving export needs the edit to stay as it is
static void
test_no_annotating_while_saving(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  WaytatorVideoEdit *edit = waytator_video_editor_get_edit(test->editor);

  waytator_video_edit_set_locked(edit, TRUE);
  test_press_key(test, GDK_KEY_b, 0);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(test_child(test, "annotate_button")), TRUE);
  g_assert_false(waytator_video_editor_get_annotating(test->editor));
  g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(test_child(test, "annotate_button"))));
  waytator_video_edit_set_locked(edit, FALSE);
}

//--- a recording with shortcuts

//the brightest it gets low in the picture, where the shortcuts are
static int
test_low_brightness(WaytatorVideoSource *source,
                    gint64               time)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoDecoder) decoder = waytator_video_decoder_new(source, WAYTATOR_VIDEO_DECODER_MEMORY, &error);
  g_autoptr(WaytatorVideoFrame) frame = NULL;
  const AVFrame *picture;
  int brightest = 0;

  g_assert_no_error(error);
  frame = waytator_video_decoder_get(decoder,
                                     waytator_video_frames_find(waytator_video_source_get_frames(source), time),
                                     NULL,
                                     &error);
  g_assert_no_error(error);
  picture = waytator_video_frame_get_av_frame(frame);
  for (int y = TEST_HEIGHT * 3 / 4; y < TEST_HEIGHT; y++) {
    for (int x = 0; x < TEST_WIDTH; x++)
      brightest = MAX(brightest, picture->data[0][y * picture->linesize[0] + x]);
  }
  return brightest;
}

//a shortcut is known by what it does, and that can be changed without typing the keys again
static void
test_changes_a_label(void)
{
  g_autoptr(TestEditor) test = test_editor_new(NULL, 1120, 760);
  GtkWidget *label;
  int from;
  int to;

  test_press_key(test, GDK_KEY_y, 0);
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  //written in one, as the README and a recording do, it goes where it belongs
  gtk_editable_set_text(GTK_EDITABLE(test_find_entry(test)), "super+t: Open terminal");
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(test_find_entry(test))), ==, "Super+T");
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(test_find_label(test))), ==, "Open terminal");
  g_assert_true(test_has_keyboard(test, test_find_label(test)));
  g_signal_emit_by_name(test_find_label(test), "activate");
  test_wait(test_find_entry(test) == NULL);
  g_assert_true(g_str_has_prefix(test_scope(test), "Open terminal, 1.50 s"));

  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(test_find_entry(test))), ==, "Super+T");
  label = test_find_label(test);
  g_assert_true(test_has_keyboard(test, label));
  g_assert_true(gtk_editable_get_selection_bounds(GTK_EDITABLE(label), &from, &to));
  g_assert_cmpint(from, ==, 0);
  g_assert_cmpint(to, ==, 13);
  gtk_editable_set_text(GTK_EDITABLE(label), "");
  g_signal_emit_by_name(label, "activate");
  test_wait(test_find_entry(test) == NULL);
  g_assert_true(g_str_has_prefix(test_scope(test), "Keys, 1.50 s"));

  //without one the keys are what there is to change
  test_send_key(GDK_KEY_Return, 0);
  test_wait(test_find_entry(test) != NULL);
  g_assert_true(gtk_editable_get_selection_bounds(GTK_EDITABLE(test_find_entry(test)), &from, &to));
  g_assert_cmpint(from, ==, 0);
  g_assert_cmpint(to, ==, 7);
}

//what was pressed is on the video when it opens, as if it had always been: nothing to undo and nothing to lose. but the file
//itself doesn't show it, so a copy of it has to be made, which does and doesn't bring it along a second time
static void
test_recording_with_shortcuts(void)
{
  g_autoptr(TestEditor) test = NULL;
  g_autoptr(GKeyFile) settings = g_key_file_new();
  g_autoptr(GPtrArray) profiles = waytator_video_profiles_load(settings);
  WaytatorVideoProfile *profile = g_ptr_array_index(profiles, 0);
  g_autofree char *path = g_build_filename(g_getenv("XDG_RUNTIME_DIR"), "copy.mp4", NULL);
  g_autofree char *opened = NULL;
  g_autoptr(GFile) made = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoSource) recording = NULL;
  g_autoptr(WaytatorVideoSource) copy = NULL;

  av_log_set_level(AV_LOG_ERROR);
  //only one: the chips of two are drawn with the very same icon, and a broadwayd that falls behind trips over that
  test_recorded = "1\n2000000 Super+T: Open terminal";
  test_n_measured = 0;
  test = test_editor_new(NULL, 1120, 760);
  test_recorded = NULL;
  //a file can have hundreds of them with letters from anywhere, which take seconds
  g_assert_cmpuint(test_n_measured, ==, 0);

  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_cmpstr(test_stroke(test, 0)->text, ==, "Super+T: Open terminal");
  g_assert_cmpint(test_stroke(test, 0)->tool, ==, WAYTATOR_TOOL_KEYS);
  g_assert_false(waytator_video_edit_can_undo(waytator_video_editor_get_edit(test->editor)));
  g_assert_false(waytator_video_editor_has_unsaved_changes(test->editor));
  g_assert_false(waytator_window_video_close_request(test->window));

  g_assert_false(waytator_video_editor_copy_is_current(test->editor));
  made = waytator_video_editor_reuse_copy(test->editor, profile);
  g_assert_null(made);
  //what the editor exports then
  profile->encoder = WAYTATOR_VIDEO_ENCODER_SOFTWARE;
  state = waytator_video_edit_get_state(waytator_video_editor_get_edit(test->editor));
  opened = g_file_get_path(waytator_video_editor_get_file(test->editor));
  recording = waytator_video_source_open(opened, NULL, &error);
  g_assert_no_error(error);
  g_assert_true(waytator_video_export(recording, state, profile, path, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error(error);

  copy = waytator_video_source_open(path, NULL, &error);
  g_assert_no_error(error);
  g_assert_cmpuint(waytator_video_source_get_recorded_keys(copy)->len, ==, 0);
  //nothing of the footage is brighter than 160
  g_assert_cmpint(test_low_brightness(copy, 1900000), <, 175);
  g_assert_cmpint(test_low_brightness(copy, 2100000), >, 215);
  g_assert_cmpint(test_low_brightness(copy, 3400000), >, 215);
  g_assert_cmpint(test_low_brightness(copy, 3600000), <, 175);
  g_unlink(path);

  //it is an object like any other
  test_press_key(test, GDK_KEY_v, 0);
  test_press_key(test, GDK_KEY_a, GDK_CONTROL_MASK);
  g_assert_cmpuint(test_n_selected(test), ==, 1);
  test_press_key(test, GDK_KEY_Delete, 0);
  g_assert_cmpuint(test_n_objects(test), ==, 0);
  g_assert_true(waytator_video_editor_has_unsaved_changes(test->editor));
  gtk_widget_activate_action(GTK_WIDGET(test->window), "win.undo", NULL);
  g_assert_cmpuint(test_n_objects(test), ==, 1);
  g_assert_false(waytator_video_editor_has_unsaved_changes(test->editor));
}

static void
test_add_all(void)
{
  g_test_add_func("/video-editor/strip-swaps", test_strip_swaps);
  g_test_add_func("/video-editor/a-tool-gives-the-keyboard-back", test_a_tool_gives_the_keyboard_back);
  g_test_add_func("/video-editor/selects-all", test_selects_all);
  g_test_add_func("/video-editor/strip-fits", test_strip_fits);
  g_test_add_func("/video-editor/keys-sit-in-their-buttons", test_keys_sit_in_their_buttons);
  g_test_add_func("/video-editor/footage-keys-do-what-their-buttons-do", test_footage_keys_do_what_their_buttons_do);
  g_test_add_func("/video-editor/changes-a-label", test_changes_a_label);
  g_test_add_func("/video-editor/a-chip-holds-still-in-a-short-window", test_a_chip_holds_still_in_a_short_window);
  g_test_add_func("/video-editor/closes-with-a-chip-held", test_closes_with_a_chip_held);
  g_test_add_func("/video-editor/short-windows-leave-a-picture", test_short_windows_leave_a_picture);
  g_test_add_func("/video-editor/draws-and-undoes", test_draws_and_undoes);
  g_test_add_func("/video-editor/a-click-takes-up-an-object", test_a_click_takes_up_an_object);
  g_test_add_func("/video-editor/undo-calls-off-a-drag", test_undo_calls_off_a_drag);
  g_test_add_func("/video-editor/duplicates", test_duplicates);
  g_test_add_func("/video-editor/options-follow-the-selection", test_options_follow_the_selection);
  g_test_add_func("/video-editor/captions-have-their-own-colors", test_captions_have_their_own_colors);
  g_test_add_func("/video-editor/a-slider-is-one-step", test_a_slider_is_one_step);
  g_test_add_func("/video-editor/size-clicks-are-one-step", test_size_clicks_are_one_step);
  g_test_add_func("/video-editor/a-slider-lost-is-let-go", test_a_slider_lost_is_let_go);
  g_test_add_func("/video-editor/escape-one-level-at-a-time", test_escape_goes_back_one_level_at_a_time);
  g_test_add_func("/video-editor/delete-leaves-the-footage", test_delete_leaves_the_footage);
  g_test_add_func("/video-editor/many-at-once", test_many_at_once);
  g_test_add_func("/video-editor/comes-back-from-outside", test_comes_back_from_outside);
  g_test_add_func("/video-editor/nudges", test_nudges);
  g_test_add_func("/video-editor/writes-a-text", test_writes_a_text);
  g_test_add_func("/video-editor/records-a-shortcut", test_records_a_shortcut);
  g_test_add_func("/video-editor/records-again-with-a-label", test_records_again_with_a_label);
  g_test_add_func("/video-editor/a-label-needs-its-keys", test_a_label_needs_its_keys);
  g_test_add_func("/video-editor/records-again-and-again", test_records_again_and_again);
  g_test_add_func("/video-editor/a-lost-key-is-let-go", test_a_lost_key_is_let_go);
  g_test_add_func("/video-editor/borrows-the-desktops-shortcuts", test_borrows_the_desktops_shortcuts);
  g_test_add_func("/video-editor/leaves-gnome-alone", test_leaves_gnome_alone);
  g_test_add_func("/video-editor/fields-have-names", test_fields_have_names);
  g_test_add_func("/video-editor/badges-go-by-the-video", test_badges_go_by_the_video);
  g_test_add_func("/video-editor/recording-with-shortcuts", test_recording_with_shortcuts);
  g_test_add_func("/video-editor/preferences-say-where-keys-work", test_preferences_say_where_keys_work);
  g_test_add_func("/video-editor/an-image-gets-its-tools-back", test_an_image_gets_its_tools_back);
  g_test_add_func("/video-editor/an-image-is-left-alone", test_an_image_is_left_alone);
  g_test_add_func("/video-editor/remembers-the-tools-of-videos", test_remembers_the_tools_of_videos);
  g_test_add_func("/video-editor/no-annotating-while-saving", test_no_annotating_while_saving);
}

int
main(int    argc,
     char **argv)
{
  return window_test_main(argc, argv, test_add_all);
}
