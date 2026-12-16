//the capture of a recording's sound against a pipewire of the test's own, with a null output to play to and
//a microphone that hears what it plays. nothing here opens a stream on the desktop's pipewire, and the test
//skips itself without pipewire and wireplumber to run one

//kill is POSIX, which strict c11 leaves out. glibc only gives it through the _REENTRANT that -pthread sets, and
//musl ignores that
#define _GNU_SOURCE

#include <errno.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <math.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __FreeBSD__
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>
#endif

#include "waytator-record-audio.h"

#include "test-process.h"

#define RATE WAYTATOR_RECORD_AUDIO_RATE
#define CHANNELS WAYTATOR_RECORD_AUDIO_CHANNELS
#define MS(ms) ((gint64) (ms) * 1000)
//the length of the sound that is played, and how steady a level of 0.25 it is
#define PULSE_SECONDS 2
#define PULSE_LEVEL 0.25
//virtual_oss writes its loop a block at a time, 8 ms with its default setup, and a block's frames are read
//as if the newest of them had just been heard. what comes from the loop can be put up to that much early
#define OSS_BLOCK MS(8)

typedef struct {
  char *directory;
  char **environment;
  GPid pipewire;
  GPid session;
  char *pulse;
  char *pw_link;
  char *pw_cat;
} Daemon;

static GPid process_groups[2];

//what a failed check leaves running is killed with the test, whatever the way it ends
static void
kill_groups(int signal_number)
{
  for (guint i = 0; i < G_N_ELEMENTS(process_groups); i++) {
    if (process_groups[i] > 0)
      kill(-process_groups[i], SIGKILL);
  }
  signal(signal_number, SIG_DFL);
  raise(signal_number);
}

//each process leads a group of its own, so wireplumber and the bus it runs under go along with it
static void
child_setup(gpointer data)
{
  (void) data;
  setsid();
  test_die_with_parent(SIGKILL);
}

static GPid
spawn(char       **argv,
      char       **environment)
{
  g_autoptr(GError) error = NULL;
  GPid pid = 0;

  g_spawn_async(NULL,
                argv,
                environment,
                G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                child_setup,
                NULL,
                &pid,
                &error);
  g_assert_no_error(error);
  return pid;
}

static void
stop_group(GPid *pid)
{
  const gint64 deadline = g_get_monotonic_time() + 3 * G_TIME_SPAN_SECOND;
  int status;

  if (*pid <= 0)
    return;

  kill(-*pid, SIGTERM);
  while (waitpid(*pid, &status, WNOHANG) == 0 && g_get_monotonic_time() < deadline)
    g_usleep(10 * 1000);
  //anything left in the group, and the leader too if it ignored the first
  kill(-*pid, SIGKILL);
  waitpid(*pid, &status, 0);
  *pid = 0;
}

static void
remove_tree(const char *path)
{
  g_autoptr(GDir) directory = g_dir_open(path, 0, NULL);
  const char *name;

  while (directory != NULL && (name = g_dir_read_name(directory)) != NULL) {
    g_autofree char *child = g_build_filename(path, name, NULL);

    if (g_file_test(child, G_FILE_TEST_IS_DIR) && !g_file_test(child, G_FILE_TEST_IS_SYMLINK))
      remove_tree(child);
    else
      g_unlink(child);
  }
  g_rmdir(path);
}

static char *
run(char       **argv,
    char       **environment)
{
  g_autoptr(GError) error = NULL;
  char *output = NULL;

  g_spawn_sync(NULL, argv, environment, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &output, NULL, NULL, &error);
  g_assert_no_error(error);
  return output;
}

static gboolean
wait_for_file(const char *path)
{
  const gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;

  while (!g_file_test(path, G_FILE_TEST_EXISTS)) {
    if (g_get_monotonic_time() > deadline)
      return FALSE;
    g_usleep(10 * 1000);
  }
  return TRUE;
}

static void
daemon_stop(Daemon *daemon)
{
  stop_group(&daemon->session);
  stop_group(&daemon->pipewire);
  process_groups[0] = 0;
  process_groups[1] = 0;
  if (daemon->directory != NULL)
    remove_tree(daemon->directory);
  g_free(daemon->directory);
  g_free(daemon->pulse);
  g_free(daemon->pw_link);
  g_free(daemon->pw_cat);
  g_strfreev(daemon->environment);
}

