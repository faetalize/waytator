#include "waytator-video-overlay.h"

#include <gio/gio.h>
#include <math.h>

#include "waytator-stroke.h"

//what cairo says a stroke covers can be a pixel short of a turned text
#define WAYTATOR_VIDEO_LAYER_PADDING 2.0

static void
waytator_video_layer_clear(gpointer data)
{
  WaytatorVideoLayer *layer = data;

  g_clear_pointer(&layer->surface, cairo_surface_destroy);
}

WaytatorVideoLayer *
waytator_video_layer_ref(WaytatorVideoLayer *layer)
{
  return g_atomic_rc_box_acquire(layer);
}

void
waytator_video_layer_unref(WaytatorVideoLayer *layer)
{
  if (layer != NULL)
    g_atomic_rc_box_release_full(layer, waytator_video_layer_clear);
}

//the whole stroke, or only some of its points in solid color
typedef struct {
  const WaytatorStroke *stroke;
  gboolean part;
  guint first;
  guint n_points;
} WaytatorVideoInk;

static gboolean
waytator_video_layer_fail(GError       **error,
                          cairo_status_t status)
{
  g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Could not draw an annotation: %s",
              cairo_status_to_string(status));
  return FALSE;
}

//with the target's x, y at the top left of the surface
static cairo_status_t
waytator_video_ink_draw(const WaytatorVideoInk *ink,
                        cairo_surface_t        *surface,
                        const cairo_matrix_t   *matrix,
                        int                     x,
                        int                     y)
{
  cairo_t *cr = cairo_create(surface);
  cairo_status_t status;

  //letters keep their shape at every scale too, not just the room between them
  waytator_stroke_unhint_text(cr);
  cairo_translate(cr, -x, -y);
  cairo_transform(cr, matrix);
  if (ink->part)
    waytator_stroke_render_part(cr, ink->stroke, ink->first, ink->n_points);
  else
    waytator_stroke_render(cr, ink->stroke, NULL);
  //goes with the context, and not everything that fails shows on the surface too
  status = cairo_status(cr);
  cairo_destroy(cr);
  return status;
}

//*layer is NULL when there is nothing to see, which isn't an error
static gboolean
waytator_video_layer_draw(const WaytatorVideoInk   *ink,
                          const WaytatorVideoPlace *place,
                          WaytatorVideoLayer      **layer,
                          GError                  **error)
{
  const cairo_matrix_t matrix = waytator_video_place_get_stroke_matrix(place, ink->stroke);
  cairo_surface_t *surface;
  cairo_status_t status;
  double ink_x;
  double ink_y;
  double ink_width;
  double ink_height;
  double left;
  double top;
  double right;
  double bottom;
  double shown_left;
  double shown_top;
  double shown_right;
  double shown_bottom;

  *layer = NULL;

  //drawn without any pixels first, for how far it reaches: the box of a stroke leaves out an outline and an arrow's head
  surface = cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, NULL);
  status = waytator_video_ink_draw(ink, surface, &matrix, 0, 0);
  cairo_recording_surface_ink_extents(surface, &ink_x, &ink_y, &ink_width, &ink_height);
  cairo_surface_destroy(surface);
  //on a view without any room, or a stroke whose size is 0. cairo takes drawing at no size for a mistake
  if (status == CAIRO_STATUS_INVALID_MATRIX)
    return TRUE;
  if (status != CAIRO_STATUS_SUCCESS)
    return waytator_video_layer_fail(error, status);
  if (ink_width <= 0.0 || ink_height <= 0.0)
    return TRUE;

  left = floor(ink_x - WAYTATOR_VIDEO_LAYER_PADDING);
  top = floor(ink_y - WAYTATOR_VIDEO_LAYER_PADDING);
  right = ceil(ink_x + ink_width + WAYTATOR_VIDEO_LAYER_PADDING);
  bottom = ceil(ink_y + ink_height + WAYTATOR_VIDEO_LAYER_PADDING);

  //cut before there are any pixels: under a small crop shown large, a stroke is many times as big as the picture
  shown_left = MAX(left, floor(place->x));
  shown_top = MAX(top, floor(place->y));
  shown_right = MIN(right, ceil(place->x + place->width));
  shown_bottom = MIN(bottom, ceil(place->y + place->height));
  if (shown_right <= shown_left || shown_bottom <= shown_top)
    return TRUE;

  surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                       (int) (shown_right - shown_left),
                                       (int) (shown_bottom - shown_top));
  status = waytator_video_ink_draw(ink, surface, &matrix, (int) shown_left, (int) shown_top);
  if (status != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    return waytator_video_layer_fail(error, status);
  }
  cairo_surface_flush(surface);

  *layer = g_atomic_rc_box_new0(WaytatorVideoLayer);
  (*layer)->surface = surface;
  (*layer)->x = (int) shown_left;
  (*layer)->y = (int) shown_top;
  (*layer)->matrix = matrix;
  //goes by the padded box, so it can be a pixel or two early but is never missed
  (*layer)->clipped = shown_left > left || shown_top > top || shown_right < right || shown_bottom < bottom;
  return TRUE;
}

