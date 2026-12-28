#include "waytator-video-object.h"

#include <math.h>
#include <string.h>

#define WAYTATOR_VIDEO_BLUR_MIN_LEVEL 4
#define WAYTATOR_VIDEO_BLUR_MAX_LEVEL 7
//two objects that touch can be rounded over each other by a few microseconds when their footage plays at another speed.
//the edit takes ends that close for the same, and it is far less than any step
#define WAYTATOR_VIDEO_ROW_SLACK 50

struct _WaytatorVideoObject {
  WaytatorStroke *stroke;
};

static void
waytator_video_object_clear(gpointer data)
{
  WaytatorVideoObject *object = data;

  g_clear_pointer(&object->stroke, waytator_stroke_free);
}

WaytatorVideoObject *
waytator_video_object_new(WaytatorStroke *stroke)
{
  WaytatorVideoObject *object;

  g_return_val_if_fail(stroke != NULL, NULL);

  object = g_atomic_rc_box_new0(WaytatorVideoObject);
  object->stroke = stroke;
  return object;
}

WaytatorVideoObject *
waytator_video_object_ref(WaytatorVideoObject *object)
{
  return g_atomic_rc_box_acquire(object);
}

void
waytator_video_object_unref(WaytatorVideoObject *object)
{
  if (object != NULL)
    g_atomic_rc_box_release_full(object, waytator_video_object_clear);
}

const WaytatorStroke *
waytator_video_object_get_stroke(const WaytatorVideoObject *object)
{
  return object->stroke;
}

gboolean
waytator_video_object_equal(const WaytatorVideoObject *first,
                            const WaytatorVideoObject *second)
{
  return first == second || waytator_stroke_equal(first->stroke, second->stroke);
}

gboolean
waytator_video_object_is_blur(const WaytatorVideoObject *object)
{
  return object->stroke->tool == WAYTATOR_TOOL_BLUR;
}

static void
waytator_video_placed_object_clear(gpointer data)
{
  WaytatorVideoPlacedObject *placed = data;

  g_clear_pointer(&placed->object, waytator_video_object_unref);
}

GArray *
waytator_video_objects_new(void)
{
  GArray *objects = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoPlacedObject));

  g_array_set_clear_func(objects, waytator_video_placed_object_clear);
  return objects;
}

void
waytator_video_objects_add(GArray              *objects,
                           guint                id,
                           gint64               start,
                           gint64               end,
                           WaytatorVideoObject *object)
{
  const WaytatorVideoPlacedObject placed = { id, start, end, waytator_video_object_ref(object), 0 };

  g_array_append_val(objects, placed);
}

void
waytator_video_objects_add_placed(GArray                          *objects,
                                  const WaytatorVideoPlacedObject *placed)
{
  g_array_append_vals(objects, placed, 1);
  waytator_video_object_ref(placed->object);
}

GArray *
waytator_video_objects_copy(const GArray *objects)
{
  GArray *copy = waytator_video_objects_new();

  for (guint i = 0; i < objects->len; i++)
    waytator_video_objects_add_placed(copy, waytator_video_objects_get(objects, i));

  return copy;
}

const WaytatorVideoPlacedObject *
waytator_video_objects_get(const GArray *objects,
                           guint         index)
{
  g_return_val_if_fail(index < objects->len, NULL);

  return &g_array_index(objects, WaytatorVideoPlacedObject, index);
}

const WaytatorVideoPlacedObject *
waytator_video_objects_find(const GArray *objects,
                            guint         id)
{
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    if (placed->id == id)
      return placed;
  }

  return NULL;
}

gboolean
waytator_video_objects_same(const GArray *first,
                            const GArray *second)
{
  const guint n_first = first != NULL ? first->len : 0;
  const guint n_second = second != NULL ? second->len : 0;

  if (n_first != n_second)
    return FALSE;

  for (guint i = 0; i < n_first; i++) {
    if (waytator_video_objects_get(first, i)->object != waytator_video_objects_get(second, i)->object)
      return FALSE;
  }

  return TRUE;
}

