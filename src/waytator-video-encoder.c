#include "waytator-video-encoder.h"

#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
#include <libavutil/opt.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

AVBufferRef *
waytator_video_encoder_open_device(void)
{
  AVDictionary *options = NULL;
  AVBufferRef *device = NULL;

  //straight to the render nodes, never through an x server
  av_dict_set(&options, "connection_type", "drm", 0);
  for (int node = 128; node < 136 && device == NULL; node++) {
    char path[32];

    g_snprintf(path, sizeof path, "/dev/dri/renderD%d", node);
    if (g_file_test(path, G_FILE_TEST_EXISTS))
      av_hwdevice_ctx_create(&device, AV_HWDEVICE_TYPE_VAAPI, path, options, 0);
  }
  av_dict_free(&options);

  return device;
}

static const char *waytator_video_encoder_nvidia_driver = "/proc/driver/nvidia/version";

void
waytator_video_encoder_set_nvidia_driver(const char *path)
{
  waytator_video_encoder_nvidia_driver = path;
}

//the nvidia gpu's video device, NULL when there is none. looking for the driver first keeps ffmpeg from
//writing errors about its missing library to the terminal everywhere else
static AVBufferRef *
waytator_video_encoder_open_nvidia(void)
{
  AVBufferRef *device = NULL;

  if (g_file_test(waytator_video_encoder_nvidia_driver, G_FILE_TEST_EXISTS))
    av_hwdevice_ctx_create(&device, AV_HWDEVICE_TYPE_CUDA, NULL, NULL, 0);
  return device;
}

enum AVPixelFormat
waytator_video_encoder_device_format(AVBufferRef *device)
{
  if (device == NULL)
    return AV_PIX_FMT_NONE;

  switch (((AVHWDeviceContext *) device->data)->type) {
  case AV_HWDEVICE_TYPE_VAAPI:
    return AV_PIX_FMT_VAAPI;
  case AV_HWDEVICE_TYPE_CUDA:
    return AV_PIX_FMT_CUDA;
  default:
    return AV_PIX_FMT_NONE;
  }
}

static gboolean
waytator_video_encoder_is_nvenc(const char *name)
{
  return g_str_has_suffix(name, "_nvenc");
}

//the devices encoders on the gpu are tried on, each opened when the first encoder for it comes up
typedef struct {
  AVBufferRef *vaapi;
  AVBufferRef *nvidia;
  gboolean vaapi_opened;
  gboolean nvidia_opened;
} WaytatorVideoEncoderDevices;

//the device the encoder called name runs on, which stays devices' own. NULL when it isn't here
static AVBufferRef *
waytator_video_encoder_devices_get(WaytatorVideoEncoderDevices *devices,
                                   const char                  *name)
{
  if (waytator_video_encoder_is_nvenc(name)) {
    if (!devices->nvidia_opened)
      devices->nvidia = waytator_video_encoder_open_nvidia();
    devices->nvidia_opened = TRUE;
    return devices->nvidia;
  }

  if (!devices->vaapi_opened)
    devices->vaapi = waytator_video_encoder_open_device();
  devices->vaapi_opened = TRUE;
  return devices->vaapi;
}

static void
waytator_video_encoder_devices_clear(WaytatorVideoEncoderDevices *devices)
{
  av_buffer_unref(&devices->vaapi);
  av_buffer_unref(&devices->nvidia);
}

AVBufferRef *
waytator_video_encoder_new_frames(AVBufferRef       *device,
                                  enum AVPixelFormat sw_format,
                                  int                width,
                                  int                height,
                                  int                pool_size)
{
  AVBufferRef *frames = av_hwframe_ctx_alloc(device);
  AVHWFramesContext *frames_context;

  if (frames == NULL)
    return NULL;

  frames_context = (AVHWFramesContext *) frames->data;
  frames_context->format = waytator_video_encoder_device_format(device);
  frames_context->sw_format = sw_format;
  frames_context->width = width;
  frames_context->height = height;
  frames_context->initial_pool_size = pool_size;
  if (av_hwframe_ctx_init(frames) < 0)
    av_buffer_unref(&frames);

  return frames;
}