static gboolean
waytator_video_layer_draw_stroke(const WaytatorStroke     *stroke,
                                 const WaytatorVideoPlace *place,
                                 WaytatorVideoLayer      **layer,
                                 GError                  **error)
{
  const WaytatorVideoInk ink = { stroke, FALSE, 0, 0 };

  *layer = NULL;
  if (stroke->tool == WAYTATOR_TOOL_BLUR)
    return TRUE;
  return waytator_video_layer_draw(&ink, place, layer, error);
}

WaytatorVideoLayer *
waytator_video_layer_new(const WaytatorStroke     *stroke,
                         const WaytatorVideoPlace *place)
{
  g_autoptr(GError) error = NULL;
  WaytatorVideoLayer *layer;

  if (!waytator_video_layer_draw_stroke(stroke, place, &layer, &error))
    g_warning("%s", error->message);
  return layer;
}

WaytatorVideoLayer *
waytator_video_layer_new_part(const WaytatorStroke     *stroke,
                              guint                     first,
                              guint                     n_points,
                              const WaytatorVideoPlace *place)
{
  const WaytatorVideoInk ink = { stroke, TRUE, first, n_points };
  g_autoptr(GError) error = NULL;
  WaytatorVideoLayer *layer;

  g_return_val_if_fail(first <= stroke->points->len && n_points <= stroke->points->len - first, NULL);

  if (n_points == 0)
    return NULL;
  if (!waytator_video_layer_draw(&ink, place, &layer, &error))
    g_warning("%s", error->message);
  return layer;
}

//how far a stroke was moved, FALSE when that isn't all that was done to its shape. its colors don't matter, the layer
//goes to the right place with the old ones too
static gboolean
waytator_video_stroke_get_move(const WaytatorStroke *from,
                               const WaytatorStroke *to,
                               double               *dx,
                               double               *dy)
{
  const WaytatorPoint *from_points = (const WaytatorPoint *) from->points->data;
  const WaytatorPoint *to_points = (const WaytatorPoint *) to->points->data;

  *dx = 0.0;
  *dy = 0.0;
  if (from == to)
    return TRUE;

  if (from->tool != to->tool
      || from->width != to->width
      || from->rotation != to->rotation
      || from->points->len != to->points->len
      || from->points->len == 0
      || g_strcmp0(from->text, to->text) != 0)
    return FALSE;

  *dx = to_points[0].x - from_points[0].x;
  *dy = to_points[0].y - from_points[0].y;
  for (guint i = 1; i < from->points->len; i++) {
    //adding the same step to different numbers rounds a little differently
    if (fabs(to_points[i].x - from_points[i].x - *dx) > 1e-6
        || fabs(to_points[i].y - from_points[i].y - *dy) > 1e-6)
      return FALSE;
  }

  return TRUE;
}

cairo_matrix_t
waytator_video_layer_get_matrix(const WaytatorVideoLayer *layer,
                                const WaytatorStroke     *drawn,
                                const WaytatorStroke     *stroke,
                                const WaytatorVideoPlace *place)
{
  const cairo_matrix_t now = waytator_video_place_get_stroke_matrix(place, drawn);
  cairo_matrix_t to_stroke = layer->matrix;
  cairo_matrix_t matrix;
  double dx = 0.0;
  double dy = 0.0;

  //from the layer back to the stroke it was drawn from, and from there to where that stroke would be drawn now
  cairo_matrix_init_translate(&matrix, layer->x, layer->y);
  cairo_matrix_invert(&to_stroke);
  cairo_matrix_multiply(&matrix, &matrix, &to_stroke);
  cairo_matrix_multiply(&matrix, &matrix, &now);

  //a move goes through the place and not through the stroke's own matrix, a text that is mirrored back would go the
  //wrong way
  if (waytator_video_stroke_get_move(drawn, stroke, &dx, &dy)) {
    cairo_matrix_transform_distance(&place->to_target, &dx, &dy);
    matrix.x0 += dx;
    matrix.y0 += dy;
  }
  return matrix;
}

typedef struct {
  //holds the object, or another one could be made at its address later and be shown as this one
  WaytatorVideoObject *object;
  WaytatorVideoPlace place;
  //NULL when there is nothing to see, which is worth knowing too
  WaytatorVideoLayer *layer;
  gsize size;
  GList link;
} WaytatorVideoOverlayEntry;

