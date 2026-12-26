#include "waytator-video-timeline.h"

#include <math.h>
#include <string.h>

#include "waytator-annotate.h"
#include "waytator-keys.h"
#include "waytator-video-lanes.h"

#define WAYTATOR_TIMELINE_RULER_HEIGHT 24
#define WAYTATOR_TIMELINE_VIDEO_HEIGHT 56
#define WAYTATOR_TIMELINE_AUDIO_HEIGHT 40
#define WAYTATOR_TIMELINE_OBJECTS_HEIGHT 18
//with chips on it or room kept for them it shows this many lanes, whatever there are, so drawing one more never moves the
//video. the rest is scrolled to
#define WAYTATOR_TIMELINE_LANES_SHOWN 3
//what the other two are lower by then, so the timeline takes less from the video
#define WAYTATOR_TIMELINE_VIDEO_GIVES 10
#define WAYTATOR_TIMELINE_AUDIO_GIVES 12
//lower than this the sound is only a line, and gone altogether it leaves its height and a gap to the others
#define WAYTATOR_TIMELINE_AUDIO_MIN_HEIGHT 12
//with less than this for the pictures and the sound there is one lane fewer, when nobody annotates
#define WAYTATOR_TIMELINE_FOOTAGE_MIN_HEIGHT 40
#define WAYTATOR_TIMELINE_RAIL_GAP 4
#define WAYTATOR_TIMELINE_SCROLLBAR_HEIGHT 10
//room before the video, so its first edge can be grabbed
#define WAYTATOR_TIMELINE_PADDING 10
//and after it, where the scroll bar of the lanes goes too. kept free also while they all fit, or the whole video would
//get narrower the moment they don't
#define WAYTATOR_TIMELINE_END_PADDING 24
//the end of the objects' rail that belongs to its scroll bar, all of it to grab the bar by, and the bar in the middle
#define WAYTATOR_TIMELINE_LANES_BAR_ZONE 20
#define WAYTATOR_TIMELINE_LANES_BAR_WIDTH 10
#define WAYTATOR_TIMELINE_LANES_BAR_MIN_THUMB 18
//what the arrow at either end of that bar takes, which the thumb leaves to it while it is there
#define WAYTATOR_TIMELINE_LANES_BAR_ARROW 9
//over how much of it the chips fade out toward more of them
#define WAYTATOR_TIMELINE_LANES_FADE 10
#define WAYTATOR_TIMELINE_GUTTER 30
//narrower than this the rail icons give their room to the rails
#define WAYTATOR_TIMELINE_GUTTER_MIN_WIDTH 640
#define WAYTATOR_TIMELINE_RADIUS 6
#define WAYTATOR_TIMELINE_CUT_GAP 1.5
#define WAYTATOR_TIMELINE_EDGE_ZONE 7
#define WAYTATOR_TIMELINE_SNAP 8
#define WAYTATOR_TIMELINE_DRAG_THRESHOLD 6
//an edge moves sooner, a press that doesn't move it at all is a click
#define WAYTATOR_TIMELINE_EDGE_THRESHOLD 3
//a finger held this long on a block picks it up, moving sooner scrolls instead
#define WAYTATOR_TIMELINE_TOUCH_HOLD 350
//zoomed all the way in, one frame is this wide
#define WAYTATOR_TIMELINE_FRAME_WIDTH 96
#define WAYTATOR_TIMELINE_FRAME_TICK_WIDTH 6
#define WAYTATOR_TIMELINE_ZOOM_STEP 2.0
#define WAYTATOR_TIMELINE_WHEEL_ZOOM_STEP 1.25
#define WAYTATOR_TIMELINE_WHEEL_SCROLL 48
#define WAYTATOR_TIMELINE_THUMBNAIL_DELAY 120
#define WAYTATOR_TIMELINE_AUTOSCROLL_ZONE 24
#define WAYTATOR_TIMELINE_AUTOSCROLL_SPEED 14
//the same for a chip held at the upper or lower edge of its rail, where a lane should not rush past
#define WAYTATOR_TIMELINE_LANES_AUTOSCROLL_ZONE 8
#define WAYTATOR_TIMELINE_LANES_AUTOSCROLL_SPEED 4
//how far a chip that is dragged up or down can stick out of its rail
#define WAYTATOR_TIMELINE_CHIP_OVERHANG 5
#define WAYTATOR_TIMELINE_BADGE_HEIGHT 16
//a chip is never drawn narrower than the first, and takes presses over the second
#define WAYTATOR_TIMELINE_CHIP_MIN_WIDTH 4
#define WAYTATOR_TIMELINE_CHIP_REACH 24
//the badge of a chip, and how far it is from the chip's edges
#define WAYTATOR_TIMELINE_CHIP_BADGE 16
#define WAYTATOR_TIMELINE_CHIP_INSET 2
//characters of a text that a chip's tooltip shows, a few lines of it
#define WAYTATOR_TIMELINE_TOOLTIP_LENGTH 200

#define WAYTATOR_TIMELINE_RAIL_OBJECTS 2
#define WAYTATOR_TIMELINE_N_RAILS 3

typedef enum {
  WAYTATOR_TIMELINE_DRAG_NONE,
  //on a block or empty space, a click until it moves
  WAYTATOR_TIMELINE_DRAG_PRESS,
  WAYTATOR_TIMELINE_DRAG_SEEK,
  WAYTATOR_TIMELINE_DRAG_SCROLLBAR,
  WAYTATOR_TIMELINE_DRAG_PAN,
  //the bar beside the lanes, and a finger moving up or down on them
  WAYTATOR_TIMELINE_DRAG_LANES_BAR,
  WAYTATOR_TIMELINE_DRAG_LANES,
  WAYTATOR_TIMELINE_DRAG_RANGE,
  WAYTATOR_TIMELINE_DRAG_MOVE,
  WAYTATOR_TIMELINE_DRAG_TRIM_START,
  WAYTATOR_TIMELINE_DRAG_TRIM_END,
  //an edge that only marks where a setting changes
  WAYTATOR_TIMELINE_DRAG_EDGE,
  //what is on the objects rail, or an end of it
  WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE,
  WAYTATOR_TIMELINE_DRAG_OBJECT_START,
  WAYTATOR_TIMELINE_DRAG_OBJECT_END,
} WaytatorTimelineDragMode;

typedef enum {
  WAYTATOR_TIMELINE_HIT_NONE,
  WAYTATOR_TIMELINE_HIT_RULER,
  WAYTATOR_TIMELINE_HIT_SCROLLBAR,
  WAYTATOR_TIMELINE_HIT_LANES_BAR,
  WAYTATOR_TIMELINE_HIT_EMPTY,
  WAYTATOR_TIMELINE_HIT_BLOCK,
  WAYTATOR_TIMELINE_HIT_EDGE,
  WAYTATOR_TIMELINE_HIT_CHIP,
  WAYTATOR_TIMELINE_HIT_CHIP_END,
} WaytatorTimelineHitKind;

typedef struct {
  WaytatorTimelineHitKind kind;
  int rail;
  //the block, or for an edge the block after it, which is the number of blocks for the very end
  guint block;
  //which side of an edge, the block before it or the one after
  gboolean before;
  //the first object of a chip, and which of the chip's ends
  guint object;
  gboolean at_start;
} WaytatorTimelineHit;

typedef struct {
  GdkRGBA foreground;
  GdkRGBA accent;
} WaytatorTimelinePalette;

//the lowest and highest sample in a run of one pixel columns of an audio block, counted from its start
typedef struct {
  gboolean has_sound;
  gint64 first;
  guint n;
  float *minimum;
  float *maximum;
} WaytatorTimelinePeaks;

typedef struct {
  double x;
  double width;
  guint frame;
} WaytatorTimelineTile;

typedef struct {
  WaytatorTimelineDragMode mode;
  WaytatorTimelineHit hit;
  //the edit as it was when the drag began, which pointer movement is measured against
  WaytatorVideoState *state;
  GArray *blocks;
  //the chips as they were laid out when the drag began, which they keep to until it ends
  WaytatorVideoLanes *lanes;
  //WaytatorVideoObjectTimes, where the objects being dragged were. NULL until they are picked up
  GArray *objects;
  //the holds from before that, for when it is called off
  GArray *holds;
  //where each of those objects lands among the rows as they were, see waytator_video_objects_drop. NULL until then
  int *landings;
  //a chip was dragged far enough up or down to leave its lane
  gboolean left_lane;
  //times a dragged edge catches on
  GArray *snaps;
  double start_x;
  double start_y;
  double x;
  double y;
  gboolean touch;
  gboolean moved;
  guint hold_source;
  double start_offset;
  double start_scrolled;
  gint64 grab_time;
  gint64 anchor;
  guint segment;
  gint64 seek_time;
  //where a moved block goes, G_MAXUINT for back where it was
  guint before;
  gint64 before_time;
  gboolean grouped;
  //ctrl was held, so a click adds a block to the selection or takes it out
  gboolean toggle;
} WaytatorTimelineDrag;

//a stretch of the selection, which holds on to the segments it covers exactly so it stays on them through
//edits and undoing, G_MAXUINT when it starts or ends inside one
typedef struct {
  gint64 start;
  gint64 end;
  guint first_id;
  guint last_id;
} WaytatorTimelineRange;

//the end of an object that stayed where it was when the other one was last dragged. a chip is drawn a little longer than
//it is when it would be too narrow to see otherwise, and this is the end it doesn't grow at, so what isn't dragged holds
//still
typedef struct {
  guint id;
  gboolean at_end;
  //how far beyond its time that end is drawn, in pixels. more than nothing when the chip had already been grown there. it
  //holds until the zoom changes, when everything goes somewhere else anyway
  double beyond;
  //the times it goes for. when something else gives the object others, it is over
  gint64 start;
  gint64 end;
} WaytatorTimelineHold;

struct _WaytatorVideoTimeline {
  GtkWidget parent_instance;

  //never drawn, the stylesheet gives it the accent colour so the timeline follows whatever the theme sets
  GtkWidget *accent;
  WaytatorVideoEdit *edit;
  gulong changed_handler;
  WaytatorVideoState *state;
  GArray *blocks[2];

  WaytatorVideoTimelineSources sources;
  gboolean has_sources;
  gpointer sources_data;
  GDestroyNotify sources_destroy;

  gint64 playhead;
  gboolean following;
  //sorted, none overlapping, all on the one rail
  GArray *ranges;
  WaytatorVideoRail selection_rail;

  //the ids of the objects selected, none while there are ranges
  GArray *selected;
  //never NULL
  WaytatorVideoLanes *lanes;
  //WaytatorTimelineHold, one for each object whose times were dragged last
  GArray *holds;
  //how far down the lanes are scrolled, in pixels
  double scrolled;
  //ids of objects to scroll to once their lanes are known and nothing is dragged, NULL for none
  GArray *wanted;
  gboolean annotating;
  //the objects rail has the height for chips
  gboolean tall;
  //the last click on a chip, which a second one on it follows soon enough to be a double click
  guint clicked_object;
  gint64 clicked_time;
  double clicked_x;

  //the time at the left end of the track and how many microseconds a pixel holds
  double offset;
  double scale;
  //the whole video fits, and keeps fitting as the width or the duration changes
  gboolean fitted;

  int allocated_width;
  int allocated_height;
  int gutter;
  double track_x;
  double track_width;
  graphene_rect_t ruler;
  graphene_rect_t rails[WAYTATOR_TIMELINE_N_RAILS];
  graphene_rect_t scrollbar;

  //everything but the playhead, the footage selected and what a drag shows, so playing redraws little. the chips are on
  //their own, so dragging one leaves the pictures and the sound as they are
  GskRenderNode *content;
  gboolean content_valid;
  GskRenderNode *chips;
  gboolean chips_valid;
  WaytatorTimelinePalette content_palette;
  GArray *peaks;
  //how long a column of the cached peaks lasts
  double peaks_column;

  WaytatorTimelineDrag drag;
  //the edit is changing because of a drag here, not from somewhere else
  gboolean editing;
  WaytatorTimelineHit hover;
  const char *cursor;
  double pointer_x;
  double pointer_y;
  double pan_offset;
  double pinch_scale;
  double pinch_time;
  guint autoscroll_tick;
  guint thumbnail_source;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoTimeline, waytator_video_timeline, GTK_TYPE_WIDGET)

enum {
  SIGNAL_SEEK,
  SIGNAL_SELECTION_CHANGED,
  SIGNAL_OBJECTS_SELECTION_CHANGED,
  SIGNAL_OBJECTS_CLICKED,
  SIGNAL_OBJECTS_DROPPED,
  SIGNAL_OBJECT_ACTIVATED,
  N_SIGNALS,
};

static guint waytator_video_timeline_signals[N_SIGNALS];

static void waytator_video_timeline_drag_apply(WaytatorVideoTimeline *self);
static void waytator_video_timeline_cancel(WaytatorVideoTimeline *self);
static void waytator_video_timeline_set_cursor(WaytatorVideoTimeline *self);
static void waytator_video_timeline_update_hover(WaytatorVideoTimeline *self);

static GdkRGBA
waytator_video_timeline_alpha(const GdkRGBA *color,
                              float          alpha)
{
  return (GdkRGBA) { color->red, color->green, color->blue, color->alpha * alpha };
}

static gint64
waytator_video_timeline_duration(WaytatorVideoTimeline *self)
{
  return self->state != NULL ? waytator_video_state_get_duration(self->state) : 0;
}

static double
waytator_video_timeline_x(WaytatorVideoTimeline *self,
                          double                 time)
{
  return self->track_x + (time - self->offset) / self->scale;
}

static gint64
waytator_video_timeline_time(WaytatorVideoTimeline *self,
                             double                 x)
{
  return llround(self->offset + (x - self->track_x) * self->scale);
}

//how long a step of the frame grid lasts, on average since the grid is rounded
static double
waytator_video_timeline_step_length(WaytatorVideoTimeline *self)
{
  const WaytatorVideoFrames *frames = waytator_video_state_get_frames(self->state);

  return (double) WAYTATOR_VIDEO_SECOND * frames->rate_den / MAX(frames->rate_num, 1);
}

static const WaytatorVideoRailBlock *
waytator_video_timeline_block(GArray *blocks,
                              guint   index)
{
  return &g_array_index(blocks, WaytatorVideoRailBlock, index);
}

//the last block to start at or before the time
static guint
waytator_video_timeline_block_at(GArray *blocks,
                                 gint64  time)
{
  guint low = 0;
  guint high = blocks->len;

  while (high - low > 1) {
    const guint middle = low + (high - low) / 2;

    if (waytator_video_timeline_block(blocks, middle)->start <= time)
      low = middle;
    else
      high = middle;
  }

  return low;
}

//where the edge before a block is, the end of the last block for the very end
static gint64
waytator_video_timeline_edge_time(GArray *blocks,
                                  guint   edge)
{
  if (edge < blocks->len)
    return waytator_video_timeline_block(blocks, edge)->start;

  return waytator_video_timeline_block(blocks, blocks->len - 1)->end;
}

//whether a block starts where only a setting changes rather than at a cut
static gboolean
waytator_video_timeline_block_continues(WaytatorVideoState *state,
                                        GArray             *blocks,
                                        guint               index)
{
  return index > 0
      && index < blocks->len
      && waytator_video_state_edge_continues(state, waytator_video_timeline_block(blocks, index)->first);
}

//what grabbing an edge does and to which segment: where a setting changes it moves the edge, at a cut it trims
//the block on the side the pointer is on, the end of the one before or the start of the one after
static WaytatorTimelineDragMode
waytator_video_timeline_edge_mode(WaytatorVideoTimeline     *self,
                                  const WaytatorTimelineHit *hit,
                                  guint                     *segment)
{
  GArray *blocks = self->blocks[hit->rail];
  const guint edge = hit->block;

  if (waytator_video_timeline_block_continues(self->state, blocks, edge)) {
    *segment = waytator_video_timeline_block(blocks, edge)->first;
    return WAYTATOR_TIMELINE_DRAG_EDGE;
  }
  if ((hit->before && edge > 0) || edge == blocks->len) {
    *segment = waytator_video_timeline_block(blocks, edge - 1)->last;
    return WAYTATOR_TIMELINE_DRAG_TRIM_END;
  }

  *segment = waytator_video_timeline_block(blocks, edge)->first;
  return WAYTATOR_TIMELINE_DRAG_TRIM_START;
}

static double
waytator_video_timeline_fit_scale(WaytatorVideoTimeline *self)
{
  const gint64 duration = waytator_video_timeline_duration(self);

  return duration > 0 ? duration / self->track_width : 1.0;
}

static double
waytator_video_timeline_min_scale(WaytatorVideoTimeline *self)
{
  if (self->state == NULL)
    return 1.0;

  return MIN(waytator_video_timeline_step_length(self) / WAYTATOR_TIMELINE_FRAME_WIDTH,
             waytator_video_timeline_fit_scale(self));
}

//zoomed all the way out the whole recording fits beside the edit, so an edge trimmed in can be pulled back out
//in one go, from either side
static double
waytator_video_timeline_max_scale(WaytatorVideoTimeline *self)
{
  if (self->state == NULL)
    return 1.0;

  return MAX(waytator_video_timeline_fit_scale(self),
             (waytator_video_timeline_duration(self) + waytator_video_state_get_frames(self->state)->duration)
             / self->track_width);
}

static gboolean
waytator_video_timeline_is_fit(WaytatorVideoTimeline *self,
                               double                 scale)
{
  const double fit = waytator_video_timeline_fit_scale(self);

  return fabs(scale - fit) <= fit * 1e-9;
}

static gboolean
waytator_video_timeline_zoomed(WaytatorVideoTimeline *self)
{
  return waytator_video_timeline_duration(self) > self->track_width * self->scale + 0.5;
}

static void
waytator_video_timeline_invalidate_chips(WaytatorVideoTimeline *self)
{
  self->chips_valid = FALSE;
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

static void
waytator_video_timeline_invalidate(WaytatorVideoTimeline *self)
{
  self->content_valid = FALSE;
  waytator_video_timeline_invalidate_chips(self);
}

//how high each rail is when the timeline has the height it asks for
static void
waytator_video_timeline_natural_heights(WaytatorVideoTimeline *self,
                                        double                 heights[WAYTATOR_TIMELINE_N_RAILS])
{
  heights[WAYTATOR_VIDEO_RAIL_VIDEO] = WAYTATOR_TIMELINE_VIDEO_HEIGHT - (self->tall ? WAYTATOR_TIMELINE_VIDEO_GIVES : 0);
  heights[WAYTATOR_VIDEO_RAIL_AUDIO] = WAYTATOR_TIMELINE_AUDIO_HEIGHT - (self->tall ? WAYTATOR_TIMELINE_AUDIO_GIVES : 0);
  heights[WAYTATOR_TIMELINE_RAIL_OBJECTS] = self->tall
                                          ? WAYTATOR_TIMELINE_LANES_SHOWN * WAYTATOR_VIDEO_LANE_STEP - WAYTATOR_VIDEO_LANE_GAP
                                          : WAYTATOR_TIMELINE_OBJECTS_HEIGHT;
}

//the height of as many whole lanes as come nearest to a height, one at least, so none is cut in half at rest
static double
waytator_video_timeline_whole_lanes(double height)
{
  const double n = round((height + WAYTATOR_VIDEO_LANE_GAP) / WAYTATOR_VIDEO_LANE_STEP);

  return CLAMP(n, 1, WAYTATOR_TIMELINE_LANES_SHOWN) * WAYTATOR_VIDEO_LANE_STEP - WAYTATOR_VIDEO_LANE_GAP;
}

//shares the height of the timeline between the rails. a taller one than it asks for gives the room to the pictures and
//the sound, and a shorter one shrinks all three alike, but while annotating the sound goes first, which nobody draws by.
//lanes never get lower, there are just fewer of them to see
static void
waytator_video_timeline_share_height(WaytatorVideoTimeline *self,
                                     double                 height,
                                     double                 heights[WAYTATOR_TIMELINE_N_RAILS])
{
  double *video = &heights[WAYTATOR_VIDEO_RAIL_VIDEO];
  double *audio = &heights[WAYTATOR_VIDEO_RAIL_AUDIO];
  double *objects = &heights[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  double room = MAX(0, height - WAYTATOR_TIMELINE_RULER_HEIGHT - 3 * WAYTATOR_TIMELINE_RAIL_GAP
                       - WAYTATOR_TIMELINE_SCROLLBAR_HEIGHT);
  double natural;

  waytator_video_timeline_natural_heights(self, heights);
  natural = *video + *audio + *objects;
  if (room >= natural) {
    *video = round(*video + (room - natural) * 4 / 7);
  } else if (!self->annotating) {
    const double footage = *video + *audio;

    *objects = round(*objects * room / natural);
    if (self->tall)
      *objects = waytator_video_timeline_whole_lanes(*objects);
    if (self->tall && *objects > WAYTATOR_VIDEO_LANE_HEIGHT && room - *objects < WAYTATOR_TIMELINE_FOOTAGE_MIN_HEIGHT)
      *objects -= WAYTATOR_VIDEO_LANE_STEP;
    *video = round(*video * MAX(0, room - *objects) / footage);
  } else if (room < *video + *objects + WAYTATOR_TIMELINE_AUDIO_MIN_HEIGHT) {
    room += WAYTATOR_TIMELINE_RAIL_GAP;
    *objects = waytator_video_timeline_whole_lanes(*objects * room / (*video + *objects));
    *video = MAX(0, room - *objects);
  }
  *audio = MAX(0, room - *objects - *video);
}

//the rail stays as it is until a drag is over, also when a trim takes the last object with it
static void
waytator_video_timeline_update_height(WaytatorVideoTimeline *self)
{
  const gboolean tall = self->annotating
                     || self->lanes->n_chips > 0
                     || (self->drag.lanes != NULL && self->drag.lanes->n_chips > 0);

  if (tall == self->tall)
    return;

  self->tall = tall;
  gtk_widget_queue_resize(GTK_WIDGET(self));
}

static double
waytator_video_timeline_farthest(WaytatorVideoTimeline *self)
{
  //a low rail has nothing on it, or is about to grow
  return self->tall
         ? waytator_video_lanes_get_farthest(self->lanes->n_lanes, self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS].size.height)
         : 0;
}

static void
waytator_video_timeline_scroll_lanes(WaytatorVideoTimeline *self,
                                     double                 scrolled)
{
  scrolled = CLAMP(scrolled, 0, waytator_video_timeline_farthest(self));
  if (scrolled == self->scrolled)
    return;

  self->scrolled = scrolled;
  waytator_video_timeline_invalidate_chips(self);
  //another chip is under the pointer by now
  waytator_video_timeline_update_hover(self);
}

//scrolls to what is wanted, or leaves that for later: the lanes hold still during any drag, and the rail can be waiting
//for its height
static void
waytator_video_timeline_scroll_to_wanted(WaytatorVideoTimeline *self)
{
  const double height = self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS].size.height;

  if (self->wanted == NULL || self->drag.lanes != NULL || !self->tall || height < WAYTATOR_VIDEO_LANE_HEIGHT)
    return;

  waytator_video_timeline_scroll_lanes(self,
                                       waytator_video_lanes_scroll_to(self->lanes,
                                                                      (const guint *) self->wanted->data,
                                                                      self->wanted->len,
                                                                      height,
                                                                      self->scrolled));
  g_clear_pointer(&self->wanted, g_array_unref);
}

static void
waytator_video_timeline_want(WaytatorVideoTimeline *self,
                             GArray                *ids)
{
  if (ids->len == 0)
    return;

  g_clear_pointer(&self->wanted, g_array_unref);
  self->wanted = g_array_copy(ids);
  //what was only just added gets its chip once the timeline hears of that
  for (guint i = 0; i < ids->len; i++) {
    if (waytator_video_lanes_find(self->lanes, g_array_index(ids, guint, i)) == NULL)
      return;
  }
  waytator_video_timeline_scroll_to_wanted(self);
}

static void
waytator_video_timeline_update_lanes(WaytatorVideoTimeline *self)
{
  g_autoptr(GArray) none = waytator_video_objects_new();

  g_clear_pointer(&self->lanes, waytator_video_lanes_free);
  self->lanes = waytator_video_lanes_new(self->state != NULL ? waytator_video_state_get_objects(self->state) : none,
                                         self->drag.lanes);
  waytator_video_timeline_update_height(self);
  waytator_video_timeline_invalidate_chips(self);
  //with fewer lanes there can be nothing left where it is
  waytator_video_timeline_scroll_lanes(self, self->scrolled);
  waytator_video_timeline_scroll_to_wanted(self);
}

static void
waytator_video_timeline_clear_peak(gpointer data)
{
  WaytatorTimelinePeaks *peaks = data;

  g_clear_pointer(&peaks->minimum, g_free);
  g_clear_pointer(&peaks->maximum, g_free);
}

static void
waytator_video_timeline_clear_peaks(WaytatorVideoTimeline *self)
{
  g_array_set_size(self->peaks, 0);
}

static gboolean
waytator_video_timeline_request_thumbnails(gpointer user_data);

static void
waytator_video_timeline_queue_thumbnails(WaytatorVideoTimeline *self)
{
  if (!self->has_sources || self->sources.request_thumbnails == NULL)
    return;

  //asked for once the view settles, scrolling past drops nothing it then needs
  g_clear_handle_id(&self->thumbnail_source, g_source_remove);
  self->thumbnail_source = g_timeout_add(WAYTATOR_TIMELINE_THUMBNAIL_DELAY,
                                         waytator_video_timeline_request_thumbnails,
                                         self);
}

static void
waytator_video_timeline_set_view(WaytatorVideoTimeline *self,
                                 double                 offset,
                                 double                 scale)
{
  double room;

  scale = CLAMP(scale, waytator_video_timeline_min_scale(self), waytator_video_timeline_max_scale(self));
  //zoomed out past the whole video, it sits anywhere in view with the room left either side of it
  room = waytator_video_timeline_duration(self) - self->track_width * scale;
  offset = CLAMP(offset, MIN(0.0, room), MAX(0.0, room));
  if (offset == self->offset && scale == self->scale)
    return;

  if (scale != self->scale) {
    waytator_video_timeline_clear_peaks(self);
    for (guint i = 0; i < self->holds->len; i++)
      g_array_index(self->holds, WaytatorTimelineHold, i).beyond = 0;
  }
  self->offset = offset;
  self->scale = scale;
  waytator_video_timeline_invalidate(self);
  waytator_video_timeline_queue_thumbnails(self);
}

//keeps the view inside the video, and all of it in view while it fits
static void
waytator_video_timeline_update_view(WaytatorVideoTimeline *self)
{
  const double fit = waytator_video_timeline_fit_scale(self);

  waytator_video_timeline_set_view(self, self->offset, self->fitted ? fit : self->scale);
  self->fitted = waytator_video_timeline_is_fit(self, self->scale);
}

