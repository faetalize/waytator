#include "waytator-video-annotate.h"

struct _WaytatorVideoAnnotate {
  GObject parent_instance;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoAnnotate, waytator_video_annotate, G_TYPE_OBJECT)

static void
waytator_video_annotate_class_init(WaytatorVideoAnnotateClass *klass)
{
  (void) klass;
}

static void
waytator_video_annotate_init(WaytatorVideoAnnotate *self)
{
  (void) self;
}

WaytatorVideoAnnotate *
waytator_video_annotate_new(void)
{
  return g_object_new(WAYTATOR_TYPE_VIDEO_ANNOTATE, NULL);
}
