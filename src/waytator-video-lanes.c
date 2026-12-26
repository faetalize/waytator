#include "waytator-video-lanes.h"

#include <math.h>

static void
waytator_video_lanes_add_chip(GArray                          *chips,
                              const WaytatorVideoPlacedObject *first,
                              guint                            lane)
{
  const WaytatorVideoChip chip = {
    .object = waytator_video_object_ref(first->object),
    .start = first->start,
    .end = first->end,
    .lane = lane,
  };

  g_array_append_val(chips, chip);
}

static void
waytator_video_lanes_set_ids(WaytatorVideoChip *chip,
                             const GArray      *ids)
{
  chip->ids = g_memdup2(ids->data, ids->len * sizeof(guint));
  chip->n_ids = ids->len;
}

//the chips of the layout to keep, for the objects that are still there
static void
waytator_video_lanes_keep(GArray                   *chips,
                          const GArray             *objects,
                          const WaytatorVideoLanes *keep,
                          GHashTable               *kept)
{
  g_autoptr(GHashTable) placed = g_hash_table_new(NULL, NULL);
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *object = waytator_video_objects_get(objects, i);

    g_hash_table_insert(placed, GUINT_TO_POINTER(object->id), (gpointer) object);
  }

  for (guint i = 0; i < keep->n_chips; i++) {
    g_array_set_size(ids, 0);
    for (guint j = 0; j < keep->chips[i].n_ids; j++) {
      const guint id = keep->chips[i].ids[j];
      const WaytatorVideoPlacedObject *object = g_hash_table_lookup(placed, GUINT_TO_POINTER(id));

      if (object == NULL)
        continue;
      if (ids->len == 0) {
        waytator_video_lanes_add_chip(chips, object, keep->chips[i].lane);
      } else {
        WaytatorVideoChip *chip = &g_array_index(chips, WaytatorVideoChip, chips->len - 1);

        //a stroke that got times of its own is still on it, so it covers them all
        chip->start = MIN(chip->start, object->start);
        chip->end = MAX(chip->end, object->end);
      }
      g_array_append_val(ids, id);
      g_hash_table_add(kept, GUINT_TO_POINTER(id));
    }
    if (ids->len > 0)
      waytator_video_lanes_set_ids(&g_array_index(chips, WaytatorVideoChip, chips->len - 1), ids);
  }
}

static gint
waytator_video_lanes_compare(gconstpointer a,
                             gconstpointer b)
{
  const WaytatorVideoChip *first = a;
  const WaytatorVideoChip *second = b;

  if (first->start != second->start)
    return first->start < second->start ? -1 : 1;
  return first->ids[0] < second->ids[0] ? -1 : first->ids[0] > second->ids[0];
}

//the first lane with nothing on it for as long as the chip lasts, one more than there are when none is free
static guint
waytator_video_lanes_find_lane(const GArray            *chips,
                               guint                    n_lanes,
                               const WaytatorVideoChip *chip)
{
  g_autofree gboolean *taken = g_new0(gboolean, n_lanes);
  guint lane = 0;

  for (guint i = 0; i < chips->len; i++) {
    const WaytatorVideoChip *other = &g_array_index(chips, WaytatorVideoChip, i);

    if (other->start < chip->end && chip->start < other->end)
      taken[other->lane] = TRUE;
  }
  while (lane < n_lanes && taken[lane])
    lane++;
  return lane;
}

WaytatorVideoLanes *
waytator_video_lanes_new(const GArray             *objects,
                         const WaytatorVideoLanes *keep)
{
  WaytatorVideoLanes *lanes = g_new0(WaytatorVideoLanes, 1);
  g_autoptr(GArray) chips = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoChip));
  g_autoptr(GArray) added = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoChip));
  g_autoptr(GHashTable) kept = g_hash_table_new(NULL, NULL);
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));

  lanes->n_lanes = keep != NULL ? keep->n_lanes : 1;
  if (keep != NULL)
    waytator_video_lanes_keep(chips, objects, keep, kept);

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *object = waytator_video_objects_get(objects, i);
    const WaytatorVideoPlacedObject *next = i + 1 < objects->len ? waytator_video_objects_get(objects, i + 1) : NULL;

    if (g_hash_table_contains(kept, GUINT_TO_POINTER(object->id)))
      continue;

    if (ids->len == 0)
      waytator_video_lanes_add_chip(added, object, object->row);
    g_array_append_val(ids, object->id);
    if (next != NULL
        && !g_hash_table_contains(kept, GUINT_TO_POINTER(next->id))
        && waytator_video_objects_share_chip(object, next))
      continue;

    waytator_video_lanes_set_ids(&g_array_index(added, WaytatorVideoChip, added->len - 1), ids);
    g_array_set_size(ids, 0);
  }

  g_array_sort(added, waytator_video_lanes_compare);
  for (guint i = 0; i < added->len; i++) {
    WaytatorVideoChip *chip = &g_array_index(added, WaytatorVideoChip, i);

    //the lanes that are kept can be other ones than the rows by now
    if (keep != NULL)
      chip->lane = waytator_video_lanes_find_lane(chips, lanes->n_lanes, chip);
    lanes->n_lanes = MAX(lanes->n_lanes, chip->lane + 1);
    g_array_append_vals(chips, chip, 1);
  }

  g_array_sort(chips, waytator_video_lanes_compare);
  lanes->n_chips = chips->len;
  lanes->chips = (WaytatorVideoChip *) g_array_free(g_steal_pointer(&chips), FALSE);
  return lanes;
}