static void
waytator_video_timeline_zoom_around(WaytatorVideoTimeline *self,
                                    double                 scale,
                                    double                 x)
{
  const double time = self->offset + (x - self->track_x) * self->scale;
  const double fit = waytator_video_timeline_fit_scale(self);

  if (self->state == NULL)
    return;

  //the whole video filling the width is a stop on the way, out or in
  if (!waytator_video_timeline_is_fit(self, self->scale) && (self->scale < fit) != (scale < fit))
    scale = fit;
  scale = CLAMP(scale, waytator_video_timeline_min_scale(self), waytator_video_timeline_max_scale(self));
  self->fitted = waytator_video_timeline_is_fit(self, scale);
  waytator_video_timeline_set_view(self, time - (x - self->track_x) * scale, scale);
}

static gint
waytator_video_timeline_compare_ranges(gconstpointer a,
                                       gconstpointer b)
{
  const WaytatorTimelineRange *first = a;
  const WaytatorTimelineRange *second = b;

  return first->start < second->start ? -1 : first->start > second->start;
}

//the segments a range covers exactly, if it does
static void
waytator_video_timeline_pin_range(WaytatorVideoTimeline *self,
                                  WaytatorTimelineRange *range)
{
  guint first;
  guint last;

  range->first_id = range->last_id = G_MAXUINT;
  if (self->state == NULL || range->end <= range->start)
    return;

  first = waytator_video_state_segment_at(self->state, range->start);
  last = waytator_video_state_segment_at(self->state, range->end - 1);
  if (waytator_video_state_get_segment_start(self->state, first) != range->start
      || waytator_video_state_get_segment_end(self->state, last) != range->end)
    return;

  range->first_id = waytator_video_state_get_segment(self->state, first)->id;
  range->last_id = waytator_video_state_get_segment(self->state, last)->id;
}

static gboolean
waytator_video_timeline_has_id(const GArray *ids,
                               guint         id)
{
  for (guint i = 0; i < ids->len; i++) {
    if (g_array_index(ids, guint, i) == id)
      return TRUE;
  }

  return FALSE;
}

//takes ids as the objects selected and gives whether those are others than before
static gboolean
waytator_video_timeline_swap_objects(WaytatorVideoTimeline *self,
                                     GArray                *ids)
{
  gboolean same = ids->len == self->selected->len;

  for (guint i = 0; same && i < ids->len; i++)
    same = waytator_video_timeline_has_id(self->selected, g_array_index(ids, guint, i));
  if (same)
    return FALSE;

  g_array_ref(ids);
  g_array_unref(self->selected);
  self->selected = ids;
  waytator_video_timeline_invalidate_chips(self);
  return TRUE;
}

//only once both kinds of selection are what they are going to be
static void
waytator_video_timeline_tell_selection(WaytatorVideoTimeline *self,
                                       gboolean               ranges_changed,
                                       gboolean               objects_changed)
{
  if (ranges_changed)
    g_signal_emit(self, waytator_video_timeline_signals[SIGNAL_SELECTION_CHANGED], 0);
  if (objects_changed)
    g_signal_emit(self, waytator_video_timeline_signals[SIGNAL_OBJECTS_SELECTION_CHANGED], 0);
}

//takes ids as the objects selected, any of which leaves no footage selected, and says so if that changes it. those that
//weren't selected before are scrolled to
static void
waytator_video_timeline_take_objects(WaytatorVideoTimeline *self,
                                     GArray                *ids)
{
  g_autoptr(GArray) added = g_array_new(FALSE, FALSE, sizeof(guint));
  gboolean ranges_changed;
  gboolean objects_changed;

  for (guint i = 0; i < ids->len; i++) {
    const guint id = g_array_index(ids, guint, i);

    if (!waytator_video_timeline_has_id(self->selected, id))
      g_array_append_val(added, id);
  }
  objects_changed = waytator_video_timeline_swap_objects(self, ids);
  ranges_changed = ids->len > 0 && self->ranges->len > 0;
  waytator_video_timeline_want(self, added);

  if (ranges_changed)
    g_array_set_size(self->ranges, 0);
  gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_timeline_tell_selection(self, ranges_changed, objects_changed);
}

static void
waytator_video_timeline_clear_selection(WaytatorVideoTimeline *self)
{
  g_autoptr(GArray) none = g_array_new(FALSE, FALSE, sizeof(guint));
  const gboolean objects_changed = waytator_video_timeline_swap_objects(self, none);
  const gboolean ranges_changed = self->ranges->len > 0;

  g_array_set_size(self->ranges, 0);
  gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_timeline_tell_selection(self, ranges_changed, objects_changed);
}

//after an edit. what is dragged here takes its hold along, and any other change ends it
static void
waytator_video_timeline_follow_holds(WaytatorVideoTimeline *self)
{
  for (guint i = self->holds->len; i-- > 0;) {
    WaytatorTimelineHold *hold = &g_array_index(self->holds, WaytatorTimelineHold, i);
    const WaytatorVideoPlacedObject *object = self->state != NULL
                                            ? waytator_video_objects_find(waytator_video_state_get_objects(self->state), hold->id)
                                            : NULL;

    if (object == NULL || (!self->editing && (object->start != hold->start || object->end != hold->end))) {
      g_array_remove_index(self->holds, i);
      continue;
    }
    hold->start = object->start;
    hold->end = object->end;
  }
}

//after an edit the selection is what of it is still there
static void
waytator_video_timeline_follow_objects(WaytatorVideoTimeline *self)
{
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));

  for (guint i = 0; self->state != NULL && i < self->selected->len; i++) {
    const guint id = g_array_index(self->selected, guint, i);

    if (waytator_video_objects_find(waytator_video_state_get_objects(self->state), id) != NULL)
      g_array_append_val(ids, id);
  }
  waytator_video_timeline_take_objects(self, ids);
}

//takes ranges as the selection, sorted and with overlaps joined, and says so if that changes it. any of them leaves no
//object selected
static void
waytator_video_timeline_take_ranges(WaytatorVideoTimeline *self,
                                    GArray                *ranges,
                                    WaytatorVideoRail      rail)
{
  gboolean objects_changed = FALSE;
  g_autoptr(GArray) merged = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineRange));
  gboolean same;

  g_array_sort(ranges, waytator_video_timeline_compare_ranges);
  for (guint i = 0; i < ranges->len; i++) {
    WaytatorTimelineRange range = g_array_index(ranges, WaytatorTimelineRange, i);
    WaytatorTimelineRange *previous = merged->len > 0
                                    ? &g_array_index(merged, WaytatorTimelineRange, merged->len - 1)
                                    : NULL;

    if (range.end <= range.start)
      continue;
    if (previous != NULL && range.start < previous->end) {
      previous->end = MAX(previous->end, range.end);
      waytator_video_timeline_pin_range(self, previous);
      continue;
    }
    g_array_append_val(merged, range);
  }

  same = merged->len == self->ranges->len && (merged->len == 0 || rail == self->selection_rail);
  for (guint i = 0; same && i < merged->len; i++) {
    const WaytatorTimelineRange *a = &g_array_index(merged, WaytatorTimelineRange, i);
    const WaytatorTimelineRange *b = &g_array_index(self->ranges, WaytatorTimelineRange, i);

    same = a->start == b->start && a->end == b->end;
  }

  g_array_set_size(self->ranges, 0);
  g_array_append_vals(self->ranges, merged->data, merged->len);
  if (merged->len > 0) {
    g_autoptr(GArray) none = g_array_new(FALSE, FALSE, sizeof(guint));

    self->selection_rail = rail;
    objects_changed = waytator_video_timeline_swap_objects(self, none);
  }
  if (!same)
    gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_timeline_tell_selection(self, !same, objects_changed);
}

//selects one stretch, or nothing when it is empty
static void
waytator_video_timeline_emit_selection(WaytatorVideoTimeline *self,
                                       gint64                 start,
                                       gint64                 end,
                                       WaytatorVideoRail      rail)
{
  g_autoptr(GArray) ranges = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineRange));

  if (end > start) {
    WaytatorTimelineRange range = { start, end, G_MAXUINT, G_MAXUINT };

    waytator_video_timeline_pin_range(self, &range);
    g_array_append_val(ranges, range);
  }
  waytator_video_timeline_take_ranges(self, ranges, rail);
}

//a block ctrl-clicked comes out of the selection if it was in it, or joins it. on another rail it starts
//the selection afresh
static void
waytator_video_timeline_toggle_selection(WaytatorVideoTimeline *self,
                                         gint64                 start,
                                         gint64                 end,
                                         WaytatorVideoRail      rail)
{
  g_autoptr(GArray) ranges = NULL;
  WaytatorTimelineRange range = { start, end, G_MAXUINT, G_MAXUINT };

  if (self->ranges->len == 0 || rail != self->selection_rail) {
    waytator_video_timeline_emit_selection(self, start, end, rail);
    return;
  }

  ranges = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineRange));
  for (guint i = 0; i < self->ranges->len; i++) {
    const WaytatorTimelineRange *held = &g_array_index(self->ranges, WaytatorTimelineRange, i);

    if (held->start == start && held->end == end)
      range.end = range.start;
    else
      g_array_append_vals(ranges, held, 1);
  }
  if (range.end > range.start) {
    waytator_video_timeline_pin_range(self, &range);
    g_array_append_val(ranges, range);
  }
  waytator_video_timeline_take_ranges(self, ranges, rail);
}

//after an edit each range goes back over the segments it covered, or stays inside the video
static void
waytator_video_timeline_follow_selection(WaytatorVideoTimeline *self)
{
  const gint64 duration = waytator_video_timeline_duration(self);
  g_autoptr(GArray) ranges = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineRange));

  for (guint i = 0; i < self->ranges->len; i++) {
    WaytatorTimelineRange range = g_array_index(self->ranges, WaytatorTimelineRange, i);
    const int first = range.first_id != G_MAXUINT && self->state != NULL
                    ? waytator_video_state_find_segment(self->state, range.first_id)
                    : -1;
    const int last = range.last_id != G_MAXUINT && self->state != NULL
                   ? waytator_video_state_find_segment(self->state, range.last_id)
                   : -1;

    if (first >= 0 && last >= first) {
      range.start = waytator_video_state_get_segment_start(self->state, first);
      range.end = waytator_video_state_get_segment_end(self->state, last);
    } else {
      range.start = MIN(range.start, duration);
      range.end = MIN(range.end, duration);
      waytator_video_timeline_pin_range(self, &range);
    }
    g_array_append_val(ranges, range);
  }
  waytator_video_timeline_take_ranges(self, ranges, self->selection_rail);
}

static void
waytator_video_timeline_select_segments(WaytatorVideoTimeline *self,
                                        guint                  first_id,
                                        guint                  last_id,
                                        WaytatorVideoRail      rail)
{
  const int first = waytator_video_state_find_segment(self->state, first_id);
  const int last = waytator_video_state_find_segment(self->state, last_id);

  if (first < 0 || last < first)
    return;

  waytator_video_timeline_emit_selection(self,
                                         waytator_video_state_get_segment_start(self->state, first),
                                         waytator_video_state_get_segment_end(self->state, last),
                                         rail);
}

static gboolean
waytator_video_timeline_drag_edits(WaytatorVideoTimeline *self)
{
  return self->drag.mode == WAYTATOR_TIMELINE_DRAG_TRIM_START
      || self->drag.mode == WAYTATOR_TIMELINE_DRAG_TRIM_END
      || self->drag.mode == WAYTATOR_TIMELINE_DRAG_EDGE;
}

static gboolean
waytator_video_timeline_drags_objects(WaytatorVideoTimeline *self)
{
  return self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE
      || self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_START
      || self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_END;
}

static void
waytator_video_timeline_load_state(WaytatorVideoTimeline *self)
{
  g_autoptr(WaytatorVideoState) previous = g_steal_pointer(&self->state);

  self->hover = (WaytatorTimelineHit) { .kind = WAYTATOR_TIMELINE_HIT_NONE, .rail = -1 };
  if (self->edit != NULL)
    self->state = waytator_video_edit_get_state(self->edit);
  if (previous != NULL && self->state != NULL && waytator_video_state_same_footage(previous, self->state)) {
    waytator_video_timeline_follow_holds(self);
    waytator_video_timeline_update_lanes(self);
    waytator_video_timeline_follow_objects(self);
    return;
  }

  g_clear_pointer(&self->blocks[WAYTATOR_VIDEO_RAIL_VIDEO], g_array_unref);
  g_clear_pointer(&self->blocks[WAYTATOR_VIDEO_RAIL_AUDIO], g_array_unref);
  if (self->state != NULL) {
    self->blocks[WAYTATOR_VIDEO_RAIL_VIDEO] = waytator_video_state_get_rail_blocks(self->state,
                                                                                  WAYTATOR_VIDEO_RAIL_VIDEO);
    self->blocks[WAYTATOR_VIDEO_RAIL_AUDIO] = waytator_video_state_get_rail_blocks(self->state,
                                                                                  WAYTATOR_VIDEO_RAIL_AUDIO);
  }

  waytator_video_timeline_clear_peaks(self);
  //a trim changes the duration as it goes, refitting under the pointer would pull the edge away from it
  if (!waytator_video_timeline_drag_edits(self))
    waytator_video_timeline_update_view(self);
  waytator_video_timeline_invalidate(self);
  waytator_video_timeline_queue_thumbnails(self);
  waytator_video_timeline_follow_holds(self);
  waytator_video_timeline_update_lanes(self);
  waytator_video_timeline_follow_selection(self);
  waytator_video_timeline_follow_objects(self);
}

static void
waytator_video_timeline_edit_changed(WaytatorVideoEdit *edit,
                                     gpointer           user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);

  (void) edit;

  //what is held from before an undo would no longer be what it was. a drag of objects just ends there, whatever else
  //changed the edit in the middle of it would be taken back too if it were called off
  if (!self->editing
      && (self->drag.mode == WAYTATOR_TIMELINE_DRAG_PRESS
          || self->drag.mode == WAYTATOR_TIMELINE_DRAG_MOVE
          || waytator_video_timeline_drags_objects(self)
          || waytator_video_timeline_drag_edits(self)))
    waytator_video_timeline_cancel(self);
  waytator_video_timeline_load_state(self);
}

//the tiles of a video block that fall between left and right. a frame gets a tile of its own once it is as
//wide as one, otherwise they line up from the block's start
static void
waytator_video_timeline_block_tiles(WaytatorVideoTimeline        *self,
                                    const WaytatorVideoRailBlock *block,
                                    double                        left,
                                    double                        right,
                                    GArray                       *tiles)
{
  const WaytatorVideoFrames *frames = waytator_video_state_get_frames(self->state);
  const double block_left = waytator_video_timeline_x(self, block->start);
  const double block_right = waytator_video_timeline_x(self, block->end);
  const double step_width = waytator_video_timeline_step_length(self) / self->scale;
  double tile_width;
  int width;
  int height;

  waytator_video_state_get_output_size(self->state, &width, &height);
  tile_width = self->rails[WAYTATOR_VIDEO_RAIL_VIDEO].size.height * MAX(width, 1) / MAX(height, 1);
  left = MAX(left, block_left);
  right = MIN(right, block_right);
  if (right <= left || tile_width < 1)
    return;

  if (step_width >= tile_width * 0.75) {
    for (gint64 step = waytator_video_frames_grid_step(frames, waytator_video_timeline_time(self, left)); ; step++) {
      const gint64 start = MAX(waytator_video_frames_grid_time(frames, step), block->start);
      const gint64 end = MIN(waytator_video_frames_grid_time(frames, step + 1), block->end);
      const double x = waytator_video_timeline_x(self, start);
      WaytatorTimelineTile tile = { x, waytator_video_timeline_x(self, end) - x, 0 };

      if (start >= block->end || x > right)
        break;
      if (end > start && waytator_video_state_frame_at(self->state, start, NULL, &tile.frame))
        g_array_append_val(tiles, tile);
    }
    return;
  }

  for (gint64 i = (gint64) floor((left - block_left) / tile_width); ; i++) {
    const gint64 time = block->start + llround(i * tile_width * self->scale);
    WaytatorTimelineTile tile = { block_left + i * tile_width, tile_width, 0 };

    if (time >= block->end || tile.x > right)
      break;
    if (waytator_video_state_frame_at(self->state, time, NULL, &tile.frame))
      g_array_append_val(tiles, tile);
  }
}

static void
waytator_video_timeline_visible_blocks(WaytatorVideoTimeline *self,
                                       GArray                *blocks,
                                       double                 left,
                                       double                 right,
                                       guint                 *first,
                                       guint                 *last)
{
  *first = waytator_video_timeline_block_at(blocks, waytator_video_timeline_time(self, left));
  *last = waytator_video_timeline_block_at(blocks, waytator_video_timeline_time(self, right));
}

static gboolean
waytator_video_timeline_request_thumbnails(gpointer user_data)
{
  WaytatorVideoTimeline *self = user_data;
  GArray *blocks = self->blocks[WAYTATOR_VIDEO_RAIL_VIDEO];
  const double right = gtk_widget_get_width(GTK_WIDGET(self));
  g_autoptr(GArray) tiles = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineTile));
  guint first = G_MAXUINT;
  guint last = 0;
  guint step = G_MAXUINT;
  guint biggest[3] = { 0, 0, 1 };
  guint biggest_tiles = 0;
  guint n_tiles = 0;
  guint first_block;
  guint last_block;

  self->thumbnail_source = 0;
  if (self->state == NULL || blocks == NULL || blocks->len == 0 || right <= self->gutter)
    return G_SOURCE_REMOVE;

  waytator_video_timeline_visible_blocks(self, blocks, self->gutter, right, &first_block, &last_block);
  for (guint i = first_block; i <= last_block; i++) {
    guint block_first = G_MAXUINT;
    guint block_last = 0;
    guint block_step;

    g_array_set_size(tiles, 0);
    waytator_video_timeline_block_tiles(self, waytator_video_timeline_block(blocks, i), self->gutter, right, tiles);
    if (tiles->len == 0)
      continue;

    for (guint j = 0; j < tiles->len; j++) {
      const guint frame = g_array_index(tiles, WaytatorTimelineTile, j).frame;

      block_first = MIN(block_first, frame);
      block_last = MAX(block_last, frame);
    }
    block_step = tiles->len > 1 ? MAX(1, (block_last - block_first) / (tiles->len - 1)) : 1;
    first = MIN(first, block_first);
    last = MAX(last, block_last);
    step = MIN(step, block_step);
    n_tiles += tiles->len;
    if (tiles->len > biggest_tiles) {
      biggest_tiles = tiles->len;
      biggest[0] = block_first;
      biggest[1] = block_last;
      biggest[2] = block_step;
    }
  }

  if (first > last)
    return G_SOURCE_REMOVE;

  //blocks moved around can come from far apart in the source, then only the biggest one on screen is asked for
  if ((last - first) / step > 4 * n_tiles) {
    first = biggest[0];
    last = biggest[1];
    step = biggest[2];
  }

  self->sources.request_thumbnails(self->sources_data, first, last, step);
  return G_SOURCE_REMOVE;
}

static const WaytatorTimelinePeaks *
waytator_video_timeline_peaks(WaytatorVideoTimeline *self,
                              guint                  index,
                              gint64                 first,
                              gint64                 end,
                              gint64                 n_columns,
                              double                 column)
{
  const WaytatorVideoRailBlock *block = waytator_video_timeline_block(self->blocks[WAYTATOR_VIDEO_RAIL_AUDIO], index);
  const WaytatorVideoSegment *segment = waytator_video_state_get_segment(self->state, block->first);
  WaytatorTimelinePeaks *peaks;
  gint64 margin;

  if (self->peaks_column != column) {
    waytator_video_timeline_clear_peaks(self);
    self->peaks_column = column;
  }
  if (self->peaks->len <= index)
    g_array_set_size(self->peaks, index + 1);

  peaks = &g_array_index(self->peaks, WaytatorTimelinePeaks, index);
  if (peaks->n > 0 && peaks->first <= first && peaks->first + peaks->n >= end)
    return peaks;

  //a screen either side, so scrolling a little asks for nothing new
  margin = MAX(end - first, 256);
  waytator_video_timeline_clear_peak(peaks);
  peaks->first = MAX(first - margin, 0);
  peaks->n = MIN(end + margin, n_columns) - peaks->first;
  peaks->minimum = g_new0(float, peaks->n);
  peaks->maximum = g_new0(float, peaks->n);
  //the segments of an audio block carry on from each other in the source at the one speed
  column *= segment->speed;
  peaks->has_sound = self->sources.peaks(self->sources_data,
                                         segment->source_start + llround(peaks->first * column),
                                         segment->source_start + llround((peaks->first + peaks->n) * column),
                                         peaks->n,
                                         peaks->minimum,
                                         peaks->maximum);
  return peaks;
}

static PangoLayout *
waytator_video_timeline_text_layout(WaytatorVideoTimeline *self,
                                    double                 scale,
                                    gboolean               bold)
{
  PangoLayout *layout = gtk_widget_create_pango_layout(GTK_WIDGET(self), NULL);
  PangoAttrList *attributes = pango_attr_list_new();

  pango_attr_list_insert(attributes, pango_attr_scale_new(scale));
  pango_attr_list_insert(attributes, pango_attr_font_features_new("tnum"));
  if (bold)
    pango_attr_list_insert(attributes, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
  pango_layout_set_attributes(layout, attributes);
  pango_attr_list_unref(attributes);
  return layout;
}

static void
waytator_video_timeline_draw_icon(WaytatorVideoTimeline *self,
                                  GtkSnapshot           *snapshot,
                                  const char            *name,
                                  double                 x,
                                  double                 y,
                                  int                    size,
                                  const GdkRGBA         *color)
{
  GtkIconTheme *theme = gtk_icon_theme_get_for_display(gtk_widget_get_display(GTK_WIDGET(self)));
  g_autoptr(GtkIconPaintable) icon = gtk_icon_theme_lookup_icon(theme,
                                                                name,
                                                                NULL,
                                                                size,
                                                                gtk_widget_get_scale_factor(GTK_WIDGET(self)),
                                                                GTK_TEXT_DIR_NONE,
                                                                0);

  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(x, y));
  gtk_symbolic_paintable_snapshot_symbolic(GTK_SYMBOLIC_PAINTABLE(icon), snapshot, size, size, color, 1);
  gtk_snapshot_restore(snapshot);
}

static void
waytator_video_timeline_append_rounded(GtkSnapshot           *snapshot,
                                       const graphene_rect_t *rect,
                                       float                  radius,
                                       const GdkRGBA         *color)
{
  GskRoundedRect rounded;

  gsk_rounded_rect_init_from_rect(&rounded, rect, MIN(radius, MIN(rect->size.width, rect->size.height) / 2));
  gtk_snapshot_push_rounded_clip(snapshot, &rounded);
  gtk_snapshot_append_color(snapshot, color, rect);
  gtk_snapshot_pop(snapshot);
}

//a small dark chip that reads the same on pictures and on either theme. gives its width, 0 when there is
//no room for it
static double
waytator_video_timeline_draw_badge(WaytatorVideoTimeline *self,
                                   GtkSnapshot           *snapshot,
                                   PangoLayout           *layout,
                                   const char            *text,
                                   const char            *icon,
                                   double                 x,
                                   double                 y,
                                   double                 room)
{
  const GdkRGBA background = { 0, 0, 0, 0.6f };
  const GdkRGBA white = { 1, 1, 1, 0.95f };
  PangoRectangle extents;
  double width;

  if (text != NULL) {
    pango_layout_set_text(layout, text, -1);
    pango_layout_get_pixel_extents(layout, NULL, &extents);
    width = extents.width + 10;
  } else {
    width = 18;
  }
  if (width > room)
    return 0;

  waytator_video_timeline_append_rounded(snapshot,
                                         &GRAPHENE_RECT_INIT(x, y, width, WAYTATOR_TIMELINE_BADGE_HEIGHT),
                                         5,
                                         &background);
  if (text != NULL) {
    gtk_snapshot_save(snapshot);
    gtk_snapshot_translate(snapshot,
                           &GRAPHENE_POINT_INIT(x + 5,
                                                y + (WAYTATOR_TIMELINE_BADGE_HEIGHT - extents.height) / 2.0 - extents.y));
    gtk_snapshot_append_layout(snapshot, layout, &white);
    gtk_snapshot_restore(snapshot);
  } else {
    waytator_video_timeline_draw_icon(self, snapshot, icon, x + 3, y + 2, 12, &white);
  }

  return width;
}

//numbers for badges, without the zeros a fixed number of decimals would leave
static void
waytator_video_timeline_format_number(double  value,
                                      char   *buffer,
                                      gsize   size)
{
  char *end;

  g_snprintf(buffer, size, "%.2f", value);
  end = buffer + strlen(buffer) - 1;
  while (end > buffer && *end == '0')
    *end-- = '\0';
  if (end > buffer && !g_ascii_isdigit(*end))
    *end = '\0';
}

//the bounds a block is drawn in, cut short well outside left and right so far off ends stay precise
static gboolean
waytator_video_timeline_block_bounds(WaytatorVideoTimeline *self,
                                     int                    rail,
                                     guint                  index,
                                     double                 left,
                                     double                 right,
                                     GskRoundedRect        *bounds)
{
  GArray *blocks = self->blocks[rail];
  const WaytatorVideoRailBlock *block = waytator_video_timeline_block(blocks, index);
  const graphene_rect_t *row = &self->rails[rail];
  const gboolean cut_before = !waytator_video_timeline_block_continues(self->state, blocks, index);
  const gboolean cut_after = !waytator_video_timeline_block_continues(self->state, blocks, index + 1);
  double x0 = waytator_video_timeline_x(self, block->start) + (cut_before ? WAYTATOR_TIMELINE_CUT_GAP : 0.5);
  double x1 = waytator_video_timeline_x(self, block->end) - (cut_after ? WAYTATOR_TIMELINE_CUT_GAP : 0.5);
  const double margin = 2 * WAYTATOR_TIMELINE_RADIUS + 4;
  float before;
  float after;

  //even a block thinner than its gaps keeps a sliver
  x1 = MAX(x1, x0 + 1);
  if (x1 < left || x0 > right)
    return FALSE;

  x0 = MAX(x0, left - margin);
  x1 = MIN(x1, right + margin);
  before = cut_before ? MIN(WAYTATOR_TIMELINE_RADIUS, (x1 - x0) / 2) : 0;
  after = cut_after ? MIN(WAYTATOR_TIMELINE_RADIUS, (x1 - x0) / 2) : 0;
  gsk_rounded_rect_init(bounds,
                        &GRAPHENE_RECT_INIT(x0, row->origin.y, x1 - x0, row->size.height),
                        &GRAPHENE_SIZE_INIT(before, before),
                        &GRAPHENE_SIZE_INIT(after, after),
                        &GRAPHENE_SIZE_INIT(after, after),
                        &GRAPHENE_SIZE_INIT(before, before));
  return TRUE;
}