//a pipewire with an output that plays to nowhere, a source that is silent, and a microphone that is the
//output's own sound looped back, plus the objects and the libraries for them a test asks for. a wireplumber
//on the same one links the recording to them, with its devices all switched off so it has no hardware to
//find. everything lives in a temporary directory, and dbus-run-session gives wireplumber a bus of its own
static gboolean
daemon_start(Daemon     *daemon,
             const char *spa_libs,
             const char *objects)
{
  g_autofree char *pipewire = g_find_program_in_path("pipewire");
  g_autofree char *wireplumber = g_find_program_in_path("wireplumber");
  g_autofree char *session = g_find_program_in_path("dbus-run-session");
  g_autofree char *config = NULL;
  g_autofree char *fragments = NULL;
  g_autofree char *fragment = NULL;
  g_autofree char *socket = NULL;
  g_autofree char *pw_metadata = g_find_program_in_path("pw-metadata");
  g_autofree char *contents = NULL;
  g_autoptr(GError) error = NULL;
  const char *format =
    "context.properties = {\n"
    "  core.daemon = true\n"
    "  core.name = waytator-test\n"
    "  support.dbus = false\n"
    "  mem.mlock-all = false\n"
    "  default.clock.rate = 48000\n"
    "  default.clock.quantum = 1024\n"
    "  log.level = 1\n"
    "}\n"
    "context.spa-libs = {\n"
    "  audio.convert.* = audioconvert/libspa-audioconvert\n"
    "  support.* = support/libspa-support\n"
    "%s"
    "}\n"
    "context.modules = [\n"
    "  { name = libpipewire-module-protocol-native }\n"
    "  { name = libpipewire-module-access }\n"
    "  { name = libpipewire-module-metadata }\n"
    "  { name = libpipewire-module-client-node }\n"
    "  { name = libpipewire-module-client-device }\n"
    "  { name = libpipewire-module-adapter }\n"
    "  { name = libpipewire-module-spa-node-factory }\n"
    "  { name = libpipewire-module-spa-device-factory }\n"
    "  { name = libpipewire-module-link-factory }\n"
    "  { name = libpipewire-module-loopback\n"
    "    args = {\n"
    "      capture.props = {\n"
    "        node.name = waytator-test-microphone-input\n"
    "        target.object = waytator-test-sink\n"
    "        stream.capture.sink = true\n"
    "        node.passive = true\n"
    "      }\n"
    "      playback.props = {\n"
    "        node.name = waytator-test-microphone\n"
    "        node.description = \"Waytator test microphone\"\n"
    "        media.class = Audio/Source\n"
    "        priority.session = 2000\n"
    "        audio.position = [ FL FR ]\n"
    "      }\n"
    "    }\n"
    "  }\n"
    "]\n"
    "context.objects = [\n"
    "  { factory = metadata\n"
    "    args = { metadata.name = default }\n"
    "  }\n"
    "  { factory = adapter\n"
    "    args = {\n"
    "      factory.name = support.null-audio-sink\n"
    "      node.name = waytator-test-sink\n"
    "      node.description = \"Waytator test output\"\n"
    "      media.class = Audio/Sink\n"
    "      object.linger = true\n"
    "      audio.position = [ FL FR ]\n"
    "      monitor.channel-volumes = true\n"
    "      node.driver = true\n"
    "      priority.driver = 20000\n"
    "    }\n"
    "  }\n"
    "  { factory = adapter\n"
    "    args = {\n"
    "      factory.name = support.null-audio-sink\n"
    "      node.name = waytator-test-silence\n"
    "      node.description = \"Waytator test silence\"\n"
    "      media.class = Audio/Source\n"
    "      object.linger = true\n"
    "      audio.position = [ FL FR ]\n"
    "    }\n"
    "  }\n"
    "%s"
    "]\n";
  const char *devices =
    "wireplumber.profiles = {\n"
    "  main = {\n"
    "    hardware.audio = disabled\n"
    "    hardware.bluetooth = disabled\n"
    "    hardware.video-capture = disabled\n"
    "  }\n"
    "}\n";
  char *pipewire_argv[] = { pipewire, "-c", NULL, NULL };
  char *session_argv[] = { session, "--", wireplumber, NULL };
  char *metadata_argv[] = { pw_metadata, "-n", (char *) "default", NULL };
  const gint64 deadline = g_get_monotonic_time() + 15 * G_TIME_SPAN_SECOND;

  daemon->pw_link = g_find_program_in_path("pw-link");
  daemon->pw_cat = g_find_program_in_path("pw-cat");
  if (pipewire == NULL || wireplumber == NULL || session == NULL || daemon->pw_link == NULL || daemon->pw_cat == NULL
      || pw_metadata == NULL)
    return FALSE;

  daemon->directory = g_dir_make_tmp("waytator-record-XXXXXX", &error);
  g_assert_no_error(error);
  g_assert_cmpint(g_chmod(daemon->directory, 0700), ==, 0);
  config = g_build_filename(daemon->directory, "pipewire.conf", NULL);
  contents = g_strdup_printf(format, spa_libs != NULL ? spa_libs : "", objects != NULL ? objects : "");
  g_assert_true(g_file_set_contents(config, contents, -1, &error));
  fragments = g_build_filename(daemon->directory, "config", "wireplumber", "wireplumber.conf.d", NULL);
  g_assert_cmpint(g_mkdir_with_parents(fragments, 0700), ==, 0);
  fragment = g_build_filename(fragments, "50-waytator-test.conf", NULL);
  g_assert_true(g_file_set_contents(fragment, devices, -1, &error));
  daemon->pulse = g_build_filename(daemon->directory, "pulse.wav", NULL);

  //the bus, the sockets and every folder wireplumber keeps things in are the test's own
  daemon->environment = g_get_environ();
  daemon->environment = g_environ_setenv(daemon->environment, "PIPEWIRE_RUNTIME_DIR", daemon->directory, TRUE);
  daemon->environment = g_environ_setenv(daemon->environment, "XDG_RUNTIME_DIR", daemon->directory, TRUE);
  daemon->environment = g_environ_setenv(daemon->environment, "PIPEWIRE_REMOTE", "waytator-test", TRUE);
  for (guint i = 0; i < 3; i++) {
    const char *names[] = { "XDG_CONFIG_HOME", "XDG_STATE_HOME", "XDG_DATA_HOME" };
    const char *folders[] = { "config", "state", "data" };
    g_autofree char *folder = g_build_filename(daemon->directory, folders[i], NULL);

    daemon->environment = g_environ_setenv(daemon->environment, names[i], folder, TRUE);
  }
  daemon->environment = g_environ_setenv(daemon->environment, "XDG_CACHE_HOME", daemon->directory, TRUE);
  daemon->environment = g_environ_unsetenv(daemon->environment, "DBUS_SESSION_BUS_ADDRESS");
  daemon->environment = g_environ_unsetenv(daemon->environment, "WAYLAND_DISPLAY");
  daemon->environment = g_environ_unsetenv(daemon->environment, "DISPLAY");
  daemon->environment = g_environ_unsetenv(daemon->environment, "PIPEWIRE_PROPS");

  pipewire_argv[2] = config;
  signal(SIGABRT, kill_groups);
  daemon->pipewire = spawn(pipewire_argv, daemon->environment);
  process_groups[0] = daemon->pipewire;
  socket = g_build_filename(daemon->directory, "waytator-test", NULL);
  if (!wait_for_file(socket))
    return FALSE;

  daemon->session = spawn(session_argv, daemon->environment);
  process_groups[1] = daemon->session;

  //the session manager has come up once it has chosen the output and microphone the recording follows
  while (g_get_monotonic_time() < deadline) {
    g_autofree char *dump = run(metadata_argv, daemon->environment);

    if (dump != NULL && strstr(dump, "default.audio.source") != NULL && strstr(dump, "default.audio.sink") != NULL)
      return TRUE;
    g_usleep(100 * 1000);
  }
  return FALSE;
}

