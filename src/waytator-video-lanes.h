#pragma once

//how the objects of a video are laid out on their rail: which share a chip, and which lane each chip goes on so that
//none covers another. plain arithmetic

#include "waytator-video-object.h"

G_BEGIN_DECLS

//more than this many at the same time, and the rest share the last lane
#define WAYTATOR_VIDEO_MAX_LANES 6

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
  //in the order they are drawn, the longest first, so on a lane that chips share the shorter ones are on top
  WaytatorVideoChip *chips;
  guint n_chips;
  //at least 1
  guint n_lanes;
} WaytatorVideoLanes;

//lays out the objects of a state, see waytator_video_state_get_objects. each goes on the first lane that is free for all
//of its time, going by start and then by id, so the same objects always come out the same. keep is the layout from when a
//drag began, or NULL: what is on it stays on its chip and its lane, whatever that covers, or chips would jump about under
//the pointer
WaytatorVideoLanes *waytator_video_lanes_new(const GArray             *objects,
                                             const WaytatorVideoLanes *keep);
void waytator_video_lanes_free(WaytatorVideoLanes *lanes);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorVideoLanes, waytator_video_lanes_free)

//the chip an object is on, NULL when it is on none
const WaytatorVideoChip *waytator_video_lanes_find(const WaytatorVideoLanes *lanes,
                                                   guint                     id);
//where a lane lies on a rail of that height, from its top. one lane is as high as each of three, so the next two don't
//change it, or as each of two on a rail that is too low for three that show what is on them
void waytator_video_lanes_get_row(guint   n_lanes,
                                  guint   lane,
                                  double  rail_height,
                                  double *y,
                                  double *height);
//a stretch of a lane that shows one chip, from one place across it to another
typedef struct {
  //which of the chips that were given
  guint chip;
  double left;
  double right;
  //lent to a chip that the ones above it cover, so it is what there is to see of that chip
  gboolean lent;
} WaytatorVideoLanePiece;

//which chip shows where on a lane, given the whole of each from the bottom one to the top one, as
//WaytatorVideoLanePiece from left to right. every chip that has a width gets a piece, however many lie over it: one
//that shows less than least anywhere, or than its width if that is less, is lent some of the longest stretch it lies
//under, up to least and never more than half
GArray *waytator_video_lanes_get_pieces(const WaytatorVideoLanePiece *chips,
                                        guint                         n_chips,
                                        double                        least);
//how far to shift a stretch of time so one of its ends lands on the nearest of the snaps, 0 when none is within reach
//of either. for one end alone, give it as both
gint64 waytator_video_lanes_snap(const gint64 *snaps,
                                 guint         n_snaps,
                                 gint64        start,
                                 gint64        end,
                                 gint64        reach);

G_END_DECLS
