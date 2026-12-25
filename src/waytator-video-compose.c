#include "waytator-video-compose.h"

#include "waytator-video-overlay.h"

struct _WaytatorVideoComposer {
  WaytatorVideoOverlay *overlay;
};

WaytatorVideoComposer *
waytator_video_composer_new(void)
{
  WaytatorVideoComposer *composer = g_new0(WaytatorVideoComposer, 1);

  composer->overlay = waytator_video_overlay_new(WAYTATOR_VIDEO_OVERLAY_BUDGET);
  return composer;
}

void
waytator_video_composer_free(WaytatorVideoComposer *composer)
{
  if (composer == NULL)
    return;

  g_clear_pointer(&composer->overlay, waytator_video_overlay_free);
  g_free(composer);
}

gboolean
waytator_video_composer_draw(WaytatorVideoComposer    *composer,
                             AVFrame                  *frame,
                             const AVFrame            *decoded,
                             const WaytatorVideoPlace *place,
                             const GArray             *objects,
                             GError                  **error)
{
  (void) composer;
  (void) frame;
  (void) decoded;
  (void) place;
  (void) objects;
  (void) error;

  return TRUE;
}
