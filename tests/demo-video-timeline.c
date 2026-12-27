//the timeline on its own over a made up recording, to look at it without the rest of the editor. it is built
//from the timeline's own source so --scenario and --check can drive the handlers its gestures call, since
//synthetic input is unreliable on the backends this runs on. --check is a test of its own, on a Broadway display that
//nobody sees: it skips where gtk4-broadwayd isn't installed, and fails where it is but doesn't come up
#include "waytator-video-timeline.c"

#include <adwaita.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/un.h>

#define DEMO_RATE 60
#define DEMO_SECONDS 120
#define DEMO_THUMBNAIL_WIDTH 160
#define DEMO_THUMBNAIL_HEIGHT 90
//thumbnails the made up thumbnailer has from the start, the others come once asked for
#define DEMO_KEYFRAME_STEP 30
#define S(seconds) ((gint64) ((seconds) * WAYTATOR_VIDEO_SECOND))

typedef struct {
  WaytatorVideoTimeline *timeline;
  WaytatorVideoEdit *edit;
  GHashTable *thumbnails;
  guint n_frames;
  guint made_first;
  guint made_last;
  guint requests;
  guint peak_calls;
  guint refresh_source;
  guint selection_changes;
  gint64 seek_time;
  gboolean seek_scrubbing;
  guint seeks;
  guint edit_changes;
  guint objects_changes;
  guint clicks;
  guint activated;
  //a signal came while footage and objects were both selected
  gboolean both_selected;
  int failures;
} Demo;

static int option_width = 1200;
static int option_height = 208;
static char *option_zoom = NULL;
static char *option_scenario = NULL;
static gboolean option_pill = FALSE;
static gboolean option_check = FALSE;
static double option_playhead = 37.5;
static int option_objects = -1;
static char *option_scroll = NULL;
static gboolean option_annotating = FALSE;
static char *option_render = NULL;
static gboolean option_stock_colors = FALSE;

static const GOptionEntry demo_options[] = {
  { "width", 0, 0, G_OPTION_ARG_INT, &option_width, "Window width", "PX" },
  { "height", 0, 0, G_OPTION_ARG_INT, &option_height, "Window height", "PX" },
  { "zoom", 0, 0, G_OPTION_ARG_STRING, &option_zoom, "fit, out, seconds or frames", "ZOOM" },
  { "scenario", 0, 0, G_OPTION_ARG_STRING, &option_scenario, "select, range, move, trim, grow, hover, hover-end, hover-start, "
    "or with objects chip, chip-narrow, chip-word, chip-several, chip-move, chip-end, chip-short-SECONDS, chip-hover, chip-hover-end or bar-hover, "
    "or on its own with one of them on its way rows-own, rows-free, rows-between, rows-above, rows-below, rows-taken, "
    "rows-several, rows-several-between, rows-scrolled, rows-longer or rows-longer-new", "NAME" },
  { "objects", 0, 0, G_OPTION_ARG_INT, &option_objects, "Put objects on the video, so many of them at the same time", "N" },
  { "scroll", 0, 0, G_OPTION_ARG_STRING, &option_scroll, "Show the top, middle or end of the lanes", "WHERE" },
  { "annotating", 0, 0, G_OPTION_ARG_NONE, &option_annotating, "As while drawing on the video", NULL },
  { "pill", 0, 0, G_OPTION_ARG_NONE, &option_pill, "Put the timeline on a dark floating pill", NULL },
  { "check", 0, 0, G_OPTION_ARG_NONE, &option_check, "Drive the handlers on a display of its own, check the results and quit", NULL },
  { "playhead", 0, 0, G_OPTION_ARG_DOUBLE, &option_playhead, "Where the playhead is, in seconds", "S" },
  { "stock-colors", 0, 0, G_OPTION_ARG_NONE, &option_stock_colors, "Libadwaita's own colours over any the user set", NULL },
  { "render", 0, 0, G_OPTION_ARG_FILENAME, &option_render, "Render the timeline to a PNG and quit", "FILE" },
  { NULL },
};

static void
demo_hsv(double  hue,
         double  saturation,
         double  value,
         double *red,
         double *green,
         double *blue)
{
  const double h = fmod(hue, 1.0) * 6;
  const double c = value * saturation;
  const double x = c * (1 - fabs(fmod(h, 2) - 1));
  const double m = value - c;
  double r = 0;
  double g = 0;
  double b = 0;

  if (h < 1) { r = c; g = x; }
  else if (h < 2) { r = x; g = c; }
  else if (h < 3) { g = c; b = x; }
  else if (h < 4) { g = x; b = c; }
  else if (h < 5) { r = x; b = c; }
  else { r = c; b = x; }

  *red = r + m;
  *green = g + m;
  *blue = b + m;
}

//a coloured screen with a window on it and the frame number, so it is plain which frame a tile shows
static GdkTexture *
demo_make_thumbnail(guint frame,
                    guint n_frames)
{
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, DEMO_THUMBNAIL_WIDTH, DEMO_THUMBNAIL_HEIGHT);
  cairo_t *cr = cairo_create(surface);
  g_autoptr(GBytes) bytes = NULL;
  char text[32];
  double red;
  double green;
  double blue;

  demo_hsv((double) frame / n_frames, 0.55, 0.7, &red, &green, &blue);
  cairo_set_source_rgb(cr, red, green, blue);
  cairo_paint(cr);
  cairo_set_source_rgba(cr, 1, 1, 1, 0.85);
  cairo_rectangle(cr, 18 + (frame % 120) / 4.0, 14, 90, 56);
  cairo_fill(cr);
  cairo_set_source_rgba(cr, 0, 0, 0, 0.25);
  cairo_rectangle(cr, 18 + (frame % 120) / 4.0, 14, 90, 8);
  cairo_fill(cr);

  g_snprintf(text, sizeof text, "%u", frame);
  cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
  cairo_set_font_size(cr, 26);
  cairo_set_source_rgb(cr, 0.1, 0.1, 0.12);
  cairo_move_to(cr, 26 + (frame % 120) / 4.0, 56);
  cairo_show_text(cr, text);
  cairo_destroy(cr);

  cairo_surface_flush(surface);
  bytes = g_bytes_new(cairo_image_surface_get_data(surface),
                      (gsize) cairo_image_surface_get_stride(surface) * DEMO_THUMBNAIL_HEIGHT);
  {
    GdkTexture *texture = gdk_memory_texture_new(DEMO_THUMBNAIL_WIDTH,
                                                 DEMO_THUMBNAIL_HEIGHT,
                                                 GDK_MEMORY_DEFAULT,
                                                 bytes,
                                                 cairo_image_surface_get_stride(surface));

    cairo_surface_destroy(surface);
    return texture;
  }
}

static GdkTexture *
demo_thumbnail(gpointer  data,
               guint     frame,
               guint    *shown_frame)
{
  Demo *demo = data;
  GdkTexture *texture;
  guint shown = frame;

  //before the made up thumbnailer gets to a frame, the keyframe before it stands in
  if (frame < demo->made_first || frame > demo->made_last)
    shown = frame - frame % DEMO_KEYFRAME_STEP;

  texture = g_hash_table_lookup(demo->thumbnails, GUINT_TO_POINTER(shown));
  if (texture == NULL) {
    texture = demo_make_thumbnail(shown, demo->n_frames);
    g_hash_table_insert(demo->thumbnails, GUINT_TO_POINTER(shown), texture);
  }

  *shown_frame = shown;
  return g_object_ref(texture);
}

static gboolean
demo_thumbnails_made(gpointer data)
{
  Demo *demo = data;

  demo->refresh_source = 0;
  waytator_video_timeline_refresh(demo->timeline);
  return G_SOURCE_REMOVE;
}

static void
demo_request_thumbnails(gpointer data,
                        guint    first,
                        guint    last,
                        guint    step)
{
  Demo *demo = data;

  (void) step;

  demo->requests++;
  demo->made_first = first;
  demo->made_last = last;
  g_clear_handle_id(&demo->refresh_source, g_source_remove);
  demo->refresh_source = g_timeout_add(150, demo_thumbnails_made, demo);
}

//speech-like bursts under a slow swell
static gboolean
demo_peaks(gpointer  data,
           gint64    source_start,
           gint64    source_end,
           guint     n,
           float    *minimum,
           float    *maximum)
{
  Demo *demo = data;

  demo->peak_calls++;
  for (guint i = 0; i < n; i++) {
    const double t = (source_start + (i + 0.5) * (source_end - source_start) / n) / (double) WAYTATOR_VIDEO_SECOND;
    const double envelope = 0.15 + 0.7 * fabs(sin(t * G_PI / 3.5));
    const double wobble = 0.65 + 0.35 * sin(t * 37.0) * sin(t * 11.3);

    maximum[i] = envelope * wobble;
    minimum[i] = -envelope * wobble * 0.9;
  }

  return TRUE;
}

static WaytatorVideoEdit *
demo_make_edit(void)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(DEMO_RATE * DEMO_SECONDS);
  WaytatorVideoEdit *edit;
  WaytatorVideoSegment values = { 0 };

  frames->rate_num = DEMO_RATE;
  frames->rate_den = 1;
  for (guint i = 0; i < frames->n_frames; i++) {
    frames->pts[i] = waytator_video_frames_grid_time(frames, i);
    frames->keyframe[i] = i % DEMO_KEYFRAME_STEP == 0;
  }
  frames->duration = S(DEMO_SECONDS);

  edit = waytator_video_edit_new(frames, 1920, 1080, TRUE);
  waytator_video_edit_split(edit, S(20));
  waytator_video_edit_split(edit, S(45));
  waytator_video_edit_split(edit, S(80));
  values.flip_horizontal = TRUE;
  waytator_video_edit_set(edit, S(80), S(100), &values, WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL);
  values.pitch = 3;
  waytator_video_edit_set(edit, S(104), S(112), &values, WAYTATOR_VIDEO_FIELD_PITCH);
  values.mute = TRUE;
  waytator_video_edit_set(edit, S(28), S(36), &values, WAYTATOR_VIDEO_FIELD_MUTE);
  //last, since it shortens everything after it
  values.speed = 2;
  waytator_video_edit_set(edit, S(45), S(80), &values, WAYTATOR_VIDEO_FIELD_SPEED);
  return edit;
}

static guint
demo_add_object(WaytatorVideoEdit *edit,
                WaytatorTool       tool,
                double             start,
                double             end,
                guint32            color,
                const char        *text)
{
  WaytatorStroke *stroke = g_new0(WaytatorStroke, 1);
  g_autoptr(WaytatorVideoObject) object = NULL;
  const WaytatorPoint point = { 100, 100, 0 };

  stroke->tool = tool;
  stroke->width = 8;
  stroke->r = (color >> 24) / 255.0;
  stroke->g = (color >> 16 & 0xff) / 255.0;
  stroke->b = (color >> 8 & 0xff) / 255.0;
  stroke->a = (color & 0xff) / 255.0;
  stroke->points = g_array_new(FALSE, FALSE, sizeof(WaytatorPoint));
  g_array_append_val(stroke->points, point);
  stroke->text = g_strdup(text);
  //one that is only filled, in green
  if (tool == WAYTATOR_TOOL_CIRCLE)
    stroke->fill_g = stroke->fill_a = 0.7;
  object = waytator_video_object_new(stroke);
  return waytator_video_edit_add_object(edit, object, S(start), S(end));
}

//some at the same time around the middle, then one of everything after them that nothing else overlaps
static void
demo_add_objects(WaytatorVideoEdit *edit,
                 int                overlapping)
{
  static const struct {
    WaytatorTool tool;
    double start;
    double end;
    guint32 color;
    const char *text;
  } objects[] = {
    { WAYTATOR_TOOL_TEXT, 24, 41, 0xffffffff, "Press the button to start\nthe recording" },
    { WAYTATOR_TOOL_ARROW, 27, 33, 0xe01b24ff, NULL },
    { WAYTATOR_TOOL_KEYS, 29, 41, 0x000000ff, "Ctrl+Shift+P" },
    { WAYTATOR_TOOL_BLUR, 22, 47, 0x000000ff, NULL },
    { WAYTATOR_TOOL_LINE, 30, 36, 0x3584e4ff, NULL },
    { WAYTATOR_TOOL_RECTANGLE, 32, 44, 0x9141acff, NULL },
    { WAYTATOR_TOOL_TEXT, 31, 34, 0xf6d32dff, "Here" },
    { WAYTATOR_TOOL_ARROW, 31, 34, 0xe01b24ff, NULL },
    { WAYTATOR_TOOL_KEYS, 36, 40, 0xffffffff, "Ctrl+S" },
  };

  if (overlapping <= 0)
    return;

  for (int i = 0; i < overlapping; i++) {
    const int kind = i % (int) G_N_ELEMENTS(objects);

    demo_add_object(edit, objects[kind].tool, objects[kind].start, objects[kind].end, objects[kind].color, objects[kind].text);
  }
  demo_add_object(edit, WAYTATOR_TOOL_ARROW, 3, 6, 0xe01b24ff, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_ARROW, 6, 9, 0x000000ff, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_RECTANGLE, 9, 12, 0xffffffff, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_LINE, 14, 14.4, 0x3584e4ff, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_ARROW, 16, 17, 0xff7800ff, NULL);
  for (int i = 0; i < 20; i++)
    demo_add_object(edit, WAYTATOR_TOOL_BRUSH, 52, 60, 0x33d17aff, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_MARKER, 62, 65, 0xf6d32d40, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_CIRCLE, 65, 68, 0x00000000, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_BLUR, 70, 76, 0, NULL);
  demo_add_object(edit, WAYTATOR_TOOL_KEYS, 77, 86, 0xffffffff, "Ctrl+K Ctrl+S");
  demo_add_object(edit, WAYTATOR_TOOL_TEXT, 88, 95, 0xff7800ff, "Thanks for watching this one");
}

static void
demo_seek(WaytatorVideoTimeline *timeline,
          gint64                 time,
          gboolean               scrubbing,
          gpointer               data)
{
  Demo *demo = data;

  demo->seek_time = time;
  demo->seek_scrubbing = scrubbing;
  demo->seeks++;
  waytator_video_timeline_set_playhead(timeline, time);
}

static void
demo_selection_changed(WaytatorVideoTimeline *timeline,
                       gpointer               data)
{
  Demo *demo = data;

  demo->selection_changes++;
  demo->both_selected |= waytator_video_timeline_get_n_ranges(timeline) > 0
                      && waytator_video_timeline_get_selected_objects(timeline, NULL) != NULL;
}

static void
demo_objects_selection_changed(WaytatorVideoTimeline *timeline,
                               gpointer               data)
{
  Demo *demo = data;

  demo->objects_changes++;
  demo->both_selected |= waytator_video_timeline_get_n_ranges(timeline) > 0
                      && waytator_video_timeline_get_selected_objects(timeline, NULL) != NULL;
}

static void
demo_edit_changed(WaytatorVideoEdit *edit,
                  gpointer           data)
{
  Demo *demo = data;

  (void) edit;

  demo->edit_changes++;
}

static void
demo_objects_clicked(WaytatorVideoTimeline *timeline,
                     gpointer               data)
{
  Demo *demo = data;

  (void) timeline;

  demo->clicks++;
}

static void
demo_object_activated(WaytatorVideoTimeline *timeline,
                      guint                  id,
                      gpointer               data)
{
  Demo *demo = data;

  (void) timeline;

  demo->activated = id;
}

static double
demo_rail_y(Demo *demo,
            int   rail)
{
  const graphene_rect_t *row = &demo->timeline->rails[rail];

  return row->origin.y + row->size.height / 2;
}

static double
demo_lane_y(Demo  *demo,
            guint  lane)
{
  return demo->timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS].origin.y
       + lane * WAYTATOR_VIDEO_LANE_STEP + WAYTATOR_VIDEO_LANE_HEIGHT / 2.0 - demo->timeline->scrolled;
}

static double
demo_x(Demo   *demo,
       double  seconds)
{
  return waytator_video_timeline_x(demo->timeline, S(seconds));
}

static void
demo_drag(Demo            *demo,
          double           x,
          double           y,
          double           to_x,
          GdkModifierType  modifiers,
          gboolean         release)
{
  waytator_video_timeline_press(demo->timeline, x, y, modifiers, FALSE);
  if (to_x != x) {
    //in steps, the way a pointer gets there
    for (int i = 1; i <= 8; i++)
      waytator_video_timeline_motion(demo->timeline, x + (to_x - x) * i / 8, y);
  }
  if (release)
    waytator_video_timeline_release(demo->timeline, to_x, y);
}

