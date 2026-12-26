#pragma once

//how the objects of a video are laid out on their rail: which share a chip, and which lane each chip is on, one for each
//row the edit has. they are always as high, and a rail too low for them all scrolls. plain arithmetic

#include "waytator-video-object.h"

G_BEGIN_DECLS

#define WAYTATOR_VIDEO_LANE_HEIGHT 20
//between two lanes, less than between two rails so they read as one
#define WAYTATOR_VIDEO_LANE_GAP 2
//from one lane to the next
#define WAYTATOR_VIDEO_LANE_STEP (WAYTATOR_VIDEO_LANE_HEIGHT + WAYTATOR_VIDEO_LANE_GAP)
//how far up or down a chip has to be dragged before it leaves its lane, a little more than half way to the next. a hand
//that drags it sideways doesn't go straight
#define WAYTATOR_VIDEO_LANE_HOLD 12

//what the rail draws for one object, or for several pen or highlighter strokes that follow each other in the list with
//the same times: a word written by hand is one thing to look at, to move and to delete
typedef struct {
  //every object it stands for, bottom first
  const guint *ids;
  guint n_ids;
  //the first of them, for the chip's icon, color and words
  WaytatorVideoObject *object;
  gint64 start;
  gint64 end;
  guint lane;
} WaytatorVideoChip;

//belongs to whoever made it, chips and all. holds references to the objects, so it outlasts the state it came from
typedef struct {
  //by when they start, and then by id
  WaytatorVideoChip *chips;
  guint n_chips;
  //at least 1
  guint n_lanes;
} WaytatorVideoLanes;

//lays out the objects of a state, see waytator_video_state_get_objects, each on the lane of its row. keep is the layout from
//when a drag began, or NULL: what is on it stays on its chip and its lane, whatever that covers and whichever row it is on
//by now, or chips would jump about under the pointer. what isn't on it goes on the first lane that is free
WaytatorVideoLanes *waytator_video_lanes_new(const GArray             *objects,
                                             const WaytatorVideoLanes *keep);
void waytator_video_lanes_free(WaytatorVideoLanes *lanes);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorVideoLanes, waytator_video_lanes_free)

//the chip an object is on, NULL when it is on none
const WaytatorVideoChip *waytator_video_lanes_find(const WaytatorVideoLanes *lanes,
                                                   guint                     id);
//the farthest n lanes can be scrolled on a rail of that height, 0 when they all fit
double waytator_video_lanes_get_farthest(guint  n_lanes,
                                         double rail_height);
//how far to scroll to have the chips of some objects in view, going no farther than it takes. when they don't all fit,
//one that is in view already will do, or else the topmost of them. ids that are on no chip don't count
double waytator_video_lanes_scroll_to(const WaytatorVideoLanes *lanes,
                                      const guint              *ids,
                                      guint                     n_ids,
                                      double                    rail_height,
                                      double                    scrolled);
//where the thumb of a scroll bar is on a track of that height, which it is as much of as the rail shows of the lanes,
//though never less than least
void waytator_video_lanes_get_thumb(guint   n_lanes,
                                    double  rail_height,
                                    double  scrolled,
                                    double  track_height,
                                    double  least,
                                    double *y,
                                    double *height);
//where a chip points that was dragged so many pixels down from its lane, one of n. nearer the middle of a lane it goes on
//that, and nearer the edge of one in between, from above the first to below the last. until it has left its own lane, which
//takes WAYTATOR_VIDEO_LANE_HOLD, it stays on that
void waytator_video_lanes_aim(double               down,
                              guint                lane,
                              guint                n_lanes,
                              gboolean             left,
                              WaytatorVideoRowAim *aim);
//how far to shift a stretch of time so one of its ends lands on the nearest of the snaps, 0 when none is within reach
//of either. for one end alone, give it as both
gint64 waytator_video_lanes_snap(const gint64 *snaps,
                                 guint         n_snaps,
                                 gint64        start,
                                 gint64        end,
                                 gint64        reach);

G_END_DECLS