//whether there are more lanes than the rail shows
static gboolean
waytator_video_timeline_lanes_overflow(WaytatorVideoTimeline *self)
{
  return waytator_video_timeline_farthest(self) > 0;
}

//where the chips of the rail end and its scroll bar begins, if it has one
static double
waytator_video_timeline_chips_end(WaytatorVideoTimeline *self)
{
  return gtk_widget_get_width(GTK_WIDGET(self))
       - (waytator_video_timeline_lanes_overflow(self) ? WAYTATOR_TIMELINE_LANES_BAR_ZONE : 0);
}

//keeps what is drawn of the lanes on their rail, with a pixel above and below for the ring around a chip
static void
waytator_video_timeline_push_lanes_clip(WaytatorVideoTimeline *self,
                                        GtkSnapshot           *snapshot)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];

  gtk_snapshot_push_clip(snapshot,
                         &GRAPHENE_RECT_INIT(self->gutter,
                                             rail->origin.y - 1,
                                             waytator_video_timeline_chips_end(self) - self->gutter,
                                             rail->size.height + 2));
}

//NULL when neither end of the chip was dragged
static WaytatorTimelineHold *
waytator_video_timeline_find_hold(WaytatorVideoTimeline   *self,
                                  const WaytatorVideoChip *chip)
{
  for (guint i = 0; i < self->holds->len; i++) {
    WaytatorTimelineHold *hold = &g_array_index(self->holds, WaytatorTimelineHold, i);

    for (guint j = 0; j < chip->n_ids; j++) {
      if (chip->ids[j] == hold->id)
        return hold;
    }
  }

  return NULL;
}

//how far down the pointer has taken what it moves, going by the lanes, which can have scrolled since
static double
waytator_video_timeline_dragged_down(WaytatorVideoTimeline *self)
{
  return self->drag.y - self->drag.start_y + self->scrolled - self->drag.start_scrolled;
}

//how far from its lane a chip is drawn while it is moved. it stays with the pointer, but in sight at the edges of the rail
static double
waytator_video_timeline_carried_by(WaytatorVideoTimeline *self)
{
  const WaytatorVideoChip *held = self->drag.lanes != NULL
                                ? waytator_video_lanes_find(self->drag.lanes, self->drag.hit.object)
                                : NULL;
  double top;

  if (held == NULL)
    return 0;

  top = held->lane * WAYTATOR_VIDEO_LANE_STEP - self->scrolled;
  return CLAMP(top + waytator_video_timeline_dragged_down(self),
               -WAYTATOR_TIMELINE_CHIP_OVERHANG,
               self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS].size.height
               - WAYTATOR_VIDEO_LANE_HEIGHT + WAYTATOR_TIMELINE_CHIP_OVERHANG) - top;
}

//where a chip is drawn from and to. a short one stays wide enough to be seen
static void
waytator_video_timeline_chip_ends(WaytatorVideoTimeline   *self,
                                  const WaytatorVideoChip *chip,
                                  double                  *left,
                                  double                  *right)
{
  const WaytatorTimelineHold *hold = waytator_video_timeline_find_hold(self, chip);

  *left = waytator_video_timeline_x(self, chip->start) + WAYTATOR_TIMELINE_CUT_GAP;
  *right = waytator_video_timeline_x(self, chip->end) - WAYTATOR_TIMELINE_CUT_GAP;
  if (hold != NULL && hold->at_end) {
    *right += hold->beyond;
    *left = MIN(*left, *right - WAYTATOR_TIMELINE_CHIP_MIN_WIDTH);
  } else {
    *left -= hold != NULL ? hold->beyond : 0;
    *right = MAX(*right, *left + WAYTATOR_TIMELINE_CHIP_MIN_WIDTH);
  }
}

//from now on the end of a chip that isn't dragged stays exactly where it is seen
static void
waytator_video_timeline_hold_end(WaytatorVideoTimeline   *self,
                                 const WaytatorVideoChip *chip,
                                 gboolean                 at_end)
{
  WaytatorTimelineHold *hold = waytator_video_timeline_find_hold(self, chip);
  WaytatorTimelineHold next = { chip->ids[0], at_end, 0, chip->start, chip->end };
  double left;
  double right;

  waytator_video_timeline_chip_ends(self, chip, &left, &right);
  next.beyond = at_end
              ? right - (waytator_video_timeline_x(self, chip->end) - WAYTATOR_TIMELINE_CUT_GAP)
              : waytator_video_timeline_x(self, chip->start) + WAYTATOR_TIMELINE_CUT_GAP - left;
  if (hold != NULL)
    *hold = next;
  else
    g_array_append_val(self->holds, next);
}

static gboolean
waytator_video_timeline_chip_selected(WaytatorVideoTimeline   *self,
                                      const WaytatorVideoChip *chip)
{
  for (guint i = 0; i < chip->n_ids; i++) {
    if (waytator_video_timeline_has_id(self->selected, chip->ids[i]))
      return TRUE;
  }

  return FALSE;
}

//whether a chip is on its way with the pointer, which lifts it over any others where it passes
static gboolean
waytator_video_timeline_chip_carried(WaytatorVideoTimeline   *self,
                                     const WaytatorVideoChip *chip)
{
  return self->drag.moved
      && waytator_video_timeline_drags_objects(self)
      && waytator_video_timeline_chip_selected(self, chip);
}

//the rectangle a chip is drawn in on its lane, which can be scrolled out of view, or where it is being moved. cut short far
//outside the timeline, or its nearer end would be off by pixels when the other one is a long way away
static void
waytator_video_timeline_chip_bounds(WaytatorVideoTimeline   *self,
                                    const WaytatorVideoChip *chip,
                                    graphene_rect_t         *bounds)
{
  const double far = gtk_widget_get_width(GTK_WIDGET(self)) + 1000;
  const gboolean moved = self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE
                      && waytator_video_timeline_chip_carried(self, chip);
  double left;
  double right;

  waytator_video_timeline_chip_ends(self, chip, &left, &right);
  left = CLAMP(left, -1000, far);
  right = CLAMP(right, -1000, far);
  //on whole pixels, so its edges are sharp
  *bounds = GRAPHENE_RECT_INIT(left,
                               self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS].origin.y
                               + chip->lane * WAYTATOR_VIDEO_LANE_STEP - round(self->scrolled)
                               + (moved ? round(waytator_video_timeline_carried_by(self)) : 0),
                               right - left,
                               WAYTATOR_VIDEO_LANE_HEIGHT);
}

//as round as a block, or less when it is too narrow for that
static double
waytator_video_timeline_chip_radius(const graphene_rect_t *bounds)
{
  return MIN(WAYTATOR_TIMELINE_RADIUS, bounds->size.width / 2);
}

//where the handle on an end of a chip goes: at the cut that the chip leaves its gap to, or that much outside one that is
//drawn longer than it is
static double
waytator_video_timeline_chip_handle_x(const graphene_rect_t *bounds,
                                      gboolean               at_start)
{
  return at_start
         ? bounds->origin.x - WAYTATOR_TIMELINE_CUT_GAP
         : bounds->origin.x + bounds->size.width + WAYTATOR_TIMELINE_CUT_GAP;
}

static WaytatorTimelineDragMode
waytator_video_timeline_chip_end_mode(const WaytatorTimelineHit *hit)
{
  return hit->at_start ? WAYTATOR_TIMELINE_DRAG_OBJECT_START : WAYTATOR_TIMELINE_DRAG_OBJECT_END;
}

//the picture as the edit shows it, cropped, turned and flipped, fitted to the height of the tile
static void
waytator_video_timeline_draw_thumbnail(WaytatorVideoTimeline      *self,
                                       GtkSnapshot                *snapshot,
                                       const WaytatorVideoSegment *segment,
                                       const graphene_rect_t      *tile,
                                       guint                       frame)
{
  const WaytatorVideoCrop crop = waytator_video_state_get_crop(self->state);
  const int rotation = waytator_video_state_get_rotation(self->state);
  const int source_width = waytator_video_state_get_source_width(self->state);
  const int source_height = waytator_video_state_get_source_height(self->state);
  g_autoptr(GdkTexture) texture = NULL;
  guint shown_frame = frame;
  double width;
  double upright_width;
  double upright_height;
  double scale_x;
  double scale_y;
  int output_width;
  int output_height;

  texture = self->sources.thumbnail(self->sources_data, frame, &shown_frame);
  if (texture == NULL)
    return;

  waytator_video_state_get_output_size(self->state, &output_width, &output_height);
  width = tile->size.height * MAX(output_width, 1) / MAX(output_height, 1);
  upright_width = rotation % 2 == 1 ? tile->size.height : width;
  upright_height = rotation % 2 == 1 ? width : tile->size.height;
  scale_x = upright_width / MAX(crop.width, 1);
  scale_y = upright_height / MAX(crop.height, 1);

  //most pictures are neither turned nor flipped and need no transform, which also keeps the nodes simple
  //enough for every renderer
  if (!segment->flip_horizontal && !segment->flip_vertical && rotation == 0) {
    const graphene_rect_t picture = GRAPHENE_RECT_INIT(tile->origin.x + (tile->size.width - width) / 2,
                                                       tile->origin.y,
                                                       width,
                                                       tile->size.height);
    graphene_rect_t shown;

    if (!graphene_rect_intersection(tile, &picture, &shown))
      return;

    gtk_snapshot_push_clip(snapshot, &shown);
    gtk_snapshot_append_scaled_texture(snapshot,
                                       texture,
                                       GSK_SCALING_FILTER_LINEAR,
                                       &GRAPHENE_RECT_INIT(picture.origin.x - crop.x * scale_x,
                                                           picture.origin.y - crop.y * scale_y,
                                                           source_width * scale_x,
                                                           source_height * scale_y));
    gtk_snapshot_pop(snapshot);
    return;
  }

  gtk_snapshot_push_clip(snapshot, tile);
  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot,
                         &GRAPHENE_POINT_INIT(tile->origin.x + tile->size.width / 2,
                                              tile->origin.y + tile->size.height / 2));
  gtk_snapshot_scale(snapshot, segment->flip_horizontal ? -1 : 1, segment->flip_vertical ? -1 : 1);
  gtk_snapshot_rotate(snapshot, 90 * rotation);
  gtk_snapshot_push_clip(snapshot,
                         &GRAPHENE_RECT_INIT(-upright_width / 2, -upright_height / 2, upright_width, upright_height));
  gtk_snapshot_append_scaled_texture(snapshot,
                                     texture,
                                     GSK_SCALING_FILTER_LINEAR,
                                     &GRAPHENE_RECT_INIT(-upright_width / 2 - crop.x * scale_x,
                                                         -upright_height / 2 - crop.y * scale_y,
                                                         source_width * scale_x,
                                                         source_height * scale_y));
  gtk_snapshot_pop(snapshot);
  gtk_snapshot_restore(snapshot);
  gtk_snapshot_pop(snapshot);
}


//how loud a sample sounds rather than how big it is, over 48 dB down to silence, so a quiet voice still
//fills the rail. gain is what the segment's volume does to it
static double
waytator_video_timeline_loudness(float  sample,
                                 double gain)
{
  const double level = fabs(sample) * gain;

  if (level <= 0.0)
    return 0.0;

  return CLAMP((20.0 * log10(MIN(level, 1.0)) + 48.0) / 48.0, 0.0, 1.0) * (sample < 0 ? -1.0 : 1.0);
}
static void
waytator_video_timeline_draw_waveform(WaytatorVideoTimeline *self,
                                      GtkSnapshot           *snapshot,
                                      guint                  index,
                                      const graphene_rect_t *bounds,
                                      double                 left,
                                      double                 right,
                                      const GdkRGBA         *color)
{
  const WaytatorVideoRailBlock *block = waytator_video_timeline_block(self->blocks[WAYTATOR_VIDEO_RAIL_AUDIO], index);
  const double gain = pow(10.0, waytator_video_state_get_segment(self->state, block->first)->volume / 20.0);
  const graphene_rect_t *row = &self->rails[WAYTATOR_VIDEO_RAIL_AUDIO];
  const double block_left = waytator_video_timeline_x(self, block->start);
  //a column a device pixel wide, so the sound stays sharp on a scaled screen
  const double width = 1.0 / gtk_widget_get_scale_factor(GTK_WIDGET(self));
  const gint64 n_columns = MAX(1, (gint64) ceil((block->end - block->start) / self->scale / width));
  const gint64 first = CLAMP((gint64) floor((MAX(left, bounds->origin.x) - block_left) / width), 0, n_columns);
  const gint64 end = CLAMP((gint64) ceil((MIN(right, bounds->origin.x + bounds->size.width) - block_left) / width),
                           0,
                           n_columns);
  const double middle = row->origin.y + row->size.height / 2;
  const double height = row->size.height / 2 - 3;
  const WaytatorTimelinePeaks *peaks;
  GskPathBuilder *builder;
  GskPath *path;

  if (end <= first || !self->has_sources || self->sources.peaks == NULL)
    return;

  peaks = waytator_video_timeline_peaks(self, index, first, end, n_columns, self->scale * width);
  if (!peaks->has_sound)
    return;

  //the top runs out along the highest samples and the bottom comes back along the lowest
  builder = gsk_path_builder_new();
  for (gint64 column = first; column < end; column++) {
    const double top = middle - waytator_video_timeline_loudness(peaks->maximum[column - peaks->first], gain) * height - 0.5;

    if (column == first)
      gsk_path_builder_move_to(builder, block_left + column * width, top);
    gsk_path_builder_line_to(builder, block_left + (column + 0.5) * width, top);
    if (column == end - 1)
      gsk_path_builder_line_to(builder, block_left + (column + 1) * width, top);
  }
  for (gint64 column = end - 1; column >= first; column--) {
    const double bottom = middle - waytator_video_timeline_loudness(peaks->minimum[column - peaks->first], gain) * height + 0.5;

    if (column == end - 1)
      gsk_path_builder_line_to(builder, block_left + (column + 1) * width, bottom);
    gsk_path_builder_line_to(builder, block_left + (column + 0.5) * width, bottom);
    if (column == first)
      gsk_path_builder_line_to(builder, block_left + column * width, bottom);
  }
  gsk_path_builder_close(builder);
  path = gsk_path_builder_free_to_path(builder);
  gtk_snapshot_append_fill(snapshot, path, GSK_FILL_RULE_WINDING, color);
  gsk_path_unref(path);
}

static void
waytator_video_timeline_draw_block(WaytatorVideoTimeline         *self,
                                   GtkSnapshot                   *snapshot,
                                   const WaytatorTimelinePalette *palette,
                                   PangoLayout                   *layout,
                                   int                            rail,
                                   guint                          index,
                                   double                         left,
                                   double                         right)
{
  const WaytatorVideoRailBlock *block = waytator_video_timeline_block(self->blocks[rail], index);
  const WaytatorVideoSegment *segment = waytator_video_state_get_segment(self->state, block->first);
  const float border_widths[4] = { 1, 1, 1, 1 };
  GskRoundedRect bounds;
  GdkRGBA background;
  GdkRGBA border;
  double x;
  double y;
  double room;
  double used;
  char text[32];

  if (!waytator_video_timeline_block_bounds(self, rail, index, left, right, &bounds))
    return;

  if (rail == WAYTATOR_VIDEO_RAIL_VIDEO) {
    background = waytator_video_timeline_alpha(&palette->foreground, 0.1f);
    border = waytator_video_timeline_alpha(&palette->foreground, 0.16f);
  } else if (segment->mute) {
    background = waytator_video_timeline_alpha(&palette->foreground, 0.05f);
    border = waytator_video_timeline_alpha(&palette->foreground, 0.12f);
  } else {
    background = waytator_video_timeline_alpha(&palette->accent, 0.18f);
    border = waytator_video_timeline_alpha(&palette->accent, 0.4f);
  }

  gtk_snapshot_push_rounded_clip(snapshot, &bounds);
  gtk_snapshot_append_color(snapshot, &background, &bounds.bounds);
  if (rail == WAYTATOR_VIDEO_RAIL_VIDEO && self->has_sources && self->sources.thumbnail != NULL) {
    g_autoptr(GArray) tiles = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineTile));

    waytator_video_timeline_block_tiles(self,
                                        block,
                                        MAX(left, bounds.bounds.origin.x),
                                        MIN(right, bounds.bounds.origin.x + bounds.bounds.size.width),
                                        tiles);
    for (guint i = 0; i < tiles->len; i++) {
      const WaytatorTimelineTile *tile = &g_array_index(tiles, WaytatorTimelineTile, i);

      waytator_video_timeline_draw_thumbnail(self,
                                             snapshot,
                                             segment,
                                             &GRAPHENE_RECT_INIT(tile->x,
                                                                 bounds.bounds.origin.y,
                                                                 tile->width,
                                                                 bounds.bounds.size.height),
                                             tile->frame);
    }
  } else if (rail == WAYTATOR_VIDEO_RAIL_AUDIO) {
    const GdkRGBA wave = segment->mute
                       ? waytator_video_timeline_alpha(&palette->foreground, 0.12f)
                       : waytator_video_timeline_alpha(&palette->accent, 0.9f);

    waytator_video_timeline_draw_waveform(self, snapshot, index, &bounds.bounds, left, right, &wave);
    if (segment->mute) {
      const GdkRGBA line = waytator_video_timeline_alpha(&palette->foreground, 0.45f);
      const graphene_rect_t *row = &self->rails[WAYTATOR_VIDEO_RAIL_AUDIO];

      gtk_snapshot_append_color(snapshot,
                                &line,
                                &GRAPHENE_RECT_INIT(bounds.bounds.origin.x,
                                                    floor(row->origin.y + row->size.height / 2),
                                                    bounds.bounds.size.width,
                                                    1));
    }
  }
  gtk_snapshot_pop(snapshot);
  gtk_snapshot_append_border(snapshot,
                             &bounds,
                             border_widths,
                             (GdkRGBA[4]) { border, border, border, border });

  //badges stay at the visible start of a block that runs off the left
  x = MAX(bounds.bounds.origin.x, left) + 4;
  y = bounds.bounds.origin.y + 4;
  room = MIN(bounds.bounds.origin.x + bounds.bounds.size.width, right) - 4 - x;
  if (room < 18 || bounds.bounds.size.height < WAYTATOR_TIMELINE_BADGE_HEIGHT + 4)
    return;

  if (rail == WAYTATOR_VIDEO_RAIL_VIDEO) {
    if (segment->speed != 1.0) {
      waytator_video_timeline_format_number(segment->speed, text, sizeof text - 3);
      g_strlcat(text, "×", sizeof text);
      used = waytator_video_timeline_draw_badge(self, snapshot, layout, text, NULL, x, y, room);
      x += used + 3;
      room -= used + 3;
    }
    if (segment->flip_horizontal) {
      used = waytator_video_timeline_draw_badge(self,
                                                snapshot,
                                                layout,
                                                NULL,
                                                "object-flip-horizontal-symbolic",
                                                x,
                                                y,
                                                room);
      x += used + 3;
      room -= used + 3;
    }
    if (segment->flip_vertical)
      waytator_video_timeline_draw_badge(self,
                                         snapshot,
                                         layout,
                                         NULL,
                                         "object-flip-vertical-symbolic",
                                         x,
                                         y,
                                         room);
  } else {
    if (segment->mute) {
      used = waytator_video_timeline_draw_badge(self,
                                                snapshot,
                                                layout,
                                                NULL,
                                                "audio-volume-muted-symbolic",
                                                x,
                                                y,
                                                room);
      x += used + 3;
      room -= used + 3;
    }
    //a real minus, the hyphen reads as a dash next to the plus
    if (segment->volume != 0.0 && !segment->mute) {
      g_strlcpy(text, segment->volume > 0 ? "+" : "−", sizeof text);
      waytator_video_timeline_format_number(fabs(segment->volume), text + strlen(text), sizeof text - strlen(text) - 3);
      g_strlcat(text, " dB", sizeof text);
      used = waytator_video_timeline_draw_badge(self, snapshot, layout, text, NULL, x, y, room);
      x += used + 3;
      room -= used + 3;
    }
    if (segment->pitch != 0.0) {
      g_strlcpy(text, segment->pitch > 0 ? "+" : "−", sizeof text);
      waytator_video_timeline_format_number(fabs(segment->pitch), text + strlen(text), sizeof text - strlen(text) - 3);
      g_strlcat(text, " st", sizeof text);
      waytator_video_timeline_draw_badge(self, snapshot, layout, text, NULL, x, y, room);
    }
  }
}

static void
waytator_video_timeline_draw_rail(WaytatorVideoTimeline         *self,
                                  GtkSnapshot                   *snapshot,
                                  const WaytatorTimelinePalette *palette,
                                  PangoLayout                   *layout,
                                  int                            rail,
                                  double                         left,
                                  double                         right)
{
  GArray *blocks = self->blocks[rail];
  guint first;
  guint last;

  if (blocks == NULL || blocks->len == 0 || right <= left)
    return;

  waytator_video_timeline_visible_blocks(self, blocks, left, right, &first, &last);
  for (guint i = first; i <= last; i++)
    waytator_video_timeline_draw_block(self, snapshot, palette, layout, rail, i, left, right);
}

//what a color is as bright as, from 0 to 1
static float
waytator_video_timeline_brightness(const GdkRGBA *color)
{
  return 0.299f * color->red + 0.587f * color->green + 0.114f * color->blue;
}

//the color a drawing goes by: its line's, or its fill's when there is no line to see. how see-through it is doesn't
//count, a faint highlighter is still yellow. FALSE for a blur, which has none
static gboolean
waytator_video_timeline_stroke_color(const WaytatorStroke *stroke,
                                     GdkRGBA              *color)
{
  const gboolean filled = (stroke->tool == WAYTATOR_TOOL_RECTANGLE || stroke->tool == WAYTATOR_TOOL_CIRCLE)
                       && stroke->a <= 0.0 && stroke->fill_a > 0.0;

  if (stroke->tool == WAYTATOR_TOOL_BLUR)
    return FALSE;

  *color = filled
         ? (GdkRGBA) { stroke->fill_r, stroke->fill_g, stroke->fill_b, 1 }
         : (GdkRGBA) { stroke->r, stroke->g, stroke->b, 1 };
  return TRUE;
}

//a color as far toward the text's as it takes to stand out from the backdrop, so black shows on a dark theme and white
//on a light one. gives whether that changed it
static gboolean
waytator_video_timeline_make_legible(const WaytatorTimelinePalette *palette,
                                     GdkRGBA                       *color)
{
  const float text = waytator_video_timeline_brightness(&palette->foreground);
  const float own = waytator_video_timeline_brightness(color);
  const float wanted = text > 0.5f ? 0.45f : 0.6f;
  float share;

  if (text > 0.5f ? own >= wanted : own <= wanted)
    return FALSE;

  share = CLAMP((wanted - own) / (text - own), 0, 1);
  color->red += (palette->foreground.red - color->red) * share;
  color->green += (palette->foreground.green - color->green) * share;
  color->blue += (palette->foreground.blue - color->blue) * share;
  return TRUE;
}

//what a text or a shortcut says, all on one line however many it has on the video. NULL for anything else
static char *
waytator_video_timeline_chip_words(const WaytatorVideoChip *chip)
{
  const WaytatorStroke *stroke = waytator_video_object_get_stroke(chip->object);

  if ((stroke->tool != WAYTATOR_TOOL_TEXT && stroke->tool != WAYTATOR_TOOL_KEYS) || stroke->text == NULL)
    return NULL;

  return g_strstrip(g_strdelimit(g_strdup(stroke->text), "\n\r\t", ' '));
}

//a word written by hand says how many strokes it has, a text what is written, and a shortcut what it does before what it is:
//those of a desktop all begin with the same key, which is as far as a short chip gets. the icon says everything there is to
//say about the rest, which leaves this empty
static void
waytator_video_timeline_set_label(PangoLayout             *layout,
                                  const WaytatorVideoChip *chip)
{
  g_autofree char *text = NULL;

  if (chip->n_ids > 1) {
    g_autofree char *shortest = g_strdup_printf("%u str…", chip->n_ids);

    //a number on its own doesn't say what of, and one cut short would be another number
    pango_layout_set_text(layout, shortest, -1);
    if (!pango_layout_is_ellipsized(layout))
      text = g_strdup_printf("%u strokes", chip->n_ids);
  } else {
    text = waytator_video_timeline_chip_words(chip);
    if (text != NULL && waytator_video_object_get_stroke(chip->object)->tool == WAYTATOR_TOOL_KEYS) {
      g_autofree char *label = NULL;
      g_autoptr(GArray) keys = waytator_keys_parse_with_label(text, &label);

      if (label != NULL) {
        g_autofree char *shortcut = waytator_keys_print(keys);

        g_free(text);
        text = g_strdup_printf("%s, %s", label, shortcut);
      }
    }
  }
  pango_layout_set_text(layout, text != NULL ? text : "", -1);
}

//cut short well outside left and right, like the blocks. FALSE when none of it is in between
static gboolean
waytator_video_timeline_cut_chip(graphene_rect_t *bounds,
                                 double           left,
                                 double           right)
{
  const double margin = 2 * WAYTATOR_TIMELINE_RADIUS + 4;
  const double x0 = MAX(bounds->origin.x, left - margin);
  const double x1 = MIN(bounds->origin.x + bounds->size.width, right + margin);

  if (bounds->origin.x > right || bounds->origin.x + bounds->size.width < left)
    return FALSE;

  bounds->origin.x = x0;
  bounds->size.width = x1 - x0;
  return TRUE;
}

//under a chip's color, so what the chip covers doesn't show through it and it reads the same on any backdrop
static GdkRGBA
waytator_video_timeline_chip_base(const WaytatorTimelinePalette *palette)
{
  return waytator_video_timeline_brightness(&palette->foreground) > 0.5f
         ? (GdkRGBA) { 0.16f, 0.16f, 0.175f, 1 }
         : (GdkRGBA) { 0.97f, 0.97f, 0.975f, 1 };
}