WaytatorVideoPlacedObject *
waytator_video_objects_entry(GArray *objects,
                             guint   index)
{
  return &g_array_index(objects, WaytatorVideoPlacedObject, index);
}

gboolean
waytator_video_ids_have(const guint *ids,
                        guint        n_ids,
                        guint        id)
{
  for (guint i = 0; i < n_ids; i++) {
    if (ids[i] == id)
      return TRUE;
  }

  return FALSE;
}

gboolean
waytator_video_id_array_has(const GArray *ids,
                            guint         id)
{
  return waytator_video_ids_have((const guint *) ids->data, ids->len, id);
}

gboolean
waytator_video_id_arrays_equal(const GArray *first,
                               const GArray *second)
{
  if (first->len != second->len)
    return FALSE;

  //as many of them all found in the other are the same
  for (guint i = 0; i < first->len; i++) {
    if (!waytator_video_id_array_has(second, g_array_index(first, guint, i)))
      return FALSE;
  }

  return TRUE;
}

GArray *
waytator_video_objects_keep_ids(const GArray *objects,
                                const guint  *ids,
                                guint         n_ids)
{
  GArray *kept = g_array_new(FALSE, FALSE, sizeof(guint));

  for (guint i = 0; objects != NULL && i < n_ids; i++) {
    if (waytator_video_objects_find(objects, ids[i]) != NULL && !waytator_video_id_array_has(kept, ids[i]))
      g_array_append_val(kept, ids[i]);
  }

  return kept;
}

//whether two stretches of time overlap by more than rounding leaves between two that are meant to touch. most of one of
//them being that short means that it is
static gboolean
waytator_video_overlap(const WaytatorVideoPlacedObject *first,
                       const WaytatorVideoPlacedObject *second)
{
  const gint64 overlap = MIN(first->end, second->end) - MAX(first->start, second->start);
  const gint64 shorter = MIN(first->end - first->start, second->end - second->start);

  return overlap > WAYTATOR_VIDEO_ROW_SLACK || (overlap > 0 && overlap * 2 > shorter);
}

gboolean
waytator_video_objects_share_chip(const WaytatorVideoPlacedObject *first,
                                  const WaytatorVideoPlacedObject *second)
{
  const WaytatorTool tool = first->object->stroke->tool;

  return waytator_tool_is_freehand(tool)
      && second->object->stroke->tool == tool
      && first->row == second->row
      && first->start == second->start
      && first->end == second->end;
}

void
waytator_video_objects_append_chip(const GArray *objects,
                                   guint         id,
                                   GArray       *ids)
{
  const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(objects, id);
  guint index;

  if (placed == NULL)
    return;

  //they lie next to each other in the list
  index = (guint) (placed - waytator_video_objects_get(objects, 0));
  while (index > 0 && waytator_video_objects_share_chip(waytator_video_objects_get(objects, index - 1), placed))
    index--;
  do {
    placed = waytator_video_objects_get(objects, index);
    g_array_append_val(ids, placed->id);
    index++;
  } while (index < objects->len && waytator_video_objects_share_chip(placed, waytator_video_objects_get(objects, index)));
}

guint
waytator_video_objects_get_n_rows(const GArray *objects)
{
  guint n_rows = 0;

  for (guint i = 0; i < objects->len; i++)
    n_rows = MAX(n_rows, waytator_video_objects_get(objects, i)->row + 1);

  return n_rows;
}

//whether an object could be on a row, whatever row it is on itself, with nothing there at its time but strokes of the
//same word
static gboolean
waytator_video_objects_has_room(const GArray                    *objects,
                                const WaytatorVideoPlacedObject *placed,
                                guint                            row)
{
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *other = waytator_video_objects_get(objects, i);

    if (other->row == row
        && other != placed
        && waytator_video_overlap(other, placed)
        && !waytator_video_objects_share_chip(other, placed))
      return FALSE;
  }

  return TRUE;
}

//makes room for a new row, which is empty until something is put on it
static void
waytator_video_objects_open_row(GArray *objects,
                                guint   row)
{
  for (guint i = 0; i < objects->len; i++) {
    WaytatorVideoPlacedObject *placed = waytator_video_objects_entry(objects, i);

    if (placed->row >= row)
      placed->row++;
  }
}