//a steady level for a couple of seconds, which a null output carries through as it is
static void
write_pulse(const char *path)
{
  const guint n_frames = PULSE_SECONDS * RATE;
  const guint data_size = n_frames * CHANNELS * sizeof(float);
  g_autofree guint8 *bytes = g_malloc0(44 + data_size);
  const guint32 numbers[] = { 36 + data_size, 16, RATE, RATE * CHANNELS * sizeof(float), data_size };
  const guint16 format[] = { 3, CHANNELS };
  const guint16 block[] = { CHANNELS * sizeof(float), 32 };
  float *samples = (float *) (bytes + 44);

  memcpy(bytes, "RIFF", 4);
  memcpy(bytes + 4, &numbers[0], 4);
  memcpy(bytes + 8, "WAVEfmt ", 8);
  memcpy(bytes + 16, &numbers[1], 4);
  memcpy(bytes + 20, format, 4);
  memcpy(bytes + 24, &numbers[2], 4);
  memcpy(bytes + 28, &numbers[3], 4);
  memcpy(bytes + 32, block, 4);
  memcpy(bytes + 36, "data", 4);
  memcpy(bytes + 40, &numbers[4], 4);
  for (guint i = 0; i < n_frames * CHANNELS; i++)
    samples[i] = PULSE_LEVEL;
  g_assert_true(g_file_set_contents(path, (const char *) bytes, 44 + data_size, NULL));
}

