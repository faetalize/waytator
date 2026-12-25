#pragma once

//puts objects on the frames of an export, on the CPU, whatever encodes them afterwards

#include <gio/gio.h>
#include <libavutil/frame.h>

#include "waytator-video-object.h"
#include "waytator-video-place.h"

G_BEGIN_DECLS

//keeps what it drew for the last frame, so a frame showing the same objects only has them put on. for one thread at a
//time, an export has one of its own
typedef struct _WaytatorVideoComposer WaytatorVideoComposer;

WaytatorVideoComposer *waytator_video_composer_new(void);
void waytator_video_composer_free(WaytatorVideoComposer *composer);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorVideoComposer, waytator_video_composer_free)

//draws objects onto a finished frame, already cropped, scaled, turned and flipped: the blurs over the picture, the
//coarsest one on top so that a weak blur never uncovers what a strong one hides, then everything else over them. objects
//is what waytator_video_state_objects_at gives, and place the result filling the frame, waytator_video_place_new_output
//from 0, 0 to the frame's size. the blur has to know the source's cells, so it goes by the place too.
//frame is written to where it is, so it has to be in memory and writable, see av_frame_make_writable: a filter can hand
//out the decoder's own picture, and drawing on that would show in every later use of it. it is nv12, yuv420p, rgba or
//rgb24, upside down in memory or not. decoded is the frame as it came out of the source, before any crop: its tags say
//which colors frame is in, and where it has none its size does, as in the preview. one in RGB says nothing about a frame
//in YUV: the filters made that BT.601 in limited range. an rgba or rgb24 frame needs none of this.
//FALSE with an error for a frame it can't draw on. with no objects the frame stays as it is
gboolean waytator_video_composer_draw(WaytatorVideoComposer    *composer,
                                      AVFrame                  *frame,
                                      const AVFrame            *decoded,
                                      const WaytatorVideoPlace *place,
                                      const GArray             *objects,
                                      GError                  **error);

G_END_DECLS