static gint
waytator_video_compare_starts(gconstpointer a,
                              gconstpointer b,
                              gpointer      user_data)
{
  const GArray *objects = user_data;
  const guint first = *(const guint *) a;
  const guint second = *(const guint *) b;
  const gint64 start = waytator_video_objects_get(objects, first)->start;
  const gint64 other = waytator_video_objects_get(objects, second)->start;

  if (start != other)
    return start < other ? -1 : 1;
  return first < second ? -1 : first > second;
}

//whether no two objects are on a row at the same time, given the order they start in. each is up against the one on its row
//that has lasted longest so far, so this is quick, and nearly always all there is to do
static gboolean
waytator_video_objects_is_separate(const GArray *objects,
                                   const guint  *order)
{
  g_autofree const WaytatorVideoPlacedObject **last = g_new0(const WaytatorVideoPlacedObject *,
                                                             waytator_video_objects_get_n_rows(objects) + 1);

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, order[i]);
    const WaytatorVideoPlacedObject *before = last[placed->row];

    if (before != NULL && waytator_video_overlap(before, placed) && !waytator_video_objects_share_chip(before, placed))
      return FALSE;
    if (before == NULL || placed->end >= before->end)
      last[placed->row] = placed;
  }

  return TRUE;
}

//moves what is on a row at the same time as something earlier to a row beneath, going by when they start. gives whether
//there was anything to move
static gboolean
waytator_video_objects_separate(GArray *objects)
{
  g_autoptr(GArray) sorted = g_array_sized_new(FALSE, FALSE, sizeof(guint), objects->len);
  g_autofree gboolean *settled = g_new0(gboolean, objects->len);
  const guint *order;

  for (guint i = 0; i < objects->len; i++)
    g_array_append_val(sorted, i);
  g_array_sort_with_data(sorted, waytator_video_compare_starts, objects);
  order = (const guint *) sorted->data;
  if (waytator_video_objects_is_separate(objects, order))
    return FALSE;

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, order[i]);
    const guint row = placed->row;
    guint free_row = row;

    if (settled[order[i]])
      continue;

    for (guint j = 0; j < i && free_row == row; j++) {
      const WaytatorVideoPlacedObject *earlier = waytator_video_objects_get(objects, order[j]);

      if (earlier->row == row
          && waytator_video_overlap(earlier, placed)
          && !waytator_video_objects_share_chip(earlier, placed))
        free_row++;
    }
    while (free_row > row && !waytator_video_objects_has_room(objects, placed, free_row))
      free_row++;

    //the strokes of a word go together. the one that is compared to goes last
    for (guint j = objects->len; j-- > i;) {
      WaytatorVideoPlacedObject *stroke = waytator_video_objects_entry(objects, order[j]);

      if (j == i || waytator_video_objects_share_chip(stroke, placed)) {
        stroke->row = free_row;
        settled[order[j]] = TRUE;
      }
    }
  }

  return TRUE;
}

static gint
waytator_video_compare_rows(gconstpointer a,
                            gconstpointer b)
{
  const WaytatorVideoPlacedObject *first = a;
  const WaytatorVideoPlacedObject *second = b;

  if (first->row != second->row)
    return first->row > second->row ? -1 : 1;
  return first->start < second->start ? -1 : first->start > second->start;
}

//sorts a list from the bottom row up, and closes the rows with nothing on them
static void
waytator_video_objects_close_rows(GArray *objects)
{
  guint row = 0;

  //a stable sort, so strokes stay in the order they were drawn
  g_array_sort(objects, waytator_video_compare_rows);
  for (guint i = objects->len; i-- > 0;) {
    WaytatorVideoPlacedObject *placed = waytator_video_objects_entry(objects, i);
    const guint was = placed->row;

    placed->row = row;
    if (i > 0 && waytator_video_objects_get(objects, i - 1)->row != was)
      row++;
  }
}

void
waytator_video_objects_arrange(GArray *objects)
{
  waytator_video_objects_close_rows(objects);
  if (waytator_video_objects_separate(objects))
    waytator_video_objects_close_rows(objects);
}