typedef struct {
  GMutex mutex;
  GArray *samples;
  gint64 first_time;
  guint64 n_calls;
  gboolean contiguous;
} Capture;

static void
capture_func(const float *samples,
             guint        n_frames,
             gint64       time,
             gpointer     user_data)
{
  Capture *capture = user_data;

  g_mutex_lock(&capture->mutex);
  if (capture->n_calls == 0)
    capture->first_time = time;
  //each call follows the last without a gap, at exactly the time the frames before it add up to
  if (time != capture->first_time + (gint64) (capture->samples->len / CHANNELS) * G_USEC_PER_SEC / RATE)
    capture->contiguous = FALSE;
  g_array_append_vals(capture->samples, samples, n_frames * CHANNELS);
  capture->n_calls++;
  g_mutex_unlock(&capture->mutex);
}

static gint
compare_floats(gconstpointer a,
               gconstpointer b)
{
  const float first = *(const float *) a;
  const float second = *(const float *) b;

  return first < second ? -1 : first > second;
}

typedef struct {
  gint64 onset;
  gint64 end;
  float level;
} Pulse;

//where the played sound starts and ends in what was captured, in the times of the capture, and the level
//it holds
static gboolean
find_pulse(Capture *capture,
           Pulse   *pulse)
{
  const guint n_frames = capture->samples->len / CHANNELS;
  g_autofree float *level = NULL;
  gint64 first = -1;
  gint64 last = -1;
  guint n_level = 0;

  for (guint i = 0; i < n_frames; i++) {
    if (g_array_index(capture->samples, float, i * CHANNELS) > PULSE_LEVEL / 2) {
      if (first < 0)
        first = i;
      last = i;
    }
  }
  if (first < 0)
    return FALSE;

  level = g_new(float, last - first + 1);
  for (gint64 i = first + RATE / 4; i < last - RATE / 4; i++)
    level[n_level++] = g_array_index(capture->samples, float, i * CHANNELS);
  g_assert_cmpuint(n_level, >, 0);
  qsort(level, n_level, sizeof(float), compare_floats);
  pulse->level = level[n_level / 2];
  pulse->onset = capture->first_time + first * G_USEC_PER_SEC / RATE;
  pulse->end = capture->first_time + (last + 1) * G_USEC_PER_SEC / RATE;
  return TRUE;
}

//waits for the session manager to have linked a node of the recording to something
static void
wait_for_link(Daemon *daemon,
              const char *node)
{
  const gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
  g_autofree char *wanted = g_strdup_printf("|-> %s:input_", node);
  char *argv[] = { daemon->pw_link, "-l", NULL };

  for (;;) {
    g_autofree char *links = run(argv, daemon->environment);

    if (links != NULL && strstr(links, wanted) != NULL)
      return;
    g_assert_cmpint(g_get_monotonic_time(), <, deadline);
    g_usleep(50 * 1000);
  }
}

typedef struct {
  WaytatorRecordAudioSources sources;
  const char *microphone;
  gboolean muted;
  //the output pw-cat plays the pulse to, waytator-test-sink without one
  const char *output;
  //the pulse is played straight to OSS's /dev/dsp instead, as programs without PipeWire do
  gboolean oss;
  //the system sound is expected to come from virtual_oss's loop alone, with no stream in PipeWire to link
  gboolean loop_alone;
  //how much of the pulse's start the way it is played loses before it gets anywhere to be recorded
  gint64 lost;
  //the level the pulse is heard at, which a looped back microphone makes twice the output's own
  float level;
} Recording;

typedef struct {
  Capture capture;
  gint64 started;
  gint64 spawned;
  gint64 exited;
} Played;

