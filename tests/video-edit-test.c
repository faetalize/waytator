#include "video-edit-test.h"

WaytatorVideoFrames *
test_video_frames_new(guint n_frames)
{
  WaytatorVideoFrames *frames = waytator_video_frames_new(n_frames);

  for (guint i = 0; i < n_frames; i++) {
    frames->pts[i] = i * WAYTATOR_VIDEO_SECOND / 10;
    frames->keyframe[i] = TRUE;
  }
  frames->duration = n_frames * WAYTATOR_VIDEO_SECOND / 10;
  frames->rate_num = 10;
  frames->rate_den = 1;
  return frames;
}

WaytatorVideoState *
test_video_state_new(int                      width,
                     int                      height,
                     const WaytatorVideoCrop *crop,
                     int                      turn)
{
  g_autoptr(WaytatorVideoFrames) frames = test_video_frames_new(2);
  g_autoptr(WaytatorVideoEdit) edit = waytator_video_edit_new(frames, width, height, FALSE);
  const WaytatorVideoSegment values = { .flip_horizontal = (turn & 4) != 0, .flip_vertical = (turn & 8) != 0 };

  if (crop != NULL)
    waytator_video_edit_set_crop(edit, crop);
  waytator_video_edit_set_rotation(edit, turn & 3);
  waytator_video_edit_set(edit, 0, frames->duration, &values,
                          WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
  return waytator_video_edit_get_state(edit);
}