//puts the last object of a list on the row for something new, beneath what shows with it or in front. joins is whether it
//can be one more stroke of the word right behind it
static void
waytator_video_objects_place_new(GArray  *objects,
                                 gboolean beneath,
                                 gboolean joins)
{
  WaytatorVideoPlacedObject *placed = waytator_video_objects_entry(objects, objects->len - 1);
  const WaytatorVideoPlacedObject *top = NULL;
  const WaytatorVideoPlacedObject *bottom = NULL;

  for (guint i = 0; i + 1 < objects->len; i++) {
    const WaytatorVideoPlacedObject *other = waytator_video_objects_get(objects, i);

    if (!waytator_video_overlap(other, placed))
      continue;
    if (top == NULL || other->row < top->row)
      top = other;
    if (bottom == NULL || other->row > bottom->row)
      bottom = other;
  }

  if (beneath && bottom != NULL) {
    placed->row = bottom->row + 1;
    return;
  }
  if (joins && top != NULL) {
    placed->row = top->row;
    if (waytator_video_objects_share_chip(top, placed))
      return;
  }

  if (top != NULL && top->row == 0)
    waytator_video_objects_open_row(objects, 0);
  placed->row = 0;
}

void
waytator_video_objects_add_in_front(GArray              *objects,
                                    guint                id,
                                    gint64               start,
                                    gint64               end,
                                    WaytatorVideoObject *object)
{
  waytator_video_objects_add(objects, id, start, end, object);
  waytator_video_objects_place_new(objects, waytator_video_object_is_blur(object), TRUE);
  waytator_video_objects_arrange(objects);
}

void
waytator_video_objects_add_copies(GArray      *objects,
                                  const guint *ids,
                                  const guint *new_ids,
                                  guint        n_ids,
                                  gint64       shift)
{
  const guint n = objects->len;
  guint previous = n;

  for (guint i = 0; i < n; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);
    WaytatorVideoPlacedObject copy = *placed;

    if (!waytator_video_ids_have(ids, n_ids, placed->id))
      continue;

    for (guint j = 0; j < n_ids; j++) {
      if (ids[j] == placed->id)
        copy.id = new_ids[j];
    }
    copy.start += shift;
    copy.end += shift;
    //the strokes of a word stay one, on the row that the copy of the first got
    if (previous < n && waytator_video_objects_share_chip(waytator_video_objects_get(objects, previous), placed)) {
      copy.row = waytator_video_objects_get(objects, objects->len - 1)->row;
      waytator_video_objects_add_placed(objects, &copy);
    } else {
      gboolean taken = FALSE;

      for (guint j = 0; j < objects->len && !taken; j++) {
        const WaytatorVideoPlacedObject *other = waytator_video_objects_get(objects, j);

        taken = other->row == copy.row && waytator_video_overlap(other, &copy);
      }
      waytator_video_objects_add_placed(objects, &copy);
      if (taken)
        waytator_video_objects_place_new(objects, waytator_video_object_is_blur(copy.object), FALSE);
    }
    previous = i;
  }
  waytator_video_objects_arrange(objects);
}

//whether an object that has no place yet gets the same one as another: everything from its row does when it goes along with
//an aim, and otherwise the strokes of its word
static gboolean
waytator_video_objects_go_together(const GArray              *objects,
                                   const int                 *places,
                                   const WaytatorVideoRowAim *aim,
                                   guint                      lead,
                                   guint                      other)
{
  const WaytatorVideoPlacedObject *first = waytator_video_objects_get(objects, lead);
  const WaytatorVideoPlacedObject *second = waytator_video_objects_get(objects, other);

  return places[other] == G_MAXINT
      && first->row == second->row
      && (aim != NULL || other == lead || waytator_video_objects_share_chip(first, second));
}