void
waytator_video_lanes_free(WaytatorVideoLanes *lanes)
{
  if (lanes == NULL)
    return;

  for (guint i = 0; i < lanes->n_chips; i++) {
    g_free((gpointer) lanes->chips[i].ids);
    waytator_video_object_unref(lanes->chips[i].object);
  }
  g_free(lanes->chips);
  g_free(lanes);
}

const WaytatorVideoChip *
waytator_video_lanes_find(const WaytatorVideoLanes *lanes,
                          guint                     id)
{
  for (guint i = 0; i < lanes->n_chips; i++) {
    for (guint j = 0; j < lanes->chips[i].n_ids; j++) {
      if (lanes->chips[i].ids[j] == id)
        return &lanes->chips[i];
    }
  }

  return NULL;
}

double
waytator_video_lanes_get_farthest(guint  n_lanes,
                                  double rail_height)
{
  return MAX(n_lanes * WAYTATOR_VIDEO_LANE_STEP - WAYTATOR_VIDEO_LANE_GAP - rail_height, 0);
}

double
waytator_video_lanes_scroll_to(const WaytatorVideoLanes *lanes,
                               const guint              *ids,
                               guint                     n_ids,
                               double                    rail_height,
                               double                    scrolled)
{
  guint first = G_MAXUINT;
  guint last = 0;
  gboolean in_view = FALSE;
  double top;
  double bottom;

  for (guint i = 0; i < n_ids; i++) {
    const WaytatorVideoChip *chip = waytator_video_lanes_find(lanes, ids[i]);

    if (chip == NULL)
      continue;
    first = MIN(first, chip->lane);
    last = MAX(last, chip->lane);
    top = chip->lane * WAYTATOR_VIDEO_LANE_STEP;
    if (top >= scrolled && top + WAYTATOR_VIDEO_LANE_HEIGHT <= scrolled + rail_height)
      in_view = TRUE;
  }
  if (first == G_MAXUINT)
    return scrolled;

  top = first * WAYTATOR_VIDEO_LANE_STEP;
  bottom = last * WAYTATOR_VIDEO_LANE_STEP + WAYTATOR_VIDEO_LANE_HEIGHT;
  if (bottom - top > rail_height) {
    if (in_view)
      return scrolled;
    bottom = top + WAYTATOR_VIDEO_LANE_HEIGHT;
  }

  //the top one last, on a rail that is lower than a lane
  scrolled = MIN(MAX(scrolled, bottom - rail_height), top);
  return CLAMP(scrolled, 0, waytator_video_lanes_get_farthest(lanes->n_lanes, rail_height));
}

void
waytator_video_lanes_get_thumb(guint   n_lanes,
                               double  rail_height,
                               double  scrolled,
                               double  track_height,
                               double  least,
                               double *y,
                               double *height)
{
  const double farthest = waytator_video_lanes_get_farthest(n_lanes, rail_height);

  *height = CLAMP(track_height * rail_height / (rail_height + farthest), MIN(least, track_height), track_height);
  *y = farthest > 0 ? (track_height - *height) * scrolled / farthest : 0;
}

void
waytator_video_lanes_aim(double               down,
                         guint                lane,
                         guint                n_lanes,
                         gboolean             left,
                         WaytatorVideoRowAim *aim)
{
  const double rows = down / WAYTATOR_VIDEO_LANE_STEP;
  double beside;

  if (!left && fabs(down) < WAYTATOR_VIDEO_LANE_HOLD) {
    //a new row goes beneath unless it clearly points up, as it does for what is made longer
    *aim = (WaytatorVideoRowAim) { 0, FALSE, down <= -WAYTATOR_VIDEO_LANE_HOLD / 2.0 };
    return;
  }

  aim->rows = (int) CLAMP(round(rows), -1 - (double) lane, (double) n_lanes - lane);
  beside = rows - aim->rows;
  aim->between = fabs(beside) > 0.25;
  aim->above = beside < 0;
}

gint64
waytator_video_lanes_snap(const gint64 *snaps,
                          guint         n_snaps,
                          gint64        start,
                          gint64        end,
                          gint64        reach)
{
  const gint64 ends[2] = { start, end };
  gint64 best = 0;
  gint64 best_distance = G_MAXINT64;

  for (guint i = 0; i < n_snaps; i++) {
    for (guint j = 0; j < G_N_ELEMENTS(ends); j++) {
      const gint64 shift = snaps[i] - ends[j];

      if (ABS(shift) <= reach && ABS(shift) < best_distance) {
        best = shift;
        best_distance = ABS(shift);
      }
    }
  }

  return best;
}
