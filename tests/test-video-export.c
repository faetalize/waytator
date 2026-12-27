#include <glib/gstdio.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/display.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fake-nvidia/fake-nvidia-test.h"
#include "waytator-stroke.h"
#include "waytator-video-edit.h"
#include "waytator-video-encoder.h"
#include "waytator-video-export.h"
#include "waytator-video-place.h"
#include "waytator-video-source.h"

//an encoder that won't open for the export, the way a stand-in ffmpeg lists for a library that was left out
//doesn't. avcodec_open2 is wrapped at link time
static const char *broken_encoder;
//exports on the stand-in driver in fake-nvidia
static gboolean nvidia;
//how often it was asked to open
static int broken_opens;

int __real_avcodec_open2(AVCodecContext *context,
                         const AVCodec  *codec,
                         AVDictionary  **options);

int
__wrap_avcodec_open2(AVCodecContext *context,
                     const AVCodec  *codec,
                     AVDictionary  **options)
{
  if (broken_encoder != NULL && codec != NULL && g_str_equal(codec->name, broken_encoder)) {
    broken_opens++;
    return AVERROR(ENOSYS);
  }
  return __real_avcodec_open2(context, codec, options);
}

#define WIDTH 320
#define HEIGHT 240
#define N_FRAMES 30

//the four quarters of every test frame, by where they sit in the picture
enum {
  TOP_LEFT,
  TOP_RIGHT,
  BOTTOM_LEFT,
  BOTTOM_RIGHT,
};

static const guint8 quarter_colours[4][3] = {
  [TOP_LEFT] = { 230, 30, 30 },
  [TOP_RIGHT] = { 30, 200, 30 },
  [BOTTOM_LEFT] = { 30, 30, 230 },
  [BOTTOM_RIGHT] = { 240, 240, 240 },
};

//what the quarters change to halfway through, in a video that does
static const guint8 later_colours[4][3] = {
  [TOP_LEFT] = { 250, 150, 0 },
  [TOP_RIGHT] = { 0, 200, 210 },
  [BOTTOM_LEFT] = { 150, 60, 170 },
  [BOTTOM_RIGHT] = { 20, 20, 20 },
};

typedef struct {
  //tagged as needing that many quarter turns clockwise to be upright
  int turns;
  //with a tone along with it
  gboolean sound;
  //losslessly, as FFV1 in a matroska file, which no gpu decodes
  gboolean lossless;
  //in other colours from the middle on
  gboolean changes;
  //with a square in the middle that says which frame it is, by how bright it is
  gboolean counted;
  //in far more colours than a GIF can have, all of them moving
  gboolean busy;
  //what the file says about its colours, nothing unless set
  enum AVColorSpace space;
  enum AVColorRange range;
  //in red, green and blue instead of YUV. for a lossless one
  gboolean rgb;
} TestVideo;

//where the counting square is
#define COUNT_LEFT 135
#define COUNT_TOP 95
#define COUNT_SIZE 50

static int
frame_level(int index)
{
  return 8 + index * 8;
}

static void
paint_frame(const TestVideo *video,
            AVFrame         *rgb,
            int              index)
{
  const guint8 (*colours)[3] = video->changes && index >= N_FRAMES / 2 ? later_colours : quarter_colours;

  for (int y = 0; y < HEIGHT; y++) {
    for (int x = 0; x < WIDTH; x++) {
      const int quarter = (y >= HEIGHT / 2 ? 2 : 0) + (x >= WIDTH / 2 ? 1 : 0);

      const gboolean counts = video->counted
                           && x >= COUNT_LEFT && x < COUNT_LEFT + COUNT_SIZE
                           && y >= COUNT_TOP && y < COUNT_TOP + COUNT_SIZE;

      if (video->busy) {
        guint8 *pixel = rgb->data[0] + y * rgb->linesize[0] + x * 3;

        pixel[0] = (guint8) lrint(125 + 122 * sin(x / 23.0 + index / 2.0));
        pixel[1] = (guint8) lrint(125 + 122 * sin(y / 19.0 - index / 3.0));
        pixel[2] = (guint8) lrint(125 + 122 * sin((x + y) / 31.0 + index / 4.0));
      } else if (counts) {
        memset(rgb->data[0] + y * rgb->linesize[0] + x * 3, frame_level(index), 3);
      } else {
        memcpy(rgb->data[0] + y * rgb->linesize[0] + x * 3, colours[quarter], 3);
      }
    }
  }
}