static void
demo_expect(Demo       *demo,
            gboolean    ok,
            const char *what)
{
  g_print("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok)
    demo->failures++;
}

static void
demo_selection(Demo              *demo,
               gint64            *start,
               gint64            *end,
               WaytatorVideoRail *rail)
{
  waytator_video_timeline_get_selection(demo->timeline, start, end, rail);
}

static void
demo_check(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  g_autoptr(WaytatorVideoState) original = waytator_video_edit_get_state(demo->edit);
  const guint original_segments = waytator_video_state_get_n_segments(original);
  const gint64 original_duration = waytator_video_state_get_duration(original);
  const double scale = timeline->scale;
  gint64 start;
  gint64 end;
  WaytatorVideoRail rail;
  guint changes;

  //a click on a block picks it on its rail
  {
    const WaytatorVideoRailBlock *block = waytator_video_timeline_block(timeline->blocks[WAYTATOR_VIDEO_RAIL_VIDEO], 2);

    changes = demo->selection_changes;
    demo_drag(demo, demo_x(demo, (block->start + block->end) / 2.0 / WAYTATOR_VIDEO_SECOND),
              demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, (block->start + block->end) / 2.0 / WAYTATOR_VIDEO_SECOND) + 2, 0, TRUE);
    demo_selection(demo, &start, &end, &rail);
    demo_expect(demo, start == block->start && end == block->end && rail == WAYTATOR_VIDEO_RAIL_VIDEO,
                "clicking a block selects its range on that rail");
    demo_expect(demo, demo->selection_changes == changes + 1, "selection-changed is emitted once");
  }

  //ctrl and a click adds a block to the selection, and takes it out again
  {
    //copies, an edit makes the blocks anew
    GArray *blocks = timeline->blocks[WAYTATOR_VIDEO_RAIL_VIDEO];
    const WaytatorVideoRailBlock first_block = *waytator_video_timeline_block(blocks, 0);
    const WaytatorVideoRailBlock third_block = *waytator_video_timeline_block(blocks, 2);
    const WaytatorVideoRailBlock *first = &first_block;
    const WaytatorVideoRailBlock *third = &third_block;
    const double first_x = demo_x(demo, (first->start + first->end) / 2.0 / WAYTATOR_VIDEO_SECOND);
    const double third_x = demo_x(demo, (third->start + third->end) / 2.0 / WAYTATOR_VIDEO_SECOND);
    const double y = demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO);
    const gint64 third_start = third->start;
    gint64 range_start;
    gint64 range_end;

    demo_drag(demo, first_x, y, first_x, GDK_CONTROL_MASK, TRUE);
    demo_expect(demo, waytator_video_timeline_get_n_ranges(timeline) == 2, "ctrl and a click adds a block to the selection");
    waytator_video_timeline_get_range(timeline, 0, &range_start, &range_end);
    demo_expect(demo, range_start == first->start && range_end == first->end, "the ranges are in timeline order");

    //cutting out the first block's head moves the third block, and its range goes with it
    waytator_video_edit_remove(demo->edit, 0, S(2));
    waytator_video_timeline_get_range(timeline, 1, &range_start, NULL);
    demo_expect(demo, waytator_video_timeline_get_n_ranges(timeline) == 2 && range_start == third_start - S(2),
                "an edit keeps each range on its blocks");
    waytator_video_edit_undo(demo->edit);

    demo_drag(demo, third_x, y, third_x, GDK_CONTROL_MASK, TRUE);
    waytator_video_timeline_get_range(timeline, 0, &range_start, &range_end);
    demo_expect(demo, waytator_video_timeline_get_n_ranges(timeline) == 1 && range_end == first->end,
                "ctrl and a click on a selected block takes it out");
  }

  //and a click past the end clears it
  demo_drag(demo, gtk_widget_get_width(GTK_WIDGET(timeline)) - 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_AUDIO),
            gtk_widget_get_width(GTK_WIDGET(timeline)) - 3, 0, TRUE);
  demo_selection(demo, &start, &end, NULL);
  demo_expect(demo, start == end, "clicking empty space clears the selection");
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);

    demo_expect(demo, state == original, "a click inside an edge's reach trims nothing");
  }

  //the ruler scrubs on the frame grid
  demo->seeks = 0;
  demo_drag(demo, demo_x(demo, 10.004), timeline->ruler.origin.y + 10, demo_x(demo, 10.004), 0, FALSE);
  demo_expect(demo, demo->seeks == 1 && demo->seek_scrubbing, "pressing on the ruler seeks while scrubbing");
  demo_expect(demo, demo->seek_time == waytator_video_state_snap_time(timeline->state, demo->seek_time),
              "the seek lands on the frame grid");
  waytator_video_timeline_motion(timeline, demo_x(demo, 15), timeline->ruler.origin.y + 10);
  demo_expect(demo, demo->seek_scrubbing && llabs(demo->seek_time - S(15)) < S(0.2), "dragging along the ruler scrubs");
  waytator_video_timeline_release(timeline, demo_x(demo, 15), timeline->ruler.origin.y + 10);
  demo_expect(demo, !demo->seek_scrubbing && waytator_video_timeline_get_playhead(timeline) == demo->seek_time,
              "letting go seeks without scrubbing");

  //shift and a drag picks a stretch on the grid
  demo_drag(demo, demo_x(demo, 5), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_AUDIO), demo_x(demo, 12), GDK_SHIFT_MASK, TRUE);
  demo_selection(demo, &start, &end, &rail);
  demo_expect(demo,
              rail == WAYTATOR_VIDEO_RAIL_AUDIO
              && start == waytator_video_state_snap_time(timeline->state, start)
              && end == waytator_video_state_snap_time(timeline->state, end)
              && llabs(start - S(5)) < S(0.2) && llabs(end - S(12)) < S(0.2),
              "shift-dragging selects a range snapped to the grid");

  //the left side of the cut at 20 s trims the end of the first block, and the rest follows. the playhead
  //goes out of the way first, an edge would catch on it
  waytator_video_timeline_set_playhead(timeline, S(90));
  demo_drag(demo, demo_x(demo, 20) - 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 20) - 53, 0, TRUE);
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);
    const gint64 trimmed = waytator_video_state_get_segment(state, 0)->source_end;

    demo_expect(demo, llabs(trimmed - (S(20) - llround(50 * scale))) < S(0.04), "dragging a cut's left side trims the block before it");
    demo_expect(demo, waytator_video_state_get_duration(state) == original_duration - (S(20) - trimmed),
                "the trim ripples into what comes after");
    waytator_video_edit_undo(demo->edit);
  }
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);

    demo_expect(demo, waytator_video_state_get_duration(state) == original_duration, "a trim undoes in one step");
  }

  //its right side trims the start of the block after it
  demo_drag(demo, demo_x(demo, 20) + 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 20) + 43, 0, TRUE);
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);

    demo_expect(demo, llabs(waytator_video_state_get_segment(state, 1)->source_start - (S(20) + llround(40 * scale))) < S(0.04),
                "dragging a cut's right side trims the block after it");
    waytator_video_edit_undo(demo->edit);
  }

  //where the sound is muted is only a setting, so its edge moves instead of cutting
  demo_drag(demo, demo_x(demo, 28) + 2, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_AUDIO), demo_x(demo, 28) + 32, 0, FALSE);
  demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_EDGE, "a setting's edge is dragged as an edge, not trimmed");
  waytator_video_timeline_release(timeline, demo_x(demo, 28) + 32, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_AUDIO));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);
    const guint muted = waytator_video_state_segment_at(state, S(33));

    demo_expect(demo,
                waytator_video_state_get_segment(state, muted)->mute
                && waytator_video_state_get_segment(state, muted)->source_start > S(28.3)
                && waytator_video_state_edge_continues(state, muted)
                && waytator_video_state_get_n_segments(state) == original_segments
                && waytator_video_state_get_duration(state) == original_duration,
                "the mute starts later and nothing is cut");
    waytator_video_edit_undo(demo->edit);
  }

  //the first block, held by its middle, goes in after the sped up one
  {
    g_autoptr(GArray) blocks = waytator_video_state_get_rail_blocks(timeline->state, WAYTATOR_VIDEO_RAIL_VIDEO);
    const WaytatorVideoRailBlock *after = waytator_video_timeline_block(blocks, 3);
    const double target = (after->start - S(20) + S(10)) / (double) WAYTATOR_VIDEO_SECOND;
    const guint moved_id = waytator_video_state_get_segment(timeline->state, 0)->id;

    demo_drag(demo, demo_x(demo, 10), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, target), 0, FALSE);
    demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_MOVE && timeline->drag.before == after->first,
                "dragging a block shows where it would go");
    waytator_video_timeline_release(timeline, demo_x(demo, target), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO));
    {
      g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);
      const int index = waytator_video_state_find_segment(state, moved_id);

      demo_selection(demo, &start, &end, &rail);
      demo_expect(demo, index >= 0 && waytator_video_state_get_segment(state, 0)->id != moved_id
                        && start == waytator_video_state_get_segment_start(state, index)
                        && end == after->start && rail == WAYTATOR_VIDEO_RAIL_VIDEO,
                  "dropping it moves it and keeps it selected where it went");
    }
    waytator_video_edit_undo(demo->edit);
    {
      g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);

      demo_expect(demo, waytator_video_state_get_segment(state, 0)->id == moved_id, "the move undoes in one step");
    }
  }

  //an undo while a block is held drops it, the block may not be there any more
  demo_drag(demo, demo_x(demo, 10), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 40), 0, FALSE);
  waytator_video_edit_undo(demo->edit);
  demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE, "an undo during a drag drops the drag");
  waytator_video_edit_redo(demo->edit);

  //zoom goes from the whole video down to a frame about 96 px wide
  waytator_video_timeline_set_playhead(timeline, S(30));
  {
    const double x = demo_x(demo, 30);

    for (int i = 0; i < 30; i++)
      waytator_video_timeline_zoom_in(timeline);
    demo_expect(demo, fabs(waytator_video_timeline_step_length(timeline) / timeline->scale - WAYTATOR_TIMELINE_FRAME_WIDTH) < 1,
                "zooming in stops at a frame 96 px wide");
    demo_expect(demo, fabs(demo_x(demo, 30) - x) < 1, "zooming in keeps the playhead in place");
  }
  {
    const double x = timeline->track_x + 100;
    const gint64 under = waytator_video_timeline_time(timeline, x);

    waytator_video_timeline_zoom_around(timeline, timeline->scale * 3, x);
    demo_expect(demo, llabs(waytator_video_timeline_time(timeline, x) - under) <= (gint64) ceil(timeline->scale),
                "zooming about the pointer keeps what is under it");
  }

  //playing on past the view turns the page
  waytator_video_timeline_set_following(timeline, TRUE);
  {
    const double span = timeline->track_width * timeline->scale;
    const gint64 past = llround(timeline->offset + span) + S(0.1);

    waytator_video_timeline_set_playhead(timeline, past);
    demo_expect(demo, past >= timeline->offset && past <= timeline->offset + span, "following turns the page");
  }
  waytator_video_timeline_set_following(timeline, FALSE);
  waytator_video_timeline_zoom_fit(timeline);
  demo_expect(demo, timeline->offset == 0 && timeline->fitted, "zoom to fit shows everything");

  //zoomed out past the whole video, the end of one cut short goes back out in a single drag
  waytator_video_timeline_set_playhead(timeline, 0);
  waytator_video_edit_remove(demo->edit, S(72.5), waytator_video_timeline_duration(timeline));
  waytator_video_timeline_zoom_fit(timeline);
  {
    const double fit = waytator_video_timeline_fit_scale(timeline);
    const gint64 duration = waytator_video_timeline_duration(timeline);
    const double y = demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO);
    double span;

    waytator_video_timeline_zoom_out(timeline);
    demo_expect(demo, timeline->scale > fit && !timeline->fitted, "zooming out goes on past the whole video");
    for (int i = 0; i < 30; i++)
      waytator_video_timeline_zoom_out(timeline);
    span = timeline->track_width * timeline->scale;
    demo_expect(demo, fabs(span - (duration + S(DEMO_SECONDS))) < timeline->scale,
                "zooming out stops once the whole recording fits beside the video");
    demo_expect(demo, timeline->offset <= 0 && timeline->offset + span >= duration, "the whole video stays in view");

    demo_drag(demo, demo_x(demo, 72.5) - 2, y, demo_x(demo, 97.5) - 2, 0, TRUE);
    demo_expect(demo, llabs(waytator_video_timeline_duration(timeline) - S(97.5)) < S(0.2),
                "its end is pulled out 25 s in one drag");
    waytator_video_edit_undo(demo->edit);

    for (int i = 0; i < 10 && !timeline->fitted; i++)
      waytator_video_timeline_zoom_in(timeline);
    demo_expect(demo, timeline->fitted && fabs(timeline->offset) < 1, "zooming back in stops at the whole video");
  }
  waytator_video_edit_undo(demo->edit);

  //the selection stays inside a video that got shorter
  {
    const gint64 duration = waytator_video_timeline_duration(timeline);

    waytator_video_timeline_set_selection(timeline, duration - S(10), duration, WAYTATOR_VIDEO_RAIL_AUDIO);
    waytator_video_edit_remove(demo->edit, 0, S(5));
    demo_selection(demo, &start, &end, NULL);
    demo_expect(demo, end <= waytator_video_timeline_duration(timeline) && start < end, "the selection is clamped to the duration");
    waytator_video_edit_undo(demo->edit);
  }

  demo_expect(demo, demo->made_first <= demo->made_last && demo->made_last < demo->n_frames,
              "thumbnails are asked for frames the video has");
  demo_expect(demo, demo->peak_calls > 0, "the waveform is asked for");
}

//an object of the edit as it is now
static WaytatorVideoPlacedObject
demo_get_object(Demo  *demo,
                guint  id)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(demo->edit);
  const WaytatorVideoPlacedObject *object = waytator_video_objects_find(waytator_video_state_get_objects(state), id);

  return object != NULL ? *object : (WaytatorVideoPlacedObject) { 0 };
}

static gboolean
demo_is_at(Demo   *demo,
           guint   id,
           double  start,
           double  end)
{
  const WaytatorVideoPlacedObject object = demo_get_object(demo, id);

  if (llabs(object.start - S(start)) <= 1 && llabs(object.end - S(end)) <= 1)
    return TRUE;
  g_print("     %u is at %.4f to %.4f\n", id, object.start / 1e6, object.end / 1e6);
  return FALSE;
}

static graphene_rect_t
demo_chip(Demo  *demo,
          guint  id)
{
  graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, 0, 0);
  const WaytatorVideoChip *chip = waytator_video_lanes_find(demo->timeline->lanes, id);

  if (chip != NULL)
    waytator_video_timeline_chip_bounds(demo->timeline, chip, &bounds);
  return bounds;
}

//presses a chip as far along it as across says and takes it by seconds
static void
demo_drag_chip(Demo            *demo,
               guint            id,
               double           across,
               double           seconds,
               GdkModifierType  modifiers,
               gboolean         release)
{
  const graphene_rect_t chip = demo_chip(demo, id);
  const double x = chip.origin.x + chip.size.width * across;

  demo_drag(demo,
            x,
            chip.origin.y + chip.size.height / 2,
            x + S(seconds) / demo->timeline->scale,
            modifiers,
            release);
}

//takes a chip by its middle, by seconds and by lanes down, or up for less than none
static void
demo_carry_chip(Demo     *demo,
                guint     id,
                double    seconds,
                double    lanes,
                gboolean  release)
{
  const graphene_rect_t chip = demo_chip(demo, id);
  const double x = chip.origin.x + chip.size.width / 2;
  const double y = chip.origin.y + chip.size.height / 2;
  const double across = S(seconds) / demo->timeline->scale;
  const double down = lanes * WAYTATOR_VIDEO_LANE_STEP;

  waytator_video_timeline_press(demo->timeline, x, y, 0, FALSE);
  for (int i = 1; i <= 8; i++)
    waytator_video_timeline_motion(demo->timeline, x + across * i / 8, y + down * i / 8);
  if (release)
    waytator_video_timeline_release(demo->timeline, x + across, y + down);
}

static void
demo_click_chip(Demo            *demo,
                guint            id,
                GdkModifierType  modifiers)
{
  //clicks of a check come faster than a double click, which only the check for one is after
  demo->timeline->clicked_object = 0;
  demo_drag_chip(demo, id, 0.5, 0, modifiers, TRUE);
}

static gboolean
demo_has_selected(Demo  *demo,
                  guint  n,
                  guint  id)
{
  guint n_ids = 0;
  const guint *ids = waytator_video_timeline_get_selected_objects(demo->timeline, &n_ids);

  for (guint i = 0; i < n_ids; i++) {
    if (ids[i] == id)
      return n_ids == n;
  }
  return n_ids == 0 && n == 0;
}

static void
demo_draw(Demo *demo)
{
  GtkSnapshot *snapshot = gtk_snapshot_new();
  GskRenderNode *node;

  waytator_video_timeline_snapshot(GTK_WIDGET(demo->timeline), snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  g_clear_pointer(&node, gsk_render_node_unref);
}

static gboolean
demo_waited(gpointer data)
{
  gboolean *waited = data;

  *waited = TRUE;
  return G_SOURCE_REMOVE;
}

//lets a finger rest, and what is on a timer happen
static void
demo_wait(guint milliseconds)
{
  gboolean waited = FALSE;

  g_timeout_add(milliseconds, demo_waited, &waited);
  while (!waited)
    g_main_context_iteration(NULL, TRUE);
}

//broadway only lays a window out again once a browser looks at it, so this does it
static double
demo_rail_height_at(Demo *demo,
                    int   height)
{
  GtkWidget *widget = GTK_WIDGET(demo->timeline);

  gtk_widget_allocate(widget, gtk_widget_get_width(widget), height, -1, NULL);
  return demo->timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS].size.height;
}

//gtk goes by what it measured before unless the timeline said that it needs another size
static int
demo_natural_height(Demo *demo)
{
  GtkWidget *widget = GTK_WIDGET(demo->timeline);
  int height;

  gtk_widget_measure(widget, GTK_ORIENTATION_VERTICAL, gtk_widget_get_width(widget), NULL, &height, NULL, NULL);
  return height;
}

//at the height the timeline asks for
static double
demo_rail_height(Demo *demo)
{
  return demo_rail_height_at(demo, demo_natural_height(demo));
}

//whether a chip says that much in as much room as this takes
static gboolean
demo_says(Demo                    *demo,
          const WaytatorVideoChip *chip,
          const char              *room_for,
          const char              *expected)
{
  g_autoptr(PangoLayout) layout = waytator_video_timeline_text_layout(demo->timeline, 0.75, FALSE);
  int width;

  pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
  pango_layout_set_text(layout, room_for, -1);
  pango_layout_get_size(layout, &width, NULL);
  pango_layout_set_width(layout, width);
  waytator_video_timeline_set_label(layout, chip);
  return g_strcmp0(pango_layout_get_text(layout), expected) == 0;
}

//what a pointer resting there is told, or NULL for nothing
static char *
demo_tooltip(Demo   *demo,
             double  x,
             double  y)
{
  GtkWidget *widget = GTK_WIDGET(demo->timeline);
  g_autoptr(GtkTooltip) tooltip = g_object_new(GTK_TYPE_TOOLTIP, NULL);
  WaytatorTimelineHit hit;

  if (!GTK_WIDGET_GET_CLASS(widget)->query_tooltip(widget, (int) x, (int) y, FALSE, tooltip))
    return NULL;

  waytator_video_timeline_hit(demo->timeline, (int) x, (int) y, FALSE, &hit);
  return waytator_video_timeline_describe_chip(demo->timeline,
                                               waytator_video_lanes_find(demo->timeline->lanes, hit.object));
}

static gboolean
demo_chip_tells(Demo       *demo,
                guint       id,
                const char *expected)
{
  const graphene_rect_t chip = demo_chip(demo, id);
  g_autofree char *told = demo_tooltip(demo,
                                       chip.origin.x + chip.size.width / 2,
                                       chip.origin.y + chip.size.height / 2);

  return g_strcmp0(told, expected) == 0;
}

//the timeline as it is drawn, in pixels of its own coordinates
static guchar *
demo_picture(Demo *demo,
             int  *stride)
{
  GtkWidget *widget = GTK_WIDGET(demo->timeline);
  const int width = gtk_widget_get_width(widget);
  const int height = gtk_widget_get_height(widget);
  GtkSnapshot *snapshot = gtk_snapshot_new();
  g_autoptr(GskRenderNode) node = NULL;
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GdkTexture) texture = NULL;
  guchar *pixels = g_malloc_n(height, width * 4);

  gtk_snapshot_append_color(snapshot, &(GdkRGBA) { 0.13f, 0.13f, 0.15f, 1 }, &GRAPHENE_RECT_INIT(0, 0, width, height));
  waytator_video_timeline_snapshot(widget, snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  gsk_renderer_realize_for_display(renderer, gtk_widget_get_display(widget), NULL);
  texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, width, height));
  gdk_texture_download(texture, pixels, width * 4);
  gsk_renderer_unrealize(renderer);
  *stride = width * 4;
  return pixels;
}

//how much more red than green there is at a point, from -1 to 1
static double
demo_redness(const guchar *pixels,
             int           stride,
             double        x,
             double        y)
{
  const guint32 pixel = *(const guint32 *) (pixels + (int) y * stride + (int) x * 4);

  return ((int) (pixel >> 16 & 0xff) - (int) (pixel >> 8 & 0xff)) / 255.0;
}

//whether there is anything in the accent color at a point
static gboolean
demo_is_accent(Demo         *demo,
               const guchar *pixels,
               int           stride,
               double        x,
               double        y)
{
  const guint32 pixel = *(const guint32 *) (pixels + (int) y * stride + (int) x * 4);
  GdkRGBA accent;

  gtk_widget_get_color(demo->timeline->accent, &accent);
  return fabs((pixel >> 16 & 0xff) / 255.0 - accent.red) < 0.1
      && fabs((pixel >> 8 & 0xff) / 255.0 - accent.green) < 0.1
      && fabs((pixel & 0xff) / 255.0 - accent.blue) < 0.1;
}

//the first or last column of a lane, as far as reach pixels from x, in which anything but the bare rail is drawn. middle
//rows only, since the corners of a chip get less round as it gets narrower
static int
demo_outermost(const guchar *pixels,
               int           stride,
               double        x,
               double        y,
               int           reach,
               gboolean      last)
{
  const int out = last ? 1 : -1;

  for (int i = reach; i >= -reach; i--) {
    const int column = (int) x + out * i;

    for (int row = (int) y - 3; row <= (int) y + 3; row++) {
      const guint32 pixel = *(const guint32 *) (pixels + row * stride + column * 4);
      const guint32 bare = *(const guint32 *) (pixels + row * stride + ((int) x + out * (reach + 1)) * 4);

      if (pixel != bare)
        return column;
    }
  }
  return G_MAXINT;
}