#ifdef __FreeBSD__
//the pulse written to /dev/dsp, which virtual_oss mixes with everything else played to it, and which comes
//back out of /dev/dsp.loop. virtual_oss drops the last of what is queued when the device is closed, even
//after SNDCTL_DSP_SYNC, so a stretch of silence follows to carry the pulse's end out
static void
play_oss(void)
{
  const guint n_frames = PULSE_SECONDS * RATE;
  const guint n_silent = RATE / 5;
  g_autofree gint16 *samples = g_new0(gint16, (n_frames + n_silent) * CHANNELS);
  const guint8 *bytes = (const guint8 *) samples;
  gsize left = (n_frames + n_silent) * CHANNELS * sizeof(gint16);
  int format = AFMT_S16_LE;
  int channels = CHANNELS;
  int rate = RATE;
  int fd;

  for (guint i = 0; i < n_frames * CHANNELS; i++)
    samples[i] = (gint16) (PULSE_LEVEL * 32768);

  fd = open("/dev/dsp", O_WRONLY);
  g_assert_cmpint(fd, >=, 0);
  g_assert_cmpint(ioctl(fd, SNDCTL_DSP_SETFMT, &format), ==, 0);
  g_assert_cmpint(ioctl(fd, SNDCTL_DSP_CHANNELS, &channels), ==, 0);
  g_assert_cmpint(ioctl(fd, SNDCTL_DSP_SPEED, &rate), ==, 0);
  g_assert_cmpint(format, ==, AFMT_S16_LE);
  g_assert_cmpint(channels, ==, CHANNELS);
  g_assert_cmpint(rate, ==, RATE);
  while (left > 0) {
    const ssize_t written = write(fd, bytes, left);

    g_assert_cmpint(written, >, 0);
    bytes += written;
    left -= written;
  }
  ioctl(fd, SNDCTL_DSP_SYNC, 0);
  close(fd);
}
#endif

//records through a play of the pulse and frees the recording again, checking that the sound is one stretch
//from the moment of the call that keeps up with the clock, and that nothing is called once it is freed
static void
play_and_record(Daemon          *daemon,
                const Recording *recording,
                Played          *played)
{
  g_autoptr(WaytatorRecordAudio) audio = NULL;
  g_autoptr(GError) error = NULL;
  char *argv[] = { daemon->pw_cat,
                   "--playback",
                   "--target",
                   (char *) (recording->output != NULL ? recording->output : "waytator-test-sink"),
                   daemon->pulse,
                   NULL };
  const gint64 before = g_get_monotonic_time();
  gint64 after;
  gint64 stopping;
  gint64 stopped;
  guint64 n_calls;
  GPid player;
  int status;

  played->capture = (Capture) { .samples = g_array_new(FALSE, FALSE, sizeof(float)), .contiguous = TRUE };
  g_mutex_init(&played->capture.mutex);
  audio = waytator_record_audio_new(recording->sources, recording->microphone, capture_func, &played->capture, &error);
  after = g_get_monotonic_time();
  g_assert_no_error(error);
  g_assert_nonnull(audio);
  if (recording->muted)
    waytator_record_audio_set_microphone_muted(audio, TRUE);

  if ((recording->sources & WAYTATOR_RECORD_AUDIO_SYSTEM) && !recording->loop_alone)
    wait_for_link(daemon, "waytator-recording-system");
  if (recording->sources & WAYTATOR_RECORD_AUDIO_MICROPHONE)
    wait_for_link(daemon, "waytator-recording-microphone");

  played->spawned = g_get_monotonic_time();
  if (recording->oss) {
#ifdef __FreeBSD__
    play_oss();
#else
    g_assert_not_reached();
#endif
  } else {
    player = spawn(argv, daemon->environment);
    g_assert_cmpint(waitpid(player, &status, 0), ==, player);
    g_assert_true(WIFEXITED(status) && WEXITSTATUS(status) == 0);
  }
  played->exited = g_get_monotonic_time();
  g_usleep(300 * 1000);

  stopping = g_get_monotonic_time();
  waytator_record_audio_free(g_steal_pointer(&audio));
  stopped = g_get_monotonic_time();
  g_mutex_lock(&played->capture.mutex);
  n_calls = played->capture.n_calls;
  g_mutex_unlock(&played->capture.mutex);
  g_usleep(100 * 1000);
  g_mutex_lock(&played->capture.mutex);
  g_assert_cmpuint(played->capture.n_calls, ==, n_calls);
  g_mutex_unlock(&played->capture.mutex);

  //the sound starts at the moment of the call and runs without a gap, to within the latency bound of now. it can
  //go on until the free has the capture's thread stopped, but not past it
  g_assert_true(played->capture.contiguous);
  g_assert_cmpint(played->capture.first_time, >=, before);
  g_assert_cmpint(played->capture.first_time, <=, after);
  g_assert_cmpint((gint64) played->capture.samples->len / CHANNELS * G_USEC_PER_SEC / RATE,
                  >,
                  stopping - played->capture.first_time - MS(300));
  g_assert_cmpint((gint64) played->capture.samples->len / CHANNELS * G_USEC_PER_SEC / RATE,
                  <=,
                  stopped - played->capture.first_time + MS(1));
}