//a short video of four coloured quarters
static char *
make_video_with(const TestVideo *video)
{
  const char *container = video->lossless ? "matroska" : "mp4";
  g_autofree char *path = g_build_filename(g_get_tmp_dir(),
                                           video->lossless ? "waytator-test-export-XXXXXX.mkv"
                                                           : "waytator-test-export-XXXXXX.mp4", NULL);
  const AVCodec *codec = video->lossless ? avcodec_find_encoder(AV_CODEC_ID_FFV1)
                                         : avcodec_find_encoder_by_name("libx264");
  AVFormatContext *muxer = NULL;
  AVCodecContext *encoder;
  AVStream *stream;
  AVFrame *rgb = av_frame_alloc();
  AVFrame *yuv = av_frame_alloc();
  AVPacket *packet = av_packet_alloc();
  struct SwsContext *scaler;
  AVCodecContext *sound_encoder = NULL;
  AVStream *sound_stream = NULL;
  int fd = g_mkstemp(path);

  g_assert_cmpint(fd, >=, 0);
  close(fd);
  if (codec == NULL)
    codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
  g_assert_nonnull(codec);

  g_assert_cmpint(avformat_alloc_output_context2(&muxer, NULL, container, path), >=, 0);
  encoder = avcodec_alloc_context3(codec);
  encoder->width = WIDTH;
  encoder->height = HEIGHT;
  encoder->pix_fmt = video->rgb ? AV_PIX_FMT_BGR0 : AV_PIX_FMT_YUV420P;
  encoder->colorspace = video->space != 0 ? video->space : AVCOL_SPC_UNSPECIFIED;
  encoder->color_range = video->range;
  encoder->time_base = (AVRational) { 1, 30 };
  encoder->framerate = (AVRational) { 30, 1 };
  encoder->gop_size = 10;
  encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  g_assert_cmpint(avcodec_open2(encoder, codec, NULL), >=, 0);
  stream = avformat_new_stream(muxer, NULL);
  stream->time_base = encoder->time_base;
  avcodec_parameters_from_context(stream->codecpar, encoder);
  if (video->turns != 0) {
    int32_t matrix[9];
    AVPacketSideData *side;

    //set takes the turn clockwise, the same way the picture needs turning to be upright
    av_display_rotation_set(matrix, 90.0 * video->turns);
    side = av_packet_side_data_new(&stream->codecpar->coded_side_data,
                                   &stream->codecpar->nb_coded_side_data,
                                   AV_PKT_DATA_DISPLAYMATRIX, sizeof matrix, 0);
    memcpy(side->data, matrix, sizeof matrix);
  }
  if (video->sound) {
    const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;

    sound_encoder = avcodec_alloc_context3(avcodec_find_encoder(AV_CODEC_ID_AAC));
    sound_encoder->sample_rate = 48000;
    sound_encoder->sample_fmt = AV_SAMPLE_FMT_FLTP;
    av_channel_layout_copy(&sound_encoder->ch_layout, &stereo);
    sound_encoder->time_base = (AVRational) { 1, 48000 };
    sound_encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    g_assert_cmpint(avcodec_open2(sound_encoder, sound_encoder->codec, NULL), >=, 0);
    sound_stream = avformat_new_stream(muxer, NULL);
    sound_stream->time_base = sound_encoder->time_base;
    avcodec_parameters_from_context(sound_stream->codecpar, sound_encoder);
  }
  g_assert_cmpint(avio_open(&muxer->pb, path, AVIO_FLAG_WRITE), >=, 0);
  g_assert_cmpint(avformat_write_header(muxer, NULL), >=, 0);

  rgb->format = AV_PIX_FMT_RGB24;
  rgb->width = WIDTH;
  rgb->height = HEIGHT;
  av_frame_get_buffer(rgb, 0);
  yuv->format = encoder->pix_fmt;
  yuv->colorspace = encoder->colorspace;
  yuv->color_range = encoder->color_range;
  yuv->width = WIDTH;
  yuv->height = HEIGHT;
  av_frame_get_buffer(yuv, 0);
  scaler = sws_getContext(WIDTH, HEIGHT, AV_PIX_FMT_RGB24, WIDTH, HEIGHT, yuv->format,
                          SWS_BILINEAR, NULL, NULL, NULL);
  if (video->space == AVCOL_SPC_BT709)
    sws_setColorspaceDetails(scaler, sws_getCoefficients(SWS_CS_DEFAULT), 1, sws_getCoefficients(SWS_CS_ITU709),
                             video->range == AVCOL_RANGE_JPEG, 0, 1 << 16, 1 << 16);

  for (int i = 0; i <= N_FRAMES; i++) {
    if (i < N_FRAMES) {
      paint_frame(video, rgb, i);
      //the encoder can still be holding the one before
      g_assert_cmpint(av_frame_make_writable(yuv), >=, 0);
      sws_scale(scaler, (const uint8_t *const *) rgb->data, rgb->linesize, 0, HEIGHT, yuv->data, yuv->linesize);
    }
    yuv->pts = i;
    g_assert_cmpint(avcodec_send_frame(encoder, i < N_FRAMES ? yuv : NULL), >=, 0);
    while (avcodec_receive_packet(encoder, packet) >= 0) {
      av_packet_rescale_ts(packet, encoder->time_base, stream->time_base);
      packet->stream_index = stream->index;
      av_interleaved_write_frame(muxer, packet);
    }
  }
  if (video->sound) {
    //a 440 Hz tone as long as the picture
    const int total = 48000 * N_FRAMES / 30;
    AVFrame *samples = av_frame_alloc();

    for (int start = 0; start <= total; start += sound_encoder->frame_size) {
      if (start < total) {
        av_frame_unref(samples);
        samples->format = AV_SAMPLE_FMT_FLTP;
        samples->sample_rate = 48000;
        samples->nb_samples = MIN(sound_encoder->frame_size, total - start);
        av_channel_layout_copy(&samples->ch_layout, &sound_encoder->ch_layout);
        av_frame_get_buffer(samples, 0);
        for (int i = 0; i < samples->nb_samples; i++) {
          const float value = 0.3f * sinf(2.0f * G_PI * 440.0f * (start + i) / 48000.0f);

          ((float *) samples->data[0])[i] = value;
          ((float *) samples->data[1])[i] = value;
        }
        samples->pts = start;
      }
      g_assert_cmpint(avcodec_send_frame(sound_encoder, start < total ? samples : NULL), >=, 0);
      while (avcodec_receive_packet(sound_encoder, packet) >= 0) {
        av_packet_rescale_ts(packet, sound_encoder->time_base, sound_stream->time_base);
        packet->stream_index = sound_stream->index;
        av_interleaved_write_frame(muxer, packet);
      }
    }
    av_frame_free(&samples);
    avcodec_free_context(&sound_encoder);
  }
  av_write_trailer(muxer);

  sws_freeContext(scaler);
  av_frame_free(&rgb);
  av_frame_free(&yuv);
  av_packet_free(&packet);
  avcodec_free_context(&encoder);
  avio_closep(&muxer->pb);
  avformat_free_context(muxer);
  return g_steal_pointer(&path);
}

static char *
make_video(int turns)
{
  return make_video_with(&(TestVideo) { .turns = turns });
}

static void
free_frame(gpointer data)
{
  AVFrame *frame = data;

  av_frame_free(&frame);
}

