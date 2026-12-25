#pragma once

//the blurs of a video in the preview, on the GPU. main thread only, inside a widget's snapshot

#include <gtk/gtk.h>

#include "waytator-video-object.h"

G_BEGIN_DECLS

//the cells of one size in the part of a picture that has blurs of it
typedef struct {
  //which ones, counted across and down the picture
  cairo_rectangle_int_t area;
  //that part of the picture at a size that averages down to them, or the whole frame itself where its size will do
  GdkTexture *picture;
  //a pixel for each, only made where something needs it
  GdkTexture *texture;
} WaytatorVideoBlurCells;

//what was made for the frame shown last, so drawing it again renders nothing. starts out all zero
typedef struct {
  //held, so another frame can't come to lie at its address and be taken for it
  GdkTexture *frame;
  //by blur level
  WaytatorVideoBlurCells levels[8];
} WaytatorVideoBlurCache;

//lets go of the frame and its cells. call it when the video closes or the renderer goes
void waytator_video_blur_cache_clear(WaytatorVideoBlurCache *cache);

//covers the boxes of the blurs among objects and passes over the rest, so it takes what waytator_video_state_objects_at
//gives. call it for every frame, also with no blur among objects: it lets go of the frame before. the snapshot has to be in pixels of the upright source picture, with the frame already drawn over all of its
//width and height. frame is that same texture as it was decoded, of any size, and orientation the quarter turns
//clockwise it needs to be upright. renderer is the window's, realized. a box is always covered whole, up to the edges of
//the picture
void waytator_video_blur_snapshot(GtkSnapshot            *snapshot,
                                  GskRenderer            *renderer,
                                  WaytatorVideoBlurCache *cache,
                                  GdkTexture             *frame,
                                  int                     width,
                                  int                     height,
                                  int                     orientation,
                                  const GArray           *objects);
//gets the GPU ready for Pixelate, whose first picture takes longer than a frame has. for an idle once Blur is picked
void waytator_video_blur_warm_up(GskRenderer *renderer);

G_END_DECLS