//one end of a chip dragged past the other, pixel by pixel, at every zoom. the other end holds still in the edit and on
//screen, with all that is drawn beyond it
static void
demo_check_other_end(Demo *demo)
{
  static const struct { double start; double end; } times[] = { { 30, 42 }, { 30.004, 30.42 }, { 24, 45 }, { 30, 30.1 } };
  WaytatorVideoTimeline *timeline = demo->timeline;
  WaytatorVideoEdit *edit = demo->edit;
  const WaytatorVideoSegment slower = { .speed = 0.7 };
  guint n_drags = 0;
  guint n_edit = 0;
  guint n_moved = 0;
  guint n_outside = 0;
  guint n_jumps = 0;
  int farthest = 0;

  //what comes after it is between two steps
  waytator_video_edit_set(edit, S(5), S(8), &slower, WAYTATOR_VIDEO_FIELD_SPEED);
  waytator_video_timeline_set_playhead(timeline, S(1));

  for (guint i = 0; i < G_N_ELEMENTS(times) * 2 * 2 * 7; i++) {
    const guint which = i % G_N_ELEMENTS(times);
    const gboolean at_start = i / G_N_ELEMENTS(times) % 2 == 0;
    const gboolean selected = i / G_N_ELEMENTS(times) / 2 % 2 == 0;
    const guint zoom = i / G_N_ELEMENTS(times) / 4;
    const guint id = demo_add_object(edit, WAYTATOR_TOOL_LINE, times[which].start, times[which].end, 0xe00000ff, NULL);
    g_autofree guchar *first = NULL;
    WaytatorVideoPlacedObject was;
    graphene_rect_t chip;
    double fixed;
    double from;
    double y;
    double way;
    int stride;
    int edge = 0;

    was = demo_get_object(demo, id);
    waytator_video_timeline_zoom_fit(timeline);
    demo_rail_height(demo);
    waytator_video_timeline_zoom_around(timeline, timeline->scale / pow(2.7, zoom), 0);
    waytator_video_timeline_set_view(timeline,
                                     (at_start ? was.end : was.start) - timeline->track_width / 2 * timeline->scale,
                                     timeline->scale);
    chip = demo_chip(demo, id);
    y = chip.origin.y + chip.size.height / 2;
    fixed = at_start ? chip.origin.x + chip.size.width : chip.origin.x;
    from = at_start ? chip.origin.x : chip.origin.x + chip.size.width;
    waytator_video_timeline_set_selected_objects(timeline, &id, selected || chip.size.width < 40);

    //its other end has to be in view for there to be anything to take hold of
    if (from < timeline->gutter + 40 || from > gtk_widget_get_width(GTK_WIDGET(timeline)) - 40) {
      waytator_video_edit_undo(edit);
      continue;
    }
    //from outside one that is selected, and inside one that isn't
    from += (at_start ? 1 : -1)
          * (selected || chip.size.width < 40 ? -3 - MAX(WAYTATOR_TIMELINE_CHIP_REACH - chip.size.width, 0) / 2 : 2);
    way = (at_start ? 1 : -1) * (chip.size.width + 60);
    waytator_video_timeline_press(timeline, from, y, 0, FALSE);
    n_drags += timeline->drag.mode == (at_start ? WAYTATOR_TIMELINE_DRAG_OBJECT_START : WAYTATOR_TIMELINE_DRAG_OBJECT_END);
    for (int j = 0; j <= 24; j++) {
      //most of them where the two ends meet
      const double x = from + (j == 0 ? 3 * (at_start ? 1 : -1) : way - (24 - j) * (at_start ? 1 : -1) * 3);
      g_autofree guchar *pixels = NULL;
      int now;

      waytator_video_timeline_motion(timeline, x, y);
      n_edit += at_start ? demo_get_object(demo, id).end != was.end : demo_get_object(demo, id).start != was.start;
      pixels = demo_picture(demo, &stride);
      now = demo_outermost(pixels, stride, fixed, y, 16, at_start);
      if (j == 0) {
        edge = now;
        first = g_steal_pointer(&pixels);
        continue;
      }
      n_moved += now != edge;
      farthest = MAX(farthest, ABS(now - edge));
      for (int row = (int) y - 2; row <= (int) y + 2; row++) {
        const int column = at_start ? edge : edge - 30;

        if (memcmp(pixels + row * stride + column * 4, first + row * stride + column * 4, 31 * 4) != 0) {
          n_outside++;
          break;
        }
      }
    }
    {
      const graphene_rect_t held = demo_chip(demo, id);
      graphene_rect_t after;

      waytator_video_timeline_release(timeline, from + way, y);
      after = demo_chip(demo, id);
      n_jumps += !graphene_rect_equal(&held, &after);

      //as short as it gets by now, and pulled long again by the end that held still
      from = after.origin.x + after.size.width / 2 + (at_start ? 1 : -1) * (MAX(after.size.width, WAYTATOR_TIMELINE_CHIP_REACH) / 2 + 3);
      fixed = at_start ? after.origin.x : after.origin.x + after.size.width;
      waytator_video_timeline_press(timeline, from, y, 0, FALSE);
      n_drags += timeline->drag.mode == (at_start ? WAYTATOR_TIMELINE_DRAG_OBJECT_END : WAYTATOR_TIMELINE_DRAG_OBJECT_START);
      for (int j = 0; j <= 14; j++) {
        g_autofree guchar *pixels = NULL;
        int now;

        //before it goes anywhere to begin with
        if (j > 0)
          waytator_video_timeline_motion(timeline, from + (at_start ? 1 : -1) * 3 * j, y);
        pixels = demo_picture(demo, &stride);
        now = demo_outermost(pixels, stride, fixed, y, 10, !at_start);
        if (j == 0)
          edge = now;
        n_moved += now != edge;
        farthest = MAX(farthest, ABS(now - edge));
      }
      waytator_video_timeline_escape(timeline);
      after = demo_chip(demo, id);
      n_jumps += !graphene_rect_equal(&held, &after);
    }
    waytator_video_edit_undo(edit);
    waytator_video_edit_undo(edit);
  }

  //zoomed in, a drag at either end of the timeline scrolls it. with nothing left to shorten that would only carry the chip
  //off, while an end that is still on its way needs it
  for (int i = 0; i < 4; i++) {
    const gboolean at_start = i % 2 == 0;
    const gboolean longer = i >= 2;
    const guint id = demo_add_object(edit, WAYTATOR_TOOL_LINE, 30, 42, 0xe00000ff, NULL);
    const int sideways = at_start == longer ? -1 : 1;
    graphene_rect_t chip;
    double from;
    double y;
    double offset;

    demo_rail_height(demo);
    waytator_video_timeline_zoom_around(timeline, timeline->scale / 3, 0);
    waytator_video_timeline_set_view(timeline, S(36) - timeline->track_width / 2 * timeline->scale, timeline->scale);
    chip = demo_chip(demo, id);
    y = chip.origin.y + chip.size.height / 2;
    from = at_start ? chip.origin.x + 2 : chip.origin.x + chip.size.width - 2;
    waytator_video_timeline_press(timeline, from, y, 0, FALSE);
    waytator_video_timeline_motion(timeline, sideways < 0 ? timeline->gutter + 2 : gtk_widget_get_width(GTK_WIDGET(timeline)) - 2, y);
    offset = timeline->offset;
    for (int j = 0; j < 20; j++)
      waytator_video_timeline_autoscroll(GTK_WIDGET(timeline), NULL, NULL);
    demo_expect(demo, longer ? (timeline->offset - offset) * sideways > 0 : timeline->offset == offset,
                longer ? "an end pulled out over the edge of the view scrolls it"
                       : "one that has passed the other doesn't, however far it is dragged");
    waytator_video_timeline_escape(timeline);
    waytator_video_edit_undo(edit);
    waytator_video_timeline_zoom_fit(timeline);
  }
  waytator_video_edit_undo(edit);
  waytator_video_timeline_zoom_fit(timeline);

  g_print("     %u drags, the other end off %u times in the edit and %u on screen, by up to %d px, %u jumps\n",
          n_drags, n_edit, n_moved, farthest, n_jumps);
  demo_expect(demo, n_drags >= 120 && n_edit == 0, "an end dragged past the other one doesn't move that in the edit");
  demo_expect(demo, n_moved == 0 && n_outside == 0, "nor by a pixel on the rail, with its ring");
  demo_expect(demo, n_jumps == 0, "and nothing jumps when it is let go of or called off");
}

//whether the white icon of a red chip is there, clear of the chip's edges
static gboolean
demo_shows_icon(Demo  *demo,
                guint  id)
{
  const graphene_rect_t chip = demo_chip(demo, id);
  g_autofree guchar *pixels = NULL;
  guint n_white = 0;
  int stride;

  pixels = demo_picture(demo, &stride);
  for (int y = (int) chip.origin.y + 1; y < chip.origin.y + chip.size.height - 1; y++) {
    for (int x = (int) ceil(chip.origin.x); x < chip.origin.x + MIN(chip.size.width, 20); x++)
      n_white += demo_redness(pixels, stride, x, y) < 0.35 && (pixels[y * stride + x * 4 + 1] > 150);
  }
  return n_white >= 4;
}

//whether a press somewhere on the rail gets to each chip once its lane is scrolled to, whatever is selected
static gboolean
demo_reaches_all(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  const graphene_rect_t *rail = &timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double width = gtk_widget_get_width(GTK_WIDGET(timeline));
  g_autoptr(GHashTable) reached = g_hash_table_new(NULL, NULL);

  for (guint lane = 0; lane < timeline->lanes->n_lanes; lane++) {
    waytator_video_timeline_scroll_lanes(timeline, lane * WAYTATOR_VIDEO_LANE_STEP);
    if (demo_lane_y(demo, lane) >= rail->origin.y + rail->size.height)
      return FALSE;
    for (double x = timeline->gutter; x < width; x += 0.25) {
      WaytatorTimelineHit hit;

      waytator_video_timeline_hit(timeline, x, demo_lane_y(demo, lane), FALSE, &hit);
      if (hit.object != 0)
        g_hash_table_add(reached, GUINT_TO_POINTER(hit.object));
    }
  }
  waytator_video_timeline_scroll_lanes(timeline, 0);

  return g_hash_table_size(reached) == timeline->lanes->n_chips;
}

static void
demo_undo_all(Demo *demo)
{
  while (waytator_video_state_get_objects(demo->timeline->state)->len > 0)
    waytator_video_edit_undo(demo->edit);
}

//adds n arrows that all show from 20 to 40 s, one on each lane, the first on the top one. each comes above the last, so the
//top one is the last to be added
static void
demo_add_at_once(Demo    *demo,
                 guint    n,
                 guint32  color,
                 guint   *ids)
{
  for (guint i = n; i-- > 0;)
    ids[i] = demo_add_object(demo->edit, WAYTATOR_TOOL_ARROW, 20, 40, color, NULL);
  demo_rail_height(demo);
}

//whether all of a chip is on the rail as it is scrolled
static gboolean
demo_in_view(Demo  *demo,
             guint  id)
{
  const graphene_rect_t *rail = &demo->timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const graphene_rect_t chip = demo_chip(demo, id);

  return chip.size.height == 20
      && chip.origin.y >= rail->origin.y
      && chip.origin.y + chip.size.height <= rail->origin.y + rail->size.height;
}

//how bright a point is, from 0 to 1
static double
demo_brightness(const guchar *pixels,
                int           stride,
                double        x,
                double        y)
{
  return pixels[(int) y * stride + (int) x * 4 + 1] / 255.0;
}

//however many there are at the same time, each has a lane of its own that is as high as ever
static void
demo_check_lanes(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  WaytatorVideoEdit *edit = demo->edit;
  const graphene_rect_t *video = &timeline->rails[WAYTATOR_VIDEO_RAIL_VIDEO];
  g_autoptr(GRand) random = g_rand_new_with_seed(7);
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));
  gboolean own = TRUE;
  gboolean same = TRUE;
  gboolean icons = TRUE;
  guint n_missed = 0;
  guint n_scrolled = 0;
  double scale;

  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, 0);
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  scale = timeline->scale;

  for (guint i = 0; i < 20; i++) {
    const guint id = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 20, 40, 0xe00000ff, NULL);

    same &= demo_rail_height(demo) == 64 && demo_natural_height(demo) == 184 && video->size.height == 46
         && timeline->scale == scale;
    own &= timeline->lanes->n_lanes == i + 1 && waytator_video_lanes_find(timeline->lanes, id)->lane == 0
        && demo_chip(demo, id).size.height == 20;
    waytator_video_timeline_scroll_lanes(timeline, 0);
    icons &= demo_shows_icon(demo, id);
    if (i == 0) {
      const double pixel = timeline->scale / WAYTATOR_VIDEO_SECOND;
      const guint icon = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 50, 50 + 17 * pixel, 0xe00000ff, NULL);
      const guint least = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 60, 60 + 15.5 * pixel, 0xe00000ff, NULL);
      const guint bare = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 70, 70 + 11 * pixel, 0xe00000ff, NULL);

      demo_expect(demo, demo_chip(demo, icon).size.width < 16 && demo_shows_icon(demo, icon) && demo_shows_icon(demo, least),
                  "a chip too narrow for more has its icon on all of its color");
      demo_expect(demo, !demo_shows_icon(demo, bare), "and only the color where it wouldn't fit");
    }
  }
  demo_expect(demo, own, "each of up to 20 at the same time gets a lane of its own above the others, 20 px high");
  demo_expect(demo, icons, "with its icon on it");
  demo_expect(demo, same, "and the timeline takes nothing more for them, up or across");
  demo_undo_all(demo);

  //one over another for as long as it is dragged, and never at rest
  {
    const guint moved = demo_add_object(edit, WAYTATOR_TOOL_LINE, 50, 70, 0x00ff00ff, NULL);
    const guint under = demo_add_object(edit, WAYTATOR_TOOL_LINE, 20, 45, 0xff0000ff, NULL);

    demo_rail_height(demo);
    for (int held = 1; held >= 0; held--) {
      const double y = demo_lane_y(demo, 0);
      g_autofree guchar *pixels = NULL;
      int stride;

      if (held)
        demo_drag_chip(demo, moved, 0.5, -20, 0, FALSE);
      else
        waytator_video_timeline_release(timeline, demo_x(demo, 40), y);
      pixels = demo_picture(demo, &stride);
      demo_expect(demo, demo_redness(pixels, stride, demo_x(demo, 40), y) * (held ? -1 : 1) > 0.05,
                  held ? "a chip that is dragged is over the others" : "and not once it is let go of");
    }
    demo_expect(demo, waytator_video_lanes_find(timeline->lanes, moved)->lane == 1
                      && waytator_video_lanes_find(timeline->lanes, under)->lane == 0,
                "when each has a lane again");
    demo_undo_all(demo);
  }

  for (int layout = 0; layout < 400; layout++) {
    const int n = g_rand_int_range(random, 1, 20);
    double start = 0;
    double length = 3;

    g_array_set_size(ids, 0);
    for (int i = 0; i < n; i++) {
      guint id;

      //a third of them for just as long as the one before, and another right after it
      if (g_rand_int_range(random, 0, 3) > 0) {
        static const double lengths[] = { 0.1, 0.1, 1, 3, 3, 12, 40, 100 };

        start = g_rand_boolean(random) ? MIN(start + length, 99) : g_rand_double_range(random, 0, layout % 2 == 0 ? 99 : 20);
        length = lengths[g_rand_int_range(random, 0, G_N_ELEMENTS(lengths))];
      }
      id = demo_add_object(edit, WAYTATOR_TOOL_ARROW, start, MIN(start + length, 102), 0xe01b24ff, NULL);
      if (g_rand_boolean(random) && layout % 3 > 0)
        g_array_append_val(ids, id);
    }
    waytator_video_timeline_set_selected_objects(timeline, (const guint *) ids->data, ids->len);
    n_scrolled += waytator_video_timeline_lanes_overflow(timeline);
    n_missed += !demo_reaches_all(demo);
    demo_undo_all(demo);
  }
  g_print("     %u of 400 layouts scroll, %u have a chip nothing gets to\n", n_scrolled, n_missed);
  demo_expect(demo, n_scrolled > 100 && n_missed == 0, "whatever is on the rail, every chip has a place to press it");
}