//every frame of a file, as it was decoded
static GPtrArray *
read_frames(const char *path)
{
  g_autoptr(GPtrArray) frames = g_ptr_array_new_with_free_func(free_frame);
  AVFormatContext *demuxer = NULL;
  const AVCodec *codec = NULL;
  AVCodecContext *decoder;
  AVPacket *packet = av_packet_alloc();
  AVFrame *frame = av_frame_alloc();
  gboolean more = TRUE;
  int index;

  g_assert_cmpint(avformat_open_input(&demuxer, path, NULL, NULL), >=, 0);
  avformat_find_stream_info(demuxer, NULL);
  index = av_find_best_stream(demuxer, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
  g_assert_cmpint(index, >=, 0);
  decoder = avcodec_alloc_context3(codec);
  avcodec_parameters_to_context(decoder, demuxer->streams[index]->codecpar);
  g_assert_cmpint(avcodec_open2(decoder, codec, NULL), >=, 0);

  while (more) {
    more = av_read_frame(demuxer, packet) >= 0;
    if (more && packet->stream_index != index) {
      av_packet_unref(packet);
      continue;
    }
    g_assert_cmpint(avcodec_send_packet(decoder, more ? packet : NULL), >=, 0);
    av_packet_unref(packet);
    while (avcodec_receive_frame(decoder, frame) >= 0)
      g_ptr_array_add(frames, av_frame_clone(frame));
  }

  av_frame_free(&frame);
  av_packet_free(&packet);
  avcodec_free_context(&decoder);
  avformat_close_input(&demuxer);
  g_assert_cmpint(frames->len, >, 0);
  return g_steal_pointer(&frames);
}

static AVFrame *
to_rgb(const AVFrame *frame)
{
  AVFrame *rgb = av_frame_alloc();
  struct SwsContext *scaler;

  rgb->format = AV_PIX_FMT_RGB24;
  rgb->width = frame->width;
  rgb->height = frame->height;
  av_frame_get_buffer(rgb, 0);
  scaler = sws_getContext(frame->width, frame->height, frame->format, rgb->width, rgb->height, AV_PIX_FMT_RGB24,
                          SWS_BILINEAR, NULL, NULL, NULL);
  if (frame->colorspace == AVCOL_SPC_BT709 || frame->color_range == AVCOL_RANGE_JPEG)
    sws_setColorspaceDetails(scaler,
                             sws_getCoefficients(frame->colorspace == AVCOL_SPC_BT709 ? SWS_CS_ITU709 : SWS_CS_ITU601),
                             frame->color_range == AVCOL_RANGE_JPEG, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0,
                             1 << 16, 1 << 16);
  sws_scale(scaler, (const uint8_t *const *) frame->data, frame->linesize, 0, frame->height, rgb->data, rgb->linesize);
  sws_freeContext(scaler);
  return rgb;
}

//the first frame of a file as RGB
static AVFrame *
read_first_frame(const char *path)
{
  g_autoptr(GPtrArray) frames = read_frames(path);

  return to_rgb(g_ptr_array_index(frames, 0));
}

//which of four colours is closest to the pixel a quarter of the way in from a corner
static int
closest_at(const AVFrame *rgb,
           int            corner,
           const guint8   colours[4][3])
{
  const int x = (corner == TOP_LEFT || corner == BOTTOM_LEFT) ? rgb->width / 4 : rgb->width * 3 / 4;
  const int y = (corner == TOP_LEFT || corner == TOP_RIGHT) ? rgb->height / 4 : rgb->height * 3 / 4;
  const guint8 *pixel = rgb->data[0] + y * rgb->linesize[0] + x * 3;
  int best = -1;
  int best_distance = G_MAXINT;

  for (int i = 0; i < 4; i++) {
    const int distance = abs(pixel[0] - colours[i][0])
                       + abs(pixel[1] - colours[i][1])
                       + abs(pixel[2] - colours[i][2]);

    if (distance < best_distance) {
      best_distance = distance;
      best = i;
    }
  }

  return best;
}

static int
quarter_at(const AVFrame *rgb,
           int            corner)
{
  return closest_at(rgb, corner, quarter_colours);
}

//where a corner of the picture ends up after turning it clockwise and then flipping it, worked out by
//following the corner around rather than the way the export does it
static int
expected_corner(int      corner,
                int      turns,
                gboolean flip_horizontal,
                gboolean flip_vertical)
{
  int column = corner % 2;
  int row = corner / 2;

  for (int i = 0; i < (turns & 3); i++) {
    //a clockwise quarter turn takes the top left to the top right
    const int turned_column = 1 - row;

    row = column;
    column = turned_column;
  }
  if (flip_horizontal)
    column = 1 - column;
  if (flip_vertical)
    row = 1 - row;
  return row * 2 + column;
}

static WaytatorVideoProfile *
test_profile(void)
{
  WaytatorVideoProfile *profile = g_new0(WaytatorVideoProfile, 1);

  profile->id = g_strdup("test");
  profile->name = g_strdup("Test");
  profile->codec = WAYTATOR_VIDEO_CODEC_H264;
  profile->encoder = WAYTATOR_VIDEO_ENCODER_AUTO;
  profile->quality = 80;
  profile->sound = WAYTATOR_VIDEO_SOUND_NONE;
  return profile;
}

static void
check_transform(const char  *input,
                int          source_turns,
                int          rotation,
                gboolean     flip_horizontal,
                gboolean     flip_vertical,
                WaytatorVideoEncoder encoder)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = g_build_filename(g_get_tmp_dir(), "waytator-test-export-out-XXXXXX.mp4", NULL);
  const WaytatorVideoSegment values = { .flip_horizontal = flip_horizontal, .flip_vertical = flip_vertical };
  AVFrame *result;
  int width;
  int height;
  int fd;

  g_assert_no_error(error);
  g_assert_cmpint(waytator_video_source_get_orientation(source), ==, source_turns);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source),
                                 waytator_video_source_get_width(source),
                                 waytator_video_source_get_height(source),
                                 FALSE);
  waytator_video_edit_set_rotation(edit, rotation);
  waytator_video_edit_set(edit, 0, G_MAXINT64, &values,
                          WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
  state = waytator_video_edit_get_state(edit);
  profile->encoder = encoder;

  fd = g_mkstemp(output);
  close(fd);
  g_assert_true(waytator_video_export(source, state, profile, output, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error(error);

  result = read_first_frame(output);
  waytator_video_state_get_output_size(state, &width, &height);
  g_assert_cmpint(result->width, ==, width);
  g_assert_cmpint(result->height, ==, height);
  for (int corner = 0; corner < 4; corner++) {
    //the source's own turn comes first, it is how the picture is meant to be seen
    const int upright = expected_corner(corner, source_turns, FALSE, FALSE);

    g_assert_cmpint(quarter_at(result, expected_corner(upright, rotation, flip_horizontal, flip_vertical)), ==, corner);
  }

  av_frame_free(&result);
  g_unlink(output);
}

//what each export on the stand-in nvidia driver has to have done: frames from memory, at a quality or at a
//rate
static void
check_nvidia_log(const char *how)
{
  g_autofree char *log = NULL;

  if (!nvidia)
    return;
  log = fake_nvidia_take_log();
  g_assert_nonnull(strstr(log, how));
  g_assert_nonnull(strstr(log, "picture memory"));
}

static void
test_transforms(gconstpointer data)
{
  const WaytatorVideoEncoder encoder = GPOINTER_TO_INT(data);

  for (int source_turns = 0; source_turns < 4; source_turns += 3) {
    g_autofree char *input = make_video(source_turns);

    for (int rotation = 0; rotation < 4; rotation++) {
      for (int flips = 0; flips < 4; flips++)
        check_transform(input, source_turns, rotation, flips & 1, (flips & 2) != 0, encoder);
    }
    check_nvidia_log(" constqp ");
    g_unlink(input);
  }
}

//whether an export on Automatic is encoded through va-api here
static gboolean
encodes_on_vaapi(void)
{
  WaytatorVideoEncoderChoice choice = { 0 };
  gboolean vaapi;

  vaapi = waytator_video_encoder_choose(WAYTATOR_VIDEO_CODEC_H264, WAYTATOR_VIDEO_ENCODER_AUTO, WIDTH, HEIGHT,
                                        waytator_video_encoder_exists, &choice, NULL)
       && waytator_video_encoder_device_format(choice.device) == AV_PIX_FMT_VAAPI;
  waytator_video_encoder_choice_clear(&choice);
  return vaapi;
}

//a video the gpu can't decode is decoded and filtered in memory, and still encoded on the gpu
static void
test_decoded_in_memory(void)
{
  g_autofree char *input = NULL;

  if (!encodes_on_vaapi()) {
    g_test_skip("Nothing here encodes H.264 through VA-API");
    return;
  }

  input = make_video_with(&(TestVideo) { .lossless = TRUE });
  for (int rotation = 0; rotation < 4; rotation++) {
    for (int flips = 0; flips < 4; flips++)
      check_transform(input, 0, rotation, flips & 1, (flips & 2) != 0, WAYTATOR_VIDEO_ENCODER_AUTO);
  }
  g_unlink(input);
}

static void
test_crop_and_speed(void)
{
  g_autofree char *input = make_video(0);
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = g_build_filename(g_get_tmp_dir(), "waytator-test-export-crop-XXXXXX.mp4", NULL);
  const WaytatorVideoCrop crop = { WIDTH / 2, 0, WIDTH / 2, HEIGHT / 2 };
  const WaytatorVideoSegment values = { .speed = 2.0 };
  AVFormatContext *demuxer = NULL;
  AVFrame *result;
  int fd;

  g_assert_no_error(error);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
  waytator_video_edit_set_crop(edit, &crop);
  waytator_video_edit_set(edit, 0, G_MAXINT64, &values, WAYTATOR_VIDEO_FIELD_SPEED);
  state = waytator_video_edit_get_state(edit);
  fd = g_mkstemp(output);
  close(fd);
  g_assert_true(waytator_video_export(source, state, profile, output, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error(error);

  //the top right quarter only, at half the length
  result = read_first_frame(output);
  g_assert_cmpint(result->width, ==, WIDTH / 2);
  g_assert_cmpint(result->height, ==, HEIGHT / 2);
  for (int corner = 0; corner < 4; corner++)
    g_assert_cmpint(quarter_at(result, corner), ==, TOP_RIGHT);
  av_frame_free(&result);
  check_nvidia_log(" constqp ");

  g_assert_cmpint(avformat_open_input(&demuxer, output, NULL, NULL), >=, 0);
  avformat_find_stream_info(demuxer, NULL);
  g_assert_cmpfloat(fabs(demuxer->duration / (double) AV_TIME_BASE - N_FRAMES / 30.0 / 2.0), <, 0.1);
  avformat_close_input(&demuxer);
  g_unlink(output);
  g_unlink(input);
}

//how long a file's streams run, in seconds, and whether it has sound
static void
probe(const char *path,
      double     *picture,
      double     *sound,
      int        *width,
      int        *height,
      double     *rate)
{
  AVFormatContext *demuxer = NULL;

  *sound = -1;
  g_assert_cmpint(avformat_open_input(&demuxer, path, NULL, NULL), >=, 0);
  avformat_find_stream_info(demuxer, NULL);
  for (unsigned i = 0; i < demuxer->nb_streams; i++) {
    const AVStream *stream = demuxer->streams[i];
    const double length = stream->duration != AV_NOPTS_VALUE
                        ? stream->duration * av_q2d(stream->time_base)
                        : demuxer->duration / (double) AV_TIME_BASE;

    if (stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
      *picture = length;
      *width = stream->codecpar->width;
      *height = stream->codecpar->height;
      *rate = av_q2d(stream->avg_frame_rate);
    } else if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
      *sound = length;
    }
  }
  avformat_close_input(&demuxer);
}

static gboolean
export_to(WaytatorVideoSource        *source,
          WaytatorVideoState         *state,
          const WaytatorVideoProfile *profile,
          const char                 *extension,
          char                      **output)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *template = g_strdup_printf("waytator-test-export-out-XXXXXX.%s", extension);
  int fd;

  *output = g_build_filename(g_get_tmp_dir(), template, NULL);
  fd = g_mkstemp(*output);
  close(fd);
  if (!waytator_video_export(source, state, profile, *output, NULL, NULL, NULL, NULL, &error)) {
    g_test_message("export failed: %s", error->message);
    return FALSE;
  }
  return TRUE;
}

static void
test_sound(gconstpointer data)
{
  const WaytatorVideoSound sound = GPOINTER_TO_INT(data);
  g_autofree char *input = make_video_with(&(TestVideo) { .sound = TRUE });
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = NULL;
  const WaytatorVideoSegment values = { .mute = TRUE, .speed = 1.5 };
  double picture = 0;
  double heard = 0;
  int width;
  int height;
  double rate;

  g_assert_no_error(error);
  g_assert_true(waytator_video_source_has_audio(source));
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, TRUE);
  //half of it muted and faster, so the sound has cuts, silence and a stretch in it
  waytator_video_edit_set(edit, 500000, G_MAXINT64, &values, WAYTATOR_VIDEO_FIELD_MUTE | WAYTATOR_VIDEO_FIELD_SPEED);
  state = waytator_video_edit_get_state(edit);
  profile->sound = sound;
  profile->sound_bitrate = 96;

  g_assert_true(export_to(source, state, profile, "mp4", &output));
  probe(output, &picture, &heard, &width, &height, &rate);
  g_assert_cmpfloat(fabs(picture - waytator_video_state_get_duration(state) / 1e6), <, 0.05);
  g_assert_cmpfloat(heard, >, 0);
  //the sound runs as long as the picture, give or take an encoder frame
  g_assert_cmpfloat(fabs(heard - picture), <, 0.05);
  g_unlink(output);
  g_unlink(input);
}

static void
test_size_limit(gconstpointer data)
{
  g_autofree char *input = make_video_with(&(TestVideo) { .sound = TRUE });
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = NULL;
  GStatBuf info;

  g_assert_no_error(error);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, TRUE);
  state = waytator_video_edit_get_state(edit);
  profile->encoder = GPOINTER_TO_INT(data);
  profile->size_limit = 0.04;
  profile->sound = WAYTATOR_VIDEO_SOUND_AAC;
  profile->sound_bitrate = 64;

  g_assert_true(export_to(source, state, profile, "mp4", &output));
  g_assert_cmpint(g_stat(output, &info), ==, 0);
  g_test_message("size limited to %d bytes, came to %d", (int) (profile->size_limit * 1e6), (int) info.st_size);
  g_assert_cmpint(info.st_size, <=, (gint64) (profile->size_limit * 1000 * 1000));
  check_nvidia_log(" rate ");
  g_unlink(output);

  //far too long for the limit says so
  profile->size_limit = 0.002;
  g_clear_pointer(&output, g_free);
  g_assert_false(export_to(source, state, profile, "mp4", &output));
  g_unlink(output);
  g_unlink(input);
}

