#pragma once

#include <gio/gio.h>

#include "waytator-video-frames.h"

G_BEGIN_DECLS

//the shortcuts a recording has in it as objects of the Keys tool, for the edit of it to start with, see
//waytator_video_edit_new_with_objects. the editor and a recording that is saved without one both take them from here, so they
//look the same. keys is what waytator_video_source_get_recorded_keys gives, and width and height the size of the upright
//source picture. a list as waytator_video_objects_new makes it, of the caller's own, empty for no keys.
//
//they look the way the Keys tool does before anyone changed it, low in the middle, and one that is too wide for the picture
//is made smaller until it fits. each shows for WAYTATOR_RECORDED_OBJECT_LENGTH from the frame it was pressed on, or until the
//next one is pressed, since they share a place. the same shortcut pressed again before it is gone is one object that lasts
//that much longer. one that would be gone before a frame shows it is left out. any thread
GArray *waytator_recorded_objects_new(const GArray              *keys,
                                      const WaytatorVideoFrames *frames,
                                      int                        width,
                                      int                        height);

//the same on a thread of its own, for a window that can't wait: a file can come from anyone, and measuring letters from all
//over Unicode takes seconds. keys and frames are held on to and mustn't change. it fails when cancellable was cancelled
void waytator_recorded_objects_new_async(const GArray              *keys,
                                         const WaytatorVideoFrames *frames,
                                         int                        width,
                                         int                        height,
                                         GCancellable              *cancellable,
                                         GAsyncReadyCallback        callback,
                                         gpointer                   user_data);
GArray *waytator_recorded_objects_new_finish(GAsyncResult *result,
                                             GError      **error);

//how long keys show after they were pressed, in microseconds
#define WAYTATOR_RECORDED_OBJECT_LENGTH (WAYTATOR_VIDEO_SECOND * 3 / 2)

G_END_DECLS
