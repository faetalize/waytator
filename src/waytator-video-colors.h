#pragma once

//what is taken to be so of a video that doesn't say what colors it is in. the preview, the thumbnails and what is drawn on
//an export have to guess the same, or an annotation comes out in another color in the file than it was seen in

#include <glib.h>
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>

//bt.709 in hd and bt.601 in sd
static inline gboolean
waytator_video_frame_is_hd(const AVFrame *frame)
{
  return frame->width >= 1280 || frame->height > 576;
}

static inline gboolean
waytator_video_frame_is_full_range(const AVFrame *frame)
{
  switch (frame->format) {
  case AV_PIX_FMT_YUVJ420P:
  case AV_PIX_FMT_YUVJ422P:
  case AV_PIX_FMT_YUVJ444P:
    return TRUE;
  default:
    return frame->color_range == AVCOL_RANGE_JPEG;
  }
}