//marks a chip as selected. a ring half outside it above and below, where there is no more room, and all of it outside at
//its ends, where it would fill a narrow one. a line inside the ring keeps the two apart, for a chip in the accent color. it
//is the same for every width, or the ring would step sideways at both ends when one of them is dragged
static void
waytator_video_timeline_draw_chip_ring(GtkSnapshot                   *snapshot,
                                       const WaytatorTimelinePalette *palette,
                                       graphene_rect_t                bounds,
                                       double                         left,
                                       double                         right)
{
  const GdkRGBA *accent = &palette->accent;
  const GdkRGBA base = waytator_video_timeline_chip_base(palette);
  GskRoundedRect ring;

  if (!waytator_video_timeline_cut_chip(&bounds, left, right))
    return;

  gsk_rounded_rect_init_from_rect(&ring, &bounds, waytator_video_timeline_chip_radius(&bounds));
  gsk_rounded_rect_shrink(&ring, -1, -2, -1, -2);
  gtk_snapshot_append_border(snapshot,
                             &ring,
                             (float[4]) { 2, 2, 2, 2 },
                             (GdkRGBA[4]) { *accent, *accent, *accent, *accent });
  gsk_rounded_rect_shrink(&ring, 2, 2, 2, 2);
  gtk_snapshot_append_border(snapshot,
                             &ring,
                             (float[4]) { 1, 1, 1, 1 },
                             (GdkRGBA[4]) { base, base, base, base });
}

//the tool of a chip in the middle of what is in its color, if that has room for it
static void
waytator_video_timeline_draw_mark(WaytatorVideoTimeline *self,
                                  GtkSnapshot           *snapshot,
                                  WaytatorTool           tool,
                                  const graphene_rect_t *area,
                                  const GdkRGBA         *color)
{
  const double room = MIN(area->size.width, area->size.height);
  const int size = room >= 14 ? 12 : room >= 10 ? 10 : 8;
  const GdkRGBA mark = waytator_video_timeline_brightness(color) > 0.6f
                     ? (GdkRGBA) { 0, 0, 0, 0.8f }
                     : (GdkRGBA) { 1, 1, 1, 0.95f };

  if (room < size)
    return;

  waytator_video_timeline_draw_icon(self,
                                    snapshot,
                                    waytator_annotate_get_icon_name(tool),
                                    area->origin.x + (area->size.width - size) / 2,
                                    area->origin.y + (area->size.height - size) / 2,
                                    size,
                                    &mark);
}

//a chip with its icon and its words on as much of it as is in view
static void
waytator_video_timeline_draw_chip(WaytatorVideoTimeline         *self,
                                  GtkSnapshot                   *snapshot,
                                  const WaytatorTimelinePalette *palette,
                                  PangoLayout                   *layout,
                                  const WaytatorVideoChip       *chip,
                                  graphene_rect_t                bounds,
                                  double                         left,
                                  double                         right)
{
  const WaytatorStroke *stroke = waytator_video_object_get_stroke(chip->object);
  const GdkRGBA base = waytator_video_timeline_chip_base(palette);
  const GdkRGBA shadow = { 0, 0, 0, 0.45f };
  const double inset = WAYTATOR_TIMELINE_CHIP_INSET;
  const double size = WAYTATOR_TIMELINE_CHIP_BADGE;
  graphene_rect_t badge;
  GskRoundedRect outline;
  GskRoundedRect rounded;
  GdkRGBA color;
  GdkRGBA tint;
  GdkRGBA border;
  gboolean faint;
  gboolean narrow;
  double radius;
  double x;
  double room;

  if (!waytator_video_timeline_cut_chip(&bounds, left, right))
    return;

  if (!waytator_video_timeline_stroke_color(stroke, &color)) {
    color = palette->foreground;
    color.alpha = 1;
  }
  tint = color;
  faint = waytator_video_timeline_make_legible(palette, &tint);
  border = waytator_video_timeline_alpha(&tint, 0.65f);
  radius = waytator_video_timeline_chip_radius(&bounds);
  gsk_rounded_rect_init_from_rect(&outline, &bounds, radius);

  //the badge is the color as it is, at the start of what can be seen of the chip
  x = MAX(bounds.origin.x, left) + inset;
  room = MIN(bounds.origin.x + bounds.size.width, right) - inset - x;
  badge = GRAPHENE_RECT_INIT(x, bounds.origin.y + inset, size, size);
  narrow = bounds.size.width < size + 2 * inset;

  //one that is only made longer or shorter lies where it did
  if (waytator_video_timeline_chip_carried(self, chip) && self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE)
    gtk_snapshot_append_outset_shadow(snapshot, &outline, &shadow, 0, 2, 0, 6);
  gtk_snapshot_push_rounded_clip(snapshot, &outline);
  gtk_snapshot_append_color(snapshot, &base, &bounds);
  if (narrow) {
    //too narrow for a badge, so all of it is one
    gtk_snapshot_append_color(snapshot, &color, &bounds);
  } else {
    const GdkRGBA fill = waytator_video_timeline_alpha(&tint, 0.24f);

    gtk_snapshot_append_color(snapshot, &fill, &bounds);
  }
  gtk_snapshot_pop(snapshot);
  //the ring of a selected one is all the edge it needs
  if (!waytator_video_timeline_chip_selected(self, chip))
    gtk_snapshot_append_border(snapshot,
                               &outline,
                               (float[4]) { 1, 1, 1, 1 },
                               (GdkRGBA[4]) { border, border, border, border });
  if (narrow) {
    graphene_rect_inset_r(&bounds, 1, 0, &badge);
    waytator_video_timeline_draw_mark(self, snapshot, stroke->tool, &badge, &color);
    return;
  }
  //one that runs off the left shows its badge for as long as there is room for it
  if (room < size)
    return;

  gsk_rounded_rect_init_from_rect(&rounded, &badge, radius - inset / 2);
  gtk_snapshot_push_rounded_clip(snapshot, &rounded);
  gtk_snapshot_append_color(snapshot, &color, &badge);
  gtk_snapshot_pop(snapshot);
  if (faint) {
    const GdkRGBA rim = waytator_video_timeline_alpha(&tint, 0.8f);

    gtk_snapshot_append_border(snapshot,
                               &rounded,
                               (float[4]) { 1, 1, 1, 1 },
                               (GdkRGBA[4]) { rim, rim, rim, rim });
  }
  waytator_video_timeline_draw_mark(self, snapshot, stroke->tool, &badge, &color);

  x += size + 4;
  room -= size + 4 + 4;
  if (room >= 14) {
    const GdkRGBA text = waytator_video_timeline_alpha(&palette->foreground, 0.92f);
    PangoRectangle extents;

    pango_layout_set_width(layout, (int) (room * PANGO_SCALE));
    waytator_video_timeline_set_label(layout, chip);
    pango_layout_get_pixel_extents(layout, NULL, &extents);
    gtk_snapshot_save(snapshot);
    gtk_snapshot_translate(snapshot,
                           &GRAPHENE_POINT_INIT(x, bounds.origin.y + round((bounds.size.height - extents.height) / 2)));
    gtk_snapshot_append_layout(snapshot, layout, &text);
    gtk_snapshot_restore(snapshot);
  }
}

//what the chips on the rail fade by toward the end that there are more behind, as a mask over them
static void
waytator_video_timeline_draw_lanes_fade(WaytatorVideoTimeline *self,
                                        GtkSnapshot           *snapshot)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double farthest = waytator_video_timeline_farthest(self);
  const double top = rail->origin.y - 1;
  const double height = rail->size.height + 2;
  //less of a rail for one lane, whose chips have to be read too
  const double fade = MIN(WAYTATOR_TIMELINE_LANES_FADE, height / 4);
  //grows with the first pixels there are to scroll, so it doesn't come all at once
  const float above = MIN(self->scrolled / fade, 1);
  const float below = MIN((farthest - self->scrolled) / fade, 1);
  const float part = fade / height;
  const GskColorStop stops[] = {
    { 0, { 0, 0, 0, 1 - 0.8f * above } },
    { part, { 0, 0, 0, 1 } },
    { 1 - part, { 0, 0, 0, 1 } },
    { 1, { 0, 0, 0, 1 - 0.8f * below } },
  };

  gtk_snapshot_append_linear_gradient(snapshot,
                                      &GRAPHENE_RECT_INIT(self->gutter,
                                                          top,
                                                          waytator_video_timeline_chips_end(self) - self->gutter,
                                                          height),
                                      &GRAPHENE_POINT_INIT(0, top),
                                      &GRAPHENE_POINT_INIT(0, top + height),
                                      stops,
                                      G_N_ELEMENTS(stops));
}

//where what is dragged comes down: a lane that has room for it lights up, with the place it takes there, and a line between
//two of them opens a new one. lines is for one of the two, since the lines go over the other chips and the lanes under them
static void
waytator_video_timeline_draw_landings(WaytatorVideoTimeline         *self,
                                      GtkSnapshot                   *snapshot,
                                      const WaytatorTimelinePalette *palette,
                                      gboolean                       lines)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double left = self->gutter;
  const double right = waytator_video_timeline_chips_end(self);
  const GdkRGBA light = waytator_video_timeline_alpha(&palette->accent, 0.2f);
  const GdkRGBA place = waytator_video_timeline_alpha(&palette->accent, 0.35f);
  const GdkRGBA rim = { 0, 0, 0, 0.45f };
  const GArray *objects = self->drag.objects;
  g_autoptr(GArray) lit = g_array_new(FALSE, FALSE, sizeof(int));

  if (!self->drag.moved || self->drag.landings == NULL || !waytator_video_timeline_drags_objects(self))
    return;

  for (guint i = 0; i < objects->len; i++) {
    const guint id = g_array_index(objects, WaytatorVideoObjectTimes, i).id;
    const WaytatorVideoChip *chip = waytator_video_lanes_find(self->lanes, id);
    const int landing = self->drag.landings[i];
    const gboolean opens = landing % 2 != 0;
    gboolean first = TRUE;
    graphene_rect_t bounds;
    double y;

    //the strokes of a word are one chip, and one that is only made longer shows by itself where it is on its own lane
    if (chip == NULL || chip->ids[0] != id || opens != lines
        || (self->drag.mode != WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE && landing == 2 * (int) chip->lane))
      continue;

    for (guint j = 0; j < lit->len; j++)
      first &= g_array_index(lit, int, j) != landing;
    g_array_append_val(lit, landing);

    waytator_video_timeline_chip_bounds(self, chip, &bounds);
    if (!waytator_video_timeline_cut_chip(&bounds, left, right))
      bounds.size.width = 0;
    if (opens) {
      const double from = MAX(bounds.origin.x, left);
      const double to = MIN(bounds.origin.x + bounds.size.width, right);

      //in the middle of the gap, and still on the rail at either end of it. of several, those of lanes out of view don't count
      y = rail->origin.y + (landing + 1) / 2 * WAYTATOR_VIDEO_LANE_STEP - WAYTATOR_VIDEO_LANE_GAP / 2.0 - round(self->scrolled);
      if (id != self->drag.hit.object
          && (y < rail->origin.y - WAYTATOR_VIDEO_LANE_GAP || y > rail->origin.y + rail->size.height + WAYTATOR_VIDEO_LANE_GAP))
        continue;
      y = CLAMP(y, rail->origin.y + 2, rail->origin.y + rail->size.height - 2);
      if (first) {
        //a dark rim, so it stands out on chips of any color, and a knob at either end
        for (int pass = 0; pass < 2; pass++) {
          const GdkRGBA *paint = pass == 0 ? &rim : &palette->accent;
          const double grow = pass == 0 ? 1 : 0;

          gtk_snapshot_append_color(snapshot, paint, &GRAPHENE_RECT_INIT(left, y - 1 - grow, right - left, 2 + 2 * grow));
          for (int end = 0; end < 2; end++)
            waytator_video_timeline_append_rounded(snapshot,
                                                   &GRAPHENE_RECT_INIT((end ? right - 8 : left) - grow,
                                                                       y - 3 - grow,
                                                                       8 + 2 * grow,
                                                                       6 + 2 * grow),
                                                   3 + grow,
                                                   paint);
        }
      }
      if (to > from)
        waytator_video_timeline_append_rounded(snapshot, &GRAPHENE_RECT_INIT(from, y - 2, to - from, 4), 2, &palette->accent);
      continue;
    }

    y = rail->origin.y + landing / 2 * WAYTATOR_VIDEO_LANE_STEP - round(self->scrolled);
    if (first)
      waytator_video_timeline_append_rounded(snapshot,
                                             &GRAPHENE_RECT_INIT(left, y, right - left, WAYTATOR_VIDEO_LANE_HEIGHT),
                                             WAYTATOR_TIMELINE_RADIUS,
                                             &light);
    bounds.origin.y = y;
    if (bounds.size.width > 0)
      waytator_video_timeline_append_rounded(snapshot, &bounds, waytator_video_timeline_chip_radius(&bounds), &place);
  }
}

//the objects rail: its chips, those on their way over all others, or what to do to get one
static void
waytator_video_timeline_draw_chips(WaytatorVideoTimeline         *self,
                                   GtkSnapshot                   *snapshot,
                                   const WaytatorTimelinePalette *palette)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double left = self->gutter;
  const double right = waytator_video_timeline_chips_end(self);
  g_autoptr(PangoLayout) layout = NULL;

  if (self->state == NULL)
    return;

  waytator_video_timeline_push_lanes_clip(self, snapshot);
  if (self->lanes->n_chips == 0 && self->annotating) {
    const GdkRGBA color = waytator_video_timeline_alpha(&palette->foreground, 0.5f);
    PangoRectangle extents;

    layout = waytator_video_timeline_text_layout(self, 0.85, FALSE);
    pango_layout_set_text(layout, "Draw on the video to annotate", -1);
    pango_layout_get_pixel_extents(layout, NULL, &extents);
    gtk_snapshot_save(snapshot);
    gtk_snapshot_translate(snapshot,
                           &GRAPHENE_POINT_INIT(rail->origin.x + round((rail->size.width - extents.width) / 2),
                                                rail->origin.y + round((rail->size.height - extents.height) / 2)));
    gtk_snapshot_append_layout(snapshot, layout, &color);
    gtk_snapshot_restore(snapshot);
  }

  g_clear_object(&layout);
  layout = waytator_video_timeline_text_layout(self, 0.75, FALSE);
  pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
  pango_layout_set_single_paragraph_mode(layout, TRUE);
  waytator_video_timeline_draw_landings(self, snapshot, palette, FALSE);
  for (int carried = 0; carried < 2; carried++) {
    //what is moved doesn't fade at the ends of the rail, it is only passing them
    const gboolean fades = !carried && waytator_video_timeline_lanes_overflow(self);

    if (fades) {
      gtk_snapshot_push_mask(snapshot, GSK_MASK_MODE_ALPHA);
      waytator_video_timeline_draw_lanes_fade(self, snapshot);
      gtk_snapshot_pop(snapshot);
    }
    for (guint i = 0; i < self->lanes->n_chips; i++) {
      const WaytatorVideoChip *chip = &self->lanes->chips[i];
      graphene_rect_t bounds;

      if (waytator_video_timeline_chip_carried(self, chip) != carried)
        continue;
      waytator_video_timeline_chip_bounds(self, chip, &bounds);
      if (bounds.origin.y + bounds.size.height <= rail->origin.y || bounds.origin.y >= rail->origin.y + rail->size.height)
        continue;
      waytator_video_timeline_draw_chip(self, snapshot, palette, layout, chip, bounds, left, right);
      if (waytator_video_timeline_chip_selected(self, chip))
        waytator_video_timeline_draw_chip_ring(snapshot, palette, bounds, left, right);
    }
    if (fades)
      gtk_snapshot_pop(snapshot);
    if (!carried)
      waytator_video_timeline_draw_landings(self, snapshot, palette, TRUE);
  }
  gtk_snapshot_pop(snapshot);
}

//whether there is anything on a rail of the footage, and it is there to be seen
static gboolean
waytator_video_timeline_rail_shown(WaytatorVideoTimeline *self,
                                   int                    rail)
{
  return self->rails[rail].size.height > 0
      && (rail == WAYTATOR_VIDEO_RAIL_VIDEO || waytator_video_state_has_audio(self->state));
}

static void
waytator_video_timeline_format_time(char     *buffer,
                                    gsize     size,
                                    gint64    seconds,
                                    gint64    frame,
                                    gboolean  frames,
                                    gboolean  hours)
{
  if (hours)
    g_snprintf(buffer, size, "%" G_GINT64_FORMAT ":%02d:%02d",
               seconds / 3600, (int) (seconds / 60 % 60), (int) (seconds % 60));
  else
    g_snprintf(buffer, size, "%" G_GINT64_FORMAT ":%02d", seconds / 60, (int) (seconds % 60));

  if (frames) {
    const gsize length = strlen(buffer);

    g_snprintf(buffer + length, size - length, ".%02d", (int) frame);
  }
}

static void
waytator_video_timeline_draw_tick(GtkSnapshot           *snapshot,
                                  const graphene_rect_t *ruler,
                                  double                 x,
                                  double                 height,
                                  const GdkRGBA         *color)
{
  gtk_snapshot_append_color(snapshot,
                            color,
                            &GRAPHENE_RECT_INIT(floor(x), ruler->origin.y + ruler->size.height - height, 1, height));
}

static void
waytator_video_timeline_draw_label(WaytatorVideoTimeline *self,
                                   GtkSnapshot           *snapshot,
                                   PangoLayout           *layout,
                                   double                 x,
                                   const char            *text,
                                   const GdkRGBA         *color)
{
  pango_layout_set_text(layout, text, -1);
  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(floor(x) + 4, self->ruler.origin.y + 2));
  gtk_snapshot_append_layout(snapshot, layout, color);
  gtk_snapshot_restore(snapshot);
}

//ticks as far apart as a label needs, in frames once the zoom gets to them, then seconds, minutes and hours
static void
waytator_video_timeline_draw_ruler(WaytatorVideoTimeline         *self,
                                   GtkSnapshot                   *snapshot,
                                   const WaytatorTimelinePalette *palette)
{
  static const int frame_counts[] = { 1, 2, 3, 5, 6, 10, 12, 15, 20, 30, 50 };
  static const struct {
    int seconds;
    int minor;
  } second_steps[] = {
    { 1, 4 }, { 2, 4 }, { 5, 5 }, { 10, 5 }, { 15, 3 }, { 30, 3 }, { 60, 4 }, { 120, 4 }, { 300, 5 },
    { 600, 5 }, { 900, 3 }, { 1800, 3 }, { 3600, 4 }, { 7200, 4 }, { 21600, 6 }, { 43200, 4 },
  };
  const WaytatorVideoFrames *frames = waytator_video_state_get_frames(self->state);
  const graphene_rect_t *ruler = &self->ruler;
  const gint64 duration = waytator_video_timeline_duration(self);
  const double right = gtk_widget_get_width(GTK_WIDGET(self));
  const gint64 last = MIN(duration, waytator_video_timeline_time(self, right));
  const int rate = MAX(1, (int) lround((double) frames->rate_num / MAX(frames->rate_den, 1)));
  const double step_width = waytator_video_timeline_step_length(self) / self->scale;
  const gboolean hours = duration >= 3600 * WAYTATOR_VIDEO_SECOND;
  const GdkRGBA major_color = waytator_video_timeline_alpha(&palette->foreground, 0.32f);
  const GdkRGBA minor_color = waytator_video_timeline_alpha(&palette->foreground, 0.2f);
  const GdkRGBA text_color = waytator_video_timeline_alpha(&palette->foreground, 0.65f);
  const GdkRGBA line_color = waytator_video_timeline_alpha(&palette->foreground, 0.1f);
  g_autoptr(PangoLayout) layout = waytator_video_timeline_text_layout(self, 0.8, FALSE);
  PangoRectangle extents;
  int frame_interval = 0;
  int second_index = G_N_ELEMENTS(second_steps) - 1;
  double frame_spacing;
  double second_spacing;
  gint64 first;
  char text[32];

  pango_layout_set_text(layout, hours ? "0:00:00.00" : "00:00.00", -1);
  pango_layout_get_pixel_extents(layout, NULL, &extents);
  frame_spacing = extents.width + 14;
  pango_layout_set_text(layout, hours ? "0:00:00" : "00:00", -1);
  pango_layout_get_pixel_extents(layout, NULL, &extents);
  second_spacing = extents.width + 14;

  for (guint i = 0; i < G_N_ELEMENTS(frame_counts) && frame_interval == 0; i++) {
    if (frame_counts[i] < rate && rate % frame_counts[i] == 0 && frame_counts[i] * step_width >= frame_spacing)
      frame_interval = frame_counts[i];
  }
  for (guint i = 0; i < G_N_ELEMENTS(second_steps); i++) {
    if (second_steps[i].seconds * WAYTATOR_VIDEO_SECOND / self->scale >= second_spacing) {
      second_index = i;
      break;
    }
  }

  gtk_snapshot_append_color(snapshot,
                            &line_color,
                            &GRAPHENE_RECT_INIT(self->gutter, ruler->origin.y + ruler->size.height - 1,
                                                right - self->gutter, 1));

  //a label to the left of the view can still show its end
  first = MAX(0, waytator_video_timeline_time(self, self->gutter - frame_spacing));
  if (step_width >= WAYTATOR_TIMELINE_FRAME_TICK_WIDTH) {
    for (gint64 step = waytator_video_frames_grid_step(frames, first); ; step++) {
      const gint64 time = waytator_video_frames_grid_time(frames, step);

      if (time > last)
        break;
      waytator_video_timeline_draw_tick(snapshot, ruler, waytator_video_timeline_x(self, time), 4, &minor_color);
    }
  }

  if (frame_interval > 0) {
    //each second starts its own count, so the labels stay whole seconds at rates that aren't
    for (gint64 second = first / WAYTATOR_VIDEO_SECOND; second * WAYTATOR_VIDEO_SECOND <= last; second++) {
      const gint64 base = waytator_video_frames_grid_step(frames, second * WAYTATOR_VIDEO_SECOND);
      const gint64 count = waytator_video_frames_grid_step(frames, (second + 1) * WAYTATOR_VIDEO_SECOND) - base;

      for (gint64 frame = 0; frame < count; frame += frame_interval) {
        const gint64 time = waytator_video_frames_grid_time(frames, base + frame);
        const double x = waytator_video_timeline_x(self, time);

        if (time > last)
          break;
        waytator_video_timeline_draw_tick(snapshot, ruler, x, ruler->size.height - 4, &major_color);
        waytator_video_timeline_format_time(text, sizeof text, second, frame, TRUE, hours);
        waytator_video_timeline_draw_label(self, snapshot, layout, x, text, &text_color);
      }
    }
    return;
  }

  {
    const gint64 unit = second_steps[second_index].seconds * WAYTATOR_VIDEO_SECOND;
    const int minor = second_steps[second_index].minor;

    for (gint64 k = first / unit; k * unit <= last; k++) {
      const double x = waytator_video_timeline_x(self, k * unit);

      waytator_video_timeline_draw_tick(snapshot, ruler, x, ruler->size.height - 4, &major_color);
      waytator_video_timeline_format_time(text, sizeof text, k * unit / WAYTATOR_VIDEO_SECOND, 0, FALSE, hours);
      waytator_video_timeline_draw_label(self, snapshot, layout, x, text, &text_color);
      for (int j = 1; j < minor && k * unit + unit * j / minor <= last; j++)
        waytator_video_timeline_draw_tick(snapshot,
                                          ruler,
                                          waytator_video_timeline_x(self, k * unit + unit * j / minor),
                                          6,
                                          &minor_color);
    }
  }
}

static void
waytator_video_timeline_draw_content(WaytatorVideoTimeline         *self,
                                     GtkSnapshot                   *snapshot,
                                     const WaytatorTimelinePalette *palette)
{
  static const char *const icons[WAYTATOR_TIMELINE_N_RAILS] = {
    "waytator-rail-video-symbolic",
    "waytator-rail-audio-symbolic",
    "waytator-shapes-symbolic",
  };
  const double width = gtk_widget_get_width(GTK_WIDGET(self));
  const double height = gtk_widget_get_height(GTK_WIDGET(self));
  const double left = self->gutter;
  const GdkRGBA icon_color = waytator_video_timeline_alpha(&palette->foreground, 0.5f);
  g_autoptr(PangoLayout) layout = NULL;

  for (int i = 0; i < WAYTATOR_TIMELINE_N_RAILS; i++) {
    const graphene_rect_t *row = &self->rails[i];
    const GdkRGBA lane = waytator_video_timeline_alpha(&palette->foreground,
                                                       i == WAYTATOR_TIMELINE_RAIL_OBJECTS ? 0.03f : 0.045f);
    const int size = row->size.height >= 16 ? 16 : 12;

    if (row->size.height <= 0)
      continue;
    waytator_video_timeline_append_rounded(snapshot, row, WAYTATOR_TIMELINE_RADIUS, &lane);
    if (self->gutter > 0)
      waytator_video_timeline_draw_icon(self,
                                        snapshot,
                                        icons[i],
                                        round((self->gutter - size) / 2.0),
                                        round(row->origin.y + (row->size.height - size) / 2),
                                        size,
                                        &icon_color);
  }

  if (self->state == NULL)
    return;

  layout = waytator_video_timeline_text_layout(self, 0.72, TRUE);
  gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(left, 0, width - left, height));
  waytator_video_timeline_draw_ruler(self, snapshot, palette);
  for (int rail = WAYTATOR_VIDEO_RAIL_VIDEO; rail <= WAYTATOR_VIDEO_RAIL_AUDIO; rail++) {
    const WaytatorVideoRailBlock *moved;
    double moved_left;
    double moved_right;

    if (!waytator_video_timeline_rail_shown(self, rail))
      continue;
    if (self->drag.mode != WAYTATOR_TIMELINE_DRAG_MOVE) {
      waytator_video_timeline_draw_rail(self, snapshot, palette, layout, rail, left, width);
      continue;
    }

    //what is being moved shows faded where it was, on both rails since the sound goes along with the picture
    moved = waytator_video_timeline_block(self->drag.blocks, self->drag.hit.block);
    moved_left = CLAMP(waytator_video_timeline_x(self, moved->start), left, width);
    moved_right = CLAMP(waytator_video_timeline_x(self, moved->end), left, width);
    gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(left, 0, moved_left - left, height));
    waytator_video_timeline_draw_rail(self, snapshot, palette, layout, rail, left, moved_left);
    gtk_snapshot_pop(snapshot);
    gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(moved_right, 0, width - moved_right, height));
    waytator_video_timeline_draw_rail(self, snapshot, palette, layout, rail, moved_right, width);
    gtk_snapshot_pop(snapshot);
    gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(moved_left, 0, moved_right - moved_left, height));
    gtk_snapshot_push_opacity(snapshot, 0.3);
    waytator_video_timeline_draw_rail(self, snapshot, palette, layout, rail, moved_left, moved_right);
    gtk_snapshot_pop(snapshot);
    gtk_snapshot_pop(snapshot);
  }
  gtk_snapshot_pop(snapshot);
}