//the bar at the end of the rail
static void
demo_check_bar(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  const graphene_rect_t *rail = &timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double width = gtk_widget_get_width(GTK_WIDGET(timeline));
  const double x = width - WAYTATOR_TIMELINE_LANES_BAR_ZONE / 2.0;
  guint ids[20];
  graphene_rect_t track;
  graphene_rect_t thumb;
  WaytatorTimelineHit hit;
  g_autofree guchar *none = NULL;
  int stride;

  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, S(60));
  waytator_video_timeline_pointer_leave(NULL, timeline);
  demo_add_at_once(demo, 3, 0xe00000ff, ids);
  none = demo_picture(demo, &stride);
  waytator_video_timeline_hit(timeline, x, rail->origin.y + 5, FALSE, &hit);
  demo_expect(demo, demo_brightness(none, stride, x, rail->origin.y + 20) < 0.2 && hit.kind == WAYTATOR_TIMELINE_HIT_EMPTY,
              "three lanes fit, and there is no scroll bar");

  //always there from the fourth on, without the pointer anywhere near
  demo_undo_all(demo);
  demo_add_at_once(demo, 4, 0xe00000ff, ids);
  demo_wait(100);
  {
    g_autofree guchar *pixels = demo_picture(demo, &stride);
    const double backdrop = demo_brightness(none, stride, x, rail->origin.y + 20);
    double on_thumb;
    double on_track;

    waytator_video_timeline_get_lanes_bar(timeline, &track, &thumb);
    on_thumb = demo_brightness(pixels, stride, x, thumb.origin.y + thumb.size.height / 2);
    on_track = demo_brightness(pixels, stride, track.origin.x + 1, thumb.origin.y + thumb.size.height + 4);
    demo_expect(demo, on_thumb > 0.5 && on_track > backdrop + 0.08 && on_track < on_thumb - 0.3,
                "with a fourth there is one, its thumb plain to see on its track");
    demo_expect(demo, thumb.size.width >= 8 && fabs(thumb.size.height / track.size.height - 64.0 / 86) < 0.01,
                "that says how much of the lanes is in view");
  }

  //with 20 of them, at the top, in the middle and at the end
  demo_undo_all(demo);
  demo_add_at_once(demo, 20, 0xe00000ff, ids);
  for (int place = 0; place < 3; place++) {
    g_autofree guchar *pixels = NULL;
    gboolean arrows[2] = { FALSE, FALSE };
    gboolean shaded[2];
    const double chip_x = demo_x(demo, 30);

    waytator_video_timeline_scroll_lanes(timeline, waytator_video_timeline_farthest(timeline) * place / 2);
    //with a lane right at the top in the middle too
    if (place == 1)
      waytator_video_timeline_scroll_lanes(timeline, 8 * WAYTATOR_VIDEO_LANE_STEP);
    pixels = demo_picture(demo, &stride);
    waytator_video_timeline_get_lanes_bar(timeline, &track, &thumb);
    for (int y = 0; y < 8; y++) {
      arrows[0] |= demo_brightness(pixels, stride, x, track.origin.y + y) > 0.6 && track.origin.y + y < thumb.origin.y;
      arrows[1] |= demo_brightness(pixels, stride, x, track.origin.y + track.size.height - 1 - y) > 0.6
                && track.origin.y + track.size.height - 1 - y > thumb.origin.y + thumb.size.height;
    }
    shaded[0] = pixels[(int) (rail->origin.y + 2) * stride + (int) chip_x * 4 + 2]
              < pixels[(int) (rail->origin.y + 32) * stride + (int) chip_x * 4 + 2] - 20;
    shaded[1] = pixels[(int) (rail->origin.y + 61) * stride + (int) chip_x * 4 + 2]
              < pixels[(int) (rail->origin.y + 32) * stride + (int) chip_x * 4 + 2] - 20;
    demo_expect(demo, arrows[0] == (place > 0) && arrows[1] == (place < 2)
                      && shaded[0] == (place > 0) && shaded[1] == (place < 2),
                place == 0 ? "at the top an arrow and a shade say that there is more below"
                           : place == 1 ? "in the middle both ways" : "and at the end above");
    demo_expect(demo, thumb.size.height >= 14 && track.origin.y >= rail->origin.y
                      && fabs(thumb.origin.y + thumb.size.height * place / 2.0
                              - track.origin.y - track.size.height * place / 2.0) < (place == 1 ? 2 : 0.01),
                "with the thumb where it belongs, up to the very end where there is no more");
  }

  //however little there is, on a rail of any height
  {
    static const struct { int height; gboolean annotating; } rails[] = { { 0, FALSE }, { 110, TRUE }, { 110, FALSE } };
    gboolean told = TRUE;

    for (guint i = 0; i < G_N_ELEMENTS(rails); i++) {
      waytator_video_timeline_set_annotating(timeline, rails[i].annotating);
      demo_rail_height_at(demo, rails[i].height > 0 ? rails[i].height : demo_natural_height(demo));
      for (int end = 0; end < 2; end++) {
        g_autofree guchar *pixels = NULL;
        gboolean arrows[2] = { FALSE, FALSE };

        waytator_video_timeline_scroll_lanes(timeline, end ? waytator_video_timeline_farthest(timeline) - 22 : 22);
        pixels = demo_picture(demo, &stride);
        waytator_video_timeline_get_lanes_bar(timeline, &track, &thumb);
        //beside the middle of the bar, where the arrows are but the round end of the thumb would be too
        for (int y = 2; y < 8; y++) {
          arrows[0] |= demo_brightness(pixels, stride, x, track.origin.y + y) > 0.6;
          arrows[1] |= demo_brightness(pixels, stride, x, track.origin.y + track.size.height - y) > 0.6;
        }
        told &= arrows[0] && arrows[1];
        if (rails[i].height == 0)
          told &= thumb.origin.y >= track.origin.y + 9
               && thumb.origin.y + thumb.size.height <= track.origin.y + track.size.height - 9;
      }
    }
    waytator_video_timeline_set_annotating(timeline, FALSE);
    demo_rail_height(demo);
    demo_expect(demo, told, "a single lane more in a direction has its arrow, clear of the thumb");
  }
  waytator_video_timeline_scroll_lanes(timeline, 5 * 22);
  waytator_video_timeline_get_lanes_bar(timeline, &track, &thumb);
  waytator_video_timeline_press(timeline, x, track.origin.y + 3, 0, FALSE);
  waytator_video_timeline_release(timeline, x, track.origin.y + 3);
  demo_expect(demo, timeline->scrolled == 4 * 22, "pressing an arrow goes up a lane");
  waytator_video_timeline_press(timeline, x, track.origin.y + track.size.height - 3, 0, FALSE);
  waytator_video_timeline_release(timeline, x, track.origin.y + track.size.height - 3);
  demo_expect(demo, timeline->scrolled == 5 * 22, "or down one");

  //dragged from end to end, and past it, and pressed beside the thumb
  waytator_video_timeline_scroll_lanes(timeline, 0);
  waytator_video_timeline_get_lanes_bar(timeline, &track, &thumb);
  waytator_video_timeline_press(timeline, x, thumb.origin.y + 3, 0, FALSE);
  demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_LANES_BAR && timeline->scrolled == 0,
              "pressing the thumb holds it where it is");
  waytator_video_timeline_motion(timeline, x - 300, thumb.origin.y + 3 + (track.size.height - thumb.size.height) / 2);
  demo_expect(demo, fabs(timeline->scrolled - 17 * 22 / 2.0) < 0.01, "half way down the track is half way down the lanes");
  waytator_video_timeline_motion(timeline, x, thumb.origin.y + 300);
  demo_expect(demo, timeline->scrolled == 17 * 22, "and it stops at the end");
  waytator_video_timeline_release(timeline, x, thumb.origin.y + 300);
  demo_expect(demo, demo_in_view(demo, ids[19]) && demo_has_selected(demo, 0, 0) && timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE,
              "which is where the last lane is");
  waytator_video_timeline_press(timeline, width - 1, rail->origin.y + 32, 0, FALSE);
  demo_expect(demo, fabs(timeline->scrolled - 17 * 22 / 2.0) < 0.01, "a press beside the thumb brings it there, up to the very edge");
  waytator_video_timeline_motion(timeline, width - 1, rail->origin.y - 100);
  waytator_video_timeline_release(timeline, width - 1, rail->origin.y - 100);
  demo_expect(demo, timeline->scrolled == 0, "and it can be dragged on from there");
  waytator_video_timeline_pointer_motion(NULL, x, rail->origin.y + 30, timeline);
  demo_expect(demo, timeline->hover.kind == WAYTATOR_TIMELINE_HIT_LANES_BAR && timeline->cursor == NULL, "it lights up under the pointer");
  waytator_video_timeline_hit(timeline, width - WAYTATOR_TIMELINE_LANES_BAR_ZONE - 3, rail->origin.y + 30, TRUE, &hit);
  demo_expect(demo, hit.kind == WAYTATOR_TIMELINE_HIT_LANES_BAR, "a finger gets hold of it from a little way off");

  //the ring around a chip has its room at either end of the rail
  waytator_video_timeline_set_selected_objects(timeline, (guint[]) { ids[0], ids[2] }, 2);
  {
    g_autofree guchar *pixels = demo_picture(demo, &stride);

    demo_expect(demo, demo_is_accent(demo, pixels, stride, demo_x(demo, 30), rail->origin.y - 1)
                      && demo_is_accent(demo, pixels, stride, demo_x(demo, 30), demo_chip(demo, ids[2]).origin.y),
                "the ring of what is selected is whole on the first lane and on the last");
  }
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);

  //nothing is under it: not the end of the video, with the handle of a chip that lasts to there, nor a chip zoomed in on
  {
    const gint64 duration = waytator_video_timeline_duration(timeline);
    const guint last = demo_add_object(timeline->edit, WAYTATOR_TOOL_LINE, 90, duration / 1e6, 0x00ff00ff, NULL);
    const double end = demo_x(demo, duration / 1e6);
    g_autofree guchar *pixels = NULL;
    double least = 1;

    demo_expect(demo, end < waytator_video_timeline_chips_end(timeline) - 2, "the video ends before the bar");
    waytator_video_timeline_set_selected_objects(timeline, &last, 1);
    waytator_video_timeline_hit(timeline, end + 2, demo_chip(demo, last).origin.y + 10, FALSE, &hit);
    demo_expect(demo, hit.kind == WAYTATOR_TIMELINE_HIT_CHIP_END && hit.object == last, "and what lasts to there is held by its end");
    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);

    waytator_video_timeline_set_playhead(timeline, S(30));
    for (int i = 0; i < 6; i++)
      waytator_video_timeline_zoom_in(timeline);
    waytator_video_timeline_set_playhead(timeline, S(60));
    pixels = demo_picture(demo, &stride);
    waytator_video_timeline_get_lanes_bar(timeline, &track, &thumb);
    for (double at = waytator_video_timeline_chips_end(timeline); at < width; at++)
      least = MIN(least, 1 - fabs(demo_redness(pixels, stride, at, rail->origin.y + 30)));
    demo_expect(demo, demo_redness(pixels, stride, waytator_video_timeline_chips_end(timeline) - 1, rail->origin.y + 30) > 0.05
                      && least > 0.97,
                "a chip that goes on past the view stops at the bar");
    waytator_video_timeline_zoom_fit(timeline);
  }

  //in short windows
  waytator_video_timeline_set_annotating(timeline, TRUE);
  demo_expect(demo, demo_rail_height_at(demo, 110) == 42 && waytator_video_timeline_farthest(timeline) == 18 * 22
                    && demo_chip(demo, ids[0]).size.height == 20,
              "a short timeline shows two lanes, as high as ever, and scrolls to the others");
  waytator_video_timeline_set_annotating(timeline, FALSE);
  demo_expect(demo, demo_rail_height_at(demo, 110) == 20 && waytator_video_timeline_farthest(timeline) == 19 * 22, "or one");
  waytator_video_timeline_scroll_lanes(timeline, 1000);
  waytator_video_timeline_get_lanes_bar(timeline, &track, &thumb);
  demo_expect(demo, demo_in_view(demo, ids[19]) && thumb.origin.y >= track.origin.y + 7 && thumb.size.height >= 8, "with room for its thumb to go");
  waytator_video_timeline_scroll_lanes(timeline, 0);
  demo_expect(demo, demo_reaches_all(demo), "every chip can be pressed there too");
  waytator_video_timeline_scroll_lanes(timeline, 1000);
  demo_expect(demo, demo_rail_height(demo) == 64 && timeline->scrolled == 17 * 22, "a higher one again shows nothing after the last");
  waytator_video_timeline_pointer_leave(NULL, timeline);
  demo_undo_all(demo);
}

//whether the view is so many pixels later than it was
static gboolean
demo_went(Demo   *demo,
          double  offset,
          double  pixels)
{
  return fabs((demo->timeline->offset - offset) / demo->timeline->scale - pixels) < 0.01;
}

static void
demo_check_wheel_and_finger(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  const graphene_rect_t *rail = &timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double over_chips = demo_rail_y(demo, WAYTATOR_TIMELINE_RAIL_OBJECTS);
  guint ids[10];
  double offset;
  double x;

  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, S(30));
  waytator_video_timeline_zoom_in(timeline);
  waytator_video_timeline_zoom_in(timeline);
  x = demo_x(demo, 30);
  offset = timeline->offset;

  //with everything in view the wheel goes through time there too
  demo_add_at_once(demo, 3, 0xe00000ff, ids);
  waytator_video_timeline_pointer_motion(NULL, x, over_chips, timeline);
  waytator_video_timeline_scroll_by(timeline, 0, 1, TRUE, 0);
  demo_expect(demo, demo_went(demo, offset, 48) && timeline->scrolled == 0,
              "over lanes that all fit the wheel scrolls through time");
  waytator_video_timeline_set_view(timeline, offset, timeline->scale);
  demo_undo_all(demo);

  demo_add_at_once(demo, 10, 0xe00000ff, ids);
  waytator_video_timeline_pointer_motion(NULL, x, over_chips, timeline);
  demo_expect(demo, timeline->hover.object == ids[1], "the pointer is on the second chip");
  waytator_video_timeline_scroll_by(timeline, 0, 1, TRUE, 0);
  demo_expect(demo, timeline->scrolled == 22 && timeline->offset == offset, "with more than that it scrolls them, a lane a turn");
  demo_expect(demo, timeline->hover.object == ids[2], "which brings another chip under the pointer");
  waytator_video_timeline_scroll_by(timeline, 0, 0.25, TRUE, 0);
  demo_expect(demo, timeline->scrolled == 27.5, "a quarter of a turn goes a quarter of that");
  for (int i = 0; i < 10; i++)
    waytator_video_timeline_scroll_by(timeline, 0, 0.3, FALSE, 0);
  demo_expect(demo, fabs(timeline->scrolled - 30.5) < 0.001 && timeline->offset == offset,
              "a touchpad scrolls by the pixel, and small motions add up");
  waytator_video_timeline_scroll_by(timeline, 2, 5, FALSE, 0);
  demo_expect(demo, fabs(timeline->scrolled - 35.5) < 0.001 && timeline->offset == offset, "without drifting through time on the way");
  waytator_video_timeline_scroll_by(timeline, 5, 2, FALSE, 0);
  demo_expect(demo, fabs(timeline->scrolled - 35.5) < 0.001 && timeline->offset > offset, "sideways it goes through time");
  waytator_video_timeline_set_view(timeline, offset, timeline->scale);
  waytator_video_timeline_scroll_by(timeline, 1, 0, TRUE, 0);
  demo_expect(demo, demo_went(demo, offset, 48), "so does a wheel that turns sideways");
  waytator_video_timeline_set_view(timeline, offset, timeline->scale);
  waytator_video_timeline_scroll_by(timeline, 0, 1, TRUE, GDK_SHIFT_MASK);
  demo_expect(demo, demo_went(demo, offset, 48) && fabs(timeline->scrolled - 35.5) < 0.001, "and one with Shift held");
  waytator_video_timeline_set_view(timeline, offset, timeline->scale);
  waytator_video_timeline_scroll_by(timeline, 0, 100, TRUE, 0);
  demo_expect(demo, timeline->scrolled == 7 * 22 && timeline->offset == offset, "it stops at the last lane, and time stands still there too");
  waytator_video_timeline_scroll_by(timeline, 0, -100, TRUE, 0);
  demo_expect(demo, timeline->scrolled == 0, "and at the first");
  {
    const double scale = timeline->scale;

    waytator_video_timeline_scroll_by(timeline, 0, -1, TRUE, GDK_CONTROL_MASK);
    demo_expect(demo, timeline->scale < scale && timeline->scrolled == 0, "with Ctrl held it zooms, as everywhere");
    waytator_video_timeline_set_view(timeline, offset, scale);
  }
  waytator_video_timeline_pointer_motion(NULL, x, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), timeline);
  waytator_video_timeline_scroll_by(timeline, 0, 1, TRUE, 0);
  demo_expect(demo, demo_went(demo, offset, 48) && timeline->scrolled == 0, "over the pictures the wheel goes through time");
  waytator_video_timeline_set_view(timeline, offset, timeline->scale);
  waytator_video_timeline_pointer_leave(NULL, timeline);

  //a finger, wherever on the lanes it comes down: on a chip, on its end and beside it
  {
    const graphene_rect_t chip = demo_chip(demo, ids[1]);
    const double places[] = { chip.origin.x + chip.size.width / 2, chip.origin.x + chip.size.width - 3, demo_x(demo, 45) };
    const double y = chip.origin.y + 10;
    gboolean scrolls = TRUE;
    gboolean pans = TRUE;

    for (guint i = 0; i < G_N_ELEMENTS(places); i++) {
      waytator_video_timeline_press(timeline, places[i], y, 0, TRUE);
      waytator_video_timeline_motion(timeline, places[i] + 1, y - 4);
      waytator_video_timeline_motion(timeline, places[i] + 3, y - 30);
      scrolls &= timeline->scrolled == 30 && timeline->offset == offset;
      waytator_video_timeline_motion(timeline, places[i] - 40, y - 20);
      demo_wait(WAYTATOR_TIMELINE_TOUCH_HOLD + 50);
      waytator_video_timeline_release(timeline, places[i] - 40, y - 20);
      scrolls &= timeline->scrolled == 20 && timeline->offset == offset && demo_has_selected(demo, 0, 0)
              && demo_is_at(demo, ids[1], 20, 40);
      waytator_video_timeline_scroll_lanes(timeline, 0);
    }
    demo_expect(demo, scrolls, "a finger that moves up scrolls the lanes along with it, and does nothing else");
    for (guint i = 0; i < G_N_ELEMENTS(places); i += 2) {
      waytator_video_timeline_press(timeline, places[i], y, 0, TRUE);
      waytator_video_timeline_motion(timeline, places[i] - 30, y - 6);
      waytator_video_timeline_motion(timeline, places[i] - 60, y - 30);
      waytator_video_timeline_release(timeline, places[i] - 60, y - 30);
      pans &= timeline->scrolled == 0 && demo_went(demo, offset, 60);
      waytator_video_timeline_set_view(timeline, offset, timeline->scale);
    }
    demo_expect(demo, pans, "one that moves sideways goes through time");
    waytator_video_timeline_press(timeline, places[0], y, 0, TRUE);
    demo_wait(WAYTATOR_TIMELINE_TOUCH_HOLD + 100);
    waytator_video_timeline_motion(timeline, places[0], y - 30);
    demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE && timeline->scrolled == 0,
                "one that has picked a chip up keeps hold of it");
    waytator_video_timeline_escape(timeline);
    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
    waytator_video_timeline_press(timeline, places[1], y, 0, TRUE);
    waytator_video_timeline_motion(timeline, places[1] + 30, y - 4);
    waytator_video_timeline_release(timeline, places[1] + 30, y - 4);
    demo_expect(demo, demo_get_object(demo, ids[1]).end > S(40) && timeline->scrolled == 0, "and one that pulls at an end does that");
    waytator_video_edit_undo(demo->edit);
  }
  demo_undo_all(demo);

  //with nothing to scroll to, up and down is as good as sideways
  demo_add_at_once(demo, 2, 0xe00000ff, ids);
  waytator_video_timeline_press(timeline, x, rail->origin.y + 10, 0, TRUE);
  waytator_video_timeline_motion(timeline, x - 5, rail->origin.y - 20);
  demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_PAN, "without more lanes a finger only goes through time");
  waytator_video_timeline_release(timeline, x - 5, rail->origin.y - 20);
  demo_undo_all(demo);
}

static void
demo_select_last(WaytatorVideoEdit *edit,
                 gpointer           data)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);
  const GArray *objects = waytator_video_state_get_objects(state);

  if (objects->len > 12)
    waytator_video_timeline_set_selected_objects(data, &waytator_video_objects_get(objects, objects->len - 1)->id, 1);
}

