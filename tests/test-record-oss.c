//where a recording's system sound comes from on FreeBSD, and the reading of an OSS device, with a pipe standing in
//for it. the pipe assumes what FreeBSD 15's virtual_oss was seen to do: its loop gives signed 32 bit stereo in
//the machine's byte order, says EAGAIN when there is nothing to read and answers FIONREAD

//pipe2 and O_NONBLOCK's friends are POSIX, which strict c11 leaves out
#define _GNU_SOURCE

#include <fcntl.h>
#include <gio/gio.h>
#include <string.h>
#include <unistd.h>

#include "waytator-record-audio.h"
#include "waytator-record-oss.h"

#define RATE WAYTATOR_RECORD_AUDIO_RATE
#define CHANNELS WAYTATOR_RECORD_AUDIO_CHANNELS
#define FRAME (CHANNELS * sizeof(gint32))

//what /dev/sndstat reads on FreeBSD 15.2 with virtual_oss's default setup running, as it lists devices
//normally and with hw.snd.verbose=2
static const char *const sndstat =
  "Installed devices:\n"
  "pcm0: <Generic (0x1af40022) (Analog)> (play/rec) default\n"
  "Installed devices from userspace:\n"
  "dsp: <virtual_oss device> (play/rec)\n"
  "dsp.loop: <virtual_oss device> (play/rec)\n";
static const char *const sndstat_verbose =
  "FreeBSD Audio Driver\n"
  "Installed devices:\n"
  "pcm0: <Generic (0x1af40022) (Analog)> on hdaa0 (1p:1v/1r:1v) default\n"
  "\tsnddev flags=0x3038<BUSY,MPSAFE,REGISTERED,PVCHANS,RVCHANS>\n"
  "\t[dsp0.play.0]: spd 48000, fmt 0x00200010, flags 0x00002108, 0x00000004\n"
  "\t\tinterrupts 132302, underruns 0, feed 132273, ready 0 \n"
  "\tdsp0.play.0[dsp0.virtual_play.0]: spd 48000, fmt 0x00210000/0x00200010, flags 0x1000110c, 0x00000023, pid 975 (virtual_oss)\n"
  "\t\t{userland} -> feeder_root(0x00210000) -> feeder_format(0x00210000 -> 0x00200010) -> {dsp0.play.0}\n"
  "Installed devices from userspace:\n"
  "dsp: <virtual_oss device> (play/rec)\n"
  "dsp.loop: <virtual_oss device> (play/rec)\n";
//and without virtual_oss
static const char *const sndstat_cards =
  "Installed devices:\n"
  "pcm0: <Generic (0x1af40022) (Analog)> (play/rec) default\n"
  "No devices installed from userspace.\n";

static void
test_userspace(void)
{
  const char *const listings[] = { sndstat, sndstat_verbose };

  for (guint i = 0; i < G_N_ELEMENTS(listings); i++) {
    g_assert_true(waytator_record_oss_is_userspace(listings[i], "/dev/dsp"));
    g_assert_true(waytator_record_oss_is_userspace(listings[i], "/dev/dsp.loop"));
    g_assert_true(waytator_record_oss_is_userspace(listings[i], "dsp"));
    //the sound card's own, and names that only start or end the same
    g_assert_false(waytator_record_oss_is_userspace(listings[i], "/dev/dsp0"));
    g_assert_false(waytator_record_oss_is_userspace(listings[i], "/dev/ds"));
    g_assert_false(waytator_record_oss_is_userspace(listings[i], "/dev/pcm0"));
    g_assert_false(waytator_record_oss_is_userspace(listings[i], "/dev/loop"));
    g_assert_false(waytator_record_oss_is_userspace(listings[i], NULL));
  }
  //without virtual_oss, /dev/dsp is the default card's
  g_assert_false(waytator_record_oss_is_userspace(sndstat_cards, "/dev/dsp"));
  g_assert_false(waytator_record_oss_is_userspace(NULL, "/dev/dsp"));
}

static void
test_plan(void)
{
  //no loop to read, whatever pipewire plays to
  g_assert_cmpint(waytator_record_oss_plan(FALSE, "/dev/dsp", sndstat), ==, WAYTATOR_RECORD_OSS_PIPEWIRE);
  g_assert_cmpint(waytator_record_oss_plan(FALSE, NULL, NULL), ==, WAYTATOR_RECORD_OSS_PIPEWIRE);
  //pipewire plays to the card, as FreeBSD's OSS plugins set it up
  g_assert_cmpint(waytator_record_oss_plan(TRUE, "/dev/dsp0", sndstat), ==, WAYTATOR_RECORD_OSS_BOTH);
  //pipewire's output doesn't say, or isn't an OSS one at all
  g_assert_cmpint(waytator_record_oss_plan(TRUE, NULL, sndstat), ==, WAYTATOR_RECORD_OSS_BOTH);
  //pipewire plays into virtual_oss
  g_assert_cmpint(waytator_record_oss_plan(TRUE, "/dev/dsp", sndstat), ==, WAYTATOR_RECORD_OSS_LOOP);
  g_assert_cmpint(waytator_record_oss_plan(TRUE, "/dev/dsp", sndstat_verbose), ==, WAYTATOR_RECORD_OSS_LOOP);
  //a listing that can't be read or has no virtual_oss can't show that it does
  g_assert_cmpint(waytator_record_oss_plan(TRUE, "/dev/dsp", NULL), ==, WAYTATOR_RECORD_OSS_BOTH);
  g_assert_cmpint(waytator_record_oss_plan(TRUE, "/dev/dsp", sndstat_cards), ==, WAYTATOR_RECORD_OSS_BOTH);
}

