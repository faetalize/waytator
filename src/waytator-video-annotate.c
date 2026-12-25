#include "waytator-video-annotate.h"

struct _WaytatorVideoAnnotate {
  GObject parent_instance;

  WaytatorVideoView *view;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoAnnotate, waytator_video_annotate, G_TYPE_OBJECT)

enum {
  PROP_0,
  PROP_BUSY,
  N_PROPS,
};

static GParamSpec *waytator_video_annotate_properties[N_PROPS];

enum {
  SIGNAL_SELECTION_CHANGED,
  SIGNAL_AREA_CHANGED,
  SIGNAL_WRITING_CHANGED,
  SIGNAL_PAUSE,
  SIGNAL_SEEK,
  N_SIGNALS,
};

static guint waytator_video_annotate_signals[N_SIGNALS];

static void
waytator_video_annotate_get_property(GObject    *object,
                                     guint       id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
  WaytatorVideoAnnotate *self = WAYTATOR_VIDEO_ANNOTATE(object);

  switch (id) {
  case PROP_BUSY:
    g_value_set_boolean(value, waytator_video_annotate_is_busy(self));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
  }
}

static void
waytator_video_annotate_dispose(GObject *object)
{
  WaytatorVideoAnnotate *self = WAYTATOR_VIDEO_ANNOTATE(object);

  g_clear_object(&self->view);

  G_OBJECT_CLASS(waytator_video_annotate_parent_class)->dispose(object);
}

static void
waytator_video_annotate_class_init(WaytatorVideoAnnotateClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);

  object_class->get_property = waytator_video_annotate_get_property;
  object_class->dispose = waytator_video_annotate_dispose;

  waytator_video_annotate_properties[PROP_BUSY] =
    g_param_spec_boolean("busy", NULL, NULL, FALSE, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
  g_object_class_install_properties(object_class, N_PROPS, waytator_video_annotate_properties);

  waytator_video_annotate_signals[SIGNAL_SELECTION_CHANGED] = g_signal_new("selection-changed",
                                                                           G_TYPE_FROM_CLASS(klass),
                                                                           G_SIGNAL_RUN_LAST,
                                                                           0,
                                                                           NULL,
                                                                           NULL,
                                                                           NULL,
                                                                           G_TYPE_NONE,
                                                                           0);
  waytator_video_annotate_signals[SIGNAL_AREA_CHANGED] = g_signal_new("area-changed",
                                                                      G_TYPE_FROM_CLASS(klass),
                                                                      G_SIGNAL_RUN_LAST,
                                                                      0,
                                                                      NULL,
                                                                      NULL,
                                                                      NULL,
                                                                      G_TYPE_NONE,
                                                                      0);
  waytator_video_annotate_signals[SIGNAL_WRITING_CHANGED] = g_signal_new("writing-changed",
                                                                         G_TYPE_FROM_CLASS(klass),
                                                                         G_SIGNAL_RUN_LAST,
                                                                         0,
                                                                         NULL,
                                                                         NULL,
                                                                         NULL,
                                                                         G_TYPE_NONE,
                                                                         0);
  waytator_video_annotate_signals[SIGNAL_PAUSE] = g_signal_new("pause",
                                                               G_TYPE_FROM_CLASS(klass),
                                                               G_SIGNAL_RUN_LAST,
                                                               0,
                                                               NULL,
                                                               NULL,
                                                               NULL,
                                                               G_TYPE_NONE,
                                                               0);
  waytator_video_annotate_signals[SIGNAL_SEEK] = g_signal_new("seek",
                                                              G_TYPE_FROM_CLASS(klass),
                                                              G_SIGNAL_RUN_LAST,
                                                              0,
                                                              NULL,
                                                              NULL,
                                                              NULL,
                                                              G_TYPE_NONE,
                                                              1,
                                                              G_TYPE_INT64);
}

static void
waytator_video_annotate_init(WaytatorVideoAnnotate *self)
{
  (void) self;
}

WaytatorVideoAnnotate *
waytator_video_annotate_new(WaytatorVideoView *view)
{
  WaytatorVideoAnnotate *self;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_VIEW(view), NULL);

  self = g_object_new(WAYTATOR_TYPE_VIDEO_ANNOTATE, NULL);
  self->view = g_object_ref(view);
  return self;
}

void
waytator_video_annotate_set_edit(WaytatorVideoAnnotate *self,
                                 WaytatorVideoEdit     *edit)
{
  (void) self;
  (void) edit;
}

