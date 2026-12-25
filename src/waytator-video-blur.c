#include "waytator-video-blur.h"

void
waytator_video_blur_cache_clear(WaytatorVideoBlurCache *cache)
{
  g_clear_object(&cache->frame);
  for (guint i = 0; i < G_N_ELEMENTS(cache->cells); i++)
    g_clear_object(&cache->cells[i]);
}

void
waytator_video_blur_snapshot(GtkSnapshot            *snapshot,
                             GskRenderer            *renderer,
                             WaytatorVideoBlurCache *cache,
                             GdkTexture             *frame,
                             int                     width,
                             int                     height,
                             int                     orientation,
                             const GArray           *objects)
{
  (void) snapshot;
  (void) renderer;
  (void) cache;
  (void) frame;
  (void) width;
  (void) height;
  (void) orientation;
  (void) objects;
}

void
waytator_video_blur_warm_up(GskRenderer *renderer)
{
  (void) renderer;
}