//what is scrolled to by itself, and what isn't
static void
demo_check_in_view(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  WaytatorVideoEdit *edit = demo->edit;
  guint ids[12];
  guint id;
  double y;

  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, S(30));
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  demo_add_at_once(demo, 12, 0xe00000ff, ids);

  waytator_video_timeline_set_selected_objects(timeline, &ids[8], 1);
  demo_expect(demo, demo_in_view(demo, ids[8]) && timeline->scrolled == 6 * 22, "what is selected is scrolled to, no farther than it takes");
  waytator_video_timeline_set_selected_objects(timeline, &ids[7], 1);
  demo_expect(demo, timeline->scrolled == 6 * 22, "what is in view already isn't");
  waytator_video_timeline_set_selected_objects(timeline, &ids[2], 1);
  demo_expect(demo, demo_in_view(demo, ids[2]) && timeline->scrolled == 2 * 22, "also up");
  waytator_video_timeline_scroll_lanes(timeline, 0);
  waytator_video_timeline_set_selected_objects(timeline, &ids[2], 1);
  waytator_video_timeline_scroll_lanes(timeline, 9 * 22);
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  demo_expect(demo, timeline->scrolled == 9 * 22, "letting go of it stays where it is");
  waytator_video_timeline_set_selected_objects(timeline, &ids[11], 1);
  waytator_video_timeline_scroll_lanes(timeline, 0);
  waytator_video_timeline_show_selected_objects(timeline);
  demo_expect(demo, demo_in_view(demo, ids[11]), "and it is scrolled back to when it is pressed on the video again");

  //picked in a short window, which then has less room for the rail
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  demo_rail_height(demo);
  waytator_video_timeline_scroll_lanes(timeline, 0);
  waytator_video_timeline_set_selected_objects(timeline, &ids[4], 1);
  waytator_video_timeline_set_annotating(timeline, TRUE);
  demo_expect(demo, demo_rail_height_at(demo, 110) == 42 && demo_in_view(demo, ids[4]),
              "what was picked stays in view when the rail gets lower");
  demo_rail_height(demo);
  waytator_video_timeline_scroll_lanes(timeline, 0);
  demo_expect(demo, demo_rail_height_at(demo, 110) == 42 && timeline->scrolled == 0, "but isn't brought back when it was scrolled away from");
  waytator_video_timeline_set_annotating(timeline, FALSE);
  demo_rail_height(demo);

  //drawn, or a copy: selected right after it was added
  waytator_video_timeline_scroll_lanes(timeline, 6 * 22);
  id = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 30, 33, 0xe00000ff, NULL);
  demo_expect(demo, timeline->scrolled == 6 * 22, "something new alone doesn't move the lanes");
  waytator_video_timeline_set_selected_objects(timeline, &id, 1);
  demo_expect(demo, waytator_video_lanes_find(timeline->lanes, id)->lane == 0 && demo_in_view(demo, id), "but what was just drawn is in view");
  {
    guint copy;

    waytator_video_timeline_scroll_lanes(timeline, 6 * 22);
    waytator_video_edit_duplicate_objects(edit, &id, 1, &copy);
    waytator_video_timeline_set_selected_objects(timeline, &copy, 1);
    demo_expect(demo, demo_in_view(demo, copy) && timeline->scrolled == 0, "and so is a copy");
    waytator_video_edit_undo(edit);
  }

  //undo and edits leave them where they are, as long as there is something there
  waytator_video_timeline_scroll_lanes(timeline, 50);
  waytator_video_edit_undo(edit);
  waytator_video_edit_split(edit, S(5));
  waytator_video_edit_remove(edit, 0, S(2));
  waytator_video_edit_undo(edit);
  waytator_video_edit_undo(edit);
  demo_expect(demo, timeline->scrolled == 50 && timeline->lanes->n_lanes == 12, "edits and undoing them leave the lanes where they are");
  waytator_video_timeline_scroll_lanes(timeline, 1000);
  waytator_video_edit_remove_objects(edit, &ids[6], 6);
  demo_expect(demo, timeline->scrolled == 3 * 22 && demo_in_view(demo, ids[5]), "when some go away there is nothing empty after the last");
  waytator_video_edit_undo(edit);
  demo_expect(demo, timeline->scrolled == 3 * 22, "and it stays there when they come back");

  //during a drag they hold still, however much goes on
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  waytator_video_timeline_scroll_lanes(timeline, 5 * 22 + 8);
  y = demo_chip(demo, ids[5]).origin.y + 15;
  waytator_video_timeline_pointer_motion(NULL, demo_x(demo, 30), y, timeline);
  demo_drag(demo, demo_x(demo, 30), y, demo_x(demo, 75), 0, FALSE);
  demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE && demo_has_selected(demo, 1, ids[5])
                    && timeline->scrolled == 5 * 22 + 8,
              "a chip that is cut off by the end of the rail can be dragged without the lanes moving");
  waytator_video_timeline_scroll_by(timeline, 0, 1, TRUE, 0);
  demo_expect(demo, timeline->scrolled == 5 * 22 + 8, "not for the wheel either");
  waytator_video_timeline_release(timeline, demo_x(demo, 75), y);
  demo_expect(demo, waytator_video_lanes_find(timeline->lanes, ids[5])->lane == 5 && demo_in_view(demo, ids[5]),
              "let go of, it is in view on the lane it was on, wherever else there is room");
  demo_drag_chip(demo, ids[5], 0.5, -45, 0, TRUE);
  demo_expect(demo, waytator_video_lanes_find(timeline->lanes, ids[5])->lane == 5 && demo_in_view(demo, ids[5]),
              "also when it was selected before");
  waytator_video_edit_undo(edit);
  waytator_video_edit_undo(edit);
  waytator_video_timeline_scroll_lanes(timeline, 1000);
  demo_drag(demo, demo_x(demo, 60), timeline->ruler.origin.y + 5, demo_x(demo, 62), 0, FALSE);
  waytator_video_timeline_set_selected_objects(timeline, &ids[0], 1);
  waytator_video_edit_remove_objects(edit, &ids[4], 8);
  demo_expect(demo, timeline->scrolled == 9 * 22, "what is selected or gone meanwhile waits for the end of any other drag too");
  waytator_video_timeline_release(timeline, demo_x(demo, 62), timeline->ruler.origin.y + 5);
  demo_expect(demo, timeline->scrolled == 0 && demo_in_view(demo, ids[0]), "and then has its way");
  waytator_video_edit_undo(edit);

  //clicked where it is cut off
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  waytator_video_timeline_scroll_lanes(timeline, 12);
  demo_drag(demo, demo_x(demo, 30), demo_lane_y(demo, 3) - 5, demo_x(demo, 30), 0, TRUE);
  demo_expect(demo, demo_has_selected(demo, 1, ids[3]) && timeline->scrolled == 22, "a chip that is cut off comes in whole with a click");
  waytator_video_timeline_scroll_lanes(timeline, 12);
  timeline->clicked_object = 0;
  demo_drag(demo, demo_x(demo, 30), demo_lane_y(demo, 3) - 5, demo_x(demo, 30), 0, TRUE);
  demo_expect(demo, timeline->scrolled == 22, "also when it was selected already");
  waytator_video_timeline_set_selected_objects(timeline, (guint[]) { ids[0], ids[3] }, 2);
  waytator_video_timeline_scroll_lanes(timeline, 22);
  timeline->clicked_object = 0;
  demo_drag(demo, demo_x(demo, 30), demo_lane_y(demo, 3), demo_x(demo, 30), GDK_CONTROL_MASK, TRUE);
  demo_expect(demo, demo_has_selected(demo, 1, ids[0]) && timeline->scrolled == 22, "taking one out of the selection doesn't move them to the rest");
  waytator_video_timeline_scroll_lanes(timeline, 100);
  waytator_video_timeline_select_all_objects(timeline);
  demo_expect(demo, timeline->scrolled == 100, "nor does selecting everything, some of which is in view");

  //another video, whose rail has more lanes too, and one selected by someone who hears of it before the timeline does
  {
    g_autoptr(WaytatorVideoEdit) other = demo_make_edit();

    g_signal_connect(other, "changed", G_CALLBACK(demo_select_last), timeline);
    for (guint i = 0; i < 12; i++)
      demo_add_object(other, WAYTATOR_TOOL_ARROW, 20, 40, 0xe00000ff, NULL);
    waytator_video_timeline_set_edit(timeline, other);
    demo_expect(demo, timeline->scrolled == 0 && timeline->lanes->n_lanes == 12, "another video starts at the first lane");
    id = demo_add_object(other, WAYTATOR_TOOL_ARROW, 20, 40, 0xe00000ff, NULL);
    demo_expect(demo, demo_has_selected(demo, 1, id) && demo_in_view(demo, id), "what is selected as it is added is in view as well");
  }

  //selected before the rail has the height to scroll
  {
    g_autoptr(WaytatorVideoEdit) other = demo_make_edit();

    waytator_video_timeline_set_edit(timeline, other);
    demo_rail_height(demo);
    for (guint i = 12; i-- > 0;)
      ids[i] = demo_add_object(other, WAYTATOR_TOOL_ARROW, 20, 40, 0xe00000ff, NULL);
    waytator_video_timeline_set_selected_objects(timeline, &ids[9], 1);
    demo_expect(demo, demo_rail_height(demo) == 64 && demo_in_view(demo, ids[9]) && timeline->scrolled == 7 * 22,
                "what is selected while the rail is still low is in view once it has its height");
    waytator_video_timeline_set_edit(timeline, edit);
  }
  demo_undo_all(demo);
}

//what the rail says of where a chip comes down: the lane that is lit, or n and a half for a line under the one before, or
//less than -1 for neither
static double
demo_shown_landing(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  const graphene_rect_t *rail = &timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  //nothing lies there in these checks
  const double x = demo_x(demo, 100);
  g_autofree guchar *pixels = NULL;
  double found = -2;
  int stride;

  pixels = demo_picture(demo, &stride);
  for (int y = (int) rail->origin.y - 1; y <= rail->origin.y + rail->size.height; y++) {
    const guchar *pixel = pixels + y * stride + (int) x * 4;
    const double row = (y - rail->origin.y + timeline->scrolled) / WAYTATOR_VIDEO_LANE_STEP;

    if (demo_is_accent(demo, pixels, stride, x, y))
      return round(row) - 0.5;
    //the rail is gray, and the light has the hue of the accent: blue, or orange on Ubuntu
    if (found < -1 && MAX(pixel[0], MAX(pixel[1], pixel[2])) > MIN(pixel[0], MIN(pixel[1], pixel[2])) + 15)
      found = floor(row + 0.05);
  }
  return found;
}

static guint
demo_lane(Demo  *demo,
          guint  id)
{
  return waytator_video_lanes_find(demo->timeline->lanes, id)->lane;
}

//chips dragged up and down
static void
demo_check_rows(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  WaytatorVideoEdit *edit = demo->edit;
  const graphene_rect_t *rail = &timeline->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  guint ids[12];
  guint low;
  guint middle;
  guint beside;
  guint top;
  graphene_rect_t others[3];
  GskRenderNode *content;

  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, 0);
  waytator_video_timeline_pointer_leave(NULL, timeline);
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  low = demo_add_object(edit, WAYTATOR_TOOL_LINE, 10, 40, 0xe00000ff, NULL);
  middle = demo_add_object(edit, WAYTATOR_TOOL_LINE, 15, 30, 0xe00000ff, NULL);
  beside = demo_add_object(edit, WAYTATOR_TOOL_LINE, 50, 60, 0xe00000ff, NULL);
  top = demo_add_object(edit, WAYTATOR_TOOL_LINE, 16, 24, 0xe00000ff, NULL);
  demo_rail_height(demo);
  demo_draw(demo);
  demo_expect(demo, demo_lane(demo, top) == 0 && demo_lane(demo, middle) == 1 && demo_lane(demo, beside) == 1 && demo_lane(demo, low) == 2,
              "what is new comes on the top lane, or on a new one above that");

  //sideways by a hand that isn't steady
  demo_carry_chip(demo, top, 13, 0.5, FALSE);
  demo_expect(demo, demo_shown_landing(demo) == 0, "a chip that goes sideways stays on its lane, which is lit");
  waytator_video_timeline_release(timeline, timeline->drag.x, timeline->drag.y);
  demo_expect(demo, demo_lane(demo, top) == 0, "also when it drifts by up to half of one");
  waytator_video_edit_undo(edit);

  //down to a free lane. the others hold still, and so does what else is drawn
  demo_draw(demo);
  others[0] = demo_chip(demo, low);
  others[1] = demo_chip(demo, middle);
  others[2] = demo_chip(demo, beside);
  content = gsk_render_node_ref(timeline->content);
  demo->seeks = 0;
  demo->edit_changes = 0;
  demo_carry_chip(demo, top, 60, 1, FALSE);
  {
    const graphene_rect_t held = demo_chip(demo, top);

    demo_draw(demo);
    demo_expect(demo, demo_shown_landing(demo) == 1, "dragged down to one that is free it lights up that");
    demo_expect(demo, fabs(held.origin.y - rail->origin.y - 22) <= 1, "with the chip under the pointer");
    demo_expect(demo, demo_chip(demo, low).origin.y == others[0].origin.y
                      && demo_chip(demo, middle).origin.y == others[1].origin.y && demo_chip(demo, beside).origin.y == others[2].origin.y,
                "while the others stay where they are");
    demo_expect(demo, demo->edit_changes > 0 && demo->seeks == 0 && timeline->content == content && demo_get_object(demo, top).row == 0
                      && demo_get_object(demo, low).row == 1,
                "in the edit it is there already, and the playhead and the footage are left alone");
    waytator_video_timeline_release(timeline, timeline->drag.x, timeline->drag.y);
    demo_expect(demo, demo_lane(demo, top) == 0 && demo_lane(demo, middle) == 0 && timeline->lanes->n_lanes == 2,
                "let go of, the lane it has left closes up");
  }
  gsk_render_node_unref(content);
  waytator_video_edit_undo(edit);
  demo_expect(demo, demo_lane(demo, top) == 0 && demo_lane(demo, middle) == 1 && demo_is_at(demo, top, 16, 24), "and one undo has it back");

  //over a lane that is taken, and between two
  {
    static const struct { double down; double seconds; double shown; const char *what; } places[] = {
      { 0.8, 0, 0, "above one that is taken is where it was, when that was its own" },
      { 1.2, 0, 1.5, "beneath it a line opens a new one" },
      { 1.8, 0, 1.5, "which is the same as above the next" },
      { 2.2, 0, 2.5, "a line beneath the last" },
      { 9, 60, 2.5, "however far beneath it, and where there is room on it" },
      { 1.5, 60, 1.5, "between two that both have room" },
      { 2, 60, 2, "and on the last one, which is lit" },
    };

    for (guint i = 0; i < G_N_ELEMENTS(places); i++) {
      demo_carry_chip(demo, top, places[i].seconds, places[i].down, FALSE);
      demo_expect(demo, fabs(demo_shown_landing(demo) - places[i].shown) < 0.01, places[i].what);
      waytator_video_timeline_release(timeline, timeline->drag.x, timeline->drag.y);
      if (places[i].shown == floor(places[i].shown))
        demo_expect(demo, places[i].shown == 0 ? demo_lane(demo, top) == 0
                                               : demo_get_object(demo, top).row == demo_get_object(demo, low).row, "and there it is");
      else
        demo_expect(demo, demo_lane(demo, top) == places[i].shown - 0.5
                          && demo_lane(demo, low) == (places[i].shown > 2 ? 1 : 2), "and there it goes");
      //the first one came down where it began, which is no step
      if (places[i].shown != 0)
        waytator_video_edit_undo(edit);
      demo_expect(demo, demo_lane(demo, top) == 0 && demo_lane(demo, low) == 2 && demo_is_at(demo, top, 16, 24), "one step to undo");
    }
    demo_carry_chip(demo, low, 0, -3, FALSE);
    demo_expect(demo, demo_shown_landing(demo) == -0.5 && demo_chip(demo, low).origin.y >= rail->origin.y - 5,
                "above the first there is a line as well, with the chip still in sight");
    waytator_video_timeline_release(timeline, timeline->drag.x, timeline->drag.y);
    demo_expect(demo, demo_lane(demo, low) == 0 && demo_lane(demo, top) == 1 && demo_lane(demo, middle) == 2, "and it is in front of them all");
    waytator_video_edit_undo(edit);
    demo_carry_chip(demo, middle, 32, 0, FALSE);
    demo_expect(demo, demo_shown_landing(demo) == 1.5, "sideways over another one it goes beneath that");
    waytator_video_timeline_escape(timeline);
  }

  //several
  waytator_video_timeline_set_selected_objects(timeline, (guint[]) { top, middle }, 2);
  demo_carry_chip(demo, top, 0, 1, FALSE);
  demo_expect(demo, demo_chip(demo, middle).origin.y - demo_chip(demo, top).origin.y == 22, "two that are dragged stay as far apart");
  waytator_video_timeline_release(timeline, timeline->drag.x, timeline->drag.y);
  demo_expect(demo, demo_get_object(demo, beside).row == 0 && demo_get_object(demo, top).row == 0
                    && demo_get_object(demo, low).row == 1 && demo_get_object(demo, middle).row == 2,
              "and each finds its place a lane further down");
  waytator_video_edit_undo(edit);
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);

  //one made longer until it runs into another, and back
  {
    const double from = demo_x(demo, 30) - 4;
    const double y = demo_lane_y(demo, 1);

    waytator_video_timeline_press(timeline, from, y, 0, FALSE);
    waytator_video_timeline_motion(timeline, from + S(25) / timeline->scale, y);
    demo_expect(demo, demo_shown_landing(demo) == 2.5 && demo_chip(demo, middle).origin.y == others[1].origin.y,
                "a chip pulled over the next one on its lane shows that it goes to a new one beneath");
    waytator_video_timeline_motion(timeline, from + S(15) / timeline->scale, y);
    demo_expect(demo, demo_shown_landing(demo) < -1 && demo_get_object(demo, middle).row == 1, "and back from there that it stays");
    waytator_video_timeline_motion(timeline, from + S(25) / timeline->scale, y);
    waytator_video_timeline_release(timeline, from + S(25) / timeline->scale, y);
    demo_expect(demo, demo_lane(demo, middle) == 3 && demo_lane(demo, beside) == 1 && demo_lane(demo, low) == 2 && demo_in_view(demo, middle),
                "let go of, that is where it is");
    waytator_video_edit_undo(edit);
  }
  demo_undo_all(demo);

  //scrolled. ten that are at the same time, the first on the top lane
  demo_add_at_once(demo, 10, 0xe00000ff, ids);
  //the top one of them for something to redo
  waytator_video_edit_undo(edit);
  waytator_video_timeline_scroll_lanes(timeline, 22);
  demo_carry_chip(demo, ids[2], 5, -0.2, FALSE);
  demo_expect(demo, timeline->drag.y < rail->origin.y + 8 && timeline->autoscroll_tick == 0,
              "a chip that hasn't left its lane scrolls nothing");
  waytator_video_timeline_escape(timeline);
  waytator_video_timeline_scroll_lanes(timeline, 0);
  demo_carry_chip(demo, ids[2], 40, 1.7, FALSE);
  demo_expect(demo, timeline->autoscroll_tick != 0, "one that is held at the lower edge scrolls the lanes");
  waytator_video_timeline_autoscroll(GTK_WIDGET(timeline), NULL, NULL);
  demo_expect(demo, timeline->scrolled > 0 && timeline->scrolled <= 4, "not too fast to follow");
  for (int i = 0; i < 200; i++)
    waytator_video_timeline_autoscroll(GTK_WIDGET(timeline), NULL, NULL);
  demo_expect(demo, timeline->scrolled == 6 * 22 && timeline->autoscroll_tick == 0, "down to the last");
  demo_expect(demo, demo_shown_landing(demo) == 8.5, "beneath which it can be put");
  waytator_video_timeline_escape(timeline);
  demo_expect(demo, timeline->scrolled == 0 && demo_lane(demo, ids[2]) == 1 && demo_is_at(demo, ids[2], 20, 40)
                    && waytator_video_edit_can_redo(edit),
              "Escape puts everything back, the lanes that are in view and what could be redone too");

  //let go of in the middle, where only what is above has changed
  waytator_video_timeline_scroll_lanes(timeline, 4 * 22);
  {
    const double before = demo_chip(demo, ids[8]).origin.y;

    demo_carry_chip(demo, ids[5], 40, 1, TRUE);
    demo_expect(demo, demo_lane(demo, ids[5]) == 4 && demo_lane(demo, ids[6]) == 4 && demo_lane(demo, ids[8]) == 6
                      && demo_chip(demo, ids[8]).origin.y == before && demo_in_view(demo, ids[5]),
                "a lane that closes above those in view doesn't move them");
    waytator_video_edit_undo(edit);
    waytator_video_timeline_scroll_lanes(timeline, 1000);
    others[0] = demo_chip(demo, ids[8]);
    demo_carry_chip(demo, ids[7], 40, 1, TRUE);
    demo_expect(demo, demo_chip(demo, ids[8]).origin.y == others[0].origin.y && demo_lane(demo, ids[7]) == demo_lane(demo, ids[8]),
                "also when they are scrolled as far as they go");
    waytator_video_edit_undo(edit);
    waytator_video_timeline_scroll_lanes(timeline, 4 * 22);
    demo_carry_chip(demo, ids[6], 0, -1.6, FALSE);
    demo_expect(demo, demo_shown_landing(demo) == 3.5, "nor does one that opens");
    waytator_video_timeline_escape(timeline);
  }

  //by touch, once it is held
  {
    const graphene_rect_t chip = demo_chip(demo, ids[5]);
    const double x = chip.origin.x + chip.size.width / 2;
    const double y = chip.origin.y + 10;

    waytator_video_timeline_press(timeline, x, y, 0, TRUE);
    demo_wait(WAYTATOR_TIMELINE_TOUCH_HOLD + 100);
    waytator_video_timeline_motion(timeline, x + S(40) / timeline->scale, y + 22);
    demo_expect(demo, demo_shown_landing(demo) == 5, "a finger takes a chip to another lane too");
    waytator_video_timeline_release(timeline, x + S(40) / timeline->scale, y + 22);
    demo_expect(demo, demo_lane(demo, ids[5]) == demo_lane(demo, ids[6]), "and leaves it there");
    waytator_video_edit_undo(edit);
  }
  demo_undo_all(demo);
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
}

