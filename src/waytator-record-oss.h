#pragma once

#include <glib.h>

G_BEGIN_DECLS

//the device of virtual_oss, FreeBSD's sound mixer, that plays back everything played to its /dev/dsp. only
//members of the audio group can read it
#define WAYTATOR_RECORD_OSS_LOOP_DEVICE "/dev/dsp.loop"

//where the system sound of a recording comes from on FreeBSD. programs that play straight to OSS, FreeBSD's
//sound system, like ncspot, never reach pipewire, and only virtual_oss's loop has them
typedef enum {
  //pipewire's default output alone, as on Linux, when there is no loop to read
  WAYTATOR_RECORD_OSS_PIPEWIRE,
  //pipewire's default output plays to a sound card, past virtual_oss, which is how FreeBSD's OSS plugins for
  //pipewire set it up. the loop then has only what was played to OSS, and the two are mixed
  WAYTATOR_RECORD_OSS_BOTH,
  //pipewire's default output plays into virtual_oss, so the loop has everything, pipewire's sound too, and is
  //taken alone. both would have pipewire's sound twice, the second time up to 100 ms late
  WAYTATOR_RECORD_OSS_LOOP,
} WaytatorRecordOssPlan;

//loop_opened is whether the loop could be opened, output the device file pipewire's default output writes to,
//NULL when it doesn't say, and sndstat what /dev/sndstat reads, NULL when it can't be read
WaytatorRecordOssPlan waytator_record_oss_plan(gboolean    loop_opened,
                                               const char *output,
                                               const char *sndstat);
//whether an OSS device file such as /dev/dsp is one a program makes, which is virtual_oss's, rather than a
//sound card's. /dev/sndstat lists those apart from the cards, under "Installed devices from userspace:"
gboolean waytator_record_oss_is_userspace(const char *sndstat,
                                          const char *path);

//reads an OSS device that records, in WAYTATOR_RECORD_AUDIO_RATE stereo, without waiting
typedef struct _WaytatorRecordOss WaytatorRecordOss;

//n_frames frames, each WAYTATOR_RECORD_AUDIO_CHANNELS floats, following on from the last call. time is when the
//first of them was recorded, in g_get_monotonic_time()'s microseconds
typedef void (*WaytatorRecordOssFunc)(const float *samples,
                                      guint        n_frames,
                                      gint64       time,
                                      gpointer     user_data);

//opens path, set to signed 32 bit stereo at the rate of the recording. fails without OSS, which Linux doesn't
//have, or when the device can't run at that rate
WaytatorRecordOss *waytator_record_oss_open(const char *path,
                                            GError    **error);
//reads a file that is already in that format and set not to block, such as a pipe. the reading is the same
WaytatorRecordOss *waytator_record_oss_new_for_fd(int fd);
//hands func everything the device has ready as of now, read in one go. a device that has gone away, such as
//virtual_oss stopping, is an error, and nothing more can be read
gboolean waytator_record_oss_read(WaytatorRecordOss    *oss,
                                  gint64                now,
                                  WaytatorRecordOssFunc func,
                                  gpointer              user_data,
                                  GError              **error);
//closes the device
void waytator_record_oss_free(WaytatorRecordOss *oss);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorRecordOss, waytator_record_oss_free)

G_END_DECLS
