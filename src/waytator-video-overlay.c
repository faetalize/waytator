#include "waytator-video-overlay.h"

struct _WaytatorVideoOverlay {
  gsize budget;
};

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

WaytatorVideoLayer *
waytator_video_layer_new(const WaytatorStroke     *stroke,
                         const WaytatorVideoPlace *place)
{
  (void) stroke;
  (void) place;

  return NULL;
}

WaytatorVideoLayer *
waytator_video_layer_new_part(const WaytatorStroke     *stroke,
                              guint                     first,
                              guint                     n_points,
                              const WaytatorVideoPlace *place)
{
  (void) stroke;
  (void) first;
  (void) n_points;
  (void) place;

  return NULL;
}

cairo_matrix_t
waytator_video_layer_get_matrix(const WaytatorVideoLayer *layer,
                                const WaytatorStroke     *drawn,
                                const WaytatorStroke     *stroke,
                                const WaytatorVideoPlace *place)
{
  cairo_matrix_t matrix;

  (void) drawn;
  (void) stroke;
  (void) place;

  cairo_matrix_init_translate(&matrix, layer->x, layer->y);
  return matrix;
}

WaytatorVideoOverlay *
waytator_video_overlay_new(gsize budget)
{
  WaytatorVideoOverlay *overlay = g_new0(WaytatorVideoOverlay, 1);

  overlay->budget = budget;
  return overlay;
}

void
waytator_video_overlay_free(WaytatorVideoOverlay *overlay)
{
  g_free(overlay);
}

WaytatorVideoLayer *
waytator_video_overlay_get(WaytatorVideoOverlay     *overlay,
                           WaytatorVideoObject      *object,
                           const WaytatorVideoPlace *place)
{
  (void) overlay;

  return waytator_video_layer_new(waytator_video_object_get_stroke(object), place);
}