//whether what follows a Mesa version marks a build from before that release: a release candidate like
//-rc3, rc3 or _rc3, Debian and Ubuntu's ~rc3 or ~git snapshot, or a -devel build of a branch. any other
//suffix is a distribution's own build of the release itself, like -arch1.3, so "rc" counts only right
//after the separator and before a digit
static gboolean
waytator_video_encoder_mesa_prerelease(const char *suffix)
{
  if (*suffix == '~')
    return TRUE;
  if (*suffix == '-' || *suffix == '_' || *suffix == '.')
    suffix++;
  return (g_str_has_prefix(suffix, "rc") && g_ascii_isdigit(suffix[2])) || g_str_has_prefix(suffix, "devel");
}

gboolean
waytator_video_encoder_vendor_hangs_on_b_frames(const char *vendor)
{
  static const char mesa[] = "Mesa Gallium driver ";
  unsigned int major;
  unsigned int minor;
  unsigned int micro;
  int end;
  gboolean prerelease;

  if (vendor == NULL)
    return TRUE;
  if (!g_str_has_prefix(vendor, mesa))
    return FALSE;
  if (sscanf(vendor + strlen(mesa), "%u.%u.%u%n", &major, &minor, &micro, &end) != 3)
    return TRUE;

  prerelease = waytator_video_encoder_mesa_prerelease(vendor + strlen(mesa) + end);
  //a prerelease comes before its release, so 26.2.7-devel and 26.3.0~rc3 still lack the fix. 27.0.0-devel is
  //main, which has it
  if (major != 26)
    return major < 26;
  if (minor == 2)
    return micro < 7 || (micro == 7 && prerelease);
  if (minor == 3)
    return micro == 0 && prerelease;
  return minor < 2;
}

gboolean
waytator_video_encoder_device_hangs_on_b_frames(AVBufferRef *device)
{
  AVVAAPIDeviceContext *vaapi;

  if (device == NULL)
    return TRUE;
  vaapi = ((AVHWDeviceContext *) device->data)->hwctx;
  return waytator_video_encoder_vendor_hangs_on_b_frames(vaQueryVendorString(vaapi->display));
}

//each encoder has its own scale for how good, this takes a profile's 0 to 100 to it
static int
waytator_video_encoder_quality(const char *encoder,
                               int         quality)
{
  if (g_str_has_prefix(encoder, "libsvtav1") || g_str_has_prefix(encoder, "libaom"))
    return (int) round(55 - quality * 0.35);
  if (g_str_has_prefix(encoder, "libvpx"))
    return (int) round(50 - quality * 0.3);
  if (g_str_equal(encoder, "av1_vaapi") || g_str_equal(encoder, "av1_nvenc"))
    return (int) round((55 - quality * 0.35) * 4);
  return (int) round(40 - quality * 0.25);
}

char *
waytator_video_encoder_find_gifski(void)
{
  return g_find_program_in_path("gifski");
}

const char *const *
waytator_video_encoder_get_names(WaytatorVideoCodec codec,
                                 gboolean           hardware)
{
  static const char *const h264_hardware[] = { "h264_vaapi", "h264_nvenc", NULL };
  static const char *const h264_software[] = { "libx264", "libopenh264", NULL };
  static const char *const hevc_hardware[] = { "hevc_vaapi", "hevc_nvenc", NULL };
  static const char *const hevc_software[] = { "libx265", NULL };
  static const char *const av1_hardware[] = { "av1_vaapi", "av1_nvenc", NULL };
  static const char *const av1_software[] = { "libsvtav1", "libaom-av1", "librav1e", NULL };
  static const char *const vp9_hardware[] = { "vp9_vaapi", NULL };
  static const char *const vp9_software[] = { "libvpx-vp9", NULL };
  static const char *const gif_hardware[] = { NULL };
  static const char *const gif_software[] = { "gif", NULL };

  switch (codec) {
  case WAYTATOR_VIDEO_CODEC_H264:
    return hardware ? h264_hardware : h264_software;
  case WAYTATOR_VIDEO_CODEC_HEVC:
    return hardware ? hevc_hardware : hevc_software;
  case WAYTATOR_VIDEO_CODEC_AV1:
    return hardware ? av1_hardware : av1_software;
  case WAYTATOR_VIDEO_CODEC_VP9:
    return hardware ? vp9_hardware : vp9_software;
  case WAYTATOR_VIDEO_CODEC_GIF:
    return hardware ? gif_hardware : gif_software;
  default:
    return NULL;
  }
}

gboolean
waytator_video_encoder_exists(const char *name)
{
  return avcodec_find_encoder_by_name(name) != NULL;
}