static void
demo_check_objects(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  WaytatorVideoEdit *edit = demo->edit;
  GskRenderNode *content;
  GskRenderNode *chips;
  guint peak_calls;
  guint requests;
  guint arrow;
  guint text;
  guint word[3];
  guint count;

  {
    const guint id = demo_add_object(demo->edit, WAYTATOR_TOOL_KEYS, 10, 12, 0xffffffff, "Super+T: Open terminal");
    const guint plain = demo_add_object(demo->edit, WAYTATOR_TOOL_KEYS, 13, 15, 0xffffffff, "Super+Q");
    g_autoptr(PangoLayout) layout = gtk_widget_create_pango_layout(GTK_WIDGET(demo->timeline), NULL);

    waytator_video_timeline_set_label(layout, waytator_video_lanes_find(demo->timeline->lanes, id));
    demo_expect(demo, g_strcmp0(pango_layout_get_text(layout), "Open terminal, Super+T") == 0,
                "a shortcut says what it does first, since many begin with the same key");
    waytator_video_timeline_set_label(layout, waytator_video_lanes_find(demo->timeline->lanes, plain));
    demo_expect(demo, g_strcmp0(pango_layout_get_text(layout), "Super+Q") == 0, "and one without a label what it is");
    demo_undo_all(demo);
  }

  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, S(60));
  waytator_video_timeline_set_selection(timeline, 0, 0, WAYTATOR_VIDEO_RAIL_VIDEO);

  //the rail makes room for what is about to be drawn, and the sound isn't read again for that
  demo_expect(demo, demo_rail_height(demo) == 18, "a video without objects has a low rail for them");
  demo_draw(demo);
  peak_calls = demo->peak_calls;
  waytator_video_timeline_set_annotating(timeline, TRUE);
  demo_expect(demo, demo_rail_height(demo) == 64, "annotating makes the rail higher");
  demo_draw(demo);
  demo_expect(demo, demo->peak_calls == peak_calls, "and doesn't read the sound again");

  //in a window too short for that the rails share what there is, and the other two are drawn where they are now
  waytator_video_timeline_set_annotating(timeline, FALSE);
  demo_rail_height_at(demo, 130);
  demo_wait(500);
  demo_draw(demo);
  requests = demo->requests;
  waytator_video_timeline_set_annotating(timeline, TRUE);
  demo_rail_height_at(demo, 130);
  demo_expect(demo, !timeline->content_valid, "a rail that takes its height from the others has them drawn again");
  demo_wait(2 * WAYTATOR_TIMELINE_THUMBNAIL_DELAY);
  demo_expect(demo, demo->requests > requests, "with thumbnails for how high they are now");

  //the pictures and the sound are lower by some of what the chips get, and more room goes to them alone
  {
    const graphene_rect_t *rails = timeline->rails;
    const graphene_rect_t *video = &rails[WAYTATOR_VIDEO_RAIL_VIDEO];
    const graphene_rect_t *audio = &rails[WAYTATOR_VIDEO_RAIL_AUDIO];
    const graphene_rect_t *objects = &rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
    gboolean fits = TRUE;
    WaytatorTimelineHit hit;

    demo_rail_height(demo);
    demo_expect(demo, demo_natural_height(demo) == 184 && video->size.height == 46 && audio->size.height == 28,
                "the pictures and the sound give some of theirs, so the timeline grows by less");
    demo_rail_height_at(demo, 184 + 70);
    demo_expect(demo, objects->size.height == 64 && video->size.height == 86 && audio->size.height == 58,
                "in a taller one they get all there is more");

    //shorter and shorter while annotating
    demo_rail_height_at(demo, 170);
    demo_expect(demo, objects->size.height == 64 && video->size.height == 46 && audio->size.height == 14,
                "in a shorter one the sound gives way first while annotating");
    demo_rail_height_at(demo, 152);
    demo_expect(demo, objects->size.height == 64 && video->size.height == 46 && audio->size.height == 0
                      && objects->origin.y == video->origin.y + video->size.height + WAYTATOR_TIMELINE_RAIL_GAP,
                "until it is gone, gap and all");
    demo_draw(demo);
    waytator_video_timeline_hit(timeline, demo_x(demo, 50), objects->origin.y - 1, FALSE, &hit);
    demo_expect(demo, hit.rail == WAYTATOR_TIMELINE_RAIL_OBJECTS, "with nothing left of it to press");
    demo_rail_height_at(demo, 110);
    demo_expect(demo, objects->size.height == 42 && video->size.height == 26 && audio->size.height == 0,
                "then the other two give way alike, down to two lanes");
    for (int height = 110; height <= 300; height++) {
      demo_rail_height_at(demo, height);
      fits &= objects->origin.y + objects->size.height + WAYTATOR_TIMELINE_SCROLLBAR_HEIGHT == height
           && video->size.height >= 26 && (audio->size.height == 0 || audio->size.height >= 12)
           && (objects->size.height == 42 || objects->size.height == 64);
    }
    demo_expect(demo, fits, "whatever the height, the rails fill it and the lanes are whole");

    //with its height the same, the sound comes back once nobody annotates
    demo_add_object(edit, WAYTATOR_TOOL_ARROW, 10, 13, 0xe01b24ff, NULL);
    demo_rail_height_at(demo, 130);
    waytator_video_timeline_set_annotating(timeline, FALSE);
    demo_rail_height_at(demo, 130);
    demo_expect(demo, audio->size.height > 12 && video->size.height > audio->size.height,
                "the sound is there again after annotating, however short the timeline");
    fits = TRUE;
    for (int height = 110; height <= 300; height++) {
      demo_rail_height_at(demo, height);
      fits &= objects->origin.y + objects->size.height + WAYTATOR_TIMELINE_SCROLLBAR_HEIGHT == height
           && video->size.height > audio->size.height && audio->size.height > 12
           && ((int) objects->size.height + 2) % 22 == 0 && objects->size.height >= 20;
    }
    demo_expect(demo, fits, "and the lanes are whole then too, one at least");
    waytator_video_edit_undo(edit);
    waytator_video_timeline_set_annotating(timeline, TRUE);
  }
  demo_rail_height(demo);

  //an object changes the chips and nothing else that is drawn. the thumbnails for the new height come first
  demo_wait(500);
  demo_draw(demo);
  peak_calls = demo->peak_calls;
  content = gsk_render_node_ref(timeline->content);
  chips = gsk_render_node_ref(timeline->chips);
  requests = demo->requests;
  arrow = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 10, 13, 0xe01b24ff, NULL);
  waytator_video_timeline_set_annotating(timeline, FALSE);
  demo_expect(demo, demo_rail_height(demo) == 64, "with an object on it the rail stays that high");
  demo_draw(demo);
  demo_wait(2 * WAYTATOR_TIMELINE_THUMBNAIL_DELAY);
  demo_expect(demo, timeline->chips != chips && timeline->content == content && demo->peak_calls == peak_calls
                    && demo->requests == requests,
              "an object leaves the pictures and the sound as they were drawn");
  gsk_render_node_unref(content);
  gsk_render_node_unref(chips);

  //clicking
  demo->clicks = demo->seeks = demo->objects_changes = 0;
  demo_click_chip(demo, arrow, 0);
  demo_expect(demo, demo_has_selected(demo, 1, arrow) && demo->objects_changes == 1 && demo->clicks == 1,
              "clicking a chip selects its object");
  demo_expect(demo, demo->seeks == 1 && !demo->seek_scrubbing && demo->seek_time == S(10),
              "and brings the playhead to where it starts, since it wasn't showing");
  waytator_video_timeline_set_playhead(timeline, S(12));
  demo_click_chip(demo, arrow, 0);
  demo_expect(demo, demo->seeks == 1 && demo->objects_changes == 1 && demo->clicks == 2,
              "clicking it again while it shows moves nothing");

  //footage and objects are never selected together
  waytator_video_timeline_set_playhead(timeline, S(12));
  count = demo->selection_changes;
  demo_drag(demo, demo_x(demo, 50), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 50), 0, TRUE);
  demo_expect(demo, demo_has_selected(demo, 0, 0) && waytator_video_timeline_get_n_ranges(timeline) == 1
                    && demo->objects_changes == 2 && demo->selection_changes == count + 1,
              "selecting footage lets go of the objects");
  demo_click_chip(demo, arrow, 0);
  demo_expect(demo, demo_has_selected(demo, 1, arrow) && waytator_video_timeline_get_n_ranges(timeline) == 0
                    && demo->objects_changes == 3 && demo->selection_changes == count + 2,
              "selecting an object lets go of the footage");
  demo_expect(demo, !demo->both_selected, "each signal comes once both have changed");
  waytator_video_timeline_set_selection(timeline, 0, 0, WAYTATOR_VIDEO_RAIL_VIDEO);
  demo_expect(demo, demo_has_selected(demo, 1, arrow), "selecting no footage leaves the objects selected");
  demo_drag(demo, demo_x(demo, 90), demo_lane_y(demo, 0), demo_x(demo, 90), 0, TRUE);
  demo_expect(demo, demo_has_selected(demo, 0, 0), "clicking beside the chips selects nothing");

  //an object of its own time, and three strokes that belong together
  text = demo_add_object(edit, WAYTATOR_TOOL_TEXT, 30, 38, 0xffffffff, "Hello");
  for (guint i = 0; i < 3; i++)
    word[i] = demo_add_object(edit, WAYTATOR_TOOL_BRUSH, 70, 76, 0x33d17aff, NULL);
  demo_click_chip(demo, arrow, 0);
  demo->seeks = 0;
  demo_click_chip(demo, text, GDK_CONTROL_MASK);
  demo_expect(demo, demo_has_selected(demo, 2, text) && demo_has_selected(demo, 2, arrow) && demo->seeks == 0,
              "ctrl and a click adds an object and leaves the playhead alone");
  demo_click_chip(demo, arrow, GDK_CONTROL_MASK);
  demo_expect(demo, demo_has_selected(demo, 1, text), "ctrl and a click on a selected one takes it out");
  demo_click_chip(demo, word[1], 0);
  demo_expect(demo, demo_has_selected(demo, 3, word[0]) && demo_has_selected(demo, 3, word[2]),
              "strokes at the same time are clicked as one");

  //what is written on a chip
  {
    const WaytatorVideoChip *strokes = waytator_video_lanes_find(timeline->lanes, word[0]);

    demo_expect(demo, demo_says(demo, strokes, "3 strokes", "3 strokes"), "a chip of several strokes says so");
    demo_expect(demo, demo_says(demo, strokes, "3 strok…", "3 strokes"), "cut short where there is less room");
    demo_expect(demo, demo_says(demo, strokes, "3 s", ""), "and never as a number alone");
    demo_expect(demo, demo_says(demo, waytator_video_lanes_find(timeline->lanes, text), "Hello", "Hello"),
                "a text's chip says what it does");
    demo_expect(demo, demo_says(demo, waytator_video_lanes_find(timeline->lanes, arrow), "Hello", ""),
                "an arrow's has nothing but its icon");
  }

  //what its tooltip says
  {
    g_autoptr(GString) hours = g_string_new(NULL);
    g_autofree char *endless = g_strnfill(500, 'e');
    g_autofree char *start = g_strnfill(WAYTATOR_TIMELINE_TOOLTIP_LENGTH, 'e');
    g_autofree char *expected = g_strdup_printf("Text\n%s…\n0:45.00 to 0:45.25", start);
    const guint lines = demo_add_object(edit, WAYTATOR_TOOL_TEXT, 80, 88.5, 0xffffffff, "One\ntwo & <three>");
    const guint tiny = demo_add_object(edit, WAYTATOR_TOOL_TEXT, 45, 45.25, 0xffffffff, endless);
    const graphene_rect_t chip = demo_chip(demo, tiny);
    const double y = chip.origin.y + chip.size.height / 2;
    g_autofree char *near = demo_tooltip(demo, chip.origin.x - 6, y);
    g_autofree char *beside = demo_tooltip(demo, demo_x(demo, 95), y);
    g_autofree char *above = demo_tooltip(demo, chip.origin.x, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_AUDIO));

    demo_expect(demo, gtk_widget_get_has_tooltip(GTK_WIDGET(timeline)) && demo_chip_tells(demo, arrow, "Arrow\n0:10.00 to 0:13.00"),
                "a chip's tooltip says what it is and when it shows");
    demo_expect(demo, demo_chip_tells(demo, lines, "Text\nOne two & <three>\n1:20.00 to 1:28.50"), "with the words of a text");
    demo_expect(demo, demo_chip_tells(demo, word[1], "Brush, 3 strokes\n1:10.00 to 1:16.00"), "with the number of strokes");
    demo_expect(demo, demo_chip_tells(demo, tiny, expected), "with the start of a text that goes on and on");
    demo_expect(demo, g_strcmp0(near, expected) == 0, "a tiny chip tells it a little beside it too");
    waytator_video_timeline_append_time(hours, S(3661.5), TRUE);
    demo_expect(demo, g_str_equal(hours->str, "1:01:01.50"), "in a video over an hour long it counts the hours");
    demo_expect(demo, beside == NULL && above == NULL, "nothing else on the rails has any");
    waytator_video_timeline_press(timeline, chip.origin.x + 1, y, 0, FALSE);
    demo_expect(demo, demo_chip_tells(demo, tiny, NULL), "and neither has what is held");
    waytator_video_timeline_escape(timeline);
    waytator_video_edit_remove_objects(edit, (guint[]) { lines, tiny }, 2);
  }

  //a double click, and two clicks too far apart in time
  demo->activated = 0;
  demo_click_chip(demo, text, 0);
  demo_expect(demo, demo->activated == 0, "one click activates nothing");
  demo_drag_chip(demo, text, 0.5, 0, 0, TRUE);
  demo_expect(demo, demo->activated == text, "a double click activates the object");
  demo->activated = 0;
  demo_click_chip(demo, text, 0);
  timeline->clicked_time -= G_USEC_PER_SEC;
  demo_drag_chip(demo, text, 0.5, 0, 0, TRUE);
  demo_expect(demo, demo->activated == 0, "two slow clicks don't");

  //what a caller selects
  waytator_video_timeline_set_selected_objects(timeline, (guint[]) { 9999, arrow, arrow }, 3);
  count = demo->objects_changes;
  demo_expect(demo, demo_has_selected(demo, 1, arrow), "ids nothing has are passed over");
  waytator_video_timeline_set_selected_objects(timeline, &arrow, 1);
  demo_expect(demo, demo->objects_changes == count, "selecting the same again says nothing");
  waytator_video_edit_remove_objects(edit, &arrow, 1);
  demo_expect(demo, demo_has_selected(demo, 0, 0) && demo->objects_changes == count + 1,
              "an object that is gone is selected no more");
  waytator_video_edit_undo(edit);

  //everything there is, right after it was added too
  waytator_video_timeline_set_selection(timeline, S(5), S(8), WAYTATOR_VIDEO_RAIL_VIDEO);
  count = demo->objects_changes;
  waytator_video_timeline_select_all_objects(timeline);
  demo_expect(demo, demo_has_selected(demo, 5, arrow) && demo_has_selected(demo, 5, text) && demo_has_selected(demo, 5, word[2])
                    && demo->objects_changes == count + 1 && waytator_video_timeline_get_n_ranges(timeline) == 0,
              "selecting all takes every object and lets go of the footage");
  waytator_video_timeline_select_all_objects(timeline);
  demo_expect(demo, demo->objects_changes == count + 1, "a second time it says nothing");
  {
    g_autoptr(WaytatorVideoEdit) empty = demo_make_edit();

    waytator_video_timeline_set_edit(timeline, empty);
    waytator_video_timeline_set_selection(timeline, S(5), S(8), WAYTATOR_VIDEO_RAIL_VIDEO);
    waytator_video_timeline_select_all_objects(timeline);
    demo_expect(demo, waytator_video_timeline_get_n_ranges(timeline) == 1, "without objects it leaves the footage selected");
    waytator_video_timeline_set_edit(timeline, edit);
  }

  //moving, over another chip and in one step to undo. the first one isn't let to catch on anything
  waytator_video_timeline_set_playhead(timeline, S(90));
  demo_drag_chip(demo, arrow, 0.5, 21.5, 0, FALSE);
  demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE && demo_has_selected(demo, 1, arrow),
              "dragging a chip selects it");
  {
    const WaytatorVideoPlacedObject moved = demo_get_object(demo, arrow);

    demo_expect(demo, llabs(moved.start - S(31.5)) < S(0.1) && moved.end - moved.start == S(3)
                      && moved.start == waytator_video_state_snap_time(timeline->state, moved.start),
                "the object goes along on the frame grid and stays as long");
  }
  demo_expect(demo, timeline->lanes->n_lanes == 1, "it stays on its lane while it is held");
  demo_draw(demo);
  waytator_video_timeline_release(timeline, demo_x(demo, 11.5 + 21.5), demo_lane_y(demo, 0));
  demo_expect(demo, timeline->lanes->n_lanes == 2, "and gets one of its own once it is let go");
  waytator_video_edit_undo(edit);
  demo_expect(demo, demo_is_at(demo, arrow, 10, 13), "the move undoes in one step");
  demo_expect(demo, timeline->lanes->n_lanes == 1, "with the lanes as they were");

  //what a moved chip catches on, within 8 px at about 9 px a second
  demo_drag_chip(demo, arrow, 0.5, 6.6, 0, TRUE);
  demo_expect(demo, demo_is_at(demo, arrow, 17, 20), "its end catches on a cut");
  demo_drag_chip(demo, arrow, 0.5, 3.4, 0, TRUE);
  demo_expect(demo, demo_is_at(demo, arrow, 20, 23), "its start catches on a cut");
  demo_drag_chip(demo, arrow, 0.5, 18.3, 0, TRUE);
  demo_expect(demo, demo_is_at(demo, arrow, 38, 41), "it catches on the end of another object");
  waytator_video_timeline_set_playhead(timeline, S(60));
  demo_drag_chip(demo, arrow, 0.5, 60.4 - demo_get_object(demo, arrow).start / 1e6, 0, TRUE);
  demo_expect(demo, demo_is_at(demo, arrow, 60, 63), "it catches on the playhead");
  demo_drag_chip(demo, arrow, 0.5, -80, 0, TRUE);
  demo_expect(demo, demo_is_at(demo, arrow, 0, 3), "it stops at the start of the video");
  demo_drag_chip(demo, arrow, 0.5, 200, 0, TRUE);
  demo_expect(demo, demo_is_at(demo, arrow, 99.5, 102.5), "it stops at the end of the video, as long as it was");
  for (int i = 0; i < 6; i++)
    waytator_video_edit_undo(edit);
  demo_expect(demo, demo_is_at(demo, arrow, 10, 13), "six moves are six steps");

  //retiming. zoomed in first, a chip has to be wide enough for handles of its own
  waytator_video_timeline_set_playhead(timeline, S(12));
  waytator_video_timeline_zoom_in(timeline);
  waytator_video_timeline_zoom_in(timeline);
  waytator_video_timeline_set_playhead(timeline, S(90));
  {
    graphene_rect_t chip = demo_chip(demo, arrow);
    double y = chip.origin.y + chip.size.height / 2;
    double right = chip.origin.x + chip.size.width;

    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
    demo_drag(demo, right - 3, y, right - 3 + S(2.5) / timeline->scale, 0, TRUE);
    demo_expect(demo, demo_get_object(demo, arrow).start == S(10)
                      && llabs(demo_get_object(demo, arrow).end - S(15.5)) < S(0.05)
                      && demo_has_selected(demo, 1, arrow),
                "dragging its end changes how long it shows");
    waytator_video_edit_undo(edit);
    demo_drag(demo, right + 5, y, right + 5 - S(20) / timeline->scale, 0, TRUE);
    demo_expect(demo, demo_get_object(demo, arrow).start == S(10)
                      && demo_get_object(demo, arrow).end == waytator_video_state_step_time(timeline->state, 601),
                "a selected chip is held by the outside of its end too, and a frame of it stays");
    waytator_video_edit_undo(edit);
    demo_drag(demo, chip.origin.x + 3, y, chip.origin.x + 3 + S(1.2) / timeline->scale, 0, TRUE);
    demo_expect(demo, demo_get_object(demo, arrow).end == S(13)
                      && llabs(demo_get_object(demo, arrow).start - S(11.2)) < S(0.05),
                "dragging its start changes when it comes");
    waytator_video_edit_undo(edit);
    demo_drag(demo, chip.origin.x + 3, y, chip.origin.x + 3 + S(20) / timeline->scale, 0, TRUE);
    demo_expect(demo, demo_get_object(demo, arrow).end == S(13)
                      && demo_get_object(demo, arrow).start == waytator_video_state_step_time(timeline->state, 779),
                "past its end a frame of it stays as well");
    waytator_video_edit_undo(edit);

    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
    waytator_video_timeline_pointer_motion(NULL, chip.origin.x + 3, y, timeline);
    demo_expect(demo, g_strcmp0(timeline->cursor, "w-resize") == 0, "the pointer shows that the start can be dragged");
    waytator_video_timeline_pointer_motion(NULL, right - 3, y, timeline);
    demo_expect(demo, g_strcmp0(timeline->cursor, "e-resize") == 0, "and the end");
    waytator_video_timeline_pointer_motion(NULL, right + 5, y, timeline);
    demo_expect(demo, timeline->cursor == NULL, "outside a chip that isn't selected there is nothing to drag");
    demo_drag(demo, right - 3, y, right - 2, 0, TRUE);
    demo_expect(demo, demo_is_at(demo, arrow, 10, 13) && demo_has_selected(demo, 1, arrow),
                "an end pressed and let go is a click");
  }

  //called off, everything is as before the drag, what could be redone too
  demo_drag_chip(demo, arrow, 0.5, 4, 0, TRUE);
  waytator_video_edit_undo(edit);
  demo_expect(demo, waytator_video_edit_can_redo(edit) && !waytator_video_timeline_escape(timeline),
              "with nothing held there is nothing to call off");
  demo_drag_chip(demo, arrow, 0.5, 2, 0, FALSE);
  demo_expect(demo, llabs(demo_get_object(demo, arrow).start - S(12)) < S(0.05), "the chip is on its way");
  demo_expect(demo, waytator_video_timeline_escape(timeline) && timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE
                    && demo_is_at(demo, arrow, 10, 13),
              "Escape puts it back");
  demo_expect(demo, waytator_video_edit_can_redo(edit), "and leaves what can be redone");
  waytator_video_timeline_motion(timeline, demo_x(demo, 14), demo_lane_y(demo, 0));
  waytator_video_timeline_drag_end(NULL, 0, 0, timeline);
  demo_expect(demo, demo_is_at(demo, arrow, 10, 13), "moving on and letting go then does nothing");
  demo_drag_chip(demo, arrow, 0.5, 2, 0, FALSE);
  waytator_video_timeline_drag_cancel(NULL, NULL, timeline);
  demo_expect(demo, demo_is_at(demo, arrow, 10, 13), "so does the pointer being taken away");

  //the edit changing under a drag ends it where it is
  demo_drag_chip(demo, arrow, 0.5, 2, 0, FALSE);
  {
    const WaytatorVideoPlacedObject held = demo_get_object(demo, arrow);
    g_autoptr(WaytatorVideoState) state = NULL;

    waytator_video_edit_split(edit, S(5));
    state = waytator_video_edit_get_state(edit);
    demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE, "a cut in the middle of a drag ends it");
    demo_expect(demo, demo_get_object(demo, arrow).start == held.start
                      && waytator_video_state_get_segment_end(state, 0) == S(5),
                "with both the cut and the object where they are");
    waytator_video_edit_undo(edit);
    demo_expect(demo, demo_is_at(demo, arrow, 10, 13), "and both undone together");
  }
  demo_drag_chip(demo, arrow, 0.5, 2, 0, FALSE);
  waytator_video_edit_undo(edit);
  demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE && demo_is_at(demo, arrow, 10, 13),
              "an undo in the middle of a drag drops it");

  //by touch, moving scrolls and holding picks up
  {
    const graphene_rect_t chip = demo_chip(demo, arrow);
    const double x = chip.origin.x + chip.size.width / 2;
    const double y = chip.origin.y + chip.size.height / 2;
    const double offset = timeline->offset;

    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
    waytator_video_timeline_press(timeline, x, y, 0, TRUE);
    waytator_video_timeline_motion(timeline, x - 60, y);
    waytator_video_timeline_release(timeline, x - 60, y);
    demo_expect(demo, timeline->offset > offset && demo_is_at(demo, arrow, 10, 13) && demo_has_selected(demo, 0, 0),
                "a finger that moves scrolls");
    waytator_video_timeline_set_view(timeline, offset, timeline->scale);

    waytator_video_timeline_press(timeline, x, y, 0, TRUE);
    demo_wait(WAYTATOR_TIMELINE_TOUCH_HOLD + 100);
    demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE && demo_has_selected(demo, 1, arrow),
                "a finger held on a chip picks it up");
    waytator_video_timeline_motion(timeline, x + S(2) / timeline->scale, y);
    waytator_video_timeline_release(timeline, x + S(2) / timeline->scale, y);
    demo_expect(demo, timeline->offset == offset && llabs(demo_get_object(demo, arrow).start - S(12)) < S(0.05),
                "and then moves it");
    waytator_video_edit_undo(edit);

    waytator_video_timeline_press(timeline, x, y, 0, TRUE);
    waytator_video_timeline_release(timeline, x + 1, y);
    demo_expect(demo, demo_has_selected(demo, 1, arrow) && demo_is_at(demo, arrow, 10, 13), "a tap is a click");
  }

  //held at the end of the view it scrolls on, taking the object along
  {
    const double offset = timeline->offset;
    const double right = gtk_widget_get_width(GTK_WIDGET(timeline)) - 2;
    const graphene_rect_t chip = demo_chip(demo, arrow);
    gint64 start;

    demo_drag(demo, chip.origin.x + chip.size.width / 2, chip.origin.y + 2, right, 0, FALSE);
    start = demo_get_object(demo, arrow).start;
    for (int i = 0; i < 20; i++)
      waytator_video_timeline_autoscroll(GTK_WIDGET(timeline), NULL, NULL);
    demo_expect(demo, timeline->offset > offset && demo_get_object(demo, arrow).start > start + S(5),
                "a chip held at the end of the view scrolls it");
    waytator_video_timeline_escape(timeline);
  }

  //a locked edit can be looked at and no more
  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, S(12));
  waytator_video_timeline_zoom_in(timeline);
  waytator_video_timeline_zoom_in(timeline);
  waytator_video_edit_set_locked(edit, TRUE);
  waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
  demo_click_chip(demo, arrow, 0);
  demo_expect(demo, demo_has_selected(demo, 1, arrow), "a locked edit's objects can be selected");
  demo_drag_chip(demo, arrow, 0.5, 5, 0, TRUE);
  demo_drag(demo, demo_chip(demo, arrow).origin.x + 2, demo_lane_y(demo, 0), demo_x(demo, 5), 0, TRUE);
  demo_expect(demo, demo_is_at(demo, arrow, 10, 13), "but not moved or retimed");
  waytator_video_timeline_pointer_motion(NULL, demo_chip(demo, arrow).origin.x + 2, demo_lane_y(demo, 0), timeline);
  demo_expect(demo, timeline->cursor == NULL, "and no pointer says they can be");
  waytator_video_edit_set_locked(edit, FALSE);

  //several at once
  waytator_video_timeline_zoom_fit(timeline);
  waytator_video_timeline_set_playhead(timeline, S(95));
  waytator_video_timeline_set_selected_objects(timeline, (guint[]) { arrow, word[1] }, 2);
  demo->edit_changes = 0;
  demo_drag_chip(demo, arrow, 0.5, 12.1, 0, TRUE);
  //eight moves and the end of the group
  demo_expect(demo, demo->edit_changes > 0 && demo->edit_changes <= 9, "four objects moved are one change to hear of");
  {
    const gint64 change = demo_get_object(demo, arrow).start - S(10);

    demo_expect(demo, llabs(change - S(12.1)) < S(0.9)
                      && demo_get_object(demo, word[0]).start == S(70) + change
                      && demo_get_object(demo, word[1]).end == S(76) + change
                      && demo_get_object(demo, word[2]).start == S(70) + change
                      && demo_is_at(demo, text, 30, 38),
                "what is selected with it moves along, all the strokes of a word together");
  }
  waytator_video_edit_undo(edit);
  demo_expect(demo, demo_is_at(demo, arrow, 10, 13) && demo_is_at(demo, word[2], 70, 76), "in one step");

  //two side by side, both with handles that would reach over the other
  {
    const guint left = demo_add_object(edit, WAYTATOR_TOOL_LINE, 40, 50, 0x3584e4ff, NULL);
    const guint right = demo_add_object(edit, WAYTATOR_TOOL_LINE, 50, 58, 0xff7800ff, NULL);
    WaytatorTimelineHit hit;

    waytator_video_timeline_set_selected_objects(timeline, (guint[]) { left, right }, 2);
    waytator_video_timeline_hit(timeline, demo_x(demo, 50) + 3, demo_lane_y(demo, 0), FALSE, &hit);
    demo_expect(demo, hit.kind == WAYTATOR_TIMELINE_HIT_CHIP_END && hit.object == right && hit.at_start,
                "of two selected ones each is held by its own side of the edge between them");
    waytator_video_timeline_set_selected_objects(timeline, &left, 1);
    waytator_video_timeline_hit(timeline, demo_x(demo, 50) + 3, demo_lane_y(demo, 0), FALSE, &hit);
    demo_expect(demo, hit.kind == WAYTATOR_TIMELINE_HIT_CHIP_END && hit.object == left && !hit.at_start,
                "and by both sides when only one is selected");
    waytator_video_edit_remove_objects(edit, (guint[]) { left, right }, 2);
  }

  //a chip of a few pixels
  {
    const guint small = demo_add_object(edit, WAYTATOR_TOOL_LINE, 49.5, 49.6, 0x3584e4ff, NULL);
    const guint beside = demo_add_object(edit, WAYTATOR_TOOL_LINE, 50.1, 58, 0xff7800ff, NULL);
    const graphene_rect_t chip = demo_chip(demo, small);
    const double middle = chip.origin.x + chip.size.width / 2;

    demo_expect(demo, chip.size.width == WAYTATOR_TIMELINE_CHIP_MIN_WIDTH, "a chip never gets too thin to see");
    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
    demo_drag(demo, middle - 10, demo_lane_y(demo, 0), middle - 10, 0, TRUE);
    demo_expect(demo, demo_has_selected(demo, 1, small), "and is clicked from a little way off");
    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
    demo_drag(demo, middle + 10, demo_lane_y(demo, 0), middle + 10, 0, TRUE);
    demo_expect(demo, demo_has_selected(demo, 1, beside), "but not through the chip beside it");
    waytator_video_timeline_set_selected_objects(timeline, NULL, 0);
    demo_drag(demo, middle - 8, demo_lane_y(demo, 0), middle - 48, 0, FALSE);
    demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE, "it is moved, not retimed");
    waytator_video_timeline_escape(timeline);
    waytator_video_timeline_set_selected_objects(timeline, &small, 1);
    waytator_video_timeline_set_playhead(timeline, S(95));
    demo_drag(demo, middle - 16, demo_lane_y(demo, 0), middle - 46, 0, TRUE);
    demo_expect(demo, demo_get_object(demo, small).end == S(49.6)
                      && demo_get_object(demo, small).start < S(48),
                "selected, it is pulled longer from beside it");
    waytator_video_edit_remove_objects(edit, (guint[]) { small, beside }, 2);
  }

  //footage trimmed under the objects: the chips hold their lanes until it is over
  {
    const guint second = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 11, 26, 0xf6d32dff, NULL);
    const guint third = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 14, 19, 0xf6d32dff, NULL);
    const guint lane = waytator_video_lanes_find(timeline->lanes, third)->lane;

    demo_expect(demo, waytator_video_lanes_find(timeline->lanes, second)->lane == 1 && lane == 0
                      && waytator_video_lanes_find(timeline->lanes, arrow)->lane == 2, "three lanes, the last to come on top");
    demo_drag(demo, demo_x(demo, 20) - 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 9) - 3, 0, FALSE);
    demo_expect(demo, timeline->drag.mode == WAYTATOR_TIMELINE_DRAG_TRIM_END
                      && waytator_video_lanes_find(timeline->lanes, arrow) == NULL
                      && waytator_video_lanes_find(timeline->lanes, third) == NULL
                      && waytator_video_lanes_find(timeline->lanes, second)->lane == 1,
                "a trim that takes objects away leaves the others on their lanes");
    waytator_video_timeline_release(timeline, demo_x(demo, 9) - 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO));
    demo_expect(demo, waytator_video_lanes_find(timeline->lanes, second)->lane == 0
                      && waytator_video_lanes_find(timeline->lanes, text)->lane == 1,
                "until it is let go, and then the one that is empty closes up");
    waytator_video_edit_undo(edit);
    waytator_video_edit_remove_objects(edit, (guint[]) { second, third }, 2);
  }

  //a start between two steps, as a changed speed before it leaves one
  {
    const WaytatorVideoSegment values = { .speed = 0.7 };
    const guint late = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 20, 23, 0xe01b24ff, NULL);

    waytator_video_edit_set(edit, 0, S(20), &values, WAYTATOR_VIDEO_FIELD_SPEED);
    waytator_video_timeline_set_playhead(timeline, 0);
    demo_click_chip(demo, late, 0);
    {
      g_autoptr(GArray) shown = waytator_video_state_objects_at(timeline->state, demo->seek_time);

      demo_expect(demo, demo_get_object(demo, late).start != waytator_video_state_snap_time(timeline->state, demo_get_object(demo, late).start)
                        && waytator_video_objects_find(shown, late) != NULL
                        && demo->seek_time - demo_get_object(demo, late).start < S(1.0 / DEMO_RATE),
                  "the playhead goes to the first frame that shows it, not the one before");
    }
    waytator_video_edit_undo(edit);
    waytator_video_edit_remove_objects(edit, &late, 1);
  }

  //the lanes are held during any press, and laid out again once it is over, whether or not it dragged anything
  {
    const guint second = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 80, 90, 0xf6d32dff, NULL);
    const guint third = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 82, 92, 0xf6d32dff, NULL);
    const double y = timeline->ruler.origin.y + 5;
    g_autoptr(WaytatorVideoState) before = NULL;

    demo_expect(demo, timeline->lanes->n_lanes == 2, "two objects at the same time have a lane each");
    waytator_video_timeline_press(timeline, demo_x(demo, 50), y, 0, FALSE);
    waytator_video_edit_undo(edit);
    waytator_video_timeline_release(timeline, demo_x(demo, 50), y);
    demo_expect(demo, timeline->lanes->n_lanes == 1, "one of them undone while the ruler is held gives its lane up");
    waytator_video_timeline_press(timeline, demo_x(demo, 50), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), GDK_SHIFT_MASK, FALSE);
    before = waytator_video_edit_get_state(edit);
    waytator_video_edit_drag_objects(edit, before, &(WaytatorVideoObjectTimes) { second, S(30), S(40) }, 1, NULL, NULL);
    waytator_video_timeline_release(timeline, demo_x(demo, 50), 0);
    demo_expect(demo, timeline->lanes->n_lanes == 2, "one moved over another while footage is marked gets a lane then");
    waytator_video_edit_undo(edit);
    waytator_video_edit_undo(edit);
    demo_expect(demo, waytator_video_lanes_find(timeline->lanes, second) == NULL
                      && waytator_video_lanes_find(timeline->lanes, third) == NULL,
                "both gone again");
  }

  waytator_video_edit_remove_objects(edit, (guint[]) { arrow, text, word[0], word[1], word[2] }, 5);
  demo_add_object(edit, WAYTATOR_TOOL_ARROW, 10, 13, 0xe01b24ff, NULL);
  waytator_video_timeline_press(timeline, demo_x(demo, 50), timeline->ruler.origin.y + 5, 0, FALSE);
  waytator_video_edit_undo(edit);
  demo_expect(demo, demo_rail_height(demo) == 64, "the rail keeps its height while something is held");
  waytator_video_timeline_release(timeline, demo_x(demo, 50), timeline->ruler.origin.y + 5);
  demo_expect(demo, demo_rail_height(demo) == 18, "with the last object gone the rail is low again");

  //another video cut just alike has other pictures
  {
    g_autoptr(WaytatorVideoEdit) one = demo_make_edit();
    g_autoptr(WaytatorVideoEdit) other = demo_make_edit();

    waytator_video_timeline_set_edit(timeline, one);
    demo_draw(demo);
    waytator_video_timeline_set_edit(timeline, other);
    demo_expect(demo, !timeline->content_valid, "another video draws everything afresh");
    waytator_video_timeline_set_edit(timeline, edit);
  }
}