static void
waytator_video_timeline_draw_move(WaytatorVideoTimeline         *self,
                                  GtkSnapshot                   *snapshot,
                                  const WaytatorTimelinePalette *palette)
{
  const WaytatorVideoRailBlock *moved = waytator_video_timeline_block(self->drag.blocks, self->drag.hit.block);
  const graphene_rect_t *row = &self->rails[self->drag.hit.rail];
  const double width = gtk_widget_get_width(GTK_WIDGET(self));
  const double moved_left = waytator_video_timeline_x(self, moved->start);
  const double moved_right = waytator_video_timeline_x(self, moved->end);
  const double shift = waytator_video_timeline_x(self, moved->start
                                                 + waytator_video_timeline_time(self, self->drag.x)
                                                 - self->drag.grab_time)
                     - moved_left;
  const double left = MAX(moved_left, self->gutter - shift);
  const double right = MIN(moved_right, width - shift);
  const GdkRGBA shadow = { 0, 0, 0, 0.35f };
  g_autoptr(PangoLayout) layout = waytator_video_timeline_text_layout(self, 0.72, TRUE);

  if (self->drag.before != G_MAXUINT) {
    const double x = waytator_video_timeline_x(self, self->drag.before_time);

    waytator_video_timeline_append_rounded(snapshot,
                                           &GRAPHENE_RECT_INIT(round(x) - 1.5, row->origin.y - 3,
                                                               3, row->size.height + 6),
                                           1.5,
                                           &palette->accent);
  }

  if (right <= left)
    return;

  //lifted a little off the rail, the sound coming along under the picture
  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(shift, -2));
  for (int rail = WAYTATOR_VIDEO_RAIL_VIDEO; rail <= WAYTATOR_VIDEO_RAIL_AUDIO; rail++) {
    const graphene_rect_t *ghost_row = &self->rails[rail];
    GskRoundedRect outline;

    if (!waytator_video_timeline_rail_shown(self, rail))
      continue;

    gsk_rounded_rect_init_from_rect(&outline,
                                    &GRAPHENE_RECT_INIT(MAX(moved_left, left - 20),
                                                        ghost_row->origin.y,
                                                        MIN(moved_right, right + 20) - MAX(moved_left, left - 20),
                                                        ghost_row->size.height),
                                    WAYTATOR_TIMELINE_RADIUS);
    if (rail == self->drag.hit.rail)
      gtk_snapshot_append_outset_shadow(snapshot, &outline, &shadow, 0, 3, 0, 10);
    gtk_snapshot_push_clip(snapshot,
                           &GRAPHENE_RECT_INIT(moved_left, ghost_row->origin.y, moved_right - moved_left,
                                               ghost_row->size.height));
    waytator_video_timeline_draw_rail(self, snapshot, palette, layout, rail, left, right);
    gtk_snapshot_pop(snapshot);
  }
  gtk_snapshot_restore(snapshot);
}

static void
waytator_video_timeline_draw_playhead(WaytatorVideoTimeline         *self,
                                      GtkSnapshot                   *snapshot,
                                      const WaytatorTimelinePalette *palette)
{
  const gint64 time = CLAMP(self->playhead, 0, waytator_video_timeline_duration(self));
  const double x = round(waytator_video_timeline_x(self, time));
  const graphene_rect_t *bottom = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const float top = self->ruler.origin.y + 2;
  GskPathBuilder *builder;
  GskPath *path;

  gtk_snapshot_append_color(snapshot,
                            &palette->accent,
                            &GRAPHENE_RECT_INIT(x - 1,
                                                top + 10,
                                                2,
                                                bottom->origin.y + bottom->size.height - top - 10));

  //a tag in the ruler that narrows to the line
  builder = gsk_path_builder_new();
  gsk_path_builder_move_to(builder, x - 4, top);
  gsk_path_builder_line_to(builder, x + 4, top);
  gsk_path_builder_cubic_to(builder, x + 6, top, x + 6.5, top + 1, x + 6.5, top + 3);
  gsk_path_builder_line_to(builder, x + 6.5, top + 9);
  gsk_path_builder_cubic_to(builder, x + 6.5, top + 10.5, x + 6, top + 11, x + 5, top + 12);
  gsk_path_builder_line_to(builder, x + 1, top + 16);
  gsk_path_builder_line_to(builder, x - 1, top + 16);
  gsk_path_builder_line_to(builder, x - 5, top + 12);
  gsk_path_builder_cubic_to(builder, x - 6, top + 11, x - 6.5, top + 10.5, x - 6.5, top + 9);
  gsk_path_builder_line_to(builder, x - 6.5, top + 3);
  gsk_path_builder_cubic_to(builder, x - 6.5, top + 1, x - 6, top, x - 4, top);
  gsk_path_builder_close(builder);
  path = gsk_path_builder_free_to_path(builder);
  gtk_snapshot_append_fill(snapshot, path, GSK_FILL_RULE_WINDING, &palette->accent);
  gsk_path_unref(path);
}

static void
waytator_video_timeline_draw_scrollbar(WaytatorVideoTimeline         *self,
                                       GtkSnapshot                   *snapshot,
                                       const WaytatorTimelinePalette *palette)
{
  const double duration = waytator_video_timeline_duration(self);
  const gboolean active = self->drag.mode == WAYTATOR_TIMELINE_DRAG_SCROLLBAR
                       || (self->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE
                           && self->hover.kind == WAYTATOR_TIMELINE_HIT_SCROLLBAR);
  const double height = active ? 5 : 3;
  const double y = self->scrollbar.origin.y + (self->scrollbar.size.height - height) / 2;
  const GdkRGBA track = waytator_video_timeline_alpha(&palette->foreground, 0.06f);
  const GdkRGBA thumb = waytator_video_timeline_alpha(&palette->foreground, active ? 0.5f : 0.3f);
  double thumb_width;
  double thumb_x;

  if (!waytator_video_timeline_zoomed(self))
    return;

  thumb_width = MAX(24, self->track_width * self->track_width * self->scale / duration);
  thumb_x = self->track_x + (self->track_width - thumb_width) * self->offset
                            / MAX(1.0, duration - self->track_width * self->scale);

  waytator_video_timeline_append_rounded(snapshot,
                                         &GRAPHENE_RECT_INIT(self->track_x, y, self->track_width, height),
                                         height / 2,
                                         &track);
  waytator_video_timeline_append_rounded(snapshot,
                                         &GRAPHENE_RECT_INIT(thumb_x, y, thumb_width, height),
                                         height / 2,
                                         &thumb);
}

//a rail one lane high has room for the arrows alone. the bar is dragged and pressed there like any other
static gboolean
waytator_video_timeline_lanes_bar_has_thumb(const graphene_rect_t *track)
{
  return track->size.height >= 2 * WAYTATOR_TIMELINE_LANES_BAR_ARROW + WAYTATOR_TIMELINE_LANES_BAR_MIN_THUMB;
}

//how much of the arrow at an end of the bar is there: all of it from a lane away on, and nothing at the end itself, where
//the thumb takes its place
static double
waytator_video_timeline_lanes_arrow(WaytatorVideoTimeline *self,
                                    gboolean               below)
{
  const double away = below ? waytator_video_timeline_farthest(self) - self->scrolled : self->scrolled;

  return CLAMP(away / WAYTATOR_VIDEO_LANE_STEP, 0, 1);
}

//where the bar beside the lanes is, and its thumb. gives how far the thumb goes from one end to the other
static double
waytator_video_timeline_get_lanes_bar(WaytatorVideoTimeline *self,
                                      graphene_rect_t       *track,
                                      graphene_rect_t       *thumb)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double x = waytator_video_timeline_chips_end(self)
                 + (WAYTATOR_TIMELINE_LANES_BAR_ZONE - WAYTATOR_TIMELINE_LANES_BAR_WIDTH) / 2.0;
  double top;
  double bottom;
  double y;
  double height;

  *track = GRAPHENE_RECT_INIT(x, rail->origin.y + 1, WAYTATOR_TIMELINE_LANES_BAR_WIDTH, rail->size.height - 2);
  waytator_video_lanes_get_thumb(self->lanes->n_lanes,
                                 rail->size.height,
                                 self->scrolled,
                                 track->size.height,
                                 //on a low rail there still has to be somewhere for it to go
                                 MIN(WAYTATOR_TIMELINE_LANES_BAR_MIN_THUMB, track->size.height / 2),
                                 &y,
                                 &height);
  top = y;
  bottom = y + height;
  //it gets shorter to make room for an arrow rather than moving over, or it wouldn't stay under the pointer that drags it
  if (waytator_video_timeline_lanes_bar_has_thumb(track)) {
    top = MAX(top, WAYTATOR_TIMELINE_LANES_BAR_ARROW * waytator_video_timeline_lanes_arrow(self, FALSE));
    bottom = MIN(bottom, track->size.height
                         - WAYTATOR_TIMELINE_LANES_BAR_ARROW * waytator_video_timeline_lanes_arrow(self, TRUE));
  }
  *thumb = GRAPHENE_RECT_INIT(x, track->origin.y + top, track->size.width, bottom - top);
  return track->size.height - height;
}

//always there while there are more lanes than the rail shows, on a track that has an arrow wherever there is more
static void
waytator_video_timeline_draw_lanes_bar(WaytatorVideoTimeline         *self,
                                       GtkSnapshot                   *snapshot,
                                       const WaytatorTimelinePalette *palette)
{
  const gboolean active = self->drag.mode == WAYTATOR_TIMELINE_DRAG_LANES_BAR
                       || (self->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE
                           && self->hover.kind == WAYTATOR_TIMELINE_HIT_LANES_BAR);
  const GdkRGBA track_color = waytator_video_timeline_alpha(&palette->foreground, active ? 0.24f : 0.18f);
  const GdkRGBA thumb_color = waytator_video_timeline_alpha(&palette->foreground, active ? 0.95f : 0.7f);
  graphene_rect_t track;
  graphene_rect_t thumb;

  if (!waytator_video_timeline_lanes_overflow(self))
    return;

  waytator_video_timeline_get_lanes_bar(self, &track, &thumb);
  waytator_video_timeline_append_rounded(snapshot, &track, track.size.width / 2, &track_color);
  for (int below = 0; below < 2; below++) {
    const double x = track.origin.x + track.size.width / 2;
    const double y = below ? track.origin.y + track.size.height - 3.5 : track.origin.y + 3.5;
    const double back = below ? -3 : 3;
    const double there = waytator_video_timeline_lanes_arrow(self, below);
    const GdkRGBA arrow_color = waytator_video_timeline_alpha(&palette->foreground, 0.8f * there);
    GskPathBuilder *builder;
    GskPath *path;
    GskStroke *stroke;

    if (there <= 0)
      continue;
    builder = gsk_path_builder_new();
    gsk_path_builder_move_to(builder, x - 3, y + back);
    gsk_path_builder_line_to(builder, x, y);
    gsk_path_builder_line_to(builder, x + 3, y + back);
    path = gsk_path_builder_free_to_path(builder);
    stroke = gsk_stroke_new(1.75);
    gsk_stroke_set_line_cap(stroke, GSK_LINE_CAP_ROUND);
    gsk_stroke_set_line_join(stroke, GSK_LINE_JOIN_ROUND);
    gtk_snapshot_append_stroke(snapshot, path, stroke, &arrow_color);
    gsk_stroke_free(stroke);
    gsk_path_unref(path);
  }
  if (waytator_video_timeline_lanes_bar_has_thumb(&track))
    waytator_video_timeline_append_rounded(snapshot, &thumb, thumb.size.width / 2, &thumb_color);
}

//the handle on an edge: a bracket hugging the block a trim changes, [ on its start and ] on its end, or a
//plain line where only a setting changes. it doesn't reach over the other end of something narrow
static void
waytator_video_timeline_draw_handle(GtkSnapshot              *snapshot,
                                    const graphene_rect_t    *row,
                                    double                    x,
                                    WaytatorTimelineDragMode  mode,
                                    const GdkRGBA            *color)
{
  const GdkRGBA rim = { 0, 0, 0, 0.55f };
  const double bar = 3;
  const double arm = MAX(MIN(7, row->size.width), bar);
  const double top = row->origin.y;
  const double height = row->size.height;
  double left;
  double arm_x;

  const gboolean at_start = mode == WAYTATOR_TIMELINE_DRAG_TRIM_START || mode == WAYTATOR_TIMELINE_DRAG_OBJECT_START;

  //the sound's rail can go away while one of its edges is held
  if (height <= 0)
    return;

  if (mode == WAYTATOR_TIMELINE_DRAG_EDGE) {
    waytator_video_timeline_append_rounded(snapshot,
                                           &GRAPHENE_RECT_INIT(round(x) - 1, top + 2, 2, height - 4),
                                           1,
                                           color);
    return;
  }

  left = at_start ? round(x) : round(x) - bar;
  arm_x = at_start ? left : left + bar - arm;
  //a dark rim first, so the bracket stands out on the brightest picture
  for (int pass = 0; pass < 2; pass++) {
    const double grow = pass == 0 ? 1 : 0;
    const GdkRGBA *paint = pass == 0 ? &rim : color;

    waytator_video_timeline_append_rounded(snapshot,
                                           &GRAPHENE_RECT_INIT(left - grow, top - grow, bar + 2 * grow, height + 2 * grow),
                                           1.5 + grow,
                                           paint);
    waytator_video_timeline_append_rounded(snapshot,
                                           &GRAPHENE_RECT_INIT(arm_x - grow, top - grow, arm + 2 * grow, bar + 2 * grow),
                                           1.5 + grow,
                                           paint);
    waytator_video_timeline_append_rounded(snapshot,
                                           &GRAPHENE_RECT_INIT(arm_x - grow, top + height - bar - grow,
                                                               arm + 2 * grow, bar + 2 * grow),
                                           1.5 + grow,
                                           paint);
  }
}

//how much later something is than before the drag, or longer, in the ruler above it
static void
waytator_video_timeline_draw_change(WaytatorVideoTimeline *self,
                                    GtkSnapshot           *snapshot,
                                    double                 x,
                                    gint64                 change)
{
  g_autoptr(PangoLayout) layout = waytator_video_timeline_text_layout(self, 0.72, TRUE);
  PangoRectangle extents;
  char number[32];
  char text[48];
  double width;

  waytator_video_timeline_format_number((double) llabs(change) / WAYTATOR_VIDEO_SECOND, number, sizeof number);
  //a real minus, the hyphen reads as a dash beside the plus
  g_snprintf(text, sizeof text, "%s%s s", change > 0 ? "+" : change < 0 ? "−" : "", number);

  pango_layout_set_text(layout, text, -1);
  pango_layout_get_pixel_extents(layout, NULL, &extents);
  width = extents.width + 10;
  waytator_video_timeline_draw_badge(self,
                                     snapshot,
                                     layout,
                                     text,
                                     NULL,
                                     CLAMP(x - width / 2, self->gutter, gtk_widget_get_width(GTK_WIDGET(self)) - width),
                                     self->ruler.origin.y + (self->ruler.size.height - WAYTATOR_TIMELINE_BADGE_HEIGHT) / 2,
                                     width);
}

static void
waytator_video_timeline_draw_trim_change(WaytatorVideoTimeline *self,
                                         GtkSnapshot           *snapshot,
                                         double                 x)
{
  const guint index = self->drag.segment;

  if (index >= waytator_video_state_get_n_segments(self->drag.state))
    return;

  waytator_video_timeline_draw_change(self,
                                      snapshot,
                                      x,
                                      waytator_video_state_get_segment_end(self->state, index)
                                      - waytator_video_state_get_segment_start(self->state, index)
                                      - (waytator_video_state_get_segment_end(self->drag.state, index)
                                         - waytator_video_state_get_segment_start(self->drag.state, index)));
}

//a line down the rails where an end of what is dragged has caught on something, so it shows on what
static void
waytator_video_timeline_draw_caught(WaytatorVideoTimeline         *self,
                                    GtkSnapshot                   *snapshot,
                                    const WaytatorTimelinePalette *palette,
                                    gint64                         time)
{
  const graphene_rect_t *top = &self->rails[WAYTATOR_VIDEO_RAIL_VIDEO];
  const graphene_rect_t *bottom = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const GdkRGBA color = waytator_video_timeline_alpha(&palette->foreground, 0.7f);

  for (guint i = 0; i < self->drag.snaps->len; i++) {
    if (g_array_index(self->drag.snaps, gint64, i) != time)
      continue;
    gtk_snapshot_append_color(snapshot,
                              &color,
                              &GRAPHENE_RECT_INIT(round(waytator_video_timeline_x(self, time)) - 0.5,
                                                  top->origin.y,
                                                  1,
                                                  bottom->origin.y + bottom->size.height - top->origin.y));
    return;
  }
}

static void
waytator_video_timeline_draw_object_drag(WaytatorVideoTimeline         *self,
                                         GtkSnapshot                   *snapshot,
                                         const WaytatorTimelinePalette *palette)
{
  const WaytatorTimelineDragMode mode = self->drag.mode;
  const WaytatorVideoChip *before = waytator_video_lanes_find(self->drag.lanes, self->drag.hit.object);
  const WaytatorVideoChip *chip = waytator_video_lanes_find(self->lanes, self->drag.hit.object);
  graphene_rect_t bounds;
  gint64 change;
  double x;

  if (before == NULL || chip == NULL)
    return;

  waytator_video_timeline_chip_bounds(self, chip, &bounds);
  if (self->drag.snaps != NULL && self->drag.moved) {
    if (mode != WAYTATOR_TIMELINE_DRAG_OBJECT_END)
      waytator_video_timeline_draw_caught(self, snapshot, palette, chip->start);
    if (mode != WAYTATOR_TIMELINE_DRAG_OBJECT_START)
      waytator_video_timeline_draw_caught(self, snapshot, palette, chip->end);
  }

  x = bounds.origin.x + bounds.size.width / 2;
  change = chip->start - before->start;
  if (mode != WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE) {
    x = waytator_video_timeline_chip_handle_x(&bounds, mode == WAYTATOR_TIMELINE_DRAG_OBJECT_START);
    change = chip->end - chip->start - (before->end - before->start);
    waytator_video_timeline_push_lanes_clip(self, snapshot);
    waytator_video_timeline_draw_handle(snapshot, &bounds, x, mode, &palette->accent);
    gtk_snapshot_pop(snapshot);
  }
  //one that only goes up or down has nothing to say of time
  if (self->drag.moved && (change != 0 || mode != WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE))
    waytator_video_timeline_draw_change(self, snapshot, x, change);
}

//a chip under the pointer lights up, since a small one takes the pointer before it is on it, and an end that can be
//dragged has its handle
static void
waytator_video_timeline_draw_chip_hover(WaytatorVideoTimeline         *self,
                                        GtkSnapshot                   *snapshot,
                                        const WaytatorTimelinePalette *palette)
{
  const WaytatorVideoChip *chip = waytator_video_lanes_find(self->lanes, self->hover.object);
  const GdkRGBA light = waytator_video_timeline_alpha(&palette->foreground, 0.12f);
  const GdkRGBA color = waytator_video_timeline_alpha(&palette->foreground, 0.95f);
  graphene_rect_t bounds;

  if (chip == NULL)
    return;

  waytator_video_timeline_chip_bounds(self, chip, &bounds);
  waytator_video_timeline_push_lanes_clip(self, snapshot);
  waytator_video_timeline_append_rounded(snapshot, &bounds, waytator_video_timeline_chip_radius(&bounds), &light);
  if (self->hover.kind == WAYTATOR_TIMELINE_HIT_CHIP_END)
    waytator_video_timeline_draw_handle(snapshot,
                                        &bounds,
                                        waytator_video_timeline_chip_handle_x(&bounds, self->hover.at_start),
                                        waytator_video_timeline_chip_end_mode(&self->hover),
                                        &color);
  gtk_snapshot_pop(snapshot);
}

static void
waytator_video_timeline_draw_overlay(WaytatorVideoTimeline         *self,
                                     GtkSnapshot                   *snapshot,
                                     const WaytatorTimelinePalette *palette)
{
  const double width = gtk_widget_get_width(GTK_WIDGET(self));
  const double height = gtk_widget_get_height(GTK_WIDGET(self));

  gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(self->gutter, 0, width - self->gutter, height));

  for (guint i = 0; i < self->ranges->len; i++) {
    const WaytatorTimelineRange *range = &g_array_index(self->ranges, WaytatorTimelineRange, i);
    const graphene_rect_t *row = &self->rails[self->selection_rail];
    const double x0 = MAX(waytator_video_timeline_x(self, range->start), self->gutter - 20);
    const double x1 = MIN(waytator_video_timeline_x(self, range->end), width + 20);
    const GdkRGBA fill = waytator_video_timeline_alpha(&palette->accent, 0.28f);
    const float widths[4] = { 2, 2, 2, 2 };
    GskRoundedRect outline;

    if (x1 <= x0)
      continue;

    //the same stretch marked along the ruler
    gtk_snapshot_append_color(snapshot,
                              &fill,
                              &GRAPHENE_RECT_INIT(x0, self->ruler.origin.y + self->ruler.size.height - 4, x1 - x0, 4));
    if (row->size.height <= 0)
      continue;

    gsk_rounded_rect_init_from_rect(&outline,
                                    &GRAPHENE_RECT_INIT(x0, row->origin.y, MAX(x1 - x0, 2), row->size.height),
                                    MIN(WAYTATOR_TIMELINE_RADIUS, (x1 - x0) / 2));
    gtk_snapshot_push_rounded_clip(snapshot, &outline);
    gtk_snapshot_append_color(snapshot, &fill, &outline.bounds);
    gtk_snapshot_pop(snapshot);
    gtk_snapshot_append_border(snapshot,
                               &outline,
                               widths,
                               (GdkRGBA[4]) { palette->accent, palette->accent, palette->accent, palette->accent });
  }

  //what is selected marked along the ruler too, like a stretch of footage
  for (guint i = 0; self->selected->len > 0 && i < self->lanes->n_chips; i++) {
    const WaytatorVideoChip *chip = &self->lanes->chips[i];
    const GdkRGBA fill = waytator_video_timeline_alpha(&palette->accent, 0.28f);
    const double x0 = MAX(waytator_video_timeline_x(self, chip->start), self->gutter - 20);
    const double x1 = MIN(waytator_video_timeline_x(self, chip->end), width + 20);

    if (x1 > x0 && waytator_video_timeline_chip_selected(self, chip))
      gtk_snapshot_append_color(snapshot,
                                &fill,
                                &GRAPHENE_RECT_INIT(x0, self->ruler.origin.y + self->ruler.size.height - 4, x1 - x0, 4));
  }

  if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE
      && (self->hover.kind == WAYTATOR_TIMELINE_HIT_CHIP || self->hover.kind == WAYTATOR_TIMELINE_HIT_CHIP_END))
    waytator_video_timeline_draw_chip_hover(self, snapshot, palette);
  else if (waytator_video_timeline_drags_objects(self))
    waytator_video_timeline_draw_object_drag(self, snapshot, palette);

  if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE && self->hover.kind == WAYTATOR_TIMELINE_HIT_EDGE
      && self->state != NULL) {
    const graphene_rect_t *row = &self->rails[self->hover.rail];
    const double x = waytator_video_timeline_x(self,
                                               waytator_video_timeline_edge_time(self->blocks[self->hover.rail],
                                                                                 self->hover.block));
    const GdkRGBA color = waytator_video_timeline_alpha(&palette->foreground, 0.95f);
    guint segment;

    waytator_video_timeline_draw_handle(snapshot,
                                        row,
                                        x,
                                        waytator_video_timeline_edge_mode(self, &self->hover, &segment),
                                        &color);
  } else if (waytator_video_timeline_drag_edits(self)
             && self->drag.segment < waytator_video_state_get_n_segments(self->state)) {
    const graphene_rect_t *row = &self->rails[self->drag.hit.rail];
    const gint64 time = self->drag.mode == WAYTATOR_TIMELINE_DRAG_TRIM_END
                      ? waytator_video_state_get_segment_end(self->state, self->drag.segment)
                      : waytator_video_state_get_segment_start(self->state, self->drag.segment);
    const double x = waytator_video_timeline_x(self, time);

    waytator_video_timeline_draw_handle(snapshot, row, x, self->drag.mode, &palette->accent);
    if (self->drag.mode != WAYTATOR_TIMELINE_DRAG_EDGE && self->drag.moved)
      waytator_video_timeline_draw_trim_change(self, snapshot, x);
  }

  if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_MOVE)
    waytator_video_timeline_draw_move(self, snapshot, palette);

  waytator_video_timeline_draw_scrollbar(self, snapshot, palette);
  if (self->state != NULL)
    waytator_video_timeline_draw_playhead(self, snapshot, palette);
  waytator_video_timeline_draw_lanes_bar(self, snapshot, palette);

  gtk_snapshot_pop(snapshot);
}

static void
waytator_video_timeline_get_palette(WaytatorVideoTimeline   *self,
                                    WaytatorTimelinePalette *palette)
{
  gtk_widget_get_color(GTK_WIDGET(self), &palette->foreground);
  gtk_widget_get_color(self->accent, &palette->accent);
}

static void
waytator_video_timeline_snapshot(GtkWidget   *widget,
                                 GtkSnapshot *snapshot)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(widget);
  WaytatorTimelinePalette palette;

  waytator_video_timeline_get_palette(self, &palette);
  if (!gdk_rgba_equal(&palette.foreground, &self->content_palette.foreground)
      || !gdk_rgba_equal(&palette.accent, &self->content_palette.accent)) {
    self->content_valid = self->chips_valid = FALSE;
    self->content_palette = palette;
  }

  if (!self->content_valid) {
    GtkSnapshot *content = gtk_snapshot_new();

    waytator_video_timeline_draw_content(self, content, &palette);
    g_clear_pointer(&self->content, gsk_render_node_unref);
    self->content = gtk_snapshot_free_to_node(content);
    self->content_valid = TRUE;
  }
  if (!self->chips_valid) {
    GtkSnapshot *chips = gtk_snapshot_new();

    waytator_video_timeline_draw_chips(self, chips, &palette);
    g_clear_pointer(&self->chips, gsk_render_node_unref);
    self->chips = gtk_snapshot_free_to_node(chips);
    self->chips_valid = TRUE;
  }

  if (self->content != NULL)
    gtk_snapshot_append_node(snapshot, self->content);
  if (self->chips != NULL)
    gtk_snapshot_append_node(snapshot, self->chips);
  waytator_video_timeline_draw_overlay(self, snapshot, &palette);
}

static void
waytator_video_timeline_measure(GtkWidget      *widget,
                                GtkOrientation  orientation,
                                int             for_size,
                                int            *minimum,
                                int            *natural,
                                int            *minimum_baseline,
                                int            *natural_baseline)
{
  (void) for_size;
  (void) minimum_baseline;
  (void) natural_baseline;

  if (orientation == GTK_ORIENTATION_HORIZONTAL) {
    *minimum = 120;
    *natural = 480;
  } else {
    double heights[WAYTATOR_TIMELINE_N_RAILS];

    waytator_video_timeline_natural_heights(WAYTATOR_VIDEO_TIMELINE(widget), heights);
    *minimum = 110;
    *natural = WAYTATOR_TIMELINE_RULER_HEIGHT + WAYTATOR_TIMELINE_SCROLLBAR_HEIGHT;
    for (int i = 0; i < WAYTATOR_TIMELINE_N_RAILS; i++)
      *natural += WAYTATOR_TIMELINE_RAIL_GAP + heights[i];
  }
}

