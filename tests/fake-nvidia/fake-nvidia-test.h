#pragma once

//for a test that can run on the stand-in driver in this folder, which it does when it is given --nvidia

#include <glib.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#include "waytator-video-encoder.h"

static char *fake_nvidia_log;
static char *fake_nvidia_room;

//whether the test was given --nvidia, which is taken out of its arguments
static inline gboolean
fake_nvidia_wanted(int    *argc,
                   char ***argv)
{
  if (*argc < 2 || !g_str_equal((*argv)[1], "--nvidia"))
    return FALSE;
  (*argv)[1] = (*argv)[0];
  (*argv)++;
  (*argc)--;
  return TRUE;
}

//adds the stand-in to the gpus there are. ends the test as skipped, which is 77 to meson, with an FFmpeg that
//was built without the encoders it takes
static inline void
fake_nvidia_add(const char *folder)
{
  if (!waytator_video_encoder_exists("h264_nvenc") || !waytator_video_encoder_exists("libx264"))
    exit(77);

  fake_nvidia_log = g_build_filename(folder, "nvidia.log", NULL);
  g_setenv("WAYTATOR_FAKE_NVIDIA_LOG", fake_nvidia_log, TRUE);
  fake_nvidia_room = g_build_filename(folder, "nvidia-room", NULL);
  g_setenv("WAYTATOR_FAKE_NVIDIA_ROOM", fake_nvidia_room, TRUE);
  waytator_video_encoder_set_nvidia_driver("/dev/null");
}

//makes the stand-in the only gpu that encodes. va-api opens no more devices from here on, and ones opened
//before keep working
static inline void
fake_nvidia_start(const char *folder)
{
  static const char *const h264[] = { "h264_nvenc", NULL };
  gboolean works = FALSE;

  fake_nvidia_add(folder);
  g_setenv("LIBVA_DRIVER_NAME", "none", TRUE);
  waytator_video_encoder_probe_hardware(h264, &works);
  if (!works)
    g_error("The stand-in nvidia driver doesn't work");
  g_unlink(fake_nvidia_log);
}

//how many more pictures the stand-in has room for, as many as there are when it is below 0
static inline void
fake_nvidia_set_room(int room)
{
  g_autofree char *text = g_strdup_printf("%d\n", room);

  if (room >= 0)
    g_assert_true(g_file_set_contents(fake_nvidia_room, text, -1, NULL));
  else
    g_unlink(fake_nvidia_room);
}

//what the driver did since the last time, see fake-nvidia.c
static inline char *
fake_nvidia_take_log(void)
{
  char *log = NULL;

  g_assert_true(g_file_get_contents(fake_nvidia_log, &log, NULL, NULL));
  g_unlink(fake_nvidia_log);
  return log;
}
