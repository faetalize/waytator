#pragma once

#include <gio/gio.h>
#include <libavutil/buffer.h>
#include <libavutil/frame.h>

G_BEGIN_DECLS

//draws the compositor's buffers into pictures for an encoder that can't take them itself, with OpenGL, which
//reads any buffer its gpu can show. NVENC's pictures stay on the gpu where cuda can read what OpenGL drew, and
//go through memory where it can't. every call is made on one thread, which has no OpenGL context of its own
typedef struct _WaytatorRecordDraw WaytatorRecordDraw;

//a part of a picture in pixels
typedef struct {
  int x;
  int y;
  int width;
  int height;
} WaytatorRecordArea;

//for width by height pictures, both sides even, out of buffers on the gpu that picture is on. cuda is the
//device the pictures are on for NVENC, and NULL for pictures in memory. fails when OpenGL can't draw there
WaytatorRecordDraw *waytator_record_draw_new(AVBufferRef   *cuda,
                                             const AVFrame *picture,
                                             int            width,
                                             int            height,
                                             GError       **error);
//draws the part from of picture, an AV_PIX_FMT_DRM_PRIME frame, over the part to of frame, with black around
//it. frame is an NV12 one on the cuda device when there is one, and an AV_PIX_FMT_YUV420P one in memory
//otherwise. to starts at even pixels. the colours come out as bt709 in limited range. fails with
//G_IO_ERROR_NOT_SUPPORTED when OpenGL can't draw a buffer like this one, and with another error when the next
//one may well work
gboolean waytator_record_draw_picture(WaytatorRecordDraw       *self,
                                      const AVFrame            *picture,
                                      const WaytatorRecordArea *from,
                                      AVFrame                  *frame,
                                      const WaytatorRecordArea *to,
                                      GError                  **error);
void waytator_record_draw_free(WaytatorRecordDraw *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorRecordDraw, waytator_record_draw_free)

G_END_DECLS