static void
played_clear(Played *played)
{
  g_mutex_clear(&played->capture.mutex);
  g_array_free(played->capture.samples, TRUE);
}

//what was recorded holds the pulse at the level it was played at, as long as it was played and in the time
//the player was running in
static void
record_pulse(Daemon          *daemon,
             const Recording *recording)
{
  Played played;
  Pulse pulse;

  play_and_record(daemon, recording, &played);
  g_assert_true(find_pulse(&played.capture, &pulse));
  g_test_message("level %.3f, heard from %.0f ms after the player started to %.0f ms before it exited, %.0f ms long",
                 pulse.level,
                 (pulse.onset - played.spawned) / 1000.0,
                 (played.exited - pulse.end) / 1000.0,
                 (pulse.end - pulse.onset) / 1000.0);
  g_assert_cmpfloat(fabsf(pulse.level - recording->level), <, 0.02f);
  g_assert_cmpint(pulse.end - pulse.onset, <, PULSE_SECONDS * G_USEC_PER_SEC + MS(60));
  g_assert_cmpint(pulse.end - pulse.onset, >, PULSE_SECONDS * G_USEC_PER_SEC - recording->lost - MS(60));
  g_assert_cmpint(pulse.onset, >, played.spawned - (recording->oss || recording->loop_alone ? OSS_BLOCK : 0));
  g_assert_cmpint(pulse.end, <, played.exited + MS(100));
  played_clear(&played);
}

static void
record_silence(Daemon          *daemon,
               const Recording *recording)
{
  Played played;
  Pulse pulse;

  play_and_record(daemon, recording, &played);
  g_assert_false(find_pulse(&played.capture, &pulse));
  played_clear(&played);
}

static void
test_listing(Daemon *daemon)
{
  g_autoptr(GPtrArray) microphones = NULL;
  g_autoptr(GError) error = NULL;
  const WaytatorRecordMicrophone *first;
  const WaytatorRecordMicrophone *second;
  const gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;

  (void) daemon;
  //the looped back microphone is made a moment after the rest
  for (;;) {
    g_clear_pointer(&microphones, g_ptr_array_unref);
    microphones = waytator_record_audio_list_microphones(&error);
    g_assert_no_error(error);
    g_assert_nonnull(microphones);
    if (microphones->len >= 2 || g_get_monotonic_time() > deadline)
      break;
    g_usleep(50 * 1000);
  }

  //the output is not one, and they come in the order of what they are called
  g_assert_cmpuint(microphones->len, ==, 2);
  first = g_ptr_array_index(microphones, 0);
  second = g_ptr_array_index(microphones, 1);
  g_assert_cmpstr(first->name, ==, "waytator-test-microphone");
  g_assert_cmpstr(first->description, ==, "Waytator test microphone");
  g_assert_cmpstr(second->name, ==, "waytator-test-silence");
  g_assert_cmpstr(second->description, ==, "Waytator test silence");
}

static void
test_unreachable(void)
{
  g_autofree char *missing = g_dir_make_tmp("waytator-no-pipewire-XXXXXX", NULL);
  g_autoptr(WaytatorRecordAudio) audio = NULL;
  g_autoptr(GPtrArray) microphones = NULL;
  g_autoptr(GError) error = NULL;

  g_unsetenv("PIPEWIRE_REMOTE");
  g_setenv("PIPEWIRE_RUNTIME_DIR", missing, TRUE);
  g_setenv("XDG_RUNTIME_DIR", missing, TRUE);

  audio = waytator_record_audio_new(WAYTATOR_RECORD_AUDIO_SYSTEM, NULL, capture_func, NULL, &error);
  g_assert_null(audio);
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED);
  g_assert_true(g_str_has_prefix(error->message, "Could not reach PipeWire: "));
  g_clear_error(&error);

  microphones = waytator_record_audio_list_microphones(&error);
  g_assert_null(microphones);
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED);
  g_assert_true(g_str_has_prefix(error->message, "Could not reach PipeWire: "));
  g_clear_error(&error);

  g_assert_null(waytator_record_audio_default_output_device(&error));
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED);
  g_assert_true(g_str_has_prefix(error->message, "Could not reach PipeWire: "));
  g_rmdir(missing);
}

//from here on the test can only reach the one it started
static void
daemon_use(Daemon *daemon)
{
  g_setenv("PIPEWIRE_RUNTIME_DIR", daemon->directory, TRUE);
  g_setenv("XDG_RUNTIME_DIR", daemon->directory, TRUE);
  g_setenv("PIPEWIRE_REMOTE", "waytator-test", TRUE);
  write_pulse(daemon->pulse);
}

