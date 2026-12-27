#include "video-file-test.h"

#include <glib/gstdio.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <string.h>

#include "waytator-recorded-keys.h"

void
test_write_gray_video(const char *path,
                      int         width,
                      int         height,
                      const char *recorded)
{
  const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
  AVCodecContext *encoder = avcodec_alloc_context3(codec);
  AVFormatContext *output = NULL;
  AVPacket *packet = av_packet_alloc();
  AVFrame *frame = av_frame_alloc();
  AVStream *stream;

  if (g_file_test(path, G_FILE_TEST_EXISTS))
    g_unlink(path);
  g_assert_nonnull(codec);
  encoder->width = frame->width = width;
  encoder->height = frame->height = height;
  encoder->pix_fmt = AV_PIX_FMT_YUV420P;
  frame->format = AV_PIX_FMT_YUV420P;
  encoder->time_base = (AVRational) { 1, TEST_VIDEO_RATE };
  encoder->framerate = (AVRational) { TEST_VIDEO_RATE, 1 };
  encoder->gop_size = 10;
  g_assert_cmpint(avformat_alloc_output_context2(&output, NULL, "matroska", path), >=, 0);
  encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  g_assert_cmpint(avcodec_open2(encoder, codec, NULL), >=, 0);
  stream = avformat_new_stream(output, NULL);
  stream->time_base = encoder->time_base;
  stream->avg_frame_rate = encoder->framerate;
  g_assert_cmpint(avcodec_parameters_from_context(stream->codecpar, encoder), >=, 0);
  if (recorded != NULL)
    av_dict_set(&output->metadata, WAYTATOR_RECORDED_KEYS_TAG, recorded, 0);
  g_assert_cmpint(avio_open(&output->pb, path, AVIO_FLAG_WRITE), >=, 0);
  g_assert_cmpint(avformat_write_header(output, NULL), >=, 0);
  g_assert_cmpint(av_frame_get_buffer(frame, 0), >=, 0);

  for (int i = 0; i <= TEST_VIDEO_FRAMES; i++) {
    if (i < TEST_VIDEO_FRAMES) {
      g_assert_cmpint(av_frame_make_writable(frame), >=, 0);
      memset(frame->data[0], 60 + i, (gsize) frame->linesize[0] * height);
      memset(frame->data[1], 128, (gsize) frame->linesize[1] * height / 2);
      memset(frame->data[2], 128, (gsize) frame->linesize[2] * height / 2);
      frame->pts = i;
    }
    g_assert_cmpint(avcodec_send_frame(encoder, i < TEST_VIDEO_FRAMES ? frame : NULL), >=, 0);
    while (avcodec_receive_packet(encoder, packet) == 0) {
      av_packet_rescale_ts(packet, encoder->time_base, stream->time_base);
      packet->duration = av_rescale_q(1, encoder->time_base, stream->time_base);
      g_assert_cmpint(av_interleaved_write_frame(output, packet), >=, 0);
    }
  }
  g_assert_cmpint(av_write_trailer(output), >=, 0);
  avio_closep(&output->pb);
  avformat_free_context(output);
  avcodec_free_context(&encoder);
  av_packet_free(&packet);
  av_frame_free(&frame);
}
