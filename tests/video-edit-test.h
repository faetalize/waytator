//videos made up for the tests of an edit and of what goes by one, with nothing of GTK
#pragma once

#include "waytator-video-edit.h"

//ten frames a second, every one of them a keyframe
WaytatorVideoFrames *test_video_frames_new(guint n_frames);
//an edit of two frames, cropped unless that is NULL and turned: by the quarter turns in the low two bits of turn, then
//mirrored across by the next one and down by the one after
WaytatorVideoState *test_video_state_new(int                      width,
                                         int                      height,
                                         const WaytatorVideoCrop *crop,
                                         int                      turn);