static void
demo_set_zoom(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  const double middle = timeline->track_x + timeline->track_width / 2;

  if (g_strcmp0(option_zoom, "seconds") == 0) {
    waytator_video_timeline_set_view(timeline, S(option_playhead) - S(6), timeline->scale);
    waytator_video_timeline_zoom_around(timeline, S(12) / timeline->track_width, middle);
    waytator_video_timeline_set_view(timeline, S(option_playhead) - S(6), timeline->scale);
  } else if (g_strcmp0(option_zoom, "out") == 0) {
    waytator_video_timeline_zoom_around(timeline, G_MAXDOUBLE, middle);
  } else if (g_strcmp0(option_zoom, "frames") == 0) {
    waytator_video_timeline_zoom_around(timeline, 0, middle);
    waytator_video_timeline_set_view(timeline, S(option_playhead) - timeline->track_width / 2 * timeline->scale,
                                     timeline->scale);
  }
}

static void
demo_set_scroll(Demo *demo)
{
  const double farthest = waytator_video_timeline_farthest(demo->timeline);

  if (g_strcmp0(option_scroll, "middle") == 0)
    waytator_video_timeline_scroll_lanes(demo->timeline, farthest / 2);
  else if (g_strcmp0(option_scroll, "end") == 0)
    waytator_video_timeline_scroll_lanes(demo->timeline, farthest);
}

//as large as was asked for, also on a display that is smaller
static void
demo_allocate_whole(Demo *demo)
{
  GtkWidget *widget = GTK_WIDGET(demo->timeline);

  gtk_widget_allocate(widget,
                      option_width - 24 + gtk_widget_get_margin_start(widget) + gtk_widget_get_margin_end(widget),
                      option_height - 24 + gtk_widget_get_margin_top(widget) + gtk_widget_get_margin_bottom(widget),
                      -1,
                      NULL);
}

//chips on three rows or more, one of them on its way
static void
demo_set_rows_scenario(Demo       *demo,
                       const char *name)
{
  WaytatorVideoTimeline *timeline = demo->timeline;
  WaytatorVideoEdit *edit = demo->edit;
  const guint blur = demo_add_object(edit, WAYTATOR_TOOL_BLUR, 8, 60, 0x000000ff, NULL);
  const guint text = demo_add_object(edit, WAYTATOR_TOOL_TEXT, 12, 34, 0xffffffff, "Press the button to start");
  const guint later = demo_add_object(edit, WAYTATOR_TOOL_KEYS, 45, 56, 0xffffffff, "Ctrl+Shift+P");
  const guint arrow = demo_add_object(edit, WAYTATOR_TOOL_ARROW, 16, 24, 0xe01b24ff, NULL);
  const guint box = demo_add_object(edit, WAYTATOR_TOOL_RECTANGLE, 28, 40, 0x9141acff, NULL);
  const guint line = demo_add_object(edit, WAYTATOR_TOOL_LINE, 62, 72, 0x3584e4ff, NULL);

  if (g_strcmp0(name, "scrolled") == 0) {
    for (int i = 0; i < 5; i++)
      demo_add_object(edit, WAYTATOR_TOOL_ARROW, 20 + 3 * i, 50 + 4 * i, i % 2 == 0 ? 0xf6d32dff : 0x33d17aff, NULL);
  }
  demo_allocate_whole(demo);
  if (g_strcmp0(name, "own") == 0) {
    demo_carry_chip(demo, arrow, 4.5, 0.3, FALSE);
  } else if (g_strcmp0(name, "free") == 0) {
    demo_carry_chip(demo, line, -26.5, 1.2, FALSE);
  } else if (g_strcmp0(name, "between") == 0) {
    demo_carry_chip(demo, arrow, 2, 1.4, FALSE);
  } else if (g_strcmp0(name, "above") == 0) {
    demo_carry_chip(demo, text, 3, -1.8, FALSE);
  } else if (g_strcmp0(name, "below") == 0) {
    demo_carry_chip(demo, arrow, 4, 3, FALSE);
  } else if (g_strcmp0(name, "taken") == 0) {
    demo_carry_chip(demo, arrow, 12, 0, FALSE);
  } else if (g_strcmp0(name, "several") == 0) {
    waytator_video_timeline_set_selected_objects(timeline, (guint[]) { box, later }, 2);
    demo_carry_chip(demo, box, 24, 1, FALSE);
  } else if (g_strcmp0(name, "several-between") == 0) {
    waytator_video_timeline_set_selected_objects(timeline, (guint[]) { arrow, text }, 2);
    demo_carry_chip(demo, arrow, 5, 1.4, FALSE);
  } else if (g_strcmp0(name, "scrolled") == 0) {
    waytator_video_timeline_scroll_lanes(timeline, 44);
    demo_carry_chip(demo, waytator_video_lanes_find(timeline->lanes, box)->object != NULL ? box + 2 : box, 5, 1.6, FALSE);
    for (int i = 0; i < 8; i++)
      waytator_video_timeline_autoscroll(GTK_WIDGET(timeline), NULL, NULL);
  } else if (g_strcmp0(name, "longer") == 0) {
    demo_drag(demo, demo_x(demo, 24) - 4, demo_lane_y(demo, 0), demo_x(demo, 33) - 4, 0, FALSE);
  } else if (g_strcmp0(name, "longer-new") == 0) {
    waytator_video_edit_remove_objects(edit, (guint[]) { text, blur, later }, 3);
    demo_drag(demo, demo_x(demo, 24) - 4, demo_lane_y(demo, 0), demo_x(demo, 33) - 4, 0, FALSE);
  }
}