struct _WaytatorVideoOverlay {
  gsize budget;
  gsize used;
  //the entries, each its own key, and the same ones with the one used last in front
  GHashTable *entries;
  GQueue recent;
};

static guint
waytator_video_overlay_entry_hash(gconstpointer key)
{
  const WaytatorVideoOverlayEntry *entry = key;

  //an object is seldom drawn for more than two places, the comparison tells those apart
  return g_direct_hash(entry->object);
}

static gboolean
waytator_video_overlay_entry_equal(gconstpointer first,
                                   gconstpointer second)
{
  const WaytatorVideoOverlayEntry *first_entry = first;
  const WaytatorVideoOverlayEntry *second_entry = second;

  return first_entry->object == second_entry->object
      && waytator_video_place_equal(&first_entry->place, &second_entry->place);
}

static void
waytator_video_overlay_entry_free(gpointer data)
{
  WaytatorVideoOverlayEntry *entry = data;

  waytator_video_object_unref(entry->object);
  waytator_video_layer_unref(entry->layer);
  g_free(entry);
}

//what an entry keeps in memory. the object counts too, since the entry can be the last to hold it, and it is what has
//entries without a layer run out some time
static gsize
waytator_video_overlay_entry_get_size(const WaytatorVideoOverlayEntry *entry)
{
  gsize size = sizeof(WaytatorVideoOverlayEntry)
             + sizeof(WaytatorStroke)
             + waytator_video_object_get_stroke(entry->object)->points->len * sizeof(WaytatorPoint);

  if (entry->layer != NULL)
    size += (gsize) cairo_image_surface_get_stride(entry->layer->surface)
          * cairo_image_surface_get_height(entry->layer->surface);
  return size;
}

WaytatorVideoOverlay *
waytator_video_overlay_new(gsize budget)
{
  WaytatorVideoOverlay *overlay = g_new0(WaytatorVideoOverlay, 1);

  overlay->budget = budget;
  overlay->entries = g_hash_table_new_full(waytator_video_overlay_entry_hash,
                                           waytator_video_overlay_entry_equal,
                                           waytator_video_overlay_entry_free,
                                           NULL);
  g_queue_init(&overlay->recent);
  return overlay;
}

void
waytator_video_overlay_free(WaytatorVideoOverlay *overlay)
{
  if (overlay == NULL)
    return;

  //the links are part of the entries and go with them
  g_hash_table_unref(overlay->entries);
  g_free(overlay);
}

gboolean
waytator_video_overlay_draw(WaytatorVideoOverlay     *overlay,
                            WaytatorVideoObject      *object,
                            const WaytatorVideoPlace *place,
                            WaytatorVideoLayer      **layer,
                            GError                  **error)
{
  const WaytatorVideoOverlayEntry wanted = { .object = object, .place = *place };
  WaytatorVideoOverlayEntry *entry = g_hash_table_lookup(overlay->entries, &wanted);

  if (entry != NULL) {
    g_queue_unlink(&overlay->recent, &entry->link);
    g_queue_push_head_link(&overlay->recent, &entry->link);
    *layer = entry->layer != NULL ? waytator_video_layer_ref(entry->layer) : NULL;
    return TRUE;
  }

  //one that couldn't be drawn isn't kept, there may be memory for it the next time
  if (!waytator_video_layer_draw_stroke(waytator_video_object_get_stroke(object), place, layer, error))
    return FALSE;

  entry = g_new0(WaytatorVideoOverlayEntry, 1);
  entry->object = waytator_video_object_ref(object);
  entry->place = *place;
  entry->layer = *layer != NULL ? waytator_video_layer_ref(*layer) : NULL;
  entry->size = waytator_video_overlay_entry_get_size(entry);
  entry->link.data = entry;
  g_hash_table_add(overlay->entries, entry);
  g_queue_push_head_link(&overlay->recent, &entry->link);
  overlay->used += entry->size;

  //one that is bigger than all of the budget goes right away too, the caller has a reference of its own
  while (overlay->used > overlay->budget) {
    WaytatorVideoOverlayEntry *oldest = g_queue_peek_tail(&overlay->recent);

    g_queue_unlink(&overlay->recent, &oldest->link);
    overlay->used -= oldest->size;
    g_hash_table_remove(overlay->entries, oldest);
  }

  return TRUE;
}

WaytatorVideoLayer *
waytator_video_overlay_get(WaytatorVideoOverlay     *overlay,
                           WaytatorVideoObject      *object,
                           const WaytatorVideoPlace *place)
{
  g_autoptr(GError) error = NULL;
  WaytatorVideoLayer *layer;

  if (!waytator_video_overlay_draw(overlay, object, place, &layer, &error))
    g_warning("%s", error->message);
  return layer;
}
