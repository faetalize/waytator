//a video file for a test to open
#pragma once

#include <glib.h>

#define TEST_VIDEO_FRAMES 100
#define TEST_VIDEO_RATE 10

//ten seconds of gray without sound, a little lighter in every frame. recorded is what the file says was pressed while it was
//recorded, or NULL. a file that is there already is replaced
void test_write_gray_video(const char *path,
                           int         width,
                           int         height,
                           const char *recorded);
