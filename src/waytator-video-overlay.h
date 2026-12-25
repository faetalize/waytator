#pragma once

//turns objects into pictures to put over a video, for the preview and the export alike, so both show the same

#include <cairo.h>

#include "waytator-video-object.h"
#include "waytator-video-place.h"

G_BEGIN_DECLS

//one object drawn for one place, as big as its ink inside the picture. nothing in it changes once it is made, so any
//thread can hold one and read its pixels, for as long as a texture made of them lasts
typedef struct {
  //cairo's ARGB32, the color already multiplied by the alpha, in pixels of the target
  cairo_surface_t *surface;
  //where its top left pixel goes on the target. on a view, whose place was turned into pixels, that is counted from
  //where its surface starts
  int x;
  int y;
  //what the stroke was drawn with, see waytator_video_place_get_stroke_matrix
  cairo_matrix_t matrix;
  //the edge of the picture cut some of the ink off, so once the object moves it has to be drawn afresh
  gboolean clipped;
} WaytatorVideoLayer;

WaytatorVideoLayer *waytator_video_layer_ref(WaytatorVideoLayer *layer);
//takes NULL too
void waytator_video_layer_unref(WaytatorVideoLayer *layer);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorVideoLayer, waytator_video_layer_unref)

//draws a stroke that is in no edit yet, like one being dragged out or a text being typed. NULL when there is nothing to
//see of it: no ink, all of it outside the picture, or a blur, which isn't drawn. place has to be in whole pixels of
//what the layer is shown on, see waytator_video_place_to_pixels, or it comes out soft
WaytatorVideoLayer *waytator_video_layer_new(const WaytatorStroke     *stroke,
                                             const WaytatorVideoPlace *place);
//part of a pen or highlighter stroke, solid, for while it is being drawn. the parts go over the video together at
//waytator_stroke_get_opacity, see waytator_stroke_render_part
WaytatorVideoLayer *waytator_video_layer_new_part(const WaytatorStroke     *stroke,
                                                  guint                     first,
                                                  guint                     n_points,
                                                  const WaytatorVideoPlace *place);
//what takes the pixels of a layer, counted from its own top left one, to where they belong now, for showing it until it
//is drawn afresh. drawn is the stroke the layer was made from and stroke the object's as it is now: when that was only
//moved the layer moves with it, any other change shows once it is drawn afresh
cairo_matrix_t waytator_video_layer_get_matrix(const WaytatorVideoLayer *layer,
                                               const WaytatorStroke     *drawn,
                                               const WaytatorStroke     *stroke,
                                               const WaytatorVideoPlace *place);

//the layers of the objects drawn last, so showing one again costs nothing. any thread can use one of these, but only
//one at a time: the preview's worker and an export each have their own
typedef struct _WaytatorVideoOverlay WaytatorVideoOverlay;

//what a cache takes up at most, in bytes of pixels. the layers used longest ago go first
#define WAYTATOR_VIDEO_OVERLAY_BUDGET ((gsize) 128 * 1024 * 1024)

WaytatorVideoOverlay *waytator_video_overlay_new(gsize budget);
void waytator_video_overlay_free(WaytatorVideoOverlay *overlay);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorVideoOverlay, waytator_video_overlay_free)

//the layer of an object on a place, drawn when it isn't there yet. *layer is a reference of the caller's own, which
//outlives the cache, or NULL when there is nothing to see, as for waytator_video_layer_new. FALSE with an error when
//there is something but it couldn't be drawn, which a file has to be told from: it would be saved without it
gboolean waytator_video_overlay_draw(WaytatorVideoOverlay     *overlay,
                                     WaytatorVideoObject      *object,
                                     const WaytatorVideoPlace *place,
                                     WaytatorVideoLayer      **layer,
                                     GError                  **error);
//the same for the preview, where one that couldn't be drawn is only missing until the next time. it is NULL then too,
//with a warning
WaytatorVideoLayer *waytator_video_overlay_get(WaytatorVideoOverlay     *overlay,
                                               WaytatorVideoObject      *object,
                                               const WaytatorVideoPlace *place);

G_END_DECLS