const char *
waytator_video_encoder_find_software(WaytatorVideoCodec codec,
                                     const char        *after,
                                     gboolean         (*has_encoder)(const char *name))
{
  const char *const *names = waytator_video_encoder_get_names(codec, FALSE);
  gboolean past = after == NULL;

  for (guint i = 0; names[i] != NULL; i++) {
    if (past && has_encoder(names[i]))
      return names[i];
    past = past || g_str_equal(names[i], after);
  }
  return NULL;
}

//whether the gpu really encodes this, which the encoder existing in ffmpeg doesn't say
static gboolean
waytator_video_encoder_hardware_encodes(const AVCodec *codec,
                                        AVBufferRef   *device,
                                        int            width,
                                        int            height)
{
  AVBufferRef *frames = waytator_video_encoder_new_frames(device, AV_PIX_FMT_NV12, width, height, 4);
  AVCodecContext *context = NULL;
  gboolean works = FALSE;

  if (frames == NULL)
    return FALSE;

  context = avcodec_alloc_context3(codec);
  if (context != NULL) {
    context->width = width;
    context->height = height;
    context->pix_fmt = waytator_video_encoder_device_format(device);
    context->time_base = (AVRational) { 1, 30 };
    context->framerate = (AVRational) { 30, 1 };
    context->hw_frames_ctx = av_buffer_ref(frames);
    waytator_video_encoder_configure(context, 50, 1.0, WAYTATOR_VIDEO_ENCODE_LIVE);
    works = avcodec_open2(context, codec, NULL) >= 0;
  }

  avcodec_free_context(&context);
  av_buffer_unref(&frames);
  return works;
}

//whether an encoder on the cpu really opens, which ffmpeg having it doesn't say: it can be a stand-in for a
//library that was left out
static gboolean
waytator_video_encoder_software_opens(const AVCodec *codec)
{
  AVCodecContext *context = avcodec_alloc_context3(codec);
  gboolean opens = FALSE;

  if (context != NULL) {
    context->width = 640;
    context->height = 360;
    context->pix_fmt = AV_PIX_FMT_YUV420P;
    context->time_base = (AVRational) { 1, 30 };
    context->framerate = (AVRational) { 30, 1 };
    //the fastest settings, which are the quickest to open too
    waytator_video_encoder_configure(context, -1, 1.0, WAYTATOR_VIDEO_ENCODE_LIVE);
    context->thread_count = 1;
    opens = avcodec_open2(context, codec, NULL) >= 0;
  }

  avcodec_free_context(&context);
  return opens;
}

gboolean
waytator_video_encoder_probe_software(const char *name)
{
  const AVCodec *found = avcodec_find_encoder_by_name(name);

  return found != NULL && waytator_video_encoder_software_opens(found);
}

const char *
waytator_video_encoder_find_working_software(WaytatorVideoCodec codec,
                                             gboolean         (*has_encoder)(const char *name),
                                             gboolean         (*cpu_opens)(const char *name))
{
  const char *name = waytator_video_encoder_find_software(codec, NULL, has_encoder);

  while (name != NULL && !cpu_opens(name))
    name = waytator_video_encoder_find_software(codec, name, has_encoder);
  return name;
}

//the size the gpu is tried at to see whether it encodes a format at all, a common one that the gpus that
//encode anything at all encode
#define WAYTATOR_VIDEO_ENCODER_COMMON_WIDTH 1280
#define WAYTATOR_VIDEO_ENCODER_COMMON_HEIGHT 720

void
waytator_video_encoder_probe_hardware(const char *const *names,
                                      gboolean          *works)
{
  WaytatorVideoEncoderDevices devices = { 0 };
  g_autoptr(GArray) made = g_array_new(FALSE, FALSE, sizeof(enum AVCodecID));

  for (guint i = 0; names[i] != NULL; i++) {
    const AVCodec *found = avcodec_find_encoder_by_name(names[i]);
    AVBufferRef *device;

    works[i] = FALSE;
    for (guint j = 0; found != NULL && j < made->len; j++) {
      if (g_array_index(made, enum AVCodecID, j) == found->id)
        found = NULL;
    }
    if (found == NULL)
      continue;

    device = waytator_video_encoder_devices_get(&devices, names[i]);
    works[i] = device != NULL
            && waytator_video_encoder_hardware_encodes(found, device, WAYTATOR_VIDEO_ENCODER_COMMON_WIDTH,
                                                       WAYTATOR_VIDEO_ENCODER_COMMON_HEIGHT);
    if (works[i])
      g_array_append_val(made, found->id);
  }
  waytator_video_encoder_devices_clear(&devices);
}

