#pragma once

#include <gio/gio.h>
#include <libavutil/buffer.h>
#include <libavutil/frame.h>

G_BEGIN_DECLS

//brings the compositor's buffers to NVENC without their pixels leaving the gpu. cuda can't take such a buffer
//itself, so OpenGL draws it into pictures that cuda can read. every call is made on one thread, which has no
//OpenGL context of its own
typedef struct _WaytatorRecordNvidia WaytatorRecordNvidia;

//a part of a picture in pixels
typedef struct {
  int x;
  int y;
  int width;
  int height;
} WaytatorRecordArea;

//for width by height pictures on the cuda device, both sides even, out of buffers like picture. fails when
//OpenGL can't draw on the gpu that picture is on, or when that isn't cuda's gpu
WaytatorRecordNvidia *waytator_record_nvidia_new(AVBufferRef   *device,
                                                 const AVFrame *picture,
                                                 int            width,
                                                 int            height,
                                                 GError       **error);
//draws the part from of picture, an AV_PIX_FMT_DRM_PRIME frame, over the part to of frame, an NV12 one in cuda's
//memory, with black around it. to starts at even pixels. the colours come out as bt709 in limited range
gboolean waytator_record_nvidia_draw(WaytatorRecordNvidia     *self,
                                     const AVFrame            *picture,
                                     const WaytatorRecordArea *from,
                                     AVFrame                  *frame,
                                     const WaytatorRecordArea *to,
                                     GError                  **error);
void waytator_record_nvidia_free(WaytatorRecordNvidia *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorRecordNvidia, waytator_record_nvidia_free)

G_END_DECLS