//has the session manager make an output the default and waits until it has
static void
set_default_output(Daemon     *daemon,
                   const char *name)
{
  g_autofree char *pw_metadata = g_find_program_in_path("pw-metadata");
  g_autofree char *value = g_strdup_printf("{ \"name\": \"%s\" }", name);
  g_autofree char *wanted = g_strdup_printf("\"name\":\"%s\"", name);
  char *set_argv[] = { pw_metadata, "-n", (char *) "default", (char *) "0", (char *) "default.configured.audio.sink",
                       value, (char *) "Spa:String:JSON", NULL };
  char *dump_argv[] = { pw_metadata, "-n", (char *) "default", NULL };
  const gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

  g_free(run(set_argv, daemon->environment));
  for (;;) {
    g_autofree char *dump = run(dump_argv, daemon->environment);
    g_auto(GStrv) lines = g_strsplit(dump != NULL ? dump : "", "\n", -1);

    for (guint i = 0; lines[i] != NULL; i++) {
      if (strstr(lines[i], "'default.audio.sink'") != NULL && strstr(lines[i], wanted) != NULL)
        return;
    }
    g_assert_cmpint(g_get_monotonic_time(), <, deadline);
    g_usleep(50 * 1000);
  }
}

//waits for a node to have its ports, FALSE when it doesn't come
static gboolean
wait_for_node(Daemon     *daemon,
              const char *node)
{
  const gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
  g_autofree char *wanted = g_strdup_printf("%s:", node);
  char *argv[] = { daemon->pw_link, "-o", NULL };

  while (g_get_monotonic_time() < deadline) {
    g_autofree char *ports = run(argv, daemon->environment);

    if (ports != NULL && strstr(ports, wanted) != NULL)
      return TRUE;
    g_usleep(50 * 1000);
  }
  return FALSE;
}

//which device file pipewire's default output plays to. an output that says, as FreeBSD's OSS plugins have theirs
//say, is stood in for by a null output saying the same, and the one that doesn't by the test's own
static void
test_default_output(void)
{
  const char *objects =
    "  { factory = adapter\n"
    "    args = {\n"
    "      factory.name = support.null-audio-sink\n"
    "      node.name = waytator-test-card\n"
    "      media.class = Audio/Sink\n"
    "      object.linger = true\n"
    "      audio.position = [ FL FR ]\n"
    "      api.freebsd-oss.dsp-path = /dev/dsp3\n"
    "    }\n"
    "  }\n";
  Daemon daemon = { 0 };
  g_autoptr(GError) error = NULL;
  g_autofree char *device = NULL;

  if (!daemon_start(&daemon, NULL, objects)) {
    daemon_stop(&daemon);
    g_test_skip("Couldn't start a pipewire and wireplumber of the test's own");
    return;
  }
  daemon_use(&daemon);
  g_assert_true(wait_for_node(&daemon, "waytator-test-card"));

  set_default_output(&daemon, "waytator-test-card");
  device = waytator_record_audio_default_output_device(&error);
  g_assert_no_error(error);
  g_assert_cmpstr(device, ==, "/dev/dsp3");
  g_clear_pointer(&device, g_free);

  set_default_output(&daemon, "waytator-test-sink");
  device = waytator_record_audio_default_output_device(&error);
  g_assert_no_error(error);
  g_assert_null(device);

  daemon_stop(&daemon);
}

#ifdef __FreeBSD__
//an output of the test's pipewire that plays to virtual_oss's /dev/dsp through the FreeBSD OSS plugin, as one a
//user adds to have everything go through virtual_oss. without the plugin installed it isn't made
#define OSS_PLUGIN_LIBS "  freebsd-oss.* = libspa_freebsd_oss\n"
#define OSS_PLUGIN_OUTPUT \
  "  { factory = adapter\n" \
  "    args = {\n" \
  "      factory.name = freebsd-oss.sink\n" \
  "      api.freebsd-oss.dsp-path = /dev/dsp\n" \
  "      node.name = waytator-test-oss\n" \
  "      node.description = \"Waytator test OSS output\"\n" \
  "    }\n" \
  "    flags = [ nofail ]\n" \
  "  }\n"

//what is played to virtual_oss comes back out of /dev/dsp.loop, which only the audio group can read
static gboolean
oss_loop_readable(void)
{
  const int fd = open("/dev/dsp.loop", O_RDONLY | O_NONBLOCK);

  if (fd < 0)
    return FALSE;
  close(fd);
  return TRUE;
}