//an encoder on the cpu that doesn't open leaves the export to the next one ffmpeg has for the format
static void
test_next_encoder(void)
{
  g_autofree char *input = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = NULL;
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = NULL;

  if (avcodec_find_encoder_by_name("libsvtav1") == NULL || avcodec_find_encoder_by_name("libaom-av1") == NULL) {
    g_test_skip("This FFmpeg doesn't have both libsvtav1 and libaom-av1");
    return;
  }

  input = make_video(0);
  source = waytator_video_source_open(input, NULL, &error);
  g_assert_no_error(error);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, TRUE);
  state = waytator_video_edit_get_state(edit);
  profile->codec = WAYTATOR_VIDEO_CODEC_AV1;
  profile->encoder = WAYTATOR_VIDEO_ENCODER_SOFTWARE;

  broken_encoder = "libsvtav1";
  broken_opens = 0;
  g_assert_true(export_to(source, state, profile, "mp4", &output));
  //the export did start on the broken one
  g_assert_cmpint(broken_opens, ==, 1);
  g_unlink(output);
  g_clear_pointer(&output, g_free);

  //a size limit on Automatic has already tried them to pick the processor, and starts on the one that opened
  profile->encoder = WAYTATOR_VIDEO_ENCODER_AUTO;
  profile->size_limit = 0.5;
  broken_opens = 0;
  g_assert_true(export_to(source, state, profile, "mp4", &output));
  g_assert_cmpint(broken_opens, ==, 1);
  broken_encoder = NULL;
  g_unlink(output);
  g_unlink(input);
}

static void
test_gif(void)
{
  g_autofree char *input = make_video(0);
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = NULL;
  AVFrame *result;
  double picture = 0;
  double heard = 0;
  int width = 0;
  int height = 0;
  double rate = 0;

  g_assert_no_error(error);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
  state = waytator_video_edit_get_state(edit);
  profile->codec = WAYTATOR_VIDEO_CODEC_GIF;
  profile->max_size = 120;
  profile->max_rate = 10;

  g_assert_true(export_to(source, state, profile, "gif", &output));
  probe(output, &picture, &heard, &width, &height, &rate);
  g_assert_cmpint(width, ==, 160);
  g_assert_cmpint(height, ==, 120);
  g_assert_cmpfloat(heard, <, 0);
  result = read_first_frame(output);
  for (int corner = 0; corner < 4; corner++)
    g_assert_cmpint(quarter_at(result, corner), ==, corner);
  av_frame_free(&result);
  g_unlink(output);
  g_unlink(input);
}

//the colours of the second half are in the GIF too. they stay to the end, so nothing changes them again, and mirrored
//they come out of filters of their own
static void
test_gif_colours(gconstpointer data)
{
  const gboolean mirrored = GPOINTER_TO_INT(data);
  g_autofree char *input = make_video_with(&(TestVideo) { .lossless = TRUE, .changes = TRUE });
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autoptr(GPtrArray) frames = NULL;
  g_autofree char *output = NULL;
  const WaytatorVideoSegment values = { .flip_horizontal = mirrored };

  g_assert_no_error(error);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
  waytator_video_edit_set(edit, G_USEC_PER_SEC / 2, G_MAXINT64, &values, WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL);
  state = waytator_video_edit_get_state(edit);
  profile->codec = WAYTATOR_VIDEO_CODEC_GIF;
  profile->max_rate = 10;

  g_assert_true(export_to(source, state, profile, "gif", &output));
  frames = read_frames(output);
  g_assert_cmpint(frames->len, >=, 10);
  //one frame out of each half
  for (guint i = 0; i < 10; i += 7) {
    const gboolean second = i >= 5;
    AVFrame *rgb = to_rgb(g_ptr_array_index(frames, i));

    for (int corner = 0; corner < 4; corner++) {
      const guint8 (*colours)[3] = second ? later_colours : quarter_colours;
      const int at = expected_corner(corner, 0, second && mirrored, FALSE);
      const int x = (at % 2 == 0 ? 1 : 3) * rgb->width / 4;
      const int y = (at / 2 == 0 ? 1 : 3) * rgb->height / 4;

      g_assert_cmpint(closest_at(rgb, at, colours), ==, corner);
      for (int c = 0; c < 3; c++)
        g_assert_cmpint(abs(rgb->data[0][y * rgb->linesize[0] + x * 3 + c] - colours[corner][c]), <=, 12);
    }
    av_frame_free(&rgb);
  }
  g_unlink(output);
  g_unlink(input);
}

//----- annotations

//what is drawn on the test video, in pixels of its upright picture: a white box in the top left quarter, a see-through
//black one in the bottom right one, and a Pixelate where the two lower quarters meet, whose cells are 64 across and 80
//down, so the column of them in the middle has half of either in it
static const WaytatorPoint white_box[] = { { 30, 20, 0 }, { 110, 80, 0 } };
static const WaytatorPoint black_box[] = { { 210, 160, 0 }, { 300, 220, 0 } };
static const WaytatorPoint blur_box[] = { { 132, 165, 0 }, { 188, 228, 0 } };