static void
waytator_video_timeline_size_allocate(GtkWidget *widget,
                                      int        width,
                                      int        height,
                                      int        baseline)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(widget);
  graphene_rect_t before[WAYTATOR_TIMELINE_N_RAILS];
  double heights[WAYTATOR_TIMELINE_N_RAILS];
  gboolean same;
  double y;

  (void) baseline;

  gtk_widget_measure(self->accent, GTK_ORIENTATION_HORIZONTAL, -1, NULL, NULL, NULL, NULL);
  gtk_widget_allocate(self->accent, 0, 0, -1, NULL);

  memcpy(before, self->rails, sizeof before);
  self->gutter = width >= WAYTATOR_TIMELINE_GUTTER_MIN_WIDTH ? WAYTATOR_TIMELINE_GUTTER : 0;
  self->track_x = self->gutter + WAYTATOR_TIMELINE_PADDING;
  self->track_width = MAX(1, width - self->track_x - WAYTATOR_TIMELINE_END_PADDING);
  self->ruler = GRAPHENE_RECT_INIT(self->gutter, 0, width - self->gutter, WAYTATOR_TIMELINE_RULER_HEIGHT);
  waytator_video_timeline_share_height(self, height, heights);
  y = WAYTATOR_TIMELINE_RULER_HEIGHT + WAYTATOR_TIMELINE_RAIL_GAP;
  for (int i = 0; i < WAYTATOR_TIMELINE_N_RAILS; i++) {
    self->rails[i] = GRAPHENE_RECT_INIT(self->gutter, y, width - self->gutter, heights[i]);
    if (heights[i] > 0)
      y += heights[i] + WAYTATOR_TIMELINE_RAIL_GAP;
  }
  self->scrollbar = GRAPHENE_RECT_INIT(self->gutter, height - WAYTATOR_TIMELINE_SCROLLBAR_HEIGHT,
                                       width - self->gutter, WAYTATOR_TIMELINE_SCROLLBAR_HEIGHT);

  //the rails can share the same height differently, in a window too short for the one of the objects to grow in
  same = width == self->allocated_width && height == self->allocated_height;
  for (int i = 0; same && i < WAYTATOR_TIMELINE_N_RAILS; i++)
    same = graphene_rect_equal(&before[i], &self->rails[i]);
  if (same)
    return;

  //whatever the pointer was on is somewhere else, or gone
  self->hover = (WaytatorTimelineHit) { .kind = WAYTATOR_TIMELINE_HIT_NONE, .rail = -1 };
  waytator_video_timeline_set_cursor(self);

  //the sound is read for the width alone, so the rail for objects can grow without reading it again
  if (width != self->allocated_width)
    waytator_video_timeline_clear_peaks(self);
  self->allocated_width = width;
  self->allocated_height = height;
  if (!waytator_video_timeline_drag_edits(self))
    waytator_video_timeline_update_view(self);
  waytator_video_timeline_invalidate(self);
  waytator_video_timeline_queue_thumbnails(self);
  //turning annotating on, which picking something on the video does, can leave the rail fewer lanes. what was picked is
  //kept in view then, unless it was scrolled away from
  if (self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS].size.height < before[WAYTATOR_TIMELINE_RAIL_OBJECTS].size.height
      && self->wanted == NULL
      && waytator_video_lanes_scroll_to(self->lanes,
                                        (const guint *) self->selected->data,
                                        self->selected->len,
                                        before[WAYTATOR_TIMELINE_RAIL_OBJECTS].size.height,
                                        self->scrolled) == self->scrolled)
    waytator_video_timeline_want(self, self->selected);
  waytator_video_timeline_scroll_lanes(self, self->scrolled);
  waytator_video_timeline_scroll_to_wanted(self);
}

//a locked edit takes no trims or moves, so its edges aren't handles and its blocks can't be picked up
static gboolean
waytator_video_timeline_editable(WaytatorVideoTimeline *self)
{
  return self->edit != NULL && !waytator_video_edit_is_locked(self->edit);
}

//what is seen under the pointer comes first, then the nearest chip that is too narrow to aim at. the handles of a selected
//one reach outside it, over the others beside it, but not over the middle half of what is seen of those, so there is
//always a place left to press each by
static void
waytator_video_timeline_hit_lane(WaytatorVideoTimeline *self,
                                 guint                  lane,
                                 double                 x,
                                 gboolean               touch,
                                 WaytatorTimelineHit   *hit)
{
  const gboolean editable = waytator_video_timeline_editable(self);
  const double zone = touch ? WAYTATOR_TIMELINE_EDGE_ZONE * 1.5 : WAYTATOR_TIMELINE_EDGE_ZONE;
  //one so short that it is drawn longer than it is reaches under the start of the next
  double next = G_MAXDOUBLE;
  double best = G_MAXDOUBLE;

  for (guint i = self->lanes->n_chips; i-- > 0;) {
    const WaytatorVideoChip *chip = &self->lanes->chips[i];
    const gboolean selected = waytator_video_timeline_chip_selected(self, chip);
    double left;
    double right;
    double seen;
    double middle;
    double reach;
    double inside;
    double score;
    gboolean at_end;

    if (chip->lane != lane)
      continue;

    waytator_video_timeline_chip_ends(self, chip, &left, &right);
    seen = MIN(right, next);
    next = left;
    middle = (left + right) / 2;
    reach = MAX(right - left, WAYTATOR_TIMELINE_CHIP_REACH) / 2;
    //a chip keeps room to be picked up by, one with none to spare is only made longer by its handles
    inside = CLAMP(reach - WAYTATOR_TIMELINE_CHIP_REACH / 2.0, 0, zone);
    if (fabs(x - middle) > reach + (selected && editable ? zone : 0))
      continue;

    at_end = editable && fabs(x - middle) > reach - inside;
    if (x >= left && x < seen)
      score = selected || fabs(x - (left + seen) / 2) <= (seen - left) / 4 ? 0 : 2;
    else
      score = at_end && selected ? 1 : 3 + MAX(left - x, x - seen);
    if (score >= best)
      continue;

    best = score;
    hit->kind = at_end ? WAYTATOR_TIMELINE_HIT_CHIP_END : WAYTATOR_TIMELINE_HIT_CHIP;
    hit->object = chip->ids[0];
    hit->at_start = at_end && x < middle;
  }
}

static void
waytator_video_timeline_hit_chip(WaytatorVideoTimeline *self,
                                 double                 x,
                                 double                 y,
                                 gboolean               touch,
                                 WaytatorTimelineHit   *hit)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double down = CLAMP(y - rail->origin.y, 0, rail->size.height - 1) + round(self->scrolled);

  //half the gap between two lanes belongs to each
  waytator_video_timeline_hit_lane(self,
                                   (guint) ((down + WAYTATOR_VIDEO_LANE_GAP / 2.0) / WAYTATOR_VIDEO_LANE_STEP),
                                   x,
                                   touch,
                                   hit);
}

static void
waytator_video_timeline_hit(WaytatorVideoTimeline *self,
                            double                 x,
                            double                 y,
                            gboolean               touch,
                            WaytatorTimelineHit   *hit)
{
  GArray *blocks;
  gint64 time;
  guint index;

  *hit = (WaytatorTimelineHit) { .kind = WAYTATOR_TIMELINE_HIT_NONE, .rail = -1 };
  if (self->state == NULL || x < self->gutter)
    return;

  if (y < self->rails[WAYTATOR_VIDEO_RAIL_VIDEO].origin.y) {
    hit->kind = WAYTATOR_TIMELINE_HIT_RULER;
    return;
  }
  if (y >= self->scrollbar.origin.y && waytator_video_timeline_zoomed(self)) {
    hit->kind = WAYTATOR_TIMELINE_HIT_SCROLLBAR;
    return;
  }

  for (int i = 0; i < WAYTATOR_TIMELINE_N_RAILS; i++) {
    const graphene_rect_t *row = &self->rails[i];

    if (y >= row->origin.y - WAYTATOR_TIMELINE_RAIL_GAP / 2.0
        && y < row->origin.y + row->size.height + WAYTATOR_TIMELINE_RAIL_GAP / 2.0)
      hit->rail = i;
  }
  if (hit->rail < 0)
    return;

  hit->kind = WAYTATOR_TIMELINE_HIT_EMPTY;
  if (hit->rail == WAYTATOR_TIMELINE_RAIL_OBJECTS) {
    //a finger gets all the room there is after the video
    const double bar = touch
                     ? gtk_widget_get_width(GTK_WIDGET(self)) - WAYTATOR_TIMELINE_END_PADDING
                     : waytator_video_timeline_chips_end(self);

    if (waytator_video_timeline_lanes_overflow(self) && x >= bar)
      *hit = (WaytatorTimelineHit) { .kind = WAYTATOR_TIMELINE_HIT_LANES_BAR, .rail = -1 };
    else
      waytator_video_timeline_hit_chip(self, x, y, touch, hit);
    return;
  }
  if (!waytator_video_timeline_rail_shown(self, hit->rail))
    return;

  blocks = self->blocks[hit->rail];
  time = waytator_video_timeline_time(self, x);
  index = waytator_video_timeline_block_at(blocks, time);

  //the edges either side of the block under the pointer, kept to a quarter of a thin block so it can still be
  //picked up by its middle
  for (guint edge = index; waytator_video_timeline_editable(self) && edge <= index + 1 && edge <= blocks->len; edge++) {
    const double distance = x - waytator_video_timeline_x(self, waytator_video_timeline_edge_time(blocks, edge));
    const guint side = distance < 0 ? edge - 1 : edge;
    double zone = touch ? WAYTATOR_TIMELINE_EDGE_ZONE * 1.5 : WAYTATOR_TIMELINE_EDGE_ZONE;

    if (side < blocks->len) {
      const WaytatorVideoRailBlock *block = waytator_video_timeline_block(blocks, side);

      zone = MIN(zone, (block->end - block->start) / self->scale / 4);
    }
    if (fabs(distance) <= zone) {
      hit->kind = WAYTATOR_TIMELINE_HIT_EDGE;
      hit->block = edge;
      hit->before = distance < 0;
      return;
    }
  }

  if (time >= 0 && time < waytator_video_timeline_duration(self)) {
    hit->kind = WAYTATOR_TIMELINE_HIT_BLOCK;
    hit->block = index;
  }
}

//the end of something moves right and its start left, so the pointer says which side is held
static const char *
waytator_video_timeline_edge_cursor(WaytatorTimelineDragMode mode)
{
  switch (mode) {
  case WAYTATOR_TIMELINE_DRAG_TRIM_START:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_START:
    return "w-resize";
  case WAYTATOR_TIMELINE_DRAG_TRIM_END:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_END:
    return "e-resize";
  default:
    return "col-resize";
  }
}

static void
waytator_video_timeline_set_cursor(WaytatorVideoTimeline *self)
{
  const char *name = NULL;

  switch (self->drag.mode) {
  case WAYTATOR_TIMELINE_DRAG_MOVE:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE:
  case WAYTATOR_TIMELINE_DRAG_PAN:
    name = "grabbing";
    break;
  case WAYTATOR_TIMELINE_DRAG_TRIM_START:
  case WAYTATOR_TIMELINE_DRAG_TRIM_END:
  case WAYTATOR_TIMELINE_DRAG_EDGE:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_START:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_END:
    name = waytator_video_timeline_edge_cursor(self->drag.mode);
    break;
  case WAYTATOR_TIMELINE_DRAG_NONE:
    if (self->hover.kind == WAYTATOR_TIMELINE_HIT_EDGE && self->state != NULL) {
      guint segment;

      name = waytator_video_timeline_edge_cursor(waytator_video_timeline_edge_mode(self, &self->hover, &segment));
    } else if (self->hover.kind == WAYTATOR_TIMELINE_HIT_CHIP_END) {
      name = waytator_video_timeline_edge_cursor(waytator_video_timeline_chip_end_mode(&self->hover));
    }
    break;
  default:
    break;
  }

  if (g_strcmp0(name, self->cursor) == 0)
    return;

  self->cursor = name;
  gtk_widget_set_cursor_from_name(GTK_WIDGET(self), name);
}

static void
waytator_video_timeline_seek(WaytatorVideoTimeline *self,
                             gint64                 time,
                             gboolean               scrubbing)
{
  self->playhead = time;
  self->drag.seek_time = time;
  gtk_widget_queue_draw(GTK_WIDGET(self));
  g_signal_emit(self, waytator_video_timeline_signals[SIGNAL_SEEK], 0, time, scrubbing);
}

static gint64
waytator_video_timeline_seek_time(WaytatorVideoTimeline *self,
                                  double                 x)
{
  return waytator_video_state_snap_time(self->state,
                                        CLAMP(waytator_video_timeline_time(self, x),
                                              0,
                                              waytator_video_timeline_duration(self)));
}

//the nearest step of the frame grid, the very end included
static gint64
waytator_video_timeline_round_time(WaytatorVideoTimeline *self,
                                   gint64                 time)
{
  const gint64 duration = waytator_video_timeline_duration(self);
  const gint64 step = waytator_video_state_time_step(self->state, CLAMP(time, 0, duration));
  const gint64 before = waytator_video_state_step_time(self->state, step);
  const gint64 after = step + 1 < waytator_video_state_get_n_steps(self->state)
                     ? waytator_video_state_step_time(self->state, step + 1)
                     : duration;

  time = CLAMP(time, 0, duration);
  return time - before < after - time ? before : after;
}

//where a dragged edge lands, caught by the playhead or another edge close enough
static gint64
waytator_video_timeline_snap(WaytatorVideoTimeline *self,
                             gint64                 time)
{
  const double x = waytator_video_timeline_x(self, time);
  gint64 best = time;
  double best_distance = WAYTATOR_TIMELINE_SNAP + 1;

  for (guint i = 0; self->drag.snaps != NULL && i < self->drag.snaps->len; i++) {
    const gint64 target = g_array_index(self->drag.snaps, gint64, i);
    const double distance = fabs(waytator_video_timeline_x(self, target) - x);

    if (distance <= WAYTATOR_TIMELINE_SNAP && distance < best_distance) {
      best = target;
      best_distance = distance;
    }
  }

  return best;
}

//the playhead and every edge of the footage, of either rail, save the one that is dragged
static void
waytator_video_timeline_collect_snaps(WaytatorVideoTimeline *self,
                                      gint64                 dragged)
{
  self->drag.snaps = g_array_new(FALSE, FALSE, sizeof(gint64));
  g_array_append_val(self->drag.snaps, self->playhead);
  for (int i = WAYTATOR_VIDEO_RAIL_VIDEO; i <= WAYTATOR_VIDEO_RAIL_AUDIO; i++) {
    for (guint j = 0; j <= self->blocks[i]->len; j++) {
      const gint64 time = waytator_video_timeline_edge_time(self->blocks[i], j);

      if (time != dragged)
        g_array_append_val(self->drag.snaps, time);
    }
  }
}

static void
waytator_video_timeline_begin_edge(WaytatorVideoTimeline *self)
{
  GArray *blocks = self->blocks[self->drag.hit.rail];
  const guint edge = self->drag.hit.block;

  self->drag.mode = waytator_video_timeline_edge_mode(self, &self->drag.hit, &self->drag.segment);
  self->drag.anchor = waytator_video_timeline_edge_time(blocks, edge);
  waytator_video_timeline_collect_snaps(self, self->drag.anchor);
}

static void
waytator_video_timeline_append_ids(GArray                  *ids,
                                   const WaytatorVideoChip *chip)
{
  g_array_append_vals(ids, chip->ids, chip->n_ids);
}

//takes hold of the chip that was pressed, and to move it, of everything else selected with it too. it is selected from
//then on. FALSE when the drag ended over that, whoever hears of the selection can change the edit
static gboolean
waytator_video_timeline_pick_up_objects(WaytatorVideoTimeline *self)
{
  const WaytatorVideoChip *held = waytator_video_lanes_find(self->lanes, self->drag.hit.object);
  const GArray *objects = waytator_video_state_get_objects(self->state);
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));
  gboolean together;

  g_return_val_if_fail(held != NULL, FALSE);

  together = self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE && waytator_video_timeline_chip_selected(self, held);
  for (guint i = 0; i < self->lanes->n_chips; i++) {
    const WaytatorVideoChip *chip = &self->lanes->chips[i];

    if (chip == held || (together && waytator_video_timeline_chip_selected(self, chip)))
      waytator_video_timeline_append_ids(ids, chip);
  }

  self->drag.holds = g_array_copy(self->holds);
  if (self->drag.mode != WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE)
    waytator_video_timeline_hold_end(self, held, self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_START);
  waytator_video_timeline_collect_snaps(self, -1);
  self->drag.objects = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoObjectTimes));
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *object = waytator_video_objects_get(objects, i);

    if (waytator_video_timeline_has_id(ids, object->id)) {
      const WaytatorVideoObjectTimes times = { object->id, object->start, object->end };

      g_array_append_val(self->drag.objects, times);
    } else {
      g_array_append_val(self->drag.snaps, object->start);
      g_array_append_val(self->drag.snaps, object->end);
    }
  }

  self->drag.landings = g_new(int, MAX(self->drag.objects->len, 1));
  for (guint i = 0; i < self->drag.objects->len; i++) {
    const guint id = g_array_index(self->drag.objects, WaytatorVideoObjectTimes, i).id;

    self->drag.landings[i] = 2 * (int) waytator_video_objects_find(objects, id)->row;
  }

  waytator_video_timeline_take_objects(self, ids);
  return waytator_video_timeline_drags_objects(self);
}

static void
waytator_video_timeline_begin_move(WaytatorVideoTimeline *self)
{
  g_clear_handle_id(&self->drag.hold_source, g_source_remove);
  self->drag.mode = WAYTATOR_TIMELINE_DRAG_MOVE;
  self->drag.blocks = g_array_ref(self->blocks[self->drag.hit.rail]);
  self->drag.before = G_MAXUINT;
  waytator_video_timeline_invalidate(self);
  waytator_video_timeline_set_cursor(self);
}

static gboolean
waytator_video_timeline_touch_held(gpointer user_data)
{
  WaytatorVideoTimeline *self = user_data;

  self->drag.hold_source = 0;
  if (self->drag.mode != WAYTATOR_TIMELINE_DRAG_PRESS || !waytator_video_timeline_editable(self))
    return G_SOURCE_REMOVE;

  if (self->drag.hit.kind == WAYTATOR_TIMELINE_HIT_BLOCK) {
    waytator_video_timeline_begin_move(self);
    waytator_video_timeline_drag_apply(self);
  } else if (self->drag.hit.kind == WAYTATOR_TIMELINE_HIT_CHIP) {
    //it shows as selected right away, so the finger knows it has it
    self->drag.mode = WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE;
    waytator_video_timeline_pick_up_objects(self);
  }

  return G_SOURCE_REMOVE;
}

static void
waytator_video_timeline_press(WaytatorVideoTimeline *self,
                              double                 x,
                              double                 y,
                              GdkModifierType        modifiers,
                              gboolean               touch)
{
  WaytatorTimelineHit hit;

  waytator_video_timeline_cancel(self);
  self->drag.start_x = self->drag.x = x;
  self->drag.start_y = self->drag.y = y;
  self->drag.touch = touch;
  self->drag.moved = FALSE;
  self->drag.start_offset = self->offset;
  self->drag.start_scrolled = self->scrolled;
  self->drag.left_lane = FALSE;
  self->drag.grab_time = waytator_video_timeline_time(self, x);
  self->drag.before = G_MAXUINT;
  self->drag.toggle = (modifiers & GDK_CONTROL_MASK) != 0;
  self->drag.mode = WAYTATOR_TIMELINE_DRAG_NONE;
  if (self->state == NULL)
    return;

  waytator_video_timeline_hit(self, x, y, touch, &hit);
  self->drag.hit = hit;
  self->drag.state = waytator_video_state_ref(self->state);
  self->drag.lanes = waytator_video_lanes_new(waytator_video_state_get_objects(self->state), NULL);

  switch (hit.kind) {
  case WAYTATOR_TIMELINE_HIT_RULER:
    self->drag.mode = WAYTATOR_TIMELINE_DRAG_SEEK;
    waytator_video_timeline_seek(self, waytator_video_timeline_seek_time(self, x), TRUE);
    break;
  case WAYTATOR_TIMELINE_HIT_SCROLLBAR: {
    const double duration = waytator_video_timeline_duration(self);
    const double span = self->track_width * self->scale;
    const double thumb_width = MAX(24, self->track_width * span / duration);
    const double thumb_x = self->track_x + (self->track_width - thumb_width) * self->offset / MAX(1.0, duration - span);

    //a press beside the thumb brings it there first
    if (x < thumb_x || x > thumb_x + thumb_width)
      waytator_video_timeline_set_view(self,
                                       (x - thumb_width / 2 - self->track_x) / (self->track_width - thumb_width)
                                       * (duration - span),
                                       self->scale);
    self->drag.mode = WAYTATOR_TIMELINE_DRAG_SCROLLBAR;
    self->drag.start_offset = self->offset;
    break;
  }
  case WAYTATOR_TIMELINE_HIT_LANES_BAR: {
    graphene_rect_t track;
    graphene_rect_t thumb;

    const double way = waytator_video_timeline_get_lanes_bar(self, &track, &thumb);
    //without a thumb between them the arrows share the bar
    const double arrow = waytator_video_timeline_lanes_bar_has_thumb(&track)
                       ? WAYTATOR_TIMELINE_LANES_BAR_ARROW
                       : track.size.height / 2;

    if (y < track.origin.y + arrow * waytator_video_timeline_lanes_arrow(self, FALSE))
      waytator_video_timeline_scroll_lanes(self, self->scrolled - WAYTATOR_VIDEO_LANE_STEP);
    else if (y > track.origin.y + track.size.height - arrow * waytator_video_timeline_lanes_arrow(self, TRUE))
      waytator_video_timeline_scroll_lanes(self, self->scrolled + WAYTATOR_VIDEO_LANE_STEP);
    else if (y < thumb.origin.y || y > thumb.origin.y + thumb.size.height)
      waytator_video_timeline_scroll_lanes(self,
                                           (y - track.origin.y - (track.size.height - way) / 2) / way
                                           * waytator_video_timeline_farthest(self));
    self->drag.mode = WAYTATOR_TIMELINE_DRAG_LANES_BAR;
    self->drag.start_scrolled = self->scrolled;
    break;
  }
  case WAYTATOR_TIMELINE_HIT_EDGE:
    waytator_video_timeline_begin_edge(self);
    break;
  case WAYTATOR_TIMELINE_HIT_CHIP_END:
    self->drag.mode = waytator_video_timeline_chip_end_mode(&hit);
    break;
  case WAYTATOR_TIMELINE_HIT_CHIP:
  case WAYTATOR_TIMELINE_HIT_BLOCK:
  case WAYTATOR_TIMELINE_HIT_EMPTY:
    if ((modifiers & GDK_SHIFT_MASK) != 0 && hit.rail != WAYTATOR_TIMELINE_RAIL_OBJECTS) {
      self->drag.mode = WAYTATOR_TIMELINE_DRAG_RANGE;
      self->drag.anchor = waytator_video_timeline_round_time(self, self->drag.grab_time);
      break;
    }
    self->drag.mode = WAYTATOR_TIMELINE_DRAG_PRESS;
    if (touch && hit.kind != WAYTATOR_TIMELINE_HIT_EMPTY)
      self->drag.hold_source = g_timeout_add(WAYTATOR_TIMELINE_TOUCH_HOLD, waytator_video_timeline_touch_held, self);
    break;
  case WAYTATOR_TIMELINE_HIT_NONE:
  default:
    break;
  }

  waytator_video_timeline_set_cursor(self);
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

//picks the boundary a moved block would land nearest to where it is held, or none for back where it was
static void
waytator_video_timeline_move_target(WaytatorVideoTimeline *self)
{
  GArray *blocks = self->drag.blocks;
  const WaytatorVideoRailBlock *moved = waytator_video_timeline_block(blocks, self->drag.hit.block);
  const gint64 length = moved->end - moved->start;
  const gint64 held = moved->start + waytator_video_timeline_time(self, self->drag.x) - self->drag.grab_time;
  const guint n_segments = waytator_video_state_get_n_segments(self->drag.state);
  gint64 best_distance = ABS(held - moved->start);

  self->drag.before = G_MAXUINT;
  for (guint edge = 0; edge <= blocks->len; edge++) {
    const guint before = edge < blocks->len ? waytator_video_timeline_block(blocks, edge)->first : n_segments;
    const gint64 time = waytator_video_timeline_edge_time(blocks, edge);
    const gint64 lands = time <= moved->start ? time : time - length;

    if (before >= moved->first && before <= moved->last + 1)
      continue;
    if (ABS(held - lands) < best_distance) {
      best_distance = ABS(held - lands);
      self->drag.before = before;
      self->drag.before_time = time;
    }
  }
}

static void
waytator_video_timeline_drag_edit(WaytatorVideoTimeline *self)
{
  const WaytatorVideoSegment *segment = waytator_video_state_get_segment(self->drag.state, self->drag.segment);
  //the edge goes as far as the pointer has, from wherever beside it the press was
  const gint64 edge = self->drag.anchor + waytator_video_timeline_time(self, self->drag.x) - self->drag.grab_time;
  const gint64 change = waytator_video_timeline_snap(self, edge) - self->drag.anchor;

  if (!self->drag.moved)
    return;

  if (!self->drag.grouped) {
    waytator_video_edit_begin_group(self->edit);
    self->drag.grouped = TRUE;
  }

  //the pointer moves through timeline time, the segment's speed turns it into source time
  self->editing = TRUE;
  switch (self->drag.mode) {
  case WAYTATOR_TIMELINE_DRAG_TRIM_END:
    waytator_video_edit_trim_end(self->edit,
                                 self->drag.segment,
                                 segment->source_end + llround(change * segment->speed));
    break;
  case WAYTATOR_TIMELINE_DRAG_TRIM_START:
    waytator_video_edit_trim_start(self->edit,
                                   self->drag.segment,
                                   segment->source_start + llround(change * segment->speed));
    break;
  case WAYTATOR_TIMELINE_DRAG_EDGE:
    if (change < 0) {
      const WaytatorVideoSegment *before = waytator_video_state_get_segment(self->drag.state, self->drag.segment - 1);

      waytator_video_edit_move_edge(self->edit,
                                    self->drag.segment,
                                    before->source_end + llround(change * before->speed));
    } else {
      waytator_video_edit_move_edge(self->edit,
                                    self->drag.segment,
                                    segment->source_start + llround(change * segment->speed));
    }
    break;
  default:
    break;
  }
  self->editing = FALSE;
}

//puts what is held where the pointer has taken it, going by where it was so nothing adds up on the way
static void
waytator_video_timeline_drag_objects(WaytatorVideoTimeline *self)
{
  const WaytatorVideoChip *held = waytator_video_lanes_find(self->drag.lanes, self->drag.hit.object);
  const gboolean start_only = self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_START;
  const gboolean end_only = self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_END;
  const double down = waytator_video_timeline_dragged_down(self);
  g_autoptr(GArray) times = NULL;
  WaytatorVideoRowAim aim;
  gint64 change = waytator_video_timeline_time(self, self->drag.x) - self->drag.grab_time;

  if (!self->drag.moved || (self->drag.objects == NULL && !waytator_video_timeline_pick_up_objects(self)))
    return;

  change += waytator_video_lanes_snap(&g_array_index(self->drag.snaps, gint64, 0),
                                      self->drag.snaps->len,
                                      (end_only ? held->end : held->start) + change,
                                      (start_only ? held->start : held->end) + change,
                                      llround(WAYTATOR_TIMELINE_SNAP * self->scale));

  //the edit keeps them inside the video, and at least a step long
  times = g_array_copy(self->drag.objects);
  for (guint i = 0; i < times->len; i++) {
    WaytatorVideoObjectTimes *moved = &g_array_index(times, WaytatorVideoObjectTimes, i);

    if (!end_only)
      moved->start += change;
    if (!start_only)
      moved->end += change;
  }

  self->drag.left_lane |= fabs(down) >= WAYTATOR_VIDEO_LANE_HOLD;
  waytator_video_lanes_aim(down, held->lane, self->drag.lanes->n_lanes, self->drag.left_lane, &aim);
  if (!self->drag.grouped) {
    self->drag.grouped = TRUE;
    waytator_video_edit_begin_group(self->edit);
  }
  self->editing = TRUE;
  waytator_video_edit_drag_objects(self->edit,
                                   self->drag.state,
                                   &g_array_index(times, WaytatorVideoObjectTimes, 0),
                                   times->len,
                                   start_only || end_only ? NULL : &aim,
                                   self->drag.landings);
  self->editing = FALSE;
  //also where it changes nothing yet, the chip goes along with the pointer
  waytator_video_timeline_invalidate_chips(self);
}

static void
waytator_video_timeline_drag_apply(WaytatorVideoTimeline *self)
{
  const double x = self->drag.x;

  switch (self->drag.mode) {
  case WAYTATOR_TIMELINE_DRAG_SEEK: {
    const gint64 time = waytator_video_timeline_seek_time(self, x);

    if (time != self->drag.seek_time)
      waytator_video_timeline_seek(self, time, TRUE);
    break;
  }
  case WAYTATOR_TIMELINE_DRAG_SCROLLBAR: {
    const double duration = waytator_video_timeline_duration(self);
    const double span = self->track_width * self->scale;
    const double thumb_width = MAX(24, self->track_width * span / duration);

    waytator_video_timeline_set_view(self,
                                     self->drag.start_offset
                                     + (x - self->drag.start_x) * (duration - span)
                                       / MAX(1.0, self->track_width - thumb_width),
                                     self->scale);
    break;
  }
  case WAYTATOR_TIMELINE_DRAG_PAN:
    waytator_video_timeline_set_view(self,
                                     self->drag.start_offset - (x - self->drag.start_x) * self->scale,
                                     self->scale);
    break;
  case WAYTATOR_TIMELINE_DRAG_LANES_BAR: {
    graphene_rect_t track;
    graphene_rect_t thumb;

    const double way = waytator_video_timeline_get_lanes_bar(self, &track, &thumb);

    waytator_video_timeline_scroll_lanes(self,
                                         self->drag.start_scrolled
                                         + (self->drag.y - self->drag.start_y) * waytator_video_timeline_farthest(self)
                                           / way);
    break;
  }
  case WAYTATOR_TIMELINE_DRAG_LANES:
    waytator_video_timeline_scroll_lanes(self, self->drag.start_scrolled - (self->drag.y - self->drag.start_y));
    break;
  case WAYTATOR_TIMELINE_DRAG_RANGE: {
    const gint64 time = waytator_video_timeline_round_time(self, waytator_video_timeline_time(self, x));

    waytator_video_timeline_emit_selection(self,
                                           MIN(time, self->drag.anchor),
                                           MAX(time, self->drag.anchor),
                                           (WaytatorVideoRail) self->drag.hit.rail);
    break;
  }
  case WAYTATOR_TIMELINE_DRAG_MOVE:
    waytator_video_timeline_move_target(self);
    gtk_widget_queue_draw(GTK_WIDGET(self));
    break;
  case WAYTATOR_TIMELINE_DRAG_TRIM_START:
  case WAYTATOR_TIMELINE_DRAG_TRIM_END:
  case WAYTATOR_TIMELINE_DRAG_EDGE:
    waytator_video_timeline_drag_edit(self);
    break;
  case WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_START:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_END:
    waytator_video_timeline_drag_objects(self);
    break;
  default:
    break;
  }
}

//whether an end of a chip has been dragged to the other one, or past it, so there is nothing left of it to shorten
static gboolean
waytator_video_timeline_passed_other_end(WaytatorVideoTimeline *self)
{
  const WaytatorVideoChip *chip = waytator_video_lanes_find(self->lanes, self->drag.hit.object);
  const gint64 time = waytator_video_timeline_time(self, self->drag.x);

  if (chip == NULL)
    return FALSE;
  if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_START)
    return time >= chip->end;
  return self->drag.mode == WAYTATOR_TIMELINE_DRAG_OBJECT_END && time <= chip->start;
}

