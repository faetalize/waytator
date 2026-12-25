#include "waytator-video-lanes.h"

#include <math.h>

//between two lanes, less than between two rails so they read as one
#define WAYTATOR_VIDEO_LANE_GAP 2
//with the badge and the words of a chip at the size they are meant to be
#define WAYTATOR_VIDEO_LANE_FULL_HEIGHT 16

//whether a stroke goes on the chip of the one below it in the list. only a line drawn by hand comes in many pieces, and
//a pen's and a highlighter's have an icon each
static gboolean
waytator_video_lanes_share(const WaytatorVideoPlacedObject *below,
                           const WaytatorVideoPlacedObject *above)
{
  const WaytatorTool tool = waytator_video_object_get_stroke(above->object)->tool;

  return (tool == WAYTATOR_TOOL_BRUSH || tool == WAYTATOR_TOOL_MARKER)
      && waytator_video_object_get_stroke(below->object)->tool == tool
      && below->start == above->start
      && below->end == above->end;
}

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

//a longer chip goes under a shorter one, which it would cover whole
static gint
waytator_video_lanes_compare_lengths(gconstpointer a,
                                     gconstpointer b)
{
  const WaytatorVideoChip *first = a;
  const WaytatorVideoChip *second = b;
  const gint64 first_length = first->end - first->start;
  const gint64 second_length = second->end - second->start;

  if (first_length != second_length)
    return first_length > second_length ? -1 : 1;
  return waytator_video_lanes_compare(a, b);
}

//the first lane with nothing on it for as long as the chip lasts, or the last one there can be
static guint
waytator_video_lanes_find_lane(const GArray            *chips,
                               const WaytatorVideoChip *chip)
{
  gboolean taken[WAYTATOR_VIDEO_MAX_LANES] = { FALSE };
  guint lane = 0;

  for (guint i = 0; i < chips->len; i++) {
    const WaytatorVideoChip *other = &g_array_index(chips, WaytatorVideoChip, i);

    if (other->start < chip->end && chip->start < other->end)
      taken[other->lane] = TRUE;
  }
  while (lane < WAYTATOR_VIDEO_MAX_LANES - 1 && taken[lane])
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
      waytator_video_lanes_add_chip(added, object, 0);
    g_array_append_val(ids, object->id);
    if (next != NULL
        && !g_hash_table_contains(kept, GUINT_TO_POINTER(next->id))
        && waytator_video_lanes_share(object, next))
      continue;

    waytator_video_lanes_set_ids(&g_array_index(added, WaytatorVideoChip, added->len - 1), ids);
    g_array_set_size(ids, 0);
  }

  g_array_sort(added, waytator_video_lanes_compare);
  for (guint i = 0; i < added->len; i++) {
    WaytatorVideoChip *chip = &g_array_index(added, WaytatorVideoChip, i);

    chip->lane = waytator_video_lanes_find_lane(chips, chip);
    lanes->n_lanes = MAX(lanes->n_lanes, chip->lane + 1);
    g_array_append_vals(chips, chip, 1);
  }

  g_array_sort(chips, waytator_video_lanes_compare_lengths);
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

void
waytator_video_lanes_get_row(guint   n_lanes,
                             guint   lane,
                             double  rail_height,
                             double *y,
                             double *height)
{
  const int fitting = (int) ((rail_height + WAYTATOR_VIDEO_LANE_GAP)
                             / (WAYTATOR_VIDEO_LANE_FULL_HEIGHT + WAYTATOR_VIDEO_LANE_GAP));
  const guint n_rows = MAX(n_lanes, (guint) CLAMP(fitting, 2, 3));
  const double each = (rail_height + WAYTATOR_VIDEO_LANE_GAP) / n_rows;
  //whole pixels, so every chip has sharp edges, with what doesn't divide spread over the lanes
  const double top = round(lane * each);
  const double bottom = round((lane + 1) * each) - WAYTATOR_VIDEO_LANE_GAP;

  *y = top;
  *height = MAX(bottom - top, 1.0);
}

//puts a chip under the pieces there are, on what they leave free
static void
waytator_video_lanes_slide_under(GArray                       *pieces,
                                 const WaytatorVideoLanePiece *chip,
                                 guint                         index)
{
  double left = chip->left;

  for (guint i = 0; i <= pieces->len && left < chip->right; i++) {
    const WaytatorVideoLanePiece *next = i < pieces->len ? &g_array_index(pieces, WaytatorVideoLanePiece, i) : NULL;
    const double right = next != NULL ? MIN(next->left, chip->right) : chip->right;
    const double after = next != NULL ? next->right : chip->right;

    if (right > left) {
      const WaytatorVideoLanePiece piece = { index, left, right, FALSE };

      g_array_insert_val(pieces, i, piece);
      i++;
    }
    left = MAX(left, after);
  }
}

//lends a chip the end of the longest stretch it lies under, unless it shows enough of itself. the end, as a chip has its
//icon at its start
static void
waytator_video_lanes_lend(GArray                       *pieces,
                          const WaytatorVideoLanePiece *chip,
                          guint                         index,
                          double                        least)
{
  double own = 0;
  double longest = 0;
  guint lender = 0;
  WaytatorVideoLanePiece lent = { .chip = index, .lent = TRUE };
  WaytatorVideoLanePiece rest;

  for (guint i = 0; i < pieces->len; i++) {
    const WaytatorVideoLanePiece *piece = &g_array_index(pieces, WaytatorVideoLanePiece, i);
    const double length = MIN(piece->right, chip->right) - MAX(piece->left, chip->left);

    if (piece->chip == index) {
      own = MAX(own, length);
    } else if (length > longest) {
      longest = length;
      lender = i;
    }
  }
  if (own >= MIN(least, chip->right - chip->left) || own >= longest / 2)
    return;

  rest = g_array_index(pieces, WaytatorVideoLanePiece, lender);
  lent.right = MIN(rest.right, chip->right);
  lent.left = lent.right - MIN(least, longest / 2);
  g_array_index(pieces, WaytatorVideoLanePiece, lender).right = lent.left;
  g_array_insert_val(pieces, lender + 1, lent);
  if (rest.right > lent.right) {
    rest.left = lent.right;
    g_array_insert_val(pieces, lender + 2, rest);
  }
}

GArray *
waytator_video_lanes_get_pieces(const WaytatorVideoLanePiece *chips,
                                guint                         n_chips,
                                double                        least)
{
  GArray *pieces = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoLanePiece));

  for (guint i = n_chips; i-- > 0;)
    waytator_video_lanes_slide_under(pieces, &chips[i], i);
  //the shortest first, it has the least to choose from
  for (guint i = n_chips; i-- > 0;)
    waytator_video_lanes_lend(pieces, &chips[i], i, least);
  return pieces;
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