typedef struct {
  GArray *samples;
  GArray *times;
  GArray *counts;
} Read;

static void
read_func(const float *samples,
          guint        n_frames,
          gint64       time,
          gpointer     user_data)
{
  Read *read = user_data;

  g_array_append_vals(read->samples, samples, n_frames * CHANNELS);
  g_array_append_val(read->times, time);
  g_array_append_val(read->counts, n_frames);
}

static void
read_clear(Read *read)
{
  g_array_set_size(read->samples, 0);
  g_array_set_size(read->times, 0);
  g_array_set_size(read->counts, 0);
}

static void
write_all(int         fd,
          const void *bytes,
          gsize       length)
{
  g_assert_cmpint(write(fd, bytes, length), ==, (gssize) length);
}

static void
assert_samples(Read        *read,
               const float *expected,
               guint        n_expected)
{
  g_assert_cmpuint(read->samples->len, ==, n_expected);
  for (guint i = 0; i < n_expected; i++)
    g_assert_cmpfloat(g_array_index(read->samples, float, i), ==, expected[i]);
}

static void
test_read(void)
{
  //five frames: the loudest and quietest a sample can be, and a few in between
  const gint32 frames[] = { G_MININT32, G_MAXINT32, 0, 1 << 29, -(1 << 30), 1, 1 << 28, -(1 << 28),
                            1 << 30, -(1 << 29) };
  const float expected[] = { -1.0f, 1.0f, 0.0f, 0.25f, -0.5f, 1.0f / 2147483648.0f, 0.125f, -0.125f, 0.5f, -0.25f };
  const guint8 *bytes = (const guint8 *) frames;
  g_autoptr(WaytatorRecordOss) oss = NULL;
  g_autoptr(GError) error = NULL;
  g_autofree gint32 *many = NULL;
  Read read = {
    .samples = g_array_new(FALSE, FALSE, sizeof(float)),
    .times = g_array_new(FALSE, FALSE, sizeof(gint64)),
    .counts = g_array_new(FALSE, FALSE, sizeof(guint)),
  };
  int ends[2];

  g_assert_cmpint(pipe(ends), ==, 0);
  g_assert_cmpint(fcntl(ends[0], F_SETFL, O_NONBLOCK), ==, 0);
  oss = waytator_record_oss_new_for_fd(ends[0]);

  //nothing there yet is nothing to hand on, not an error
  g_assert_true(waytator_record_oss_read(oss, 1000000, read_func, &read, &error));
  g_assert_no_error(error);
  g_assert_cmpuint(read.counts->len, ==, 0);

  //two frames and part of the third, which waits for the rest of it. the frames were recorded just before now
  write_all(ends[1], bytes, 2 * FRAME + 5);
  g_assert_true(waytator_record_oss_read(oss, 1000000, read_func, &read, &error));
  g_assert_no_error(error);
  g_assert_cmpuint(read.counts->len, ==, 1);
  g_assert_cmpuint(g_array_index(read.counts, guint, 0), ==, 2);
  g_assert_cmpint(g_array_index(read.times, gint64, 0), ==, 1000000 - 2 * G_USEC_PER_SEC / RATE);

  //the rest of the third and the two after it. every value comes out, in order
  write_all(ends[1], bytes + 2 * FRAME + 5, 3 * FRAME - 5);
  g_assert_true(waytator_record_oss_read(oss, 2000000, read_func, &read, &error));
  g_assert_no_error(error);
  g_assert_cmpuint(read.counts->len, ==, 2);
  g_assert_cmpuint(g_array_index(read.counts, guint, 1), ==, 3);
  assert_samples(&read, expected, G_N_ELEMENTS(expected));
  read_clear(&read);

  //a byte at a time comes out the same
  for (gsize i = 0; i < sizeof frames; i++) {
    write_all(ends[1], bytes + i, 1);
    g_assert_true(waytator_record_oss_read(oss, 3000000, read_func, &read, &error));
    g_assert_no_error(error);
  }
  g_assert_cmpuint(read.counts->len, ==, 5);
  assert_samples(&read, expected, G_N_ELEMENTS(expected));

  //what piled up between two reads comes in one go, its first frame as long before now as it all lasts. 10 ms
  //of it, as a pipe on FreeBSD holds 16 KiB
  read_clear(&read);
  many = g_new0(gint32, RATE / 100 * CHANNELS);
  write_all(ends[1], many, RATE / 100 * FRAME);
  g_assert_true(waytator_record_oss_read(oss, 5000000, read_func, &read, &error));
  g_assert_cmpuint(read.counts->len, ==, 1);
  g_assert_cmpuint(g_array_index(read.counts, guint, 0), ==, RATE / 100);
  g_assert_cmpint(g_array_index(read.times, gint64, 0), ==, 5000000 - G_USEC_PER_SEC / 100);

  //a device that went away is an error
  close(ends[1]);
  read_clear(&read);
  g_assert_false(waytator_record_oss_read(oss, 6000000, read_func, &read, &error));
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_BROKEN_PIPE);
  g_assert_cmpuint(read.counts->len, ==, 0);

  g_array_unref(read.samples);
  g_array_unref(read.times);
  g_array_unref(read.counts);
}

static void
test_open(void)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorRecordOss) oss = waytator_record_oss_open("/nonexistent/dsp.loop", &error);

  g_assert_null(oss);
#ifdef __FreeBSD__
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
#else
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
#endif
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/record-oss/userspace", test_userspace);
  g_test_add_func("/record-oss/plan", test_plan);
  g_test_add_func("/record-oss/read", test_read);
  g_test_add_func("/record-oss/open", test_open);
  return g_test_run();
}