//how fast a drag held near either end scrolls, in pixels a frame
static double
waytator_video_timeline_autoscroll_speed(WaytatorVideoTimeline *self)
{
  const double left = self->gutter + WAYTATOR_TIMELINE_AUTOSCROLL_ZONE;
  const double right = gtk_widget_get_width(GTK_WIDGET(self)) - WAYTATOR_TIMELINE_AUTOSCROLL_ZONE;

  switch (self->drag.mode) {
  case WAYTATOR_TIMELINE_DRAG_SEEK:
  case WAYTATOR_TIMELINE_DRAG_RANGE:
  case WAYTATOR_TIMELINE_DRAG_MOVE:
  case WAYTATOR_TIMELINE_DRAG_TRIM_START:
  case WAYTATOR_TIMELINE_DRAG_TRIM_END:
  case WAYTATOR_TIMELINE_DRAG_EDGE:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_START:
  case WAYTATOR_TIMELINE_DRAG_OBJECT_END:
    break;
  default:
    return 0;
  }

  //it would only carry the end that holds still away
  if (waytator_video_timeline_passed_other_end(self))
    return 0;

  if (self->drag.x < left)
    return -WAYTATOR_TIMELINE_AUTOSCROLL_SPEED * MIN(1.0, (left - self->drag.x) / WAYTATOR_TIMELINE_AUTOSCROLL_ZONE);
  if (self->drag.x > right)
    return WAYTATOR_TIMELINE_AUTOSCROLL_SPEED * MIN(1.0, (self->drag.x - right) / WAYTATOR_TIMELINE_AUTOSCROLL_ZONE);
  return 0;
}

//the same up and down, for a chip that is moved to another lane. one on the first or last lane in view is that near an edge
//from the start, so it has to have left its lane
static double
waytator_video_timeline_autoscroll_lanes_speed(WaytatorVideoTimeline *self)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double zone = WAYTATOR_TIMELINE_LANES_AUTOSCROLL_ZONE;
  const double above = rail->origin.y + zone - self->drag.y;
  const double below = self->drag.y - (rail->origin.y + rail->size.height - zone);

  if (self->drag.mode != WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE || !self->drag.left_lane)
    return 0;

  if (above > 0 && self->scrolled > 0)
    return -WAYTATOR_TIMELINE_LANES_AUTOSCROLL_SPEED * MIN(1.0, above / (2 * zone));
  if (below > 0 && self->scrolled < waytator_video_timeline_farthest(self))
    return WAYTATOR_TIMELINE_LANES_AUTOSCROLL_SPEED * MIN(1.0, below / (2 * zone));
  return 0;
}

static gboolean
waytator_video_timeline_autoscroll(GtkWidget     *widget,
                                   GdkFrameClock *clock,
                                   gpointer       user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(widget);
  const double speed = waytator_video_timeline_autoscroll_speed(self);
  const double lanes_speed = waytator_video_timeline_autoscroll_lanes_speed(self);
  const double offset = self->offset;
  const double scrolled = self->scrolled;

  (void) clock;
  (void) user_data;

  if (speed == 0 && lanes_speed == 0) {
    self->autoscroll_tick = 0;
    return G_SOURCE_REMOVE;
  }

  waytator_video_timeline_set_view(self, self->offset + speed * self->scale, self->scale);
  waytator_video_timeline_scroll_lanes(self, self->scrolled + lanes_speed);
  if (self->offset != offset || self->scrolled != scrolled)
    waytator_video_timeline_drag_apply(self);
  return G_SOURCE_CONTINUE;
}

//whether a finger on the lanes has set off up or down, which is for scrolling them. it hasn't picked up anything yet
//then, though it can have come down on the end of a chip
static gboolean
waytator_video_timeline_finger_scrolls_lanes(WaytatorVideoTimeline *self)
{
  const double across = fabs(self->drag.x - self->drag.start_x);
  const double down = fabs(self->drag.y - self->drag.start_y);
  const gboolean at_end = waytator_video_timeline_drags_objects(self) && self->drag.objects == NULL;

  return self->drag.touch
      && (self->drag.mode == WAYTATOR_TIMELINE_DRAG_PRESS || at_end)
      && self->drag.hit.rail == WAYTATOR_TIMELINE_RAIL_OBJECTS
      && waytator_video_timeline_lanes_overflow(self)
      && down > across
      && down >= (at_end ? WAYTATOR_TIMELINE_EDGE_THRESHOLD : WAYTATOR_TIMELINE_DRAG_THRESHOLD);
}

static void
waytator_video_timeline_motion(WaytatorVideoTimeline *self,
                               double                 x,
                               double                 y)
{
  const double distance = hypot(x - self->drag.start_x, y - self->drag.start_y);

  self->drag.x = x;
  self->drag.y = y;
  if (waytator_video_timeline_finger_scrolls_lanes(self)) {
    g_clear_handle_id(&self->drag.hold_source, g_source_remove);
    self->drag.mode = WAYTATOR_TIMELINE_DRAG_LANES;
    waytator_video_timeline_set_cursor(self);
  }
  if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_PRESS) {
    if (distance < WAYTATOR_TIMELINE_DRAG_THRESHOLD)
      return;

    g_clear_handle_id(&self->drag.hold_source, g_source_remove);
    if (self->drag.touch)
      self->drag.mode = WAYTATOR_TIMELINE_DRAG_PAN;
    else if (self->drag.hit.kind == WAYTATOR_TIMELINE_HIT_BLOCK && waytator_video_timeline_editable(self))
      waytator_video_timeline_begin_move(self);
    else if (self->drag.hit.kind == WAYTATOR_TIMELINE_HIT_CHIP && waytator_video_timeline_editable(self))
      self->drag.mode = WAYTATOR_TIMELINE_DRAG_OBJECT_MOVE;
    else if (self->drag.hit.rail != WAYTATOR_TIMELINE_RAIL_OBJECTS)
      self->drag.mode = WAYTATOR_TIMELINE_DRAG_RANGE;
    else
      self->drag.mode = WAYTATOR_TIMELINE_DRAG_NONE;

    if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_RANGE)
      self->drag.anchor = waytator_video_timeline_round_time(self, self->drag.grab_time);
    waytator_video_timeline_set_cursor(self);
  }

  if ((waytator_video_timeline_drag_edits(self) || waytator_video_timeline_drags_objects(self))
      && distance >= WAYTATOR_TIMELINE_EDGE_THRESHOLD)
    self->drag.moved = TRUE;

  waytator_video_timeline_drag_apply(self);
  if (self->autoscroll_tick == 0
      && (waytator_video_timeline_autoscroll_speed(self) != 0 || waytator_video_timeline_autoscroll_lanes_speed(self) != 0))
    self->autoscroll_tick = gtk_widget_add_tick_callback(GTK_WIDGET(self),
                                                         waytator_video_timeline_autoscroll,
                                                         NULL,
                                                         NULL);
}

//keeps a chip that was let go of where it came down, in view. the lanes above it can have closed up or been opened, and
//scrolling by as much from where they were scrolled to leaves the others where they were
static void
waytator_video_timeline_settle_chip(WaytatorVideoTimeline *self,
                                    guint                  object,
                                    int                    landing,
                                    double                 scrolled)
{
  g_autoptr(GArray) held = g_array_new(FALSE, FALSE, sizeof(guint));
  const WaytatorVideoChip *chip = waytator_video_lanes_find(self->lanes, object);

  if (chip == NULL)
    return;

  //a new lane opens where the one beneath it was
  waytator_video_timeline_scroll_lanes(self,
                                       scrolled
                                       + ((int) chip->lane - (landing + 1) / 2) * WAYTATOR_VIDEO_LANE_STEP);
  g_array_append_val(held, object);
  waytator_video_timeline_want(self, held);
}

gboolean
waytator_video_timeline_is_dragging_objects(WaytatorVideoTimeline *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self), FALSE);

  return waytator_video_timeline_drags_objects(self) && self->drag.objects != NULL;
}

//lets go of whatever is held, keeping what the drag has done to the edit, or with call_off taking it back
static void
waytator_video_timeline_end_drag(WaytatorVideoTimeline *self,
                                 gboolean               call_off)
{
  const gboolean moved = self->drag.mode == WAYTATOR_TIMELINE_DRAG_MOVE;
  const gboolean edited = waytator_video_timeline_drag_edits(self);
  const gboolean grouped = self->drag.grouped;
  const gboolean held_lanes = self->drag.lanes != NULL;
  const gboolean carried = waytator_video_timeline_drags_objects(self) && self->drag.landings != NULL;
  const gboolean dropped = waytator_video_timeline_is_dragging_objects(self);
  const guint object = self->drag.hit.object;
  const double scrolled = self->scrolled;
  int landing = 0;

  for (guint i = 0; carried && i < self->drag.objects->len; i++) {
    if (g_array_index(self->drag.objects, WaytatorVideoObjectTimes, i).id == object)
      landing = self->drag.landings[i];
  }

  g_clear_handle_id(&self->drag.hold_source, g_source_remove);
  if (self->autoscroll_tick != 0) {
    gtk_widget_remove_tick_callback(GTK_WIDGET(self), self->autoscroll_tick);
    self->autoscroll_tick = 0;
  }
  g_clear_pointer(&self->drag.state, waytator_video_state_unref);
  g_clear_pointer(&self->drag.blocks, g_array_unref);
  g_clear_pointer(&self->drag.snaps, g_array_unref);
  g_clear_pointer(&self->drag.lanes, waytator_video_lanes_free);
  g_clear_pointer(&self->drag.objects, g_array_unref);
  g_clear_pointer(&self->drag.landings, g_free);
  if (call_off && self->drag.holds != NULL) {
    g_array_unref(self->holds);
    self->holds = g_steal_pointer(&self->drag.holds);
  }
  g_clear_pointer(&self->drag.holds, g_array_unref);
  self->drag.mode = WAYTATOR_TIMELINE_DRAG_NONE;
  self->drag.grouped = FALSE;
  self->drag.toggle = FALSE;

  //last, since the edit can change with it and the drag is over by then
  if (grouped) {
    if (call_off)
      waytator_video_edit_cancel_group(self->edit);
    else
      waytator_video_edit_end_group(self->edit);
  }
  //any press holds the lanes, and what it did isn't all that can have changed the objects meanwhile
  if (held_lanes)
    waytator_video_timeline_update_lanes(self);
  if (carried && call_off)
    waytator_video_timeline_scroll_lanes(self, self->drag.start_scrolled);
  else if (carried)
    waytator_video_timeline_settle_chip(self, object, landing, scrolled);
  if (edited)
    waytator_video_timeline_update_view(self);
  if (moved)
    waytator_video_timeline_invalidate(self);
  waytator_video_timeline_set_cursor(self);
  gtk_widget_queue_draw(GTK_WIDGET(self));
  if (dropped)
    g_signal_emit(self, waytator_video_timeline_signals[SIGNAL_OBJECTS_DROPPED], 0);
}

//a click on a block selects it, or with ctrl adds it to the selection or takes it out
static void
waytator_video_timeline_pick_block(WaytatorVideoTimeline        *self,
                                   const WaytatorVideoRailBlock *block,
                                   WaytatorVideoRail             rail)
{
  if (self->drag.toggle)
    waytator_video_timeline_toggle_selection(self, block->start, block->end, rail);
  else
    waytator_video_timeline_emit_selection(self, block->start, block->end, rail);
}

static gboolean
waytator_video_timeline_shows_any(WaytatorVideoTimeline *self,
                                  const GArray          *ids,
                                  gint64                 time)
{
  const gint64 step_time = waytator_video_state_snap_time(self->state, time);
  g_autoptr(GArray) shown = waytator_video_state_objects_at(self->state, step_time);

  for (guint i = 0; i < shown->len; i++) {
    if (waytator_video_timeline_has_id(ids, waytator_video_objects_get(shown, i)->id))
      return TRUE;
  }

  return FALSE;
}

//the first step a chip shows on. an edit can leave its start between two of them, and then that is the later one
static gint64
waytator_video_timeline_chip_first_step(WaytatorVideoTimeline *self,
                                        const GArray          *ids,
                                        gint64                 start)
{
  const gint64 step = waytator_video_state_time_step(self->state, start);
  const gint64 time = waytator_video_state_step_time(self->state, step);

  if (waytator_video_timeline_shows_any(self, ids, time) || step + 1 >= waytator_video_state_get_n_steps(self->state))
    return time;
  return waytator_video_state_step_time(self->state, step + 1);
}

//a click on a chip selects everything on it, or with ctrl adds that to the selection or takes it out. the playhead only
//goes there when nothing of it shows where it is, and not for ctrl, which is for gathering several
static void
waytator_video_timeline_click_objects(WaytatorVideoTimeline     *self,
                                      const WaytatorTimelineHit *hit,
                                      double                     x,
                                      gboolean                   toggle)
{
  GtkSettings *settings = gtk_widget_get_settings(GTK_WIDGET(self));
  const WaytatorVideoChip *chip = hit->kind != WAYTATOR_TIMELINE_HIT_EMPTY
                                ? waytator_video_lanes_find(self->lanes, hit->object)
                                : NULL;
  const gint64 now = g_get_monotonic_time();
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));
  g_autoptr(GArray) selected = g_array_new(FALSE, FALSE, sizeof(guint));
  gint64 shown_at;
  gboolean twice;
  int longest;
  int farthest;

  if (chip == NULL) {
    self->clicked_object = 0;
    if (!toggle)
      waytator_video_timeline_clear_selection(self);
    g_signal_emit(self, waytator_video_timeline_signals[SIGNAL_OBJECTS_CLICKED], 0);
    return;
  }

  waytator_video_timeline_append_ids(ids, chip);
  shown_at = waytator_video_timeline_shows_any(self, ids, self->playhead)
           ? -1
           : waytator_video_timeline_chip_first_step(self, ids, chip->start);

  g_object_get(settings, "gtk-double-click-time", &longest, "gtk-double-click-distance", &farthest, NULL);
  twice = !toggle
       && self->clicked_object == g_array_index(ids, guint, 0)
       && now - self->clicked_time <= (gint64) longest * 1000
       && fabs(x - self->clicked_x) <= farthest;
  self->clicked_object = toggle || twice ? 0 : g_array_index(ids, guint, 0);
  self->clicked_time = now;
  self->clicked_x = x;

  if (toggle) {
    const gboolean out = waytator_video_timeline_chip_selected(self, chip);

    for (guint i = 0; i < self->selected->len; i++) {
      const guint id = g_array_index(self->selected, guint, i);

      if (!waytator_video_timeline_has_id(ids, id))
        g_array_append_val(selected, id);
    }
    if (!out)
      waytator_video_timeline_append_ids(selected, chip);
  } else {
    waytator_video_timeline_append_ids(selected, chip);
  }

  //one that is cut off by the end of the rail comes in whole, also when it was selected already
  waytator_video_timeline_want(self, ids);
  waytator_video_timeline_take_objects(self, selected);
  g_signal_emit(self, waytator_video_timeline_signals[SIGNAL_OBJECTS_CLICKED], 0);
  if (!toggle && shown_at >= 0)
    waytator_video_timeline_seek(self, shown_at, FALSE);
  if (twice && waytator_video_timeline_editable(self))
    g_signal_emit(self, waytator_video_timeline_signals[SIGNAL_OBJECT_ACTIVATED], 0, g_array_index(ids, guint, 0));
}

static void
waytator_video_timeline_release(WaytatorVideoTimeline *self,
                                double                 x,
                                double                 y)
{
  waytator_video_timeline_motion(self, x, y);

  if (self->drag.hit.rail == WAYTATOR_TIMELINE_RAIL_OBJECTS) {
    const WaytatorTimelineHit hit = self->drag.hit;
    const gboolean toggle = self->drag.toggle;
    //an end that never moved is a click too, a chip picked up and put back isn't
    const gboolean click = self->drag.mode == WAYTATOR_TIMELINE_DRAG_PRESS
                        || (waytator_video_timeline_drags_objects(self)
                            && !self->drag.moved
                            && self->drag.objects == NULL);

    //over before anyone hears of the click, which can lead to anything
    waytator_video_timeline_end_drag(self, FALSE);
    if (click)
      waytator_video_timeline_click_objects(self, &hit, x, toggle);
    return;
  }

  switch (self->drag.mode) {
  case WAYTATOR_TIMELINE_DRAG_PRESS:
    if (self->drag.hit.kind == WAYTATOR_TIMELINE_HIT_BLOCK) {
      const WaytatorVideoRailBlock *block = waytator_video_timeline_block(self->blocks[self->drag.hit.rail],
                                                                          self->drag.hit.block);

      waytator_video_timeline_pick_block(self, block, (WaytatorVideoRail) self->drag.hit.rail);
    } else if (!self->drag.toggle) {
      waytator_video_timeline_clear_selection(self);
    }
    break;
  case WAYTATOR_TIMELINE_DRAG_SEEK:
    waytator_video_timeline_seek(self, self->drag.seek_time, FALSE);
    break;
  case WAYTATOR_TIMELINE_DRAG_MOVE: {
    const WaytatorVideoRailBlock *block = waytator_video_timeline_block(self->drag.blocks, self->drag.hit.block);
    const guint first_id = waytator_video_state_get_segment(self->drag.state, block->first)->id;
    const guint last_id = waytator_video_state_get_segment(self->drag.state, block->last)->id;
    const WaytatorVideoRail rail = (WaytatorVideoRail) self->drag.hit.rail;

    gboolean moved = FALSE;

    if (self->drag.before != G_MAXUINT) {
      self->editing = TRUE;
      moved = waytator_video_edit_move(self->edit, block->first, block->last - block->first + 1, self->drag.before);
      self->editing = FALSE;
    }
    //picked up and put back where it was still picks it
    if (moved)
      waytator_video_timeline_select_segments(self, first_id, last_id, rail);
    else
      waytator_video_timeline_emit_selection(self, block->start, block->end, rail);
    break;
  }
  case WAYTATOR_TIMELINE_DRAG_TRIM_START:
  case WAYTATOR_TIMELINE_DRAG_TRIM_END:
  case WAYTATOR_TIMELINE_DRAG_EDGE: {
    //an edge pressed and let go picks what is under the pointer, so clicks near edges still land
    GArray *blocks = self->blocks[self->drag.hit.rail];
    const gint64 time = waytator_video_timeline_time(self, x);

    if (self->drag.moved)
      break;
    if (time >= 0 && time < waytator_video_timeline_duration(self)) {
      const guint index = waytator_video_timeline_block_at(blocks, time);
      const WaytatorVideoRailBlock *block = waytator_video_timeline_block(blocks, index);

      waytator_video_timeline_pick_block(self, block, (WaytatorVideoRail) self->drag.hit.rail);
    } else if (!self->drag.toggle) {
      waytator_video_timeline_clear_selection(self);
    }
    break;
  }
  default:
    break;
  }

  waytator_video_timeline_end_drag(self, FALSE);
}

static void
waytator_video_timeline_cancel(WaytatorVideoTimeline *self)
{
  if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_SEEK)
    waytator_video_timeline_seek(self, self->drag.seek_time, FALSE);
  if (self->drag.mode != WAYTATOR_TIMELINE_DRAG_NONE || self->drag.state != NULL)
    waytator_video_timeline_end_drag(self, FALSE);
}

//for whoever holds a chip to think better of it, which puts it back. FALSE when none is held
static gboolean
waytator_video_timeline_call_off(WaytatorVideoTimeline *self)
{
  if (!waytator_video_timeline_drags_objects(self)
      && (self->drag.mode != WAYTATOR_TIMELINE_DRAG_PRESS || self->drag.hit.kind != WAYTATOR_TIMELINE_HIT_CHIP))
    return FALSE;

  waytator_video_timeline_end_drag(self, TRUE);
  return TRUE;
}

static void
waytator_video_timeline_drag_begin(GtkGestureDrag *gesture,
                                   double          x,
                                   double          y,
                                   gpointer        user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);
  GtkEventController *controller = GTK_EVENT_CONTROLLER(gesture);
  GdkEvent *event = gtk_event_controller_get_current_event(controller);
  const gboolean touch = event != NULL && gdk_event_get_event_type(event) == GDK_TOUCH_BEGIN;

  if (!touch)
    gtk_widget_grab_focus(GTK_WIDGET(self));
  waytator_video_timeline_press(self, x, y, gtk_event_controller_get_current_event_state(controller), touch);
}

static void
waytator_video_timeline_drag_update(GtkGestureDrag *gesture,
                                    double          offset_x,
                                    double          offset_y,
                                    gpointer        user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);
  double x;
  double y;

  gtk_gesture_drag_get_start_point(gesture, &x, &y);
  waytator_video_timeline_motion(self, x + offset_x, y + offset_y);
}

static void
waytator_video_timeline_drag_end(GtkGestureDrag *gesture,
                                 double          offset_x,
                                 double          offset_y,
                                 gpointer        user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);
  double x;
  double y;

  if (self->drag.state == NULL)
    return;

  gtk_gesture_drag_get_start_point(gesture, &x, &y);
  waytator_video_timeline_release(self, x + offset_x, y + offset_y);
}