static guint
add_box(WaytatorVideoEdit   *edit,
        WaytatorTool         tool,
        GdkRGBA              color,
        const WaytatorPoint  box[2],
        gint64               start,
        gint64               end)
{
  WaytatorStroke *stroke = waytator_stroke_new(tool, tool == WAYTATOR_TOOL_BLUR ? 64 : 2, &color, &color, 1);
  g_autoptr(WaytatorVideoObject) object = NULL;

  waytator_stroke_add_point(stroke, box[0].x, box[0].y);
  waytator_stroke_add_point(stroke, box[1].x, box[1].y);
  object = waytator_video_object_new(stroke);
  return waytator_video_edit_add_object(edit, object, start, end);
}

//further into a box than the edges reach, once they are scaled and compressed: 1 inside, 0 outside, -1 in between
static int
inside(const WaytatorPoint box[2],
       double              x,
       double              y)
{
  const double margin = 9;

  if (x > box[0].x + margin && x < box[1].x - margin && y > box[0].y + margin && y < box[1].y - margin)
    return 1;
  if (x > box[0].x - margin && x < box[1].x + margin && y > box[0].y - margin && y < box[1].y + margin)
    return -1;
  return 0;
}

//goes over a finished frame and back to the source from every few pixels, and has what was in the video there and what
//was drawn over it, by the times in the edit. counts what it saw of each box. on the gpu a few blocks of a box can be
//those of the frame before or after it: that is how h264_vaapi makes B-frames on Mesa, also of a file ffmpeg gives it
static void
check_annotated(const AVFrame      *frame,
                WaytatorVideoState *state,
                gint64              time,
                gboolean            on_gpu,
                guint               seen[3])
{
  static const WaytatorPoint count_box[] = {
    { COUNT_LEFT, COUNT_TOP, 0 }, { COUNT_LEFT + COUNT_SIZE, COUNT_TOP + COUNT_SIZE, 0 }
  };
  const WaytatorPoint *boxes[] = { white_box, black_box, blur_box };
  g_autoptr(GArray) objects = waytator_video_state_objects_at(state, time);
  gboolean shown[3] = { FALSE };
  //of the three boxes, the square that counts and the rest of the picture
  guint n_pixels[5] = { 0 };
  guint n_wrong[5] = { 0 };
  WaytatorVideoPlace place;
  AVFrame *rgb = to_rgb(frame);
  //OpenH264, which Fedora has instead of x264, is off by up to 24 along the bottom of a cropped picture
  const double tolerance = avcodec_find_encoder_by_name("libx264") != NULL ? 14 : 25;
  guint segment;
  guint source_frame;

  g_assert_true(waytator_video_state_frame_at(state, time, &segment, &source_frame));
  place = waytator_video_place_new_output(state, waytator_video_state_get_segment(state, segment),
                                          0, 0, rgb->width, rgb->height);
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorPoint *first = &g_array_index(waytator_video_object_get_stroke(
                                                  waytator_video_objects_get(objects, i)->object)->points,
                                                WaytatorPoint, 0);

    for (int box = 0; box < 3; box++)
      shown[box] |= first->x == boxes[box][0].x;
  }

  for (int row = 2; row < rgb->height; row += 5) {
    for (int column = 2; column < rgb->width; column += 5) {
      const guint8 *pixel = rgb->data[0] + row * rgb->linesize[0] + column * 3;
      double x = column + 0.5;
      double y = row + 0.5;
      double expected[3];
      int quarter;
      gboolean wrong = FALSE;
      int part = 4;
      int in_count;
      int in[3];

      waytator_video_place_point_to_source(&place, &x, &y);
      in_count = inside(count_box, x, y);
      for (int box = 0; box < 3; box++)
        in[box] = inside(boxes[box], x, y);
      if (fabs(x - WIDTH / 2.0) < 9 || fabs(y - HEIGHT / 2.0) < 9)
        in_count = in_count == 1 ? 1 : -1;
      if (in[2] == 1 && shown[2])
        in_count = 0;
      if (in_count < 0 || in[0] < 0 || in[1] < 0 || in[2] < 0)
        continue;

      quarter = (y >= HEIGHT / 2.0 ? 2 : 0) + (x >= WIDTH / 2.0 ? 1 : 0);
      for (int c = 0; c < 3; c++) {
        expected[c] = in_count == 1 ? frame_level((int) source_frame) : quarter_colours[quarter][c];
        if (in[0] == 1 && shown[0])
          expected[c] = 255;
        if (in[1] == 1 && shown[1])
          expected[c] *= 0.5;
        if (in[2] == 1 && shown[2])
          expected[c] = (quarter_colours[BOTTOM_LEFT][c] + quarter_colours[BOTTOM_RIGHT][c]) / 2.0;
        wrong |= fabs(expected[c] - pixel[c]) > tolerance;
      }
      //the levels that count are 8 apart. they are grays, and go by how bright they are: OpenH264 gives them a tint on ARM
      if (in_count == 1)
        wrong |= fabs(expected[0] - (0.299 * pixel[0] + 0.587 * pixel[1] + 0.114 * pixel[2])) > 4.5;
      if (in_count == 1)
        part = 3;
      for (int box = 0; box < 3; box++) {
        if (in[box] == 1)
          part = box;
        seen[box] += in[box] == 1 && shown[box];
      }
      n_pixels[part]++;
      n_wrong[part] += wrong;
      //on stderr, since of a long log meson only shows the end, which has nothing of stdout. on the gpu some are expected
      if (wrong && !on_gpu)
        g_printerr("%s, %.3f s: %d, %d, from %.0f, %.0f in the source, is %d, %d, %d and not %.0f, %.0f, %.0f\n",
                   g_test_get_path(), time / 1e6, column, row, x, y, pixel[0], pixel[1], pixel[2],
                   expected[0], expected[1], expected[2]);
      else if (wrong)
        g_test_message("%.3f s: %d, %d, from %.0f, %.0f in the source, is %d, %d, %d and not %.0f, %.0f, %.0f",
                       time / 1e6, column, row, x, y, pixel[0], pixel[1], pixel[2],
                       expected[0], expected[1], expected[2]);
    }
  }
  for (int part = 0; part < 5; part++)
    g_assert_cmpint(n_wrong[part] * 4, <=, on_gpu ? n_pixels[part] : 0);
  av_frame_free(&rgb);
}

//pictures the gpu has to pad come out turned and flipped without moving by what was padded. 180 is no multiple of 16
//and 240 is one, the crop is neither way round
static void
test_padded(gconstpointer data)
{
  const WaytatorVideoCrop crops[] = { { 0, 0, WIDTH, HEIGHT }, { 14, 6, 292, 220 } };
  g_autofree char *input = make_video_with(&(TestVideo) { .counted = TRUE });
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);

  g_assert_no_error(error);
  for (int i = 0; i < 32; i++) {
    const WaytatorVideoSegment values = { .flip_horizontal = i & 1, .flip_vertical = (i & 2) != 0 };
    g_autoptr(WaytatorVideoEdit) edit = NULL;
    g_autoptr(WaytatorVideoState) state = NULL;
    g_autoptr(WaytatorVideoProfile) profile = test_profile();
    g_autoptr(GPtrArray) frames = NULL;
    g_autofree char *output = NULL;
    guint seen[3] = { 0 };

    edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
    waytator_video_edit_set_crop(edit, &crops[i / 16]);
    waytator_video_edit_set_rotation(edit, i / 4);
    waytator_video_edit_set(edit, 0, G_MAXINT64, &values,
                            WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL | WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
    state = waytator_video_edit_get_state(edit);
    profile->encoder = GPOINTER_TO_INT(data);
    profile->quality = 95;
    profile->max_size = i < 16 ? 180 : 0;
    g_assert_true(export_to(source, state, profile, "mp4", &output));
    frames = read_frames(output);
    g_test_message("crop %d, %d turns, flips %d", i / 16, i / 4 % 4, i % 4);
    check_annotated(g_ptr_array_index(frames, 0), state, 0, FALSE, seen);
    g_unlink(output);
  }
  g_unlink(input);
}

