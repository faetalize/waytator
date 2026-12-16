//ioctl and FIONREAD are left out of strict c11
#define _GNU_SOURCE

#include "waytator-record-oss.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifdef __FreeBSD__
#include <sys/filio.h>
#include <sys/soundcard.h>
#endif

#include "waytator-record-audio.h"

#define WAYTATOR_RECORD_OSS_FRAME (WAYTATOR_RECORD_AUDIO_CHANNELS * sizeof(gint32))
//the most one read takes, a second, so a device that keeps up with the reading can't hold it for good
#define WAYTATOR_RECORD_OSS_MAX_READ (WAYTATOR_RECORD_AUDIO_RATE * WAYTATOR_RECORD_OSS_FRAME)
#define WAYTATOR_RECORD_OSS_CHUNK 16384
//8 fragments of 8 KiB, about 170 ms, so a read that comes late loses nothing. virtual_oss's loop has 2 of
//3 KiB otherwise, 16 ms, which is less than the time between two reads
#define WAYTATOR_RECORD_OSS_FRAGMENTS 0x0008000d
#define WAYTATOR_RECORD_OSS_USERSPACE "Installed devices from userspace:"

struct _WaytatorRecordOss {
  int fd;
  //what was read, a frame cut off at the end of the last read at the start of it
  guint8 *bytes;
  gsize allocated;
  gsize partial;
  float *samples;
  gsize samples_allocated;
};

gboolean
waytator_record_oss_is_userspace(const char *sndstat,
                                 const char *path)
{
  g_auto(GStrv) lines = NULL;
  const char *name;
  gboolean userspace = FALSE;

  if (sndstat == NULL || path == NULL)
    return FALSE;

  name = g_str_has_prefix(path, "/dev/") ? path + strlen("/dev/") : path;
  lines = g_strsplit(sndstat, "\n", -1);
  for (guint i = 0; lines[i] != NULL; i++) {
    const char *line = lines[i];
    const char *colon;

    //the details a verbose listing adds under a device are indented
    if (line[0] == '\0' || g_ascii_isspace(line[0]))
      continue;
    //a heading, which ends the section before it
    if (g_str_has_suffix(line, ":")) {
      userspace = g_str_equal(line, WAYTATOR_RECORD_OSS_USERSPACE);
      continue;
    }
    //a device is listed as "dsp: <virtual_oss device> (play/rec)"
    colon = strstr(line, ": ");
    if (userspace && colon != NULL && (gsize) (colon - line) == strlen(name) && strncmp(line, name, colon - line) == 0)
      return TRUE;
  }
  return FALSE;
}

WaytatorRecordOssPlan
waytator_record_oss_plan(gboolean    loop_opened,
                         const char *output,
                         const char *sndstat)
{
  if (!loop_opened)
    return WAYTATOR_RECORD_OSS_PIPEWIRE;
  if (waytator_record_oss_is_userspace(sndstat, output))
    return WAYTATOR_RECORD_OSS_LOOP;
  return WAYTATOR_RECORD_OSS_BOTH;
}

WaytatorRecordOss *
waytator_record_oss_new_for_fd(int fd)
{
  WaytatorRecordOss *oss = g_new0(WaytatorRecordOss, 1);

  oss->fd = fd;
  return oss;
}