//whether an object and what goes with it could be on a row. places are twice the rows and in between for new ones, and
//G_MAXINT for what has none yet
static gboolean
waytator_video_objects_fits(const GArray              *objects,
                            const int                 *places,
                            const WaytatorVideoRowAim *aim,
                            guint                      lead,
                            int                        row)
{
  for (guint i = 0; i < objects->len; i++) {
    if (!waytator_video_objects_go_together(objects, places, aim, lead, i))
      continue;
    //one stroke of a word is enough to look at, there can be many
    if (i != lead
        && waytator_video_objects_share_chip(waytator_video_objects_get(objects, lead), waytator_video_objects_get(objects, i)))
      continue;
    for (guint j = 0; j < objects->len; j++) {
      if (places[j] == 2 * row
          && waytator_video_overlap(waytator_video_objects_get(objects, i), waytator_video_objects_get(objects, j)))
        return FALSE;
    }
  }

  return TRUE;
}

void
waytator_video_objects_drop(GArray                    *objects,
                            const guint               *ids,
                            guint                      n_ids,
                            const WaytatorVideoRowAim *aim,
                            int                       *landings)
{
  const guint n_rows = waytator_video_objects_get_n_rows(objects);
  g_autoptr(GHashTable) rows = landings != NULL ? g_hash_table_new(NULL, NULL) : NULL;
  g_autofree int *places = g_new(int, objects->len);
  g_autofree int *found = g_new(int, objects->len);
  gboolean stays = TRUE;
  int lowest = G_MAXINT;

  for (guint i = 0; landings != NULL && i < n_ids; i++)
    landings[i] = 0;

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    places[i] = waytator_video_ids_have(ids, n_ids, placed->id) ? G_MAXINT : 2 * (int) placed->row;
    if (rows != NULL)
      g_hash_table_insert(rows, GUINT_TO_POINTER(placed->id), GUINT_TO_POINTER(placed->row));
  }

  for (guint i = 0; i < objects->len; i++) {
    int row = (int) waytator_video_objects_get(objects, i)->row + (aim != NULL ? aim->rows : 0);
    int place;

    if (places[i] != G_MAXINT)
      continue;

    //taken there, what is dragged goes beside that row, and what was only made longer beneath it
    while (aim == NULL && !waytator_video_objects_fits(objects, places, aim, i, row))
      row++;
    place = 2 * row;
    if (aim != NULL && (aim->between || !waytator_video_objects_fits(objects, places, aim, i, row)))
      place += aim->above ? -1 : 1;

    for (guint j = 0; j < objects->len; j++)
      found[j] = waytator_video_objects_go_together(objects, places, aim, i, j) ? place : places[j];
    memcpy(places, found, objects->len * sizeof *places);
  }

  for (guint i = 0; i < objects->len; i++) {
    lowest = MIN(lowest, places[i]);
    if (landings == NULL)
      continue;
    for (guint j = 0; j < n_ids; j++) {
      if (ids[j] == waytator_video_objects_get(objects, i)->id)
        landings[j] = CLAMP(places[i], -1, 2 * (int) n_rows - 1);
    }
  }
  //any rows will do as long as they are in this order, those with nothing on them close up
  for (guint i = 0; i < objects->len; i++)
    waytator_video_objects_entry(objects, i)->row = (guint) (places[i] - lowest);
  waytator_video_objects_arrange(objects);

  if (landings == NULL)
    return;

  //a new row right beside one that is left empty for it is that row
  for (guint i = 0; i < objects->len && stays; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    stays = GPOINTER_TO_UINT(g_hash_table_lookup(rows, GUINT_TO_POINTER(placed->id))) == placed->row;
  }
  for (guint i = 0; i < n_ids && stays; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(objects, ids[i]);

    landings[i] = placed != NULL ? 2 * (int) placed->row : 0;
  }
}

guint
waytator_video_blur_get_level(const WaytatorStroke *stroke)
{
  return (guint) CLAMP(lround(log2(MAX(stroke->width, 1.0))),
                       WAYTATOR_VIDEO_BLUR_MIN_LEVEL,
                       WAYTATOR_VIDEO_BLUR_MAX_LEVEL);
}

void
waytator_video_blur_get_cells(guint level,
                              int   width,
                              int   height,
                              int  *columns,
                              int  *rows)
{
  *columns = MAX(1, width >> level);
  *rows = MAX(1, height >> level);
}