//every frame of an export
static void
check_annotated_file(const char                 *path,
                     WaytatorVideoState         *state,
                     const WaytatorVideoProfile *profile)
{
  g_autoptr(GPtrArray) frames = read_frames(path);
  const double seconds = waytator_video_state_get_duration(state) / 1e6;
  const WaytatorVideoFrames *times = waytator_video_state_get_frames(state);
  const double own_rate = (double) times->rate_num / times->rate_den;
  const double rate = profile->max_rate > 0 ? MIN(profile->max_rate, own_rate) : own_rate;
  guint seen[3] = { 0 };

  g_assert_cmpint(abs((int) frames->len - (int) ceil(seconds * rate - 0.01)), <=, 1);
  for (guint i = 0; i < frames->len; i++)
    check_annotated(g_ptr_array_index(frames, i), state, llround(i * 1e6 / rate),
                    profile->encoder != WAYTATOR_VIDEO_ENCODER_SOFTWARE, seen);
  for (int box = 0; box < 3; box++)
    g_assert_cmpint(seen[box], >, 0);
}

//a video of a second: a quarter of it at a quarter of the speed, a half mirrored, and the rest upside down on top of
//that. the boxes come and go in the first part in the middle of a frame that is shown four times, and lie across where
//the others begin
static WaytatorVideoEdit *
make_annotated_edit(WaytatorVideoSource *source,
                    int                  rotation)
{
  const gint64 step = 1000000 / 30;
  const GdkRGBA white = { 1, 1, 1, 1 };
  const GdkRGBA black = { 0, 0, 0, 0.5 };
  const WaytatorVideoSegment mirrored = { .flip_horizontal = TRUE };
  const WaytatorVideoSegment upside_down = { .flip_vertical = TRUE };
  const WaytatorVideoSegment slow = { .speed = 0.25 };
  WaytatorVideoEdit *edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);

  waytator_video_edit_set_rotation(edit, rotation);
  waytator_video_edit_set(edit, 250000, 5000000, &mirrored, WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL);
  waytator_video_edit_set(edit, 750000, 5000000, &upside_down, WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
  waytator_video_edit_set(edit, 0, 250000, &slow, WAYTATOR_VIDEO_FIELD_SPEED);
  g_assert_cmpint(add_box(edit, WAYTATOR_TOOL_RECTANGLE, white, white_box, 5 * step, 18 * step), >, 0);
  g_assert_cmpint(add_box(edit, WAYTATOR_TOOL_RECTANGLE, white, white_box, 33 * step, 47 * step), >, 0);
  g_assert_cmpint(add_box(edit, WAYTATOR_TOOL_RECTANGLE, black, black_box, 13 * step, 38 * step), >, 0);
  g_assert_cmpint(add_box(edit, WAYTATOR_TOOL_BLUR, white, blur_box, 9 * step, 45 * step), >, 0);
  return edit;
}

typedef struct {
  const char *name;
  WaytatorVideoEncoder encoder;
  TestVideo video;
  int rotation;
  WaytatorVideoCrop crop;
  int max_size;
  double max_rate;
  double size_limit;
} AnnotatedCase;

#define SOFTWARE WAYTATOR_VIDEO_ENCODER_SOFTWARE
#define AUTOMATIC WAYTATOR_VIDEO_ENCODER_AUTO
#define WHOLE { 0, 0, WIDTH, HEIGHT }

static const AnnotatedCase annotated_cases[] = {
  { "software", SOFTWARE, { .counted = TRUE }, 0, WHOLE, 0, 0, 0 },
  //the filters have nothing to do for this one and hand out the decoder's own frames
  { "software-as-decoded", SOFTWARE, { .counted = TRUE, .lossless = TRUE }, 0, WHOLE, 0, 0, 0 },
  { "software-turned", SOFTWARE, { .counted = TRUE, .lossless = TRUE }, 3, WHOLE, 0, 0, 0 },
  { "software-small", SOFTWARE, { .counted = TRUE }, 1, WHOLE, 180, 15, 0 },
  { "software-cropped", SOFTWARE, { .counted = TRUE }, 2, { 14, 6, 300, 234 }, 0, 0, 0 },
  { "software-two-passes", SOFTWARE, { .counted = TRUE }, 0, WHOLE, 0, 0, 1 },
  { "software-full-range", SOFTWARE, { .counted = TRUE, .space = AVCOL_SPC_BT709, .range = AVCOL_RANGE_JPEG },
    0, WHOLE, 0, 0, 0 },
  { "software-rgb", SOFTWARE, { .counted = TRUE, .lossless = TRUE, .rgb = TRUE }, 0, WHOLE, 0, 0, 0 },
  { "automatic", AUTOMATIC, { .counted = TRUE }, 0, WHOLE, 0, 0, 0 },
  { "automatic-turned", AUTOMATIC, { .counted = TRUE }, 1, WHOLE, 0, 0, 0 },
  { "automatic-small", AUTOMATIC, { .counted = TRUE }, 2, WHOLE, 180, 15, 0 },
  { "automatic-cropped", AUTOMATIC, { .counted = TRUE }, 3, { 14, 6, 300, 234 }, 0, 0, 0 },
  { "automatic-from-memory", AUTOMATIC, { .counted = TRUE, .lossless = TRUE }, 0, WHOLE, 0, 0, 0 },
};

//Fedora's ffmpeg decodes H.264 with OpenH264, which doesn't say what range its pictures have
static gboolean
skip_without_range(void)
{
  if (!g_str_equal(avcodec_find_decoder(AV_CODEC_ID_H264)->name, "libopenh264"))
    return FALSE;

  g_test_skip("OpenH264 decodes the pictures and doesn't tell their range");
  return TRUE;
}

static void
test_annotated(gconstpointer data)
{
  const AnnotatedCase *test = data;
  g_autofree char *input = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = NULL;
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = NULL;

  if (test->video.range == AVCOL_RANGE_JPEG && skip_without_range())
    return;

  input = make_video_with(&test->video);
  source = waytator_video_source_open(input, NULL, &error);
  g_assert_no_error(error);
  edit = make_annotated_edit(source, test->rotation);
  waytator_video_edit_set_crop(edit, &test->crop);
  state = waytator_video_edit_get_state(edit);
  profile->encoder = test->encoder;
  profile->quality = 95;
  profile->max_size = test->max_size;
  profile->max_rate = test->max_rate;
  profile->size_limit = test->size_limit;
  g_assert_true(export_to(source, state, profile, "mp4", &output));
  check_nvidia_log(" constqp ");
  check_annotated_file(output, state, profile);
  g_unlink(output);
  g_unlink(input);
}

