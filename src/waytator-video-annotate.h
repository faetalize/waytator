#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

//drawing on a video and changing what was drawn, with the pointer, a pen, a finger and the keys
#define WAYTATOR_TYPE_VIDEO_ANNOTATE (waytator_video_annotate_get_type())
G_DECLARE_FINAL_TYPE(WaytatorVideoAnnotate, waytator_video_annotate, WAYTATOR, VIDEO_ANNOTATE, GObject)

WaytatorVideoAnnotate *waytator_video_annotate_new(void);

G_END_DECLS