//the first encoder on one of devices that encodes a width by height picture in codec, NULL when none does
static const AVCodec *
waytator_video_encoder_find_hardware(WaytatorVideoCodec           codec,
                                     WaytatorVideoEncoderDevices *devices,
                                     int                          width,
                                     int                          height,
                                     gboolean                   (*has_encoder)(const char *name))
{
  const char *const *names = waytator_video_encoder_get_names(codec, TRUE);

  for (guint i = 0; names[i] != NULL; i++) {
    const AVCodec *found = has_encoder(names[i]) ? avcodec_find_encoder_by_name(names[i]) : NULL;
    AVBufferRef *device = found != NULL ? waytator_video_encoder_devices_get(devices, names[i]) : NULL;

    if (device != NULL && waytator_video_encoder_hardware_encodes(found, device, width, height))
      return found;
  }
  return NULL;
}

const char *
waytator_video_encoder_for_size_limit(WaytatorVideoCodec   codec,
                                      WaytatorVideoEncoder preference,
                                      gboolean           (*has_encoder)(const char *name),
                                      gboolean           (*cpu_opens)(const char *name))
{
  if (preference == WAYTATOR_VIDEO_ENCODER_HARDWARE)
    return NULL;
  return waytator_video_encoder_find_working_software(codec, has_encoder, cpu_opens);
}

gboolean
waytator_video_encoder_choose(WaytatorVideoCodec          codec,
                              WaytatorVideoEncoder        preference,
                              int                         width,
                              int                         height,
                              gboolean                  (*has_encoder)(const char *name),
                              WaytatorVideoEncoderChoice *choice,
                              GError                    **error)
{
  const char *software = waytator_video_encoder_find_software(codec, NULL, has_encoder);
  WaytatorVideoEncoderDevices devices = { 0 };
  gboolean other_sizes;
  g_autofree char *wanted = NULL;

  waytator_video_encoder_choice_clear(choice);

  if (preference != WAYTATOR_VIDEO_ENCODER_SOFTWARE)
    choice->codec = waytator_video_encoder_find_hardware(codec, &devices, width, height, has_encoder);
  if (choice->codec != NULL) {
    choice->device = av_buffer_ref(waytator_video_encoder_devices_get(&devices, choice->codec->name));
    waytator_video_encoder_devices_clear(&devices);
    return TRUE;
  }

  if (software != NULL)
    choice->codec = avcodec_find_encoder_by_name(software);
  if (choice->codec != NULL) {
    if (preference == WAYTATOR_VIDEO_ENCODER_HARDWARE)
      g_debug("No hardware encoder for this profile here, encoding on the cpu");
    waytator_video_encoder_devices_clear(&devices);
    return TRUE;
  }

  //the checks try the gpu at a common size and offer codec when it encodes there, so an export of another
  //size is told that the size is what the gpu can't take. trying again costs only this failing export
  other_sizes = preference != WAYTATOR_VIDEO_ENCODER_SOFTWARE
             && waytator_video_encoder_find_hardware(codec, &devices, WAYTATOR_VIDEO_ENCODER_COMMON_WIDTH,
                                                     WAYTATOR_VIDEO_ENCODER_COMMON_HEIGHT, has_encoder) != NULL;
  waytator_video_encoder_devices_clear(&devices);
  if (other_sizes) {
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                "Only the GPU encodes this profile's video here, and it can't encode a %dx%d picture",
                width, height);
    return FALSE;
  }

  wanted = g_strjoinv(", ", (char **) waytator_video_encoder_get_names(codec, FALSE));
  g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
              "This system's FFmpeg can't encode this profile's video, it needs one of: %s", wanted);
  return FALSE;
}

gboolean
waytator_video_encoder_choose_next_software(WaytatorVideoCodec          codec,
                                            gboolean                  (*has_encoder)(const char *name),
                                            WaytatorVideoEncoderChoice *choice)
{
  const char *next;
  const AVCodec *found;

  if (choice->codec == NULL || choice->device != NULL)
    return FALSE;

  next = waytator_video_encoder_find_software(codec, choice->codec->name, has_encoder);
  found = next != NULL ? avcodec_find_encoder_by_name(next) : NULL;
  if (found == NULL)
    return FALSE;
  choice->codec = found;
  return TRUE;
}