//in slow motion one frame of the source is shown several times, and it can be mirrored from the middle of them on
static void
test_flipped_while_held(void)
{
  g_autofree char *input = make_video_with(&(TestVideo) { .counted = TRUE });
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  //every frame shows for four steps, so the second one from step 4 to 7, and this is where step 6 begins
  const gint64 flip = 200000;
  const WaytatorVideoSegment slow = { .speed = 0.25 };
  const WaytatorVideoSegment mirrored = { .flip_horizontal = TRUE };

  g_assert_no_error(error);
  for (int with_box = 0; with_box < 2; with_box++) {
    g_autoptr(WaytatorVideoEdit) edit = NULL;
    g_autoptr(WaytatorVideoState) state = NULL;
    g_autoptr(WaytatorVideoProfile) profile = test_profile();
    g_autoptr(GPtrArray) frames = NULL;
    g_autofree char *output = NULL;
    guint seen[3] = { 0 };
    guint segments[2];
    guint shown[2];

    edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
    waytator_video_edit_set(edit, 0, 5000000, &slow, WAYTATOR_VIDEO_FIELD_SPEED);
    waytator_video_edit_set(edit, flip, 5000000, &mirrored, WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL);
    if (with_box)
      add_box(edit, WAYTATOR_TOOL_RECTANGLE, (GdkRGBA) { 1, 1, 1, 1 }, white_box, 0, 5000000);
    state = waytator_video_edit_get_state(edit);
    waytator_video_state_frame_at(state, flip - 10000, &segments[0], &shown[0]);
    waytator_video_state_frame_at(state, flip + 10000, &segments[1], &shown[1]);
    g_assert_cmpuint(shown[0], ==, shown[1]);
    g_assert_cmpuint(segments[0], !=, segments[1]);

    profile->encoder = WAYTATOR_VIDEO_ENCODER_SOFTWARE;
    profile->quality = 95;
    g_assert_true(export_to(source, state, profile, "mp4", &output));
    frames = read_frames(output);
    for (guint i = 0; i < 12; i++)
      check_annotated(g_ptr_array_index(frames, i), state, llround(i * 1e6 / 30), FALSE, seen);
    g_unlink(output);
  }
  g_unlink(input);
}

//white is as bright as the video's own range has it, and red as its matrix has it, whatever encodes them
static void
test_annotated_colours(gconstpointer data)
{
  const WaytatorVideoEncoder encoder = GPOINTER_TO_INT(data);
  static const struct {
    TestVideo video;
    //what the export says about its colours
    enum AVColorSpace space;
    enum AVColorRange range;
    int white[3];
    int red[3];
  } tests[] = {
    { { .space = AVCOL_SPC_BT709, .range = AVCOL_RANGE_MPEG },
      AVCOL_SPC_BT709, AVCOL_RANGE_MPEG, { 235, 128, 128 }, { 63, 102, 240 } },
    { { .turns = 0 },
      AVCOL_SPC_UNSPECIFIED, AVCOL_RANGE_UNSPECIFIED, { 235, 128, 128 }, { 81, 90, 240 } },
    { { .space = AVCOL_SPC_BT709, .range = AVCOL_RANGE_JPEG },
      AVCOL_SPC_BT709, AVCOL_RANGE_JPEG, { 255, 128, 128 }, { 54, 99, 255 } },
    //one in red, green and blue is made YUV on the way, and doesn't say it is still the former
    { { .lossless = TRUE, .rgb = TRUE, .range = AVCOL_RANGE_JPEG },
      AVCOL_SPC_SMPTE170M, AVCOL_RANGE_MPEG, { 235, 128, 128 }, { 81, 90, 240 } },
  };

  if (skip_without_range())
    return;

  for (guint i = 0; i < G_N_ELEMENTS(tests); i++) {
    g_autofree char *input = make_video_with(&tests[i].video);
    g_autoptr(GError) error = NULL;
    g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
    g_autoptr(WaytatorVideoEdit) edit = NULL;
    g_autoptr(WaytatorVideoState) state = NULL;
    g_autoptr(WaytatorVideoProfile) profile = test_profile();
    g_autoptr(GPtrArray) frames = NULL;
    g_autofree char *output = NULL;

    g_assert_no_error(error);
    edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
    add_box(edit, WAYTATOR_TOOL_RECTANGLE, (GdkRGBA) { 1, 1, 1, 1 }, white_box, 0, 2 * G_USEC_PER_SEC);
    add_box(edit, WAYTATOR_TOOL_RECTANGLE, (GdkRGBA) { 1, 0, 0, 1 }, black_box, 0, 2 * G_USEC_PER_SEC);
    state = waytator_video_edit_get_state(edit);
    profile->encoder = encoder;
    profile->quality = 95;
    g_assert_true(export_to(source, state, profile, "mp4", &output));

    frames = read_frames(output);
    for (guint frame = 0; frame < frames->len; frame += 10) {
      const AVFrame *yuv = g_ptr_array_index(frames, frame);

      //a full range one can come back as that in its format alone
      if (yuv->format != AV_PIX_FMT_YUVJ420P)
        g_assert_cmpint(yuv->format, ==, AV_PIX_FMT_YUV420P);
      if (tests[i].range != AVCOL_RANGE_UNSPECIFIED)
        g_assert_cmpint(yuv->color_range, ==, tests[i].range);
      g_assert_cmpint(yuv->colorspace, ==, tests[i].space);
      for (int plane = 0; plane < 3; plane++) {
        const int sub = plane > 0 ? 2 : 1;
        const guint8 white = yuv->data[plane][50 / sub * yuv->linesize[plane] + 70 / sub];
        const guint8 red = yuv->data[plane][190 / sub * yuv->linesize[plane] + 255 / sub];

        g_assert_cmpint(abs(white - tests[i].white[plane]), <=, 2);
        g_assert_cmpint(abs(red - tests[i].red[plane]), <=, 2);
      }
    }
    g_unlink(output);
    g_unlink(input);
  }
}

//a GIF has its annotations either way it is made, in colours of their own that nothing in the video has
static void
test_annotated_gif(gconstpointer data)
{
  const gboolean with_gifski = GPOINTER_TO_INT(data);
  g_autofree char *input = make_video_with(&(TestVideo) { .lossless = TRUE, .counted = TRUE });
  g_autofree char *path = g_strdup(g_getenv("PATH"));
  g_autofree char *folder = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *output = NULL;
  gboolean exported;

  g_assert_no_error(error);
  edit = make_annotated_edit(source, 1);
  state = waytator_video_edit_get_state(edit);
  profile->codec = WAYTATOR_VIDEO_CODEC_GIF;
  profile->max_rate = 10;

  folder = g_dir_make_tmp("waytator-test-gifski-XXXXXX", &error);
  g_assert_no_error(error);
  if (with_gifski) {
    //in its place one that puts the frames it is given in the output one after the other. PNGs in a row are read as a
    //video again
    g_autofree char *script = g_build_filename(folder, "gifski", NULL);

    g_assert_true(g_file_set_contents(script,
                                      "#!/bin/sh\n"
                                      "while [ \"$1\" != --output ]; do shift; done\n"
                                      "output=$2; shift 2\n"
                                      "exec cat \"$@\" > \"$output\"\n", -1, NULL));
    g_assert_cmpint(g_chmod(script, 0755), ==, 0);
    {
      g_autofree char *with = g_strconcat(folder, ":", path, NULL);

      g_setenv("PATH", with, TRUE);
    }
  } else {
    //without one, also where it is installed
    g_setenv("PATH", folder, TRUE);
  }
  exported = export_to(source, state, profile, with_gifski ? "png" : "gif", &output);
  g_setenv("PATH", path, TRUE);
  g_assert_true(exported);

  profile->encoder = WAYTATOR_VIDEO_ENCODER_SOFTWARE;
  check_annotated_file(output, state, profile);
  if (with_gifski) {
    g_autofree char *script = g_build_filename(folder, "gifski", NULL);

    g_unlink(script);
  }
  g_rmdir(folder);
  g_unlink(output);
  g_unlink(input);
}