static void
demo_set_scenario(Demo *demo)
{
  WaytatorVideoTimeline *timeline = demo->timeline;

  if (option_scenario != NULL && g_str_has_prefix(option_scenario, "rows-")) {
    demo_set_rows_scenario(demo, option_scenario + strlen("rows-"));
    return;
  }
  if (g_strcmp0(option_scenario, "select") == 0) {
    demo_drag(demo, demo_x(demo, 50), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 50), 0, TRUE);
  } else if (g_strcmp0(option_scenario, "range") == 0) {
    demo_drag(demo, demo_x(demo, 30), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_AUDIO), demo_x(demo, 42), GDK_SHIFT_MASK, TRUE);
  } else if (g_strcmp0(option_scenario, "move") == 0) {
    demo_drag(demo, demo_x(demo, 10), demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 51), 0, FALSE);
  } else if (g_strcmp0(option_scenario, "trim") == 0) {
    demo_drag(demo, demo_x(demo, 20) + 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 20) + 60, 0, FALSE);
  } else if (g_strcmp0(option_scenario, "hover") == 0) {
    waytator_video_timeline_pointer_motion(NULL, demo_x(demo, 45) + 2, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_AUDIO), timeline);
  } else if (g_strcmp0(option_scenario, "hover-end") == 0) {
    waytator_video_timeline_pointer_motion(NULL, demo_x(demo, 20) - 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), timeline);
  } else if (g_strcmp0(option_scenario, "hover-start") == 0) {
    waytator_video_timeline_pointer_motion(NULL, demo_x(demo, 20) + 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), timeline);
  } else if (g_strcmp0(option_scenario, "chip") == 0) {
    demo_drag(demo, demo_x(demo, 35), demo_lane_y(demo, 0), demo_x(demo, 35), 0, TRUE);
  } else if (g_strcmp0(option_scenario, "chip-narrow") == 0) {
    demo_drag(demo, demo_x(demo, 14.2), demo_lane_y(demo, 0), demo_x(demo, 14.2), 0, TRUE);
    demo_drag(demo, demo_x(demo, 16.5), demo_lane_y(demo, 0), demo_x(demo, 16.5), GDK_CONTROL_MASK, TRUE);
    waytator_video_timeline_set_playhead(timeline, S(option_playhead));
  } else if (g_strcmp0(option_scenario, "chip-word") == 0) {
    demo_drag(demo, demo_x(demo, 55), demo_lane_y(demo, 0), demo_x(demo, 55), 0, TRUE);
  } else if (g_strcmp0(option_scenario, "chip-several") == 0) {
    demo_drag(demo, demo_x(demo, 55), demo_lane_y(demo, 0), demo_x(demo, 55), GDK_CONTROL_MASK, TRUE);
    demo_drag(demo, demo_x(demo, 63), demo_lane_y(demo, 0), demo_x(demo, 63), GDK_CONTROL_MASK, TRUE);
    demo_drag(demo, demo_x(demo, 7), demo_lane_y(demo, 0), demo_x(demo, 7), GDK_CONTROL_MASK, TRUE);
  } else if (g_strcmp0(option_scenario, "chip-move") == 0) {
    demo_drag(demo, demo_x(demo, 80), demo_lane_y(demo, 0), demo_x(demo, 71), 0, FALSE);
  } else if (g_strcmp0(option_scenario, "chip-end") == 0) {
    demo_drag(demo, demo_x(demo, 95) - 4, demo_lane_y(demo, 0), demo_x(demo, 98) - 4, 0, FALSE);
  } else if (g_str_has_prefix(option_scenario != NULL ? option_scenario : "", "chip-short-")) {
    //an end pulled in as far as the number says, past the other one with a big one. backwards for the start
    const double by = g_ascii_strtod(option_scenario + strlen("chip-short-"), NULL);

    demo_drag(demo, demo_x(demo, by > 0 ? 95 : 88) + (by > 0 ? -4 : 4), demo_lane_y(demo, 0),
              demo_x(demo, (by > 0 ? 95 : 88) - by), 0, FALSE);
  } else if (g_strcmp0(option_scenario, "chip-hover") == 0) {
    waytator_video_timeline_pointer_motion(NULL, demo_x(demo, 82), demo_lane_y(demo, 0), timeline);
  } else if (g_strcmp0(option_scenario, "chip-hover-end") == 0) {
    waytator_video_timeline_pointer_motion(NULL, demo_x(demo, 77) + 4, demo_lane_y(demo, 0), timeline);
  } else if (g_strcmp0(option_scenario, "bar-hover") == 0) {
    waytator_video_timeline_pointer_motion(NULL,
                                           gtk_widget_get_width(GTK_WIDGET(timeline)) - WAYTATOR_TIMELINE_LANES_BAR_ZONE / 2.0,
                                           demo_rail_y(demo, WAYTATOR_TIMELINE_RAIL_OBJECTS),
                                           timeline);
  } else if (g_strcmp0(option_scenario, "grow") == 0) {
    //the end of the first block pulled out against the plain split after it, which holds it where it is
    demo_drag(demo, demo_x(demo, 20) - 3, demo_rail_y(demo, WAYTATOR_VIDEO_RAIL_VIDEO), demo_x(demo, 22.5) - 3, 0, FALSE);
  }
}

//the window goes first, so a leak checker only reports what outlives it
static void
demo_quit(Demo *demo)
{
  gtk_window_destroy(GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(demo->timeline))));
  g_application_quit(g_application_get_default());
}

//the timeline's own render node through gsk's cairo renderer, which draws everything gtk can, unlike a
//backend that only knows some kinds of node
static gboolean
demo_render(gpointer data)
{
  Demo *demo = data;
  GtkWidget *widget = GTK_WIDGET(demo->timeline);
  const int margin = 12;
  const int width = option_width;
  const int height = option_height;
  const GdkRGBA background = adw_style_manager_get_dark(adw_style_manager_get_default())
                           ? (GdkRGBA) { 0.133f, 0.133f, 0.149f, 1 }
                           : (GdkRGBA) { 0.98f, 0.98f, 0.984f, 1 };
  const GdkRGBA pill = { 0, 0, 0, 0.55f };
  GtkSnapshot *snapshot = gtk_snapshot_new();
  g_autoptr(GskRenderNode) node = NULL;
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GdkTexture) texture = NULL;

  demo_allocate_whole(demo);
  gtk_snapshot_append_color(snapshot, &background, &GRAPHENE_RECT_INIT(0, 0, width, height));
  if (option_pill)
    waytator_video_timeline_append_rounded(snapshot,
                                           &GRAPHENE_RECT_INIT(margin / 2.0, margin / 2.0, width - margin, height - margin),
                                           14,
                                           &pill);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(margin, margin));
  waytator_video_timeline_snapshot(widget, snapshot);
  node = gtk_snapshot_free_to_node(snapshot);
  gsk_renderer_realize_for_display(renderer, gtk_widget_get_display(widget), NULL);
  texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, width, height));
  gdk_texture_save_to_png(texture, option_render);
  gsk_renderer_unrealize(renderer);
  demo_quit(demo);
  return G_SOURCE_REMOVE;
}

static gboolean
demo_start(gpointer data)
{
  Demo *demo = data;

  if (gtk_widget_get_width(GTK_WIDGET(demo->timeline)) == 0)
    return G_SOURCE_CONTINUE;

  if (option_check) {
    //thumbnails are asked for once the view has settled after the window comes up
    if (demo->requests == 0)
      return G_SOURCE_CONTINUE;
    demo_check(demo);
    demo_check_objects(demo);
    demo_check_other_end(demo);
    demo_check_rows(demo);
    demo_check_lanes(demo);
    demo_check_bar(demo);
    demo_check_wheel_and_finger(demo);
    demo_check_in_view(demo);
    g_print("%s\n", demo->failures == 0 ? "all good" : "some checks failed");
    demo_quit(demo);
    return G_SOURCE_REMOVE;
  }

  if (option_render != NULL)
    demo_allocate_whole(demo);
  demo_set_zoom(demo);
  demo_set_scenario(demo);
  demo_set_scroll(demo);
  if (option_render != NULL)
    g_timeout_add(800, demo_render, demo);
  return G_SOURCE_REMOVE;
}

static void
demo_load_style(void)
{
  GdkDisplay *display = gdk_display_get_default();
  g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();
  g_autoptr(GtkCssProvider) pill = gtk_css_provider_new();

  //the same as the app: no icon theme, only waytator's, gtk's and libadwaita's own icons
  g_object_set(gtk_settings_get_default(), "gtk-icon-theme-name", "waytator-bundled-only", NULL);
  gtk_icon_theme_add_resource_path(gtk_icon_theme_get_for_display(display), "/dev/faetalize/waytator/icons/hicolor");
  gtk_css_provider_load_from_resource(provider, "/dev/faetalize/waytator/ui/style.css");
  gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  //what the window sets on the floating controls at run time
  gtk_css_provider_load_from_string(pill,
                                    ".overlay-pill { color: white; background: alpha(black, 0.55);"
                                    " border: 1px solid alpha(white, 0.12); border-radius: 14px; }");
  gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(pill), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

  //a theme in the user's gtk.css would otherwise colour both schemes alike. picked here rather than with a
  //media query, which only follows the scheme in libadwaita's own stylesheets
  if (option_stock_colors) {
    g_autoptr(GtkCssProvider) stock = gtk_css_provider_new();
    const gboolean dark = adw_style_manager_get_dark(adw_style_manager_get_default());
    g_autofree char *css = g_strdup_printf("@define-color accent_bg_color #3584e4; @define-color accent_fg_color white;"
                                           " @define-color window_bg_color %s; @define-color window_fg_color %s;"
                                           " @define-color view_bg_color %s; @define-color view_fg_color %s;"
                                           " :root { --accent-bg-color: @accent_bg_color; --accent-fg-color: @accent_fg_color;"
                                           " --accent-color: @accent_bg_color; --window-bg-color: @window_bg_color;"
                                           " --window-fg-color: @window_fg_color; --view-bg-color: @view_bg_color;"
                                           " --view-fg-color: @view_fg_color; }",
                                           dark ? "#222226" : "#fafafb",
                                           dark ? "white" : "rgb(0 0 6 / 80%)",
                                           dark ? "#1d1d20" : "#ffffff",
                                           dark ? "white" : "rgb(0 0 6 / 80%)");

    gtk_css_provider_load_from_string(stock, css);
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(stock), GTK_STYLE_PROVIDER_PRIORITY_USER + 1);
  }
}

static void
demo_activate(GApplication *application,
              gpointer      data)
{
  Demo *demo = data;
  GtkWidget *window = gtk_application_window_new(GTK_APPLICATION(application));
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *timeline = waytator_video_timeline_new();
  const WaytatorVideoTimelineSources sources = {
    .thumbnail = demo_thumbnail,
    .request_thumbnails = demo_request_thumbnails,
    .peaks = demo_peaks,
  };

  demo_load_style();
  demo->timeline = WAYTATOR_VIDEO_TIMELINE(timeline);
  demo->edit = demo_make_edit();
  demo->n_frames = DEMO_RATE * DEMO_SECONDS;
  demo->made_first = G_MAXUINT;
  demo->thumbnails = g_hash_table_new_full(NULL, NULL, NULL, g_object_unref);

  demo_add_objects(demo->edit, option_objects);
  waytator_video_timeline_set_edit(demo->timeline, demo->edit);
  waytator_video_timeline_set_annotating(demo->timeline, option_annotating);
  waytator_video_timeline_set_sources(demo->timeline, &sources, demo, NULL);
  waytator_video_timeline_set_playhead(demo->timeline, S(option_playhead));
  g_signal_connect(demo->edit, "changed", G_CALLBACK(demo_edit_changed), demo);
  g_signal_connect(timeline, "seek", G_CALLBACK(demo_seek), demo);
  g_signal_connect(timeline, "selection-changed", G_CALLBACK(demo_selection_changed), demo);
  g_signal_connect(timeline, "objects-selection-changed", G_CALLBACK(demo_objects_selection_changed), demo);
  g_signal_connect(timeline, "objects-clicked", G_CALLBACK(demo_objects_clicked), demo);
  g_signal_connect(timeline, "object-activated", G_CALLBACK(demo_object_activated), demo);

  gtk_widget_set_margin_start(box, 12);
  gtk_widget_set_margin_end(box, 12);
  gtk_widget_set_margin_top(box, 12);
  gtk_widget_set_margin_bottom(box, 12);
  gtk_widget_set_valign(box, GTK_ALIGN_START);
  if (option_pill) {
    gtk_widget_add_css_class(box, "overlay-pill");
    gtk_widget_set_margin_start(timeline, 6);
    gtk_widget_set_margin_end(timeline, 6);
    gtk_widget_set_margin_top(timeline, 6);
    gtk_widget_set_margin_bottom(timeline, 4);
  }
  gtk_box_append(GTK_BOX(box), timeline);
  gtk_window_set_child(GTK_WINDOW(window), box);
  gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
  gtk_window_set_default_size(GTK_WINDOW(window), option_width, option_height);
  gtk_window_present(GTK_WINDOW(window));
  g_timeout_add(300, demo_start, demo);
}

static int
demo_run(int    argc,
         char **argv)
{
  g_autoptr(AdwApplication) application = adw_application_new("dev.faetalize.waytator.TimelineDemo",
                                                               G_APPLICATION_NON_UNIQUE);
  Demo demo = { 0 };
  int status;

  g_application_add_main_option_entries(G_APPLICATION(application), demo_options);
  g_signal_connect(application, "activate", G_CALLBACK(demo_activate), &demo);
  status = g_application_run(G_APPLICATION(application), argc, argv);

  g_clear_object(&demo.edit);
  g_clear_pointer(&demo.thumbnails, g_hash_table_unref);
  return status != 0 ? status : demo.failures > 0;
}

static void
demo_remove_tree(const char *path)
{
  g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
  const char *name;

  while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
    g_autofree char *child = g_build_filename(path, name, NULL);

    if (g_file_test(child, G_FILE_TEST_IS_DIR))
      demo_remove_tree(child);
    else
      g_remove(child);
  }
  g_rmdir(path);
}

static void
demo_die_with_us(gpointer data)
{
  (void) data;

  prctl(PR_SET_PDEATHSIG, SIGKILL);
}

//a folder of the check's own for broadwayd's sockets. in TMPDIR, unless that is long enough to make a socket's path
//longer than a Unix socket can have, in /tmp then
static char *
demo_make_folder(void)
{
  const gsize longest = sizeof ((struct sockaddr_un *) NULL)->sun_path - 1;
  g_autofree char *folder = g_dir_make_tmp("waytator-timeline-XXXXXX", NULL);

  if (folder != NULL && strlen(folder) + strlen("/broadway6.socket") <= longest)
    return g_steal_pointer(&folder);
  if (folder != NULL)
    g_rmdir(folder);
  g_free(folder);
  folder = g_strdup("/tmp/waytator-timeline-XXXXXX");
  return g_mkdtemp(folder) != NULL ? g_steal_pointer(&folder) : NULL;
}

//program, a broadwayd, keeping its sockets in folder and listening on no network port. NULL when it doesn't come up
static GSubprocess *
demo_start_broadway(const char *program,
                    const char *folder)
{
  g_autofree char *http = g_build_filename(folder, "http", NULL);
  g_autofree char *socket_path = g_build_filename(folder, "broadway6.socket", NULL);
  g_autoptr(GSubprocessLauncher) launcher = NULL;
  GSubprocess *broadway;

  launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  g_subprocess_launcher_set_child_setup(launcher, demo_die_with_us, NULL, NULL);
  broadway = g_subprocess_launcher_spawn(launcher, NULL, program, "--unixsocket", http, ":5", NULL);
  for (int i = 0; broadway != NULL && i < 500; i++) {
    if (g_file_test(socket_path, G_FILE_TEST_EXISTS))
      return broadway;
    g_usleep(10000);
  }

  g_clear_object(&broadway);
  return NULL;
}

//runs the check with nothing of the desktop's within reach: its display, session, settings and portals stay out of it
static int
demo_run_check(int    argc,
               char **argv)
{
  g_autofree char *program = g_find_program_in_path("gtk4-broadwayd");
  g_autofree char *folder = NULL;
  g_autoptr(GSubprocess) broadway = NULL;
  int result = 1;

  if (program == NULL) {
    g_print("skipped, gtk4-broadwayd isn't installed\n");
    return 77;
  }

  folder = demo_make_folder();
  g_assert_nonnull(folder);
  //set before anything of GTK or GLib reads them
  g_unsetenv("WAYLAND_DISPLAY");
  g_unsetenv("DISPLAY");
  g_setenv("XDG_RUNTIME_DIR", folder, TRUE);
  g_setenv("XDG_CONFIG_HOME", folder, TRUE);
  g_setenv("XDG_DATA_HOME", folder, TRUE);
  g_setenv("XDG_CACHE_HOME", folder, TRUE);
  g_setenv("HOME", folder, TRUE);
  g_setenv("GDK_BACKEND", "broadway", TRUE);
  g_setenv("BROADWAY_DISPLAY", ":5", TRUE);
  g_setenv("GDK_DEBUG", "no-portals", TRUE);
  g_setenv("GTK_USE_PORTAL", "0", TRUE);
  g_setenv("ADW_DISABLE_PORTAL", "1", TRUE);
  g_setenv("GTK_A11Y", "none", TRUE);
  g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
  g_setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);

  broadway = demo_start_broadway(program, folder);
  if (broadway == NULL) {
    g_print("%s didn't bring up a display with its sockets in %s\n", program, folder);
  } else {
    //libadwaita looks for the desktop's settings as it starts, and complains where nothing has any, as in a build sandbox
    adw_init();
    g_log_set_always_fatal(G_LOG_LEVEL_CRITICAL | G_LOG_FATAL_MASK);
    result = demo_run(argc, argv);
    g_subprocess_force_exit(broadway);
    g_subprocess_wait(broadway, NULL, NULL);
  }
  demo_remove_tree(folder);
  return result;
}

int
main(int    argc,
     char **argv)
{
  for (int i = 1; i < argc; i++) {
    if (g_str_equal(argv[i], "--check"))
      return demo_run_check(argc, argv);
  }

  return demo_run(argc, argv);
}