static gboolean
oss_daemon_start(Daemon *daemon)
{
  if (!oss_loop_readable()) {
    g_test_skip("virtual_oss's /dev/dsp.loop isn't there, or this user can't read it");
    return FALSE;
  }
  if (!daemon_start(daemon, OSS_PLUGIN_LIBS, OSS_PLUGIN_OUTPUT)) {
    daemon_stop(daemon);
    g_test_skip("Couldn't start a pipewire and wireplumber of the test's own");
    return FALSE;
  }
  daemon_use(daemon);
  return TRUE;
}
#endif

//with pipewire's default output playing to the sound card, as it does on FreeBSD out of the box, what
//programs play straight to OSS never reaches pipewire. the system sound has it as well as pipewire's own
static void
test_oss_beside_pipewire(void)
{
#ifdef __FreeBSD__
  Daemon daemon = { 0 };

  if (!oss_daemon_start(&daemon))
    return;

  //the null output stands in for the sound card, as neither carries what goes to /dev/dsp
  set_default_output(&daemon, "waytator-test-sink");
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_SYSTEM, .oss = TRUE, .level = 0.25f });
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_SYSTEM, .level = 0.25f });
  //the microphone alone doesn't take the system sound in from anywhere
  record_silence(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_MICROPHONE,
                                         .microphone = "waytator-test-silence",
                                         .oss = TRUE });

  daemon_stop(&daemon);
#else
  g_test_skip("Only FreeBSD has OSS's virtual_oss");
#endif
}

//with pipewire's default output playing into virtual_oss, /dev/dsp.loop has pipewire's sound too. the
//system sound has everything once, not pipewire's twice
static void
test_oss_through_virtual_oss(void)
{
#ifdef __FreeBSD__
  Daemon daemon = { 0 };

  if (!oss_daemon_start(&daemon))
    return;
  if (!wait_for_node(&daemon, "waytator-test-oss")) {
    daemon_stop(&daemon);
    g_test_skip("The FreeBSD OSS plugin for PipeWire isn't installed");
    return;
  }

  set_default_output(&daemon, "waytator-test-oss");
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_SYSTEM,
                                       .oss = TRUE,
                                       .loop_alone = TRUE,
                                       .level = 0.25f });
  //the plugin drops about the first 100 ms of what it starts playing into virtual_oss, as a reader of the loop of
  //its own sees too, with pipewire-spa-oss-ng 0.9.12 on FreeBSD 15.2
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_SYSTEM,
                                       .output = "waytator-test-oss",
                                       .loop_alone = TRUE,
                                       .lost = MS(150),
                                       .level = 0.25f });

  daemon_stop(&daemon);
#else
  g_test_skip("Only FreeBSD has OSS's virtual_oss");
#endif
}

static void
test_capture(void)
{
  Daemon daemon = { 0 };

  test_unreachable();

  if (!daemon_start(&daemon, NULL, NULL)) {
    daemon_stop(&daemon);
    g_test_skip("Couldn't start a pipewire and wireplumber of the test's own");
    return;
  }
  daemon_use(&daemon);

  test_listing(&daemon);

  //the system sound alone, all of it
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_SYSTEM, .level = 0.25f });
  //the named microphone, which here hears the output
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_MICROPHONE,
                                       .microphone = "waytator-test-microphone",
                                       .level = 0.25f });
  //one that isn't there any more falls back to the default, which is the same microphone
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_MICROPHONE,
                                       .microphone = "waytator-test-gone",
                                       .level = 0.25f });
  //both at once, the two sounds added
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_SYSTEM | WAYTATOR_RECORD_AUDIO_MICROPHONE,
                                       .level = 0.5f });
  //and with the microphone muted, only the system sound
  record_pulse(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_SYSTEM | WAYTATOR_RECORD_AUDIO_MICROPHONE,
                                       .muted = TRUE,
                                       .level = 0.25f });
  //a microphone picked by name is the one that is used, not the default
  record_silence(&daemon, &(Recording) { .sources = WAYTATOR_RECORD_AUDIO_MICROPHONE,
                                         .microphone = "waytator-test-silence" });

  daemon_stop(&daemon);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/record-audio/capture", test_capture);
  g_test_add_func("/record-audio/default-output", test_default_output);
  g_test_add_func("/record-audio/oss-beside-pipewire", test_oss_beside_pipewire);
  g_test_add_func("/record-audio/oss-through-virtual-oss", test_oss_through_virtual_oss);
  return g_test_run();
}