void
waytator_video_annotate_set_active(WaytatorVideoAnnotate *self,
                                   gboolean               active)
{
  (void) self;
  (void) active;
}

gboolean
waytator_video_annotate_get_active(WaytatorVideoAnnotate *self)
{
  (void) self;

  return FALSE;
}

void
waytator_video_annotate_set_style(WaytatorVideoAnnotate            *self,
                                  const WaytatorVideoAnnotateStyle *style)
{
  (void) self;
  (void) style;
}

void
waytator_video_annotate_set_input(WaytatorVideoAnnotate *self,
                                  GdkModifierType        snap_modifiers,
                                  gboolean               pen_pressure)
{
  (void) self;
  (void) snap_modifiers;
  (void) pen_pressure;
}

void
waytator_video_annotate_set_palm_rejection(WaytatorVideoAnnotate *self,
                                           WaytatorPalmRejection *palm)
{
  (void) self;
  (void) palm;
}

void
waytator_video_annotate_call_off_touches(WaytatorVideoAnnotate *self)
{
  (void) self;
}

void
waytator_video_annotate_set_playhead(WaytatorVideoAnnotate *self,
                                     gint64                 time,
                                     gboolean               playing)
{
  (void) self;
  (void) time;
  (void) playing;
}

const guint *
waytator_video_annotate_get_selected(WaytatorVideoAnnotate *self,
                                     guint                 *n_ids)
{
  (void) self;

  if (n_ids != NULL)
    *n_ids = 0;
  return NULL;
}

void
waytator_video_annotate_set_selected(WaytatorVideoAnnotate *self,
                                     const guint           *ids,
                                     guint                  n_ids)
{
  (void) self;
  (void) ids;
  (void) n_ids;
}

gboolean
waytator_video_annotate_get_selected_style(WaytatorVideoAnnotate      *self,
                                           WaytatorVideoAnnotateStyle *style)
{
  (void) self;
  (void) style;

  return FALSE;
}

gboolean
waytator_video_annotate_restyle(WaytatorVideoAnnotate            *self,
                                const WaytatorVideoAnnotateStyle *values,
                                WaytatorVideoAnnotateField        fields)
{
  (void) self;
  (void) values;
  (void) fields;

  return FALSE;
}

gboolean
waytator_video_annotate_get_selection_area(WaytatorVideoAnnotate *self,
                                           WaytatorSelectArea    *area)
{
  (void) self;
  (void) area;

  return FALSE;
}

gboolean
waytator_video_annotate_nudge(WaytatorVideoAnnotate *self,
                              int                    right,
                              int                    down)
{
  (void) self;
  (void) right;
  (void) down;

  return FALSE;
}

void
waytator_video_annotate_settle(WaytatorVideoAnnotate *self)
{
  (void) self;
}

gboolean
waytator_video_annotate_delete(WaytatorVideoAnnotate *self)
{
  (void) self;

  return FALSE;
}

gboolean
waytator_video_annotate_duplicate(WaytatorVideoAnnotate *self)
{
  (void) self;

  return FALSE;
}

gboolean
waytator_video_annotate_escape(WaytatorVideoAnnotate *self)
{
  (void) self;

  return FALSE;
}

void
waytator_video_annotate_cancel(WaytatorVideoAnnotate *self)
{
  (void) self;
}

gboolean
waytator_video_annotate_write_new(WaytatorVideoAnnotate *self)
{
  (void) self;

  return FALSE;
}

gboolean
waytator_video_annotate_write_object(WaytatorVideoAnnotate *self,
                                     guint                  id)
{
  (void) self;
  (void) id;

  return FALSE;
}

gboolean
waytator_video_annotate_get_writing(WaytatorVideoAnnotate *self,
                                    WaytatorTool          *tool,
                                    const char           **text,
                                    GdkRectangle          *area)
{
  (void) self;
  (void) tool;
  (void) text;
  (void) area;

  return FALSE;
}

void
waytator_video_annotate_set_text(WaytatorVideoAnnotate *self,
                                 const char            *text)
{
  (void) self;
  (void) text;
}

void
waytator_video_annotate_finish_writing(WaytatorVideoAnnotate *self,
                                       gboolean               keep)
{
  (void) self;
  (void) keep;
}

gboolean
waytator_video_annotate_is_busy(WaytatorVideoAnnotate *self)
{
  (void) self;

  return FALSE;
}
