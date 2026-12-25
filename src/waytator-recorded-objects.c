#include "waytator-recorded-objects.h"

#include "waytator-video-object.h"

//none are made yet
GArray *
waytator_recorded_objects_new(const GArray              *keys,
                              const WaytatorVideoFrames *frames,
                              int                        width,
                              int                        height)
{
  (void) keys;
  (void) frames;
  (void) width;
  (void) height;

  return waytator_video_objects_new();
}