static void
waytator_video_timeline_drag_cancel(GtkGesture       *gesture,
                                    GdkEventSequence *sequence,
                                    gpointer          user_data)
{
  (void) gesture;
  (void) sequence;

  if (!waytator_video_timeline_call_off(WAYTATOR_VIDEO_TIMELINE(user_data)))
    waytator_video_timeline_cancel(WAYTATOR_VIDEO_TIMELINE(user_data));
}

static void
waytator_video_timeline_pan_begin(GtkGestureDrag *gesture,
                                  double          x,
                                  double          y,
                                  gpointer        user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);

  (void) gesture;
  (void) x;
  (void) y;

  self->pan_offset = self->offset;
}

static void
waytator_video_timeline_pan_update(GtkGestureDrag *gesture,
                                   double          offset_x,
                                   double          offset_y,
                                   gpointer        user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);

  (void) gesture;
  (void) offset_y;

  waytator_video_timeline_set_view(self, self->pan_offset - offset_x * self->scale, self->scale);
}

static void
waytator_video_timeline_pinch_begin(GtkGesture       *gesture,
                                    GdkEventSequence *sequence,
                                    gpointer          user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);
  double x;
  double y;

  (void) sequence;

  if (!gtk_gesture_get_bounding_box_center(gesture, &x, &y))
    return;

  //two fingers zoom, whatever the first one had started
  if (!waytator_video_timeline_call_off(self))
    waytator_video_timeline_cancel(self);
  self->pinch_scale = self->scale;
  self->pinch_time = self->offset + (x - self->track_x) * self->scale;
  gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
}

static void
waytator_video_timeline_pinch_changed(GtkGestureZoom *gesture,
                                      double          scale,
                                      gpointer        user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);
  double x;
  double y;
  double zoom;

  if (self->state == NULL || !gtk_gesture_get_bounding_box_center(GTK_GESTURE(gesture), &x, &y) || scale <= 0)
    return;

  //the time under the fingers stays under them, so a pinch can pan too
  zoom = CLAMP(self->pinch_scale / scale,
               waytator_video_timeline_min_scale(self),
               waytator_video_timeline_max_scale(self));
  self->fitted = waytator_video_timeline_is_fit(self, zoom);
  waytator_video_timeline_set_view(self, self->pinch_time - (x - self->track_x) * zoom, zoom);
}

static gboolean
waytator_video_timeline_is_over_lanes(WaytatorVideoTimeline *self)
{
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const double margin = WAYTATOR_TIMELINE_RAIL_GAP / 2.0;

  return self->pointer_x >= 0
      && self->pointer_y >= rail->origin.y - margin
      && self->pointer_y < rail->origin.y + rail->size.height + margin;
}

//by turns of a wheel, or by pixels
static void
waytator_video_timeline_scroll_by(WaytatorVideoTimeline *self,
                                  double                 dx,
                                  double                 dy,
                                  gboolean               wheel,
                                  GdkModifierType        modifiers)
{
  if ((modifiers & GDK_CONTROL_MASK) != 0) {
    const double x = self->pointer_x >= 0 ? self->pointer_x : self->track_x + self->track_width / 2;
    const double zoom = wheel ? pow(WAYTATOR_TIMELINE_WHEEL_ZOOM_STEP, dy) : exp(dy * 0.01);

    waytator_video_timeline_zoom_around(self, self->scale * zoom, x);
    return;
  }

  //the lanes are the one thing here to go up and down. whichever way there is more of, or a finger on a touchpad would
  //drift through time as it goes down
  if (waytator_video_timeline_is_over_lanes(self)
      && (modifiers & GDK_SHIFT_MASK) == 0
      && waytator_video_timeline_lanes_overflow(self)
      && fabs(dy) >= fabs(dx)) {
    if (self->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE)
      waytator_video_timeline_scroll_lanes(self, self->scrolled + dy * (wheel ? WAYTATOR_VIDEO_LANE_STEP : 1));
    return;
  }

  //everything else only goes sideways, so the wheel and either touchpad direction scroll it
  waytator_video_timeline_set_view(self,
                                   self->offset + (dx + dy) * (wheel ? WAYTATOR_TIMELINE_WHEEL_SCROLL : 1) * self->scale,
                                   self->scale);
}

static gboolean
waytator_video_timeline_scroll(GtkEventControllerScroll *controller,
                               double                    dx,
                               double                    dy,
                               gpointer                  user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);

  if (self->state == NULL)
    return FALSE;

  waytator_video_timeline_scroll_by(self,
                                    dx,
                                    dy,
                                    gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_WHEEL,
                                    gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller)));
  return TRUE;
}

static void
waytator_video_timeline_update_hover(WaytatorVideoTimeline *self)
{
  WaytatorTimelineHit hit;

  if (self->drag.mode != WAYTATOR_TIMELINE_DRAG_NONE || self->pointer_x < 0)
    return;

  waytator_video_timeline_hit(self, self->pointer_x, self->pointer_y, FALSE, &hit);
  if (hit.kind != self->hover.kind || hit.rail != self->hover.rail || hit.block != self->hover.block
      || hit.before != self->hover.before || hit.object != self->hover.object || hit.at_start != self->hover.at_start)
    gtk_widget_queue_draw(GTK_WIDGET(self));
  self->hover = hit;
  waytator_video_timeline_set_cursor(self);
}

static void
waytator_video_timeline_pointer_motion(GtkEventControllerMotion *controller,
                                       double                    x,
                                       double                    y,
                                       gpointer                  user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);

  (void) controller;

  self->pointer_x = x;
  self->pointer_y = y;
  waytator_video_timeline_update_hover(self);
}

static void
waytator_video_timeline_pointer_leave(GtkEventControllerMotion *controller,
                                      gpointer                  user_data)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(user_data);

  (void) controller;

  self->pointer_x = -1;
  self->hover = (WaytatorTimelineHit) { .kind = WAYTATOR_TIMELINE_HIT_NONE, .rail = -1 };
  waytator_video_timeline_set_cursor(self);
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

static void
waytator_video_timeline_clear_sources(WaytatorVideoTimeline *self)
{
  if (self->sources_destroy != NULL && self->sources_data != NULL)
    self->sources_destroy(self->sources_data);
  self->sources_data = NULL;
  self->sources_destroy = NULL;
  self->has_sources = FALSE;
}

static void
waytator_video_timeline_dispose(GObject *object)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(object);

  waytator_video_timeline_cancel(self);
  g_clear_handle_id(&self->thumbnail_source, g_source_remove);
  if (self->edit != NULL) {
    g_clear_signal_handler(&self->changed_handler, self->edit);
    g_clear_object(&self->edit);
  }
  waytator_video_timeline_clear_sources(self);
  g_clear_pointer(&self->state, waytator_video_state_unref);
  g_clear_pointer(&self->blocks[WAYTATOR_VIDEO_RAIL_VIDEO], g_array_unref);
  g_clear_pointer(&self->blocks[WAYTATOR_VIDEO_RAIL_AUDIO], g_array_unref);
  g_clear_pointer(&self->content, gsk_render_node_unref);
  g_clear_pointer(&self->chips, gsk_render_node_unref);
  g_clear_pointer(&self->accent, gtk_widget_unparent);

  G_OBJECT_CLASS(waytator_video_timeline_parent_class)->dispose(object);
}

static void
waytator_video_timeline_finalize(GObject *object)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(object);

  g_array_unref(self->peaks);
  g_array_unref(self->ranges);
  g_array_unref(self->selected);
  g_array_unref(self->holds);
  g_clear_pointer(&self->wanted, g_array_unref);
  waytator_video_lanes_free(self->lanes);

  G_OBJECT_CLASS(waytator_video_timeline_parent_class)->finalize(object);
}

//a time down to hundredths, the way the editor shows where the playhead is
static void
waytator_video_timeline_append_time(GString *text,
                                    gint64   time,
                                    gboolean hours)
{
  const gint64 seconds = time / WAYTATOR_VIDEO_SECOND;
  char buffer[32];

  waytator_video_timeline_format_time(buffer,
                                      sizeof buffer,
                                      seconds,
                                      time % WAYTATOR_VIDEO_SECOND / (WAYTATOR_VIDEO_SECOND / 100),
                                      TRUE,
                                      hours);
  g_string_append(text, buffer);
}

//all there is to know of a chip, since one that is short shows no more than a color: its tool or how
//many strokes it has, what it says, and when it shows
static char *
waytator_video_timeline_describe_chip(WaytatorVideoTimeline   *self,
                                      const WaytatorVideoChip *chip)
{
  const gboolean hours = waytator_video_timeline_duration(self) >= 3600 * WAYTATOR_VIDEO_SECOND;
  g_autofree char *words = waytator_video_timeline_chip_words(chip);
  GString *text = g_string_new(waytator_annotate_get_tool_name(waytator_video_object_get_stroke(chip->object)->tool));

  if (chip->n_ids > 1)
    g_string_append_printf(text, ", %u strokes", chip->n_ids);
  if (words != NULL && *words != '\0') {
    const glong length = g_utf8_strlen(words, -1);
    g_autofree char *start = g_utf8_substring(words, 0, MIN(length, WAYTATOR_TIMELINE_TOOLTIP_LENGTH));

    g_string_append_printf(text, "\n%s%s", start, length > WAYTATOR_TIMELINE_TOOLTIP_LENGTH ? "…" : "");
  }
  g_string_append_c(text, '\n');
  waytator_video_timeline_append_time(text, chip->start, hours);
  g_string_append(text, " to ");
  waytator_video_timeline_append_time(text, chip->end, hours);
  return g_string_free(text, FALSE);
}

static gboolean
waytator_video_timeline_query_tooltip(GtkWidget  *widget,
                                      int         x,
                                      int         y,
                                      gboolean    keyboard,
                                      GtkTooltip *tooltip)
{
  WaytatorVideoTimeline *self = WAYTATOR_VIDEO_TIMELINE(widget);
  const graphene_rect_t *rail = &self->rails[WAYTATOR_TIMELINE_RAIL_OBJECTS];
  const WaytatorVideoChip *chip;
  WaytatorTimelineHit hit;
  graphene_rect_t bounds;
  g_autofree char *text = NULL;
  double left;
  double right;

  //what is dragged says by itself how far it has gone
  if (keyboard || self->drag.mode != WAYTATOR_TIMELINE_DRAG_NONE)
    return FALSE;

  waytator_video_timeline_hit(self, x, y, FALSE, &hit);
  chip = hit.object != 0 ? waytator_video_lanes_find(self->lanes, hit.object) : NULL;
  if (chip == NULL)
    return FALSE;

  text = waytator_video_timeline_describe_chip(self, chip);
  gtk_tooltip_set_text(tooltip, text);

  //beside the part of the chip that is in view. gtk only shows it for an area the pointer is in, which can be a little
  //beside a small chip or in the gap between two lanes. a pixel more than that, as x and y are rounded
  waytator_video_timeline_chip_bounds(self, chip, &bounds);
  left = CLAMP(bounds.origin.x, self->gutter, x);
  right = CLAMP(bounds.origin.x + bounds.size.width, x + 1, MAX(waytator_video_timeline_chips_end(self), x + 1));
  graphene_rect_intersection(&bounds,
                             &GRAPHENE_RECT_INIT(bounds.origin.x, rail->origin.y, bounds.size.width, rail->size.height),
                             &bounds);
  gtk_tooltip_set_tip_area(tooltip,
                           &(GdkRectangle) {
                             (int) left - 1,
                             (int) bounds.origin.y - 2,
                             (int) ceil(right - left) + 2,
                             (int) bounds.size.height + 4,
                           });
  return TRUE;
}

static void
waytator_video_timeline_class_init(WaytatorVideoTimelineClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  object_class->dispose = waytator_video_timeline_dispose;
  object_class->finalize = waytator_video_timeline_finalize;
  widget_class->snapshot = waytator_video_timeline_snapshot;
  widget_class->measure = waytator_video_timeline_measure;
  widget_class->size_allocate = waytator_video_timeline_size_allocate;
  widget_class->query_tooltip = waytator_video_timeline_query_tooltip;

  waytator_video_timeline_signals[SIGNAL_SEEK] = g_signal_new("seek",
                                                             G_TYPE_FROM_CLASS(klass),
                                                             G_SIGNAL_RUN_LAST,
                                                             0,
                                                             NULL,
                                                             NULL,
                                                             NULL,
                                                             G_TYPE_NONE,
                                                             2,
                                                             G_TYPE_INT64,
                                                             G_TYPE_BOOLEAN);
  waytator_video_timeline_signals[SIGNAL_SELECTION_CHANGED] = g_signal_new("selection-changed",
                                                                          G_TYPE_FROM_CLASS(klass),
                                                                          G_SIGNAL_RUN_LAST,
                                                                          0,
                                                                          NULL,
                                                                          NULL,
                                                                          NULL,
                                                                          G_TYPE_NONE,
                                                                          0);
  waytator_video_timeline_signals[SIGNAL_OBJECTS_SELECTION_CHANGED] = g_signal_new("objects-selection-changed",
                                                                                   G_TYPE_FROM_CLASS(klass),
                                                                                   G_SIGNAL_RUN_LAST,
                                                                                   0,
                                                                                   NULL,
                                                                                   NULL,
                                                                                   NULL,
                                                                                   G_TYPE_NONE,
                                                                                   0);
  waytator_video_timeline_signals[SIGNAL_OBJECTS_CLICKED] = g_signal_new("objects-clicked",
                                                                         G_TYPE_FROM_CLASS(klass),
                                                                         G_SIGNAL_RUN_LAST,
                                                                         0,
                                                                         NULL,
                                                                         NULL,
                                                                         NULL,
                                                                         G_TYPE_NONE,
                                                                         0);
  waytator_video_timeline_signals[SIGNAL_OBJECTS_DROPPED] = g_signal_new("objects-dropped",
                                                                         G_TYPE_FROM_CLASS(klass),
                                                                         G_SIGNAL_RUN_LAST,
                                                                         0,
                                                                         NULL,
                                                                         NULL,
                                                                         NULL,
                                                                         G_TYPE_NONE,
                                                                         0);
  waytator_video_timeline_signals[SIGNAL_OBJECT_ACTIVATED] = g_signal_new("object-activated",
                                                                          G_TYPE_FROM_CLASS(klass),
                                                                          G_SIGNAL_RUN_LAST,
                                                                          0,
                                                                          NULL,
                                                                          NULL,
                                                                          NULL,
                                                                          G_TYPE_NONE,
                                                                          1,
                                                                          G_TYPE_UINT);

  gtk_widget_class_set_css_name(widget_class, "videotimeline");
}

static void
waytator_video_timeline_init(WaytatorVideoTimeline *self)
{
  GtkWidget *widget = GTK_WIDGET(self);
  GtkGesture *drag = gtk_gesture_drag_new();
  GtkGesture *pan = gtk_gesture_drag_new();
  GtkGesture *pinch = gtk_gesture_zoom_new();
  GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  GtkEventController *motion = gtk_event_controller_motion_new();

  self->scale = 1.0;
  self->track_width = 1.0;
  self->fitted = TRUE;
  self->pointer_x = -1;
  self->hover.rail = -1;
  self->drag.hit.rail = -1;
  self->peaks = g_array_new(FALSE, TRUE, sizeof(WaytatorTimelinePeaks));
  self->ranges = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineRange));
  g_array_set_clear_func(self->peaks, waytator_video_timeline_clear_peak);
  self->selected = g_array_new(FALSE, FALSE, sizeof(guint));
  self->holds = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineHold));
  waytator_video_timeline_update_lanes(self);

  gtk_widget_set_focusable(widget, TRUE);
  gtk_widget_set_has_tooltip(widget, TRUE);
  gtk_widget_set_overflow(widget, GTK_OVERFLOW_HIDDEN);
  self->accent = g_object_new(GTK_TYPE_BOX,
                              "css-name", "accent",
                              "accessible-role", GTK_ACCESSIBLE_ROLE_PRESENTATION,
                              NULL);
  gtk_widget_set_parent(self->accent, widget);

  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);
  g_signal_connect(drag, "drag-begin", G_CALLBACK(waytator_video_timeline_drag_begin), self);
  g_signal_connect(drag, "drag-update", G_CALLBACK(waytator_video_timeline_drag_update), self);
  g_signal_connect(drag, "drag-end", G_CALLBACK(waytator_video_timeline_drag_end), self);
  g_signal_connect(drag, "cancel", G_CALLBACK(waytator_video_timeline_drag_cancel), self);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));

  //the middle button pans, the way it does on the image
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(pan), GDK_BUTTON_MIDDLE);
  g_signal_connect(pan, "drag-begin", G_CALLBACK(waytator_video_timeline_pan_begin), self);
  g_signal_connect(pan, "drag-update", G_CALLBACK(waytator_video_timeline_pan_update), self);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(pan));

  g_signal_connect(pinch, "begin", G_CALLBACK(waytator_video_timeline_pinch_begin), self);
  g_signal_connect(pinch, "scale-changed", G_CALLBACK(waytator_video_timeline_pinch_changed), self);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(pinch));

  g_signal_connect(scroll, "scroll", G_CALLBACK(waytator_video_timeline_scroll), self);
  gtk_widget_add_controller(widget, scroll);

  //the wheel can come before the pointer has moved
  g_signal_connect(motion, "enter", G_CALLBACK(waytator_video_timeline_pointer_motion), self);
  g_signal_connect(motion, "motion", G_CALLBACK(waytator_video_timeline_pointer_motion), self);
  g_signal_connect(motion, "leave", G_CALLBACK(waytator_video_timeline_pointer_leave), self);
  gtk_widget_add_controller(widget, motion);
}

GtkWidget *
waytator_video_timeline_new(void)
{
  return g_object_new(WAYTATOR_TYPE_VIDEO_TIMELINE, NULL);
}

void
waytator_video_timeline_set_edit(WaytatorVideoTimeline *self,
                                 WaytatorVideoEdit     *edit)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));
  g_return_if_fail(edit == NULL || WAYTATOR_IS_VIDEO_EDIT(edit));

  if (self->edit == edit)
    return;

  waytator_video_timeline_cancel(self);
  if (self->edit != NULL) {
    g_clear_signal_handler(&self->changed_handler, self->edit);
    g_clear_object(&self->edit);
  }
  if (edit != NULL) {
    self->edit = g_object_ref(edit);
    self->changed_handler = g_signal_connect(edit,
                                             "changed",
                                             G_CALLBACK(waytator_video_timeline_edit_changed),
                                             self);
  }

  //another video starts out whole and unselected, and shares no footage with this one however alike the edits are
  g_clear_pointer(&self->state, waytator_video_state_unref);
  self->fitted = TRUE;
  self->offset = 0;
  self->scrolled = 0;
  g_array_set_size(self->holds, 0);
  g_clear_pointer(&self->wanted, g_array_unref);
  self->clicked_object = 0;
  waytator_video_timeline_load_state(self);
  waytator_video_timeline_clear_selection(self);
}

void
waytator_video_timeline_set_sources(WaytatorVideoTimeline              *self,
                                    const WaytatorVideoTimelineSources *sources,
                                    gpointer                            data,
                                    GDestroyNotify                      destroy)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  waytator_video_timeline_clear_sources(self);
  if (sources != NULL) {
    self->sources = *sources;
    self->has_sources = TRUE;
  }
  self->sources_data = data;
  self->sources_destroy = destroy;

  waytator_video_timeline_clear_peaks(self);
  waytator_video_timeline_invalidate(self);
  waytator_video_timeline_queue_thumbnails(self);
}

void
waytator_video_timeline_refresh(WaytatorVideoTimeline *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  waytator_video_timeline_clear_peaks(self);
  waytator_video_timeline_invalidate(self);
}

void
waytator_video_timeline_set_playhead(WaytatorVideoTimeline *self,
                                     gint64                 time)
{
  gint64 previous;

  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  previous = self->playhead;
  if (time == previous)
    return;

  self->playhead = time;
  gtk_widget_queue_draw(GTK_WIDGET(self));

  //turns the page the way it is playing once it runs out of view, a little of the last page staying in sight
  if (self->following && self->drag.mode == WAYTATOR_TIMELINE_DRAG_NONE && self->state != NULL) {
    const double span = self->track_width * self->scale;
    const double margin = MIN(span * 0.05, 40 * self->scale);

    if (time > previous && time > self->offset + span)
      waytator_video_timeline_set_view(self, time - margin, self->scale);
    else if (time < previous && time < self->offset)
      waytator_video_timeline_set_view(self, time - span + margin, self->scale);
  }
}

gint64
waytator_video_timeline_get_playhead(WaytatorVideoTimeline *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self), 0);

  return self->playhead;
}

void
waytator_video_timeline_set_following(WaytatorVideoTimeline *self,
                                      gboolean               following)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  self->following = following;
}

void
waytator_video_timeline_get_selection(WaytatorVideoTimeline *self,
                                      gint64                *start,
                                      gint64                *end,
                                      WaytatorVideoRail     *rail)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  if (start != NULL)
    *start = self->ranges->len > 0 ? g_array_index(self->ranges, WaytatorTimelineRange, 0).start : 0;
  if (end != NULL)
    *end = self->ranges->len > 0 ? g_array_index(self->ranges, WaytatorTimelineRange, self->ranges->len - 1).end : 0;
  if (rail != NULL)
    *rail = self->selection_rail;
}

void
waytator_video_timeline_set_ranges(WaytatorVideoTimeline *self,
                                   const gint64          *bounds,
                                   guint                  n,
                                   WaytatorVideoRail      rail)
{
  g_autoptr(GArray) ranges = NULL;
  const gint64 duration = waytator_video_timeline_duration(self);

  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  ranges = g_array_new(FALSE, FALSE, sizeof(WaytatorTimelineRange));
  for (guint i = 0; i < n; i++) {
    WaytatorTimelineRange range = {
      CLAMP(bounds[2 * i], 0, duration), CLAMP(bounds[2 * i + 1], 0, duration), G_MAXUINT, G_MAXUINT,
    };

    waytator_video_timeline_pin_range(self, &range);
    g_array_append_val(ranges, range);
  }
  waytator_video_timeline_take_ranges(self, ranges, rail);
}

guint
waytator_video_timeline_get_n_ranges(WaytatorVideoTimeline *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self), 0);

  return self->ranges->len;
}

void
waytator_video_timeline_get_range(WaytatorVideoTimeline *self,
                                  guint                  index,
                                  gint64                *start,
                                  gint64                *end)
{
  const WaytatorTimelineRange *range;

  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));
  g_return_if_fail(index < self->ranges->len);

  range = &g_array_index(self->ranges, WaytatorTimelineRange, index);
  if (start != NULL)
    *start = range->start;
  if (end != NULL)
    *end = range->end;
}

void
waytator_video_timeline_set_selection(WaytatorVideoTimeline *self,
                                      gint64                 start,
                                      gint64                 end,
                                      WaytatorVideoRail      rail)
{
  gint64 duration;

  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  duration = waytator_video_timeline_duration(self);
  waytator_video_timeline_emit_selection(self,
                                         CLAMP(MIN(start, end), 0, duration),
                                         CLAMP(MAX(start, end), 0, duration),
                                         rail);
}

const guint *
waytator_video_timeline_get_selected_objects(WaytatorVideoTimeline *self,
                                             guint                 *n_ids)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self), NULL);

  if (n_ids != NULL)
    *n_ids = self->selected->len;
  return self->selected->len > 0 ? &g_array_index(self->selected, guint, 0) : NULL;
}

void
waytator_video_timeline_set_selected_objects(WaytatorVideoTimeline *self,
                                             const guint           *ids,
                                             guint                  n_ids)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) found = NULL;

  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  state = self->edit != NULL ? waytator_video_edit_get_state(self->edit) : NULL;
  found = g_array_new(FALSE, FALSE, sizeof(guint));
  for (guint i = 0; state != NULL && i < n_ids; i++) {
    if (waytator_video_objects_find(waytator_video_state_get_objects(state), ids[i]) != NULL
        && !waytator_video_timeline_has_id(found, ids[i]))
      g_array_append_val(found, ids[i]);
  }
  waytator_video_timeline_take_objects(self, found);
}

void
waytator_video_timeline_show_selected_objects(WaytatorVideoTimeline *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  waytator_video_timeline_want(self, self->selected);
}

void
waytator_video_timeline_select_all_objects(WaytatorVideoTimeline *self)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) ids = NULL;
  const GArray *objects;

  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  state = self->edit != NULL ? waytator_video_edit_get_state(self->edit) : NULL;
  if (state == NULL)
    return;

  objects = waytator_video_state_get_objects(state);
  ids = g_array_sized_new(FALSE, FALSE, sizeof(guint), objects->len);
  for (guint i = 0; i < objects->len; i++)
    g_array_append_val(ids, waytator_video_objects_get(objects, i)->id);
  if (ids->len > 0)
    waytator_video_timeline_take_objects(self, ids);
}

void
waytator_video_timeline_set_annotating(WaytatorVideoTimeline *self,
                                       gboolean               annotating)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  if (self->annotating == annotating)
    return;

  self->annotating = annotating;
  waytator_video_timeline_update_height(self);
  //the sound gives way sooner while annotating, also where the rail was high already
  gtk_widget_queue_allocate(GTK_WIDGET(self));
  waytator_video_timeline_invalidate_chips(self);
}

gboolean
waytator_video_timeline_escape(WaytatorVideoTimeline *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self), FALSE);

  return waytator_video_timeline_call_off(self);
}

//zooms keeping the playhead where it is, or bringing it to the middle when it is out of view
static void
waytator_video_timeline_zoom_playhead(WaytatorVideoTimeline *self,
                                      double                 scale)
{
  const double x = waytator_video_timeline_x(self, self->playhead);

  if (self->state == NULL)
    return;

  if (x >= self->track_x && x <= self->track_x + self->track_width) {
    waytator_video_timeline_zoom_around(self, scale, x);
    return;
  }

  waytator_video_timeline_set_view(self, self->playhead - self->track_width / 2 * self->scale, self->scale);
  waytator_video_timeline_zoom_around(self, scale, self->track_x + self->track_width / 2);
}

void
waytator_video_timeline_zoom_in(WaytatorVideoTimeline *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  waytator_video_timeline_zoom_playhead(self, self->scale / WAYTATOR_TIMELINE_ZOOM_STEP);
}

void
waytator_video_timeline_zoom_out(WaytatorVideoTimeline *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  waytator_video_timeline_zoom_playhead(self, self->scale * WAYTATOR_TIMELINE_ZOOM_STEP);
}

void
waytator_video_timeline_zoom_fit(WaytatorVideoTimeline *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_TIMELINE(self));

  self->fitted = TRUE;
  waytator_video_timeline_set_view(self, 0, waytator_video_timeline_fit_scale(self));
}