WaytatorRecordOss *
waytator_record_oss_open(const char *path,
                         GError    **error)
{
#ifdef __FreeBSD__
  int fragments = WAYTATOR_RECORD_OSS_FRAGMENTS;
  int trigger = PCM_ENABLE_INPUT;
  int format = AFMT_S32_NE;
  int channels = WAYTATOR_RECORD_AUDIO_CHANNELS;
  int rate = WAYTATOR_RECORD_AUDIO_RATE;
  int fd;

  fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    const int code = errno;

    g_set_error(error, G_IO_ERROR, g_io_error_from_errno(code), "Could not open %s: %s", path, g_strerror(code));
    return NULL;
  }

  //the fragments go first, the device fixes them once it has a format. a device that won't take them reads
  //with its own
  ioctl(fd, SNDCTL_DSP_SETFRAGMENT, &fragments);
  if (ioctl(fd, SNDCTL_DSP_SETFMT, &format) < 0 || format != AFMT_S32_NE
      || ioctl(fd, SNDCTL_DSP_CHANNELS, &channels) < 0 || channels != WAYTATOR_RECORD_AUDIO_CHANNELS
      || ioctl(fd, SNDCTL_DSP_SPEED, &rate) < 0 || rate != WAYTATOR_RECORD_AUDIO_RATE) {
    close(fd);
    g_set_error(error,
                G_IO_ERROR,
                G_IO_ERROR_NOT_SUPPORTED,
                "%s can't record 32 bit stereo at %d Hz",
                path,
                WAYTATOR_RECORD_AUDIO_RATE);
    return NULL;
  }
  //a device records from the first read on otherwise, which is a while after this. what is played until then
  //would be lost
  ioctl(fd, SNDCTL_DSP_SETTRIGGER, &trigger);

  return waytator_record_oss_new_for_fd(fd);
#else
  g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Could not open %s: there is no OSS here", path);
  return NULL;
#endif
}

gboolean
waytator_record_oss_read(WaytatorRecordOss    *oss,
                         gint64                now,
                         WaytatorRecordOssFunc func,
                         gpointer              user_data,
                         GError              **error)
{
  const gint32 *frames;
  gsize length = oss->partial;
  gsize n_frames;
  int queued = 0;

  g_return_val_if_fail(oss->fd >= 0, FALSE);

  while (length < WAYTATOR_RECORD_OSS_MAX_READ) {
    ssize_t got;

    if (length + WAYTATOR_RECORD_OSS_CHUNK > oss->allocated) {
      oss->allocated = MAX(oss->allocated * 2, length + WAYTATOR_RECORD_OSS_CHUNK);
      oss->bytes = g_realloc(oss->bytes, oss->allocated);
    }
    got = read(oss->fd, oss->bytes + length, WAYTATOR_RECORD_OSS_CHUNK);
    if (got > 0) {
      length += got;
    } else if (got < 0 && errno == EINTR) {
      continue;
    } else if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      break;
    } else {
      const int code = got < 0 ? errno : EPIPE;

      g_set_error_literal(error,
                          G_IO_ERROR,
                          g_io_error_from_errno(code),
                          got < 0 ? g_strerror(code) : "the device went away");
      return FALSE;
    }
  }

  n_frames = length / WAYTATOR_RECORD_OSS_FRAME;
  if (n_frames > 0) {
    //what is still waiting was recorded after these, and the newest of all just now
    if (ioctl(oss->fd, FIONREAD, &queued) < 0 || queued < 0)
      queued = 0;

    if (n_frames * WAYTATOR_RECORD_AUDIO_CHANNELS > oss->samples_allocated) {
      oss->samples_allocated = n_frames * WAYTATOR_RECORD_AUDIO_CHANNELS;
      oss->samples = g_renew(float, oss->samples, oss->samples_allocated);
    }
    frames = (const gint32 *) oss->bytes;
    for (gsize i = 0; i < n_frames * WAYTATOR_RECORD_AUDIO_CHANNELS; i++)
      oss->samples[i] = (float) frames[i] / 2147483648.0f;

    func(oss->samples,
         (guint) n_frames,
         now - (gint64) ((length + queued) / WAYTATOR_RECORD_OSS_FRAME) * G_USEC_PER_SEC / WAYTATOR_RECORD_AUDIO_RATE,
         user_data);
  }

  oss->partial = length % WAYTATOR_RECORD_OSS_FRAME;
  memmove(oss->bytes, oss->bytes + n_frames * WAYTATOR_RECORD_OSS_FRAME, oss->partial);
  return TRUE;
}

void
waytator_record_oss_free(WaytatorRecordOss *oss)
{
  if (oss == NULL)
    return;

  if (oss->fd >= 0)
    close(oss->fd);
  g_free(oss->bytes);
  g_free(oss->samples);
  g_free(oss);
}