void
waytator_video_encoder_choice_clear(WaytatorVideoEncoderChoice *choice)
{
  av_buffer_unref(&choice->device);
  choice->codec = NULL;
}

//the encoders that trade picture for speed do it with a preset of their own
static void
waytator_video_encoder_set_presets(AVCodecContext          *encoder,
                                   WaytatorVideoEncodeSpeed speed)
{
  const char *name = encoder->codec->name;
  const gboolean live = speed == WAYTATOR_VIDEO_ENCODE_LIVE;

  if (g_str_equal(name, "libx264"))
    av_opt_set(encoder->priv_data, "preset", live ? "superfast" : "medium", 0);
  else if (g_str_equal(name, "libx265"))
    av_opt_set(encoder->priv_data, "preset", live ? "ultrafast" : "medium", 0);
  else if (g_str_equal(name, "libsvtav1"))
    av_opt_set(encoder->priv_data, "preset", live ? "12" : "8", 0);
  else if (g_str_equal(name, "libaom-av1")) {
    av_opt_set_int(encoder->priv_data, "cpu-used", live ? 8 : 6, 0);
    if (live)
      av_opt_set(encoder->priv_data, "usage", "realtime", 0);
  } else if (g_str_has_prefix(name, "libvpx")) {
    av_opt_set_int(encoder->priv_data, "cpu-used", live ? 8 : 4, 0);
    if (live)
      av_opt_set(encoder->priv_data, "deadline", "realtime", 0);
    av_opt_set_int(encoder->priv_data, "row-mt", 1, 0);
  } else if (waytator_video_encoder_is_nvenc(name)) {
    av_opt_set(encoder->priv_data, "preset", live ? "p4" : "p6", 0);
    av_opt_set(encoder->priv_data, "tune", live ? "ll" : "hq", 0);
    //a keyframe that is asked for has to be one a player can start at, which nvenc doesn't make it on its own
    av_opt_set_int(encoder->priv_data, "forced-idr", 1, 0);
  }
}

void
waytator_video_encoder_configure(AVCodecContext          *encoder,
                                 int                      quality,
                                 double                   keyframe_seconds,
                                 WaytatorVideoEncodeSpeed speed)
{
  const char *name = encoder->codec->name;
  const gboolean nvenc = waytator_video_encoder_is_nvenc(name);

  encoder->thread_count = 0;
  encoder->gop_size = (int) ceil(av_q2d(encoder->framerate) * keyframe_seconds);

  //asked for rather than read off the bit rate, which some encoders start out with on their own
  if (quality >= 0) {
    if (nvenc) {
      //global_quality stays unset, newer ffmpegs refuse to open nvenc with it
      av_opt_set(encoder->priv_data, "rc", "constqp", 0);
      av_opt_set_int(encoder->priv_data, "qp", waytator_video_encoder_quality(name, quality), 0);
      encoder->bit_rate = 0;
    } else if (encoder->pix_fmt == AV_PIX_FMT_VAAPI) {
      av_opt_set(encoder->priv_data, "rc_mode", "CQP", 0);
      encoder->global_quality = waytator_video_encoder_quality(name, quality);
      av_opt_set_int(encoder->priv_data, "qp", waytator_video_encoder_quality(name, quality), 0);
    } else if (g_str_equal(name, "libopenh264")) {
      //no constant quality there, so a rate that suits the picture's size instead
      encoder->bit_rate = (gint64) (encoder->width * encoder->height * av_q2d(encoder->framerate) * 0.12);
    } else {
      av_opt_set_int(encoder->priv_data, "crf", waytator_video_encoder_quality(name, quality), 0);
      if (g_str_has_prefix(name, "libvpx"))
        encoder->bit_rate = 0;
    }
  } else if (nvenc) {
    av_opt_set(encoder->priv_data, "rc", "vbr", 0);
  } else if (encoder->pix_fmt == AV_PIX_FMT_VAAPI) {
    av_opt_set(encoder->priv_data, "rc_mode", "VBR", 0);
  }

  waytator_video_encoder_set_presets(encoder, speed);
}

gboolean
waytator_video_encoder_fail(GError    **error,
                            int         code,
                            const char *what)
{
  char message[AV_ERROR_MAX_STRING_SIZE] = "";

  av_strerror(code, message, sizeof message);
  g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s: %s", what, message);
  return FALSE;
}
