#include "waytator-video-lanes.h"

WaytatorVideoLanes *
waytator_video_lanes_new(const GArray             *objects,
                         const WaytatorVideoLanes *keep)
{
  WaytatorVideoLanes *lanes = g_new0(WaytatorVideoLanes, 1);

  (void) objects;
  (void) keep;

  lanes->n_lanes = 1;
  return lanes;
}

void
waytator_video_lanes_free(WaytatorVideoLanes *lanes)
{
  g_free(lanes);
}

const WaytatorVideoChip *
waytator_video_lanes_find(const WaytatorVideoLanes *lanes,
                          guint                     id)
{
  (void) lanes;
  (void) id;

  return NULL;
}

void
waytator_video_lanes_get_row(guint   n_lanes,
                             guint   lane,
                             double  rail_height,
                             double *y,
                             double *height)
{
  (void) n_lanes;
  (void) lane;

  *y = 0.0;
  *height = rail_height;
}

gint64
waytator_video_lanes_snap(const gint64 *snaps,
                          guint         n_snaps,
                          gint64        start,
                          gint64        end,
                          gint64        reach)
{
  (void) snaps;
  (void) n_snaps;
  (void) start;
  (void) end;
  (void) reach;

  return 0;
}