//a flat annotation keeps its colour in a GIF of a video that has every other one, though it never changes and the video
//does all the time
static void
test_annotated_gif_busy(void)
{
  g_autofree char *input = make_video_with(&(TestVideo) { .lossless = TRUE, .busy = TRUE });
  g_autofree char *path = g_strdup(g_getenv("PATH"));
  g_autofree char *folder = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autoptr(GPtrArray) frames = NULL;
  g_autofree char *output = NULL;
  gboolean exported;

  g_assert_no_error(error);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
  add_box(edit, WAYTATOR_TOOL_RECTANGLE, (GdkRGBA) { 1, 1, 1, 1 }, white_box, 0, 2 * G_USEC_PER_SEC);
  add_box(edit, WAYTATOR_TOOL_RECTANGLE, (GdkRGBA) { 1, 0, 0, 1 }, black_box, 0, 2 * G_USEC_PER_SEC);
  state = waytator_video_edit_get_state(edit);
  profile->codec = WAYTATOR_VIDEO_CODEC_GIF;

  //gifski picks its colours itself, so it is left out where it is installed
  folder = g_dir_make_tmp("waytator-test-gif-XXXXXX", &error);
  g_assert_no_error(error);
  g_setenv("PATH", folder, TRUE);
  exported = export_to(source, state, profile, "gif", &output);
  g_setenv("PATH", path, TRUE);
  g_assert_true(exported);

  frames = read_frames(output);
  for (guint i = 0; i < frames->len; i++) {
    AVFrame *rgb = to_rgb(g_ptr_array_index(frames, i));

    for (int box = 0; box < 2; box++) {
      const WaytatorPoint *corners = box == 0 ? white_box : black_box;
      const double wanted[] = { 255, box == 0 ? 255 : 0, box == 0 ? 255 : 0 };
      double sums[3] = { 0 };
      double off = 0;
      int n = 0;

      for (int y = (int) corners[0].y + 3; y < (int) corners[1].y - 3; y++) {
        for (int x = (int) corners[0].x + 3; x < (int) corners[1].x - 3; x++, n++) {
          for (int c = 0; c < 3; c++) {
            const guint8 value = rgb->data[0][y * rgb->linesize[0] + x * 3 + c];

            sums[c] += value;
            off = MAX(off, fabs(value - wanted[c]));
          }
        }
      }
      g_test_message("frame %u, box %d: %.1f, %.1f, %.1f, at most %.0f off", i, box,
                     sums[0] / n, sums[1] / n, sums[2] / n, off);
      g_assert_cmpfloat(off, <=, 4);
    }
    av_frame_free(&rgb);
  }
  g_rmdir(folder);
  g_unlink(output);
  g_unlink(input);
}

//the mode an export lands with, written to path in place of replaces
static int
export_mode(WaytatorVideoSource        *source,
            WaytatorVideoState         *state,
            const WaytatorVideoProfile *profile,
            const char                 *path,
            const char                 *replaces)
{
  g_autoptr(GError) error = NULL;
  GStatBuf info;

  g_assert_true(waytator_video_export(source, state, profile, path, replaces, NULL, NULL, NULL, &error));
  g_assert_no_error(error);
  g_assert_cmpint(g_stat(path, &info), ==, 0);
  return info.st_mode & 0777;
}

static void
test_permissions(void)
{
  g_autofree char *input = make_video(0);
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorVideoSource) source = waytator_video_source_open(input, NULL, &error);
  g_autoptr(WaytatorVideoEdit) edit = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(WaytatorVideoProfile) profile = test_profile();
  g_autofree char *folder = g_dir_make_tmp("waytator-test-export-XXXXXX", &error);
  g_autofree char *copy = NULL;
  g_autofree char *original = NULL;
  g_autofree char *renamed = NULL;
  mode_t mask;

  g_assert_no_error(error);
  edit = waytator_video_edit_new(waytator_video_source_get_frames(source), WIDTH, HEIGHT, FALSE);
  state = waytator_video_edit_get_state(edit);
  profile->encoder = WAYTATOR_VIDEO_ENCODER_SOFTWARE;
  copy = g_build_filename(folder, "copy.mp4", NULL);
  original = g_build_filename(folder, "original.mp4", NULL);
  renamed = g_build_filename(folder, "original.webm", NULL);
  mask = umask(022);

  //a new file is open to others like a recording, not kept to us alone
  g_assert_cmpint(export_mode(source, state, profile, copy, NULL), ==, 0644);

  //one written over keeps the mode the old one had
  g_assert_true(g_file_set_contents(original, "", 0, NULL));
  g_assert_cmpint(g_chmod(original, 0640), ==, 0);
  g_assert_cmpint(export_mode(source, state, profile, original, NULL), ==, 0640);

  //and so does one taking the place of another under a new name
  g_assert_cmpint(g_chmod(original, 0604), ==, 0);
  g_assert_cmpint(export_mode(source, state, profile, renamed, original), ==, 0604);

  umask(mask);
  g_unlink(copy);
  g_unlink(original);
  g_unlink(renamed);
  g_rmdir(folder);
  g_unlink(input);
}

int
main(int   argc,
     char *argv[])
{
  nvidia = fake_nvidia_wanted(&argc, &argv);
  g_test_init(&argc, &argv, NULL);

  if (nvidia) {
    g_autofree char *folder = g_dir_make_tmp("waytator-test-export-nvidia-XXXXXX", NULL);
    int result;

    fake_nvidia_start(folder);
    g_test_add_data_func("/video-export/transforms/nvidia",
                         GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_AUTO), test_transforms);
    g_test_add_func("/video-export/crop-and-speed/nvidia", test_crop_and_speed);
    g_test_add_data_func("/video-export/size-limit/nvidia",
                         GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_HARDWARE), test_size_limit);
    for (guint i = 0; i < G_N_ELEMENTS(annotated_cases); i++) {
      if (annotated_cases[i].encoder == WAYTATOR_VIDEO_ENCODER_AUTO) {
        g_autofree char *path = g_strconcat("/video-export/annotated/nvidia/", annotated_cases[i].name, NULL);

        g_test_add_data_func(path, &annotated_cases[i], test_annotated);
      }
    }
    result = g_test_run();
    g_rmdir(folder);
    return result;
  }

  g_test_add_data_func("/video-export/transforms/software",
                       GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_SOFTWARE), test_transforms);
  g_test_add_data_func("/video-export/transforms/automatic",
                       GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_AUTO), test_transforms);
  g_test_add_func("/video-export/transforms/decoded-in-memory", test_decoded_in_memory);
  g_test_add_data_func("/video-export/transforms/padded/software",
                       GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_SOFTWARE), test_padded);
  g_test_add_data_func("/video-export/transforms/padded/automatic",
                       GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_AUTO), test_padded);
  g_test_add_func("/video-export/crop-and-speed", test_crop_and_speed);
  g_test_add_data_func("/video-export/sound/aac", GINT_TO_POINTER(WAYTATOR_VIDEO_SOUND_AAC), test_sound);
  g_test_add_data_func("/video-export/sound/opus", GINT_TO_POINTER(WAYTATOR_VIDEO_SOUND_OPUS), test_sound);
  g_test_add_data_func("/video-export/size-limit",
                       GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_SOFTWARE), test_size_limit);
  g_test_add_func("/video-export/next-encoder", test_next_encoder);
  g_test_add_func("/video-export/gif", test_gif);
  g_test_add_data_func("/video-export/gif/colours/plain", GINT_TO_POINTER(FALSE), test_gif_colours);
  g_test_add_data_func("/video-export/gif/colours/mirrored", GINT_TO_POINTER(TRUE), test_gif_colours);
  g_test_add_func("/video-export/flipped-while-held", test_flipped_while_held);
  g_test_add_func("/video-export/permissions", test_permissions);
  for (guint i = 0; i < G_N_ELEMENTS(annotated_cases); i++) {
    g_autofree char *path = g_strconcat("/video-export/annotated/", annotated_cases[i].name, NULL);

    g_test_add_data_func(path, &annotated_cases[i], test_annotated);
  }
  g_test_add_data_func("/video-export/annotated/colours/software",
                       GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_SOFTWARE), test_annotated_colours);
  g_test_add_data_func("/video-export/annotated/colours/automatic",
                       GINT_TO_POINTER(WAYTATOR_VIDEO_ENCODER_AUTO), test_annotated_colours);
  g_test_add_data_func("/video-export/annotated/gif/palette", GINT_TO_POINTER(FALSE), test_annotated_gif);
  g_test_add_data_func("/video-export/annotated/gif/gifski", GINT_TO_POINTER(TRUE), test_annotated_gif);
  g_test_add_func("/video-export/annotated/gif/busy", test_annotated_gif_busy);

  return g_test_run();
}
