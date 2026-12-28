#include <libavutil/pixdesc.h>
#include <math.h>

#include "waytator-stroke.h"
#include "waytator-video-compose.h"
#include "waytator-video-edit.h"
#include "waytator-video-overlay.h"
#include "waytator-video-place.h"

#define SOURCE_WIDTH 320
#define SOURCE_HEIGHT 240

static const enum AVPixelFormat formats[] = {
  AV_PIX_FMT_NV12,
  AV_PIX_FMT_YUV420P,
  AV_PIX_FMT_RGBA,
  AV_PIX_FMT_RGB24,
};

//----- frames to draw on

//one color of a frame, read a pixel at a time
typedef struct {
  guint8 *data;
  int stride;
  int step;
  int sub;
  int width;
  int height;
} Plane;

static guint
get_planes(const AVFrame *frame,
           Plane          planes[4])
{
  const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(frame->format);

  for (int i = 0; i < descriptor->nb_components; i++) {
    const AVComponentDescriptor *component = &descriptor->comp[i];
    const int sub = i > 0 && descriptor->log2_chroma_w > 0 ? 2 : 1;

    planes[i] = (Plane) {
      frame->data[component->plane] + component->offset,
      frame->linesize[component->plane],
      component->step,
      sub,
      (frame->width + sub - 1) / sub,
      (frame->height + sub - 1) / sub,
    };
  }
  return descriptor->nb_components;
}

static guint8 *
pixel_at(const Plane *plane,
         int          x,
         int          y)
{
  return plane->data + (ptrdiff_t) y * plane->stride + (ptrdiff_t) x * plane->step;
}

//uneven blocks, each at a level of its own, with noise on top: the cells of a blur come out far apart, and one that is
//off by a pixel doesn't come out the same. upward has the rows bottom to top in memory, as ffmpeg's vflip leaves them
static AVFrame *
make_frame(enum AVPixelFormat format,
           int                width,
           int                height,
           gboolean           upward)
{
  AVFrame *frame = av_frame_alloc();
  g_autoptr(GRand) random = g_rand_new_with_seed(7);
  Plane planes[4];
  guint n_planes;

  frame->format = format;
  frame->width = width;
  frame->height = height;
  g_assert_cmpint(av_frame_get_buffer(frame, 0), >=, 0);
  if (upward) {
    for (int i = 0; i < 3 && frame->data[i] != NULL; i++) {
      const int rows = i > 0 ? (height + 1) / 2 : height;

      frame->data[i] += (ptrdiff_t) (rows - 1) * frame->linesize[i];
      frame->linesize[i] = -frame->linesize[i];
    }
  }

  n_planes = get_planes(frame, planes);
  for (guint i = 0; i < n_planes; i++) {
    for (int y = 0; y < planes[i].height; y++) {
      for (int x = 0; x < planes[i].width; x++) {
        const guint block = (guint) (x * planes[i].sub / 22) * 7919u
                          + (guint) (y * planes[i].sub / 26) * 104729u
                          + i * 31u;

        *pixel_at(&planes[i], x, y) = i == 3 ? 255 : 30 + block * 2654435761u % 180 + g_rand_int_range(random, 0, 30);
      }
    }
  }
  return frame;
}

static AVFrame *
copy_frame(const AVFrame *frame)
{
  AVFrame *copy = av_frame_alloc();

  copy->format = frame->format;
  copy->width = frame->width;
  copy->height = frame->height;
  g_assert_cmpint(av_frame_get_buffer(copy, 0), >=, 0);
  g_assert_cmpint(av_frame_copy(copy, frame), >=, 0);
  return copy;
}

//a frame as the source gave it, for its tags alone
static AVFrame *
make_decoded(enum AVPixelFormat format,
             int                width,
             int                height,
             enum AVColorSpace  space,
             enum AVColorRange  range)
{
  AVFrame *decoded = av_frame_alloc();

  decoded->format = format;
  decoded->width = width;
  decoded->height = height;
  decoded->colorspace = space;
  decoded->color_range = range;
  return decoded;
}

//how many pixels of two frames differ
static guint
count_changes(const AVFrame *first,
              const AVFrame *second)
{
  Plane ours[4];
  Plane theirs[4];
  const guint n_planes = get_planes(first, ours);
  guint n = 0;

  get_planes(second, theirs);
  for (guint i = 0; i < n_planes; i++) {
    for (int y = 0; y < ours[i].height; y++) {
      for (int x = 0; x < ours[i].width; x++)
        n += *pixel_at(&ours[i], x, y) != *pixel_at(&theirs[i], x, y);
    }
  }
  return n;
}

//----- objects and where they go

static WaytatorVideoState *
make_state(int                      rotation,
           const WaytatorVideoCrop *crop)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(1);
  g_autoptr(WaytatorVideoEdit) edit = NULL;

  frames->keyframe[0] = TRUE;
  frames->duration = WAYTATOR_VIDEO_SECOND;
  frames->rate_num = 10;
  frames->rate_den = 1;
  edit = waytator_video_edit_new(frames, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
  if (crop != NULL)
    waytator_video_edit_set_crop(edit, crop);
  waytator_video_edit_set_rotation(edit, rotation);
  return waytator_video_edit_get_state(edit);
}

static WaytatorVideoPlace
make_place(int                      rotation,
           int                      flips,
           const WaytatorVideoCrop *crop,
           int                      width,
           int                      height)
{
  g_autoptr(WaytatorVideoState) state = make_state(rotation, crop);
  const WaytatorVideoSegment segment = { .flip_horizontal = flips & 1, .flip_vertical = (flips & 2) != 0 };

  return waytator_video_place_new_output(state, &segment, 0, 0, width, height);
}

static WaytatorStroke *
make_shape(WaytatorTool tool,
           double       width,
           GdkRGBA      color,
           GdkRGBA      fill,
           int          blur_type,
           double       x1,
           double       y1,
           double       x2,
           double       y2)
{
  WaytatorStroke *stroke = waytator_stroke_new(tool, width, &color, &fill, blur_type);

  waytator_stroke_add_point(stroke, x1, y1);
  waytator_stroke_add_point(stroke, x2, y2);
  return stroke;
}

static void
add_stroke(GArray         *objects,
           WaytatorStroke *stroke)
{
  g_autoptr(WaytatorVideoObject) object = waytator_video_object_new(stroke);

  waytator_video_objects_add(objects, objects->len + 1, 0, WAYTATOR_VIDEO_SECOND, object);
}

static void
add_blur(GArray  *objects,
         double   width,
         gboolean mosaic,
         double   x1,
         double   y1,
         double   x2,
         double   y2)
{
  const GdkRGBA black = { 0, 0, 0, 1 };

  add_stroke(objects, make_shape(WAYTATOR_TOOL_BLUR, width, black, black, mosaic ? 1 : 0, x1, y1, x2, y2));
}

//a box filled with one solid color all over, its outline too
static void
add_fill(GArray *objects,
         GdkRGBA color,
         double  x1,
         double  y1,
         double  x2,
         double  y2)
{
  add_stroke(objects, make_shape(WAYTATOR_TOOL_RECTANGLE, 2, color, color, 0, x1, y1, x2, y2));
}

static void
draw(WaytatorVideoComposer    *composer,
     AVFrame                  *frame,
     const AVFrame            *decoded,
     const WaytatorVideoPlace *place,
     const GArray             *objects)
{
  g_autoptr(GError) error = NULL;

  g_assert_true(waytator_video_composer_draw(composer, frame, decoded, place, objects, &error));
  g_assert_no_error(error);
}

//----- drawings

//every pixel against the layers put over it one by one in floating point, in the frame's own colors
static void
check_blend(enum AVPixelFormat format,
            gboolean           upward,
            enum AVColorSpace  space,
            enum AVColorRange  range,
            int                rotation,
            int                flips,
            int                width,
            int                height,
            gboolean           inside)
{
  g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
  const WaytatorVideoPlace place = make_place(rotation, flips, NULL, width, height);
  g_autoptr(GArray) objects = waytator_video_objects_new();
  const double red = space == AVCOL_SPC_BT709 ? 0.2126 : 0.299;
  const double blue = space == AVCOL_SPC_BT709 ? 0.0722 : 0.114;
  const double green = 1.0 - red - blue;
  const gboolean full = range == AVCOL_RANGE_JPEG;
  const gboolean rgb = (av_pix_fmt_desc_get(format)->flags & AV_PIX_FMT_FLAG_RGB) != 0;
  AVFrame *decoded = make_decoded(AV_PIX_FMT_NV12, SOURCE_WIDTH, SOURCE_HEIGHT, space, range);
  AVFrame *frame = make_frame(format, width, height, upward);
  AVFrame *before = copy_frame(frame);
  //red, green, blue and alpha of everything drawn, multiplied by the alpha, from 0 to 1
  g_autofree double *drawn = g_new0(double, (gsize) width * height * 4);
  Plane planes[4];
  Plane old[4];
  guint n_planes;
  guint n_drawn = 0;

  //see-through, one over the other, and across the edge of the picture or with all of it inside
  if (!inside)
    add_stroke(objects, make_shape(WAYTATOR_TOOL_RECTANGLE, 7, (GdkRGBA) { 0.9, 0.1, 0.2, 0.6 },
                                   (GdkRGBA) { 0.1, 0.9, 0.3, 0.4 }, 0, -20, 31, 101, 97));
  add_stroke(objects, make_shape(WAYTATOR_TOOL_CIRCLE, 5, (GdkRGBA) { 1, 1, 1, 1 }, (GdkRGBA) { 0, 0, 0, 0.7 }, 0,
                                 63, 55, 203, 171));
  add_stroke(objects, make_shape(WAYTATOR_TOOL_ARROW, 9, (GdkRGBA) { 0.1, 0.3, 1, 1 }, (GdkRGBA) { 0 }, 0,
                                 40, 200, 315, 235));
  draw(composer, frame, decoded, &place, objects);

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);
    g_autoptr(WaytatorVideoLayer) layer = waytator_video_layer_new(waytator_video_object_get_stroke(placed->object),
                                                                   &place);

    g_assert_nonnull(layer);
    for (int y = 0; y < cairo_image_surface_get_height(layer->surface); y++) {
      const guint32 *row = (const guint32 *) (cairo_image_surface_get_data(layer->surface)
                                              + (gsize) y * cairo_image_surface_get_stride(layer->surface));

      for (int x = 0; x < cairo_image_surface_get_width(layer->surface); x++) {
        const double alpha = (row[x] >> 24) / 255.0;
        double *under;

        if (layer->x + x < 0 || layer->x + x >= width || layer->y + y < 0 || layer->y + y >= height)
          continue;
        under = drawn + ((gsize) (layer->y + y) * width + layer->x + x) * 4;
        for (int c = 0; c < 3; c++)
          under[c] = under[c] * (1.0 - alpha) + ((row[x] >> (16 - 8 * c)) & 0xff) / 255.0;
        under[3] = under[3] * (1.0 - alpha) + alpha;
      }
    }
  }

  n_planes = get_planes(frame, planes);
  get_planes(before, old);
  for (guint i = 0; i < n_planes; i++) {
    for (int y = 0; y < planes[i].height; y++) {
      for (int x = 0; x < planes[i].width; x++) {
        const int sub = planes[i].sub;
        double sum[4] = { 0 };
        double expected;

        for (int n = 0; n < sub * sub; n++) {
          const int column = MIN(x * sub + n % sub, width - 1);
          const int row = MIN(y * sub + n / sub, height - 1);

          for (int c = 0; c < 4; c++)
            sum[c] += drawn[((gsize) row * width + column) * 4 + c] / (sub * sub);
        }
        if (sum[3] == 0.0) {
          g_assert_cmpint(*pixel_at(&planes[i], x, y), ==, *pixel_at(&old[i], x, y));
          continue;
        }
        n_drawn++;

        if (rgb) {
          expected = i == 3 ? 255.0 : sum[i] * 255.0;
        } else {
          const double luma = red * sum[0] + green * sum[1] + blue * sum[2];

          if (i == 0)
            expected = luma * (full ? 255.0 : 219.0) + (full ? 0.0 : 16.0) * sum[3];
          else
            expected = (i == 1 ? (sum[2] - luma) / (1.0 - blue) : (sum[0] - luma) / (1.0 - red))
                     * (full ? 127.5 : 112.0) + 128.0 * sum[3];
        }
        if (i != 3)
          expected += *pixel_at(&old[i], x, y) * (1.0 - sum[3]);
        g_assert_cmpfloat(fabs(CLAMP(expected, 0.0, 255.0) - *pixel_at(&planes[i], x, y)), <, 2.6);
      }
    }
  }
  g_assert_cmpint(n_drawn, >, width * height / 6);

  av_frame_free(&decoded);
  av_frame_free(&before);
  av_frame_free(&frame);
}

static void
test_blend(void)
{
  for (guint i = 0; i < G_N_ELEMENTS(formats); i++) {
    for (int way = 0; way < 4; way++) {
      const gboolean upward = way & 1;
      const gboolean inside = way >= 2;

      check_blend(formats[i], upward, AVCOL_SPC_SMPTE170M, AVCOL_RANGE_MPEG, 0, 0, 320, 240, inside);
      check_blend(formats[i], upward, AVCOL_SPC_BT709, AVCOL_RANGE_MPEG, 1, 2, 180, 240, inside);
      check_blend(formats[i], upward, AVCOL_SPC_BT709, AVCOL_RANGE_JPEG, 2, 3, 326, 250, inside);
      //nothing makes a frame of an odd size today, but its last row and column are drawn on all the same
      check_blend(formats[i], upward, AVCOL_SPC_SMPTE170M, AVCOL_RANGE_JPEG, 0, 1, 321, 243, inside);
    }
  }
}

typedef struct {
  const char *name;
  //the picture that was decoded
  enum AVPixelFormat format;
  int width;
  int height;
  enum AVColorSpace space;
  enum AVColorRange range;
  //what white, and then red, has to be on the frame
  guint8 white[3];
  guint8 red[3];
} ColorCase;

//the values are the ones BT.601, BT.709 and BT.2020 give, worked out by hand
static const ColorCase color_cases[] = {
  { "untagged-sd", AV_PIX_FMT_YUV420P, 720, 576, AVCOL_SPC_UNSPECIFIED, AVCOL_RANGE_UNSPECIFIED,
    { 235, 128, 128 }, { 81, 90, 240 } },
  { "untagged-hd", AV_PIX_FMT_YUV420P, 1280, 534, AVCOL_SPC_UNSPECIFIED, AVCOL_RANGE_UNSPECIFIED,
    { 235, 128, 128 }, { 63, 102, 240 } },
  { "untagged-tall", AV_PIX_FMT_YUV420P, 608, 1080, AVCOL_SPC_UNSPECIFIED, AVCOL_RANGE_UNSPECIFIED,
    { 235, 128, 128 }, { 63, 102, 240 } },
  { "sd-tagged-709", AV_PIX_FMT_NV12, 320, 240, AVCOL_SPC_BT709, AVCOL_RANGE_MPEG,
    { 235, 128, 128 }, { 63, 102, 240 } },
  { "hd-tagged-601", AV_PIX_FMT_NV12, 1920, 1080, AVCOL_SPC_SMPTE170M, AVCOL_RANGE_MPEG,
    { 235, 128, 128 }, { 81, 90, 240 } },
  { "2020", AV_PIX_FMT_YUV420P10, 3840, 2160, AVCOL_SPC_BT2020_NCL, AVCOL_RANGE_MPEG,
    { 235, 128, 128 }, { 74, 97, 240 } },
  { "full-range", AV_PIX_FMT_YUV420P, 1920, 1080, AVCOL_SPC_BT709, AVCOL_RANGE_JPEG,
    { 255, 128, 128 }, { 54, 99, 255 } },
  { "full-range-by-format", AV_PIX_FMT_YUVJ420P, 640, 480, AVCOL_SPC_UNSPECIFIED, AVCOL_RANGE_UNSPECIFIED,
    { 255, 128, 128 }, { 76, 85, 255 } },
  //the scale filter turns these into BT.601 in limited range, however big they are and whatever they are tagged as
  { "rgb", AV_PIX_FMT_GBRP, 1920, 1080, AVCOL_SPC_RGB, AVCOL_RANGE_JPEG,
    { 235, 128, 128 }, { 81, 90, 240 } },
};

static void
test_colors(gconstpointer data)
{
  const ColorCase *test = data;
  const WaytatorVideoPlace place = make_place(0, 0, NULL, SOURCE_WIDTH, SOURCE_HEIGHT);
  AVFrame *decoded = make_decoded(test->format, test->width, test->height, test->space, test->range);

  for (int red = 0; red < 2; red++) {
    const GdkRGBA color = { 1, red ? 0 : 1, red ? 0 : 1, 1 };
    const guint8 *expected = red ? test->red : test->white;

    for (guint i = 0; i < 2; i++) {
      g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
      g_autoptr(GArray) objects = waytator_video_objects_new();
      AVFrame *frame = make_frame(formats[i], SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
      Plane planes[4];

      add_fill(objects, color, 50, 50, 150, 150);
      draw(composer, frame, decoded, &place, objects);
      get_planes(frame, planes);
      for (int c = 0; c < 3; c++)
        g_assert_cmpint(abs(*pixel_at(&planes[c], 100 / planes[c].sub, 100 / planes[c].sub) - expected[c]), <=, 1);
      av_frame_free(&frame);
    }
  }
  av_frame_free(&decoded);
}

//a video can say its colors are others from some frame on. the same red is then something else on the frame
static void
test_colors_change(void)
{
  g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
  g_autoptr(GArray) objects = waytator_video_objects_new();
  const WaytatorVideoPlace place = make_place(0, 0, NULL, SOURCE_WIDTH, SOURCE_HEIGHT);
  static const struct {
    enum AVColorSpace space;
    enum AVColorRange range;
    guint8 red[3];
  } parts[] = {
    { AVCOL_SPC_BT709, AVCOL_RANGE_MPEG, { 63, 102, 240 } },
    { AVCOL_SPC_SMPTE170M, AVCOL_RANGE_MPEG, { 81, 90, 240 } },
    { AVCOL_SPC_SMPTE170M, AVCOL_RANGE_JPEG, { 76, 85, 255 } },
  };

  add_fill(objects, (GdkRGBA) { 1, 0, 0, 1 }, 50, 50, 150, 150);
  for (guint i = 0; i < G_N_ELEMENTS(parts); i++) {
    AVFrame *decoded = make_decoded(AV_PIX_FMT_YUV420P, SOURCE_WIDTH, SOURCE_HEIGHT, parts[i].space, parts[i].range);
    AVFrame *frame = make_frame(AV_PIX_FMT_YUV420P, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
    Plane planes[4];

    draw(composer, frame, decoded, &place, objects);
    get_planes(frame, planes);
    for (int c = 0; c < 3; c++)
      g_assert_cmpint(abs(*pixel_at(&planes[c], 100 / planes[c].sub, 100 / planes[c].sub) - parts[i].red[c]), <=, 1);
    av_frame_free(&frame);
    av_frame_free(&decoded);
  }
}

//a GIF is see-through in places. what is drawn there is as solid as it is anywhere, and its color stays its own
static void
test_see_through(void)
{
  g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
  g_autoptr(GArray) objects = waytator_video_objects_new();
  const WaytatorVideoPlace place = make_place(0, 0, NULL, SOURCE_WIDTH, SOURCE_HEIGHT);
  AVFrame *decoded = make_decoded(AV_PIX_FMT_BGRA, SOURCE_WIDTH, SOURCE_HEIGHT, AVCOL_SPC_RGB, AVCOL_RANGE_JPEG);
  AVFrame *frame = make_frame(AV_PIX_FMT_RGBA, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
  Plane planes[4];

  get_planes(frame, planes);
  for (int y = 0; y < SOURCE_HEIGHT; y++) {
    for (int x = 0; x < SOURCE_WIDTH; x++) {
      for (int c = 0; c < 4; c++)
        *pixel_at(&planes[c], x, y) = c == 3 ? (x < 160 ? 0 : 128) : 255;
    }
  }

  add_fill(objects, (GdkRGBA) { 1, 0, 0, 1 }, 20, 20, 300, 60);
  add_stroke(objects, make_shape(WAYTATOR_TOOL_RECTANGLE, 0, (GdkRGBA) { 0 }, (GdkRGBA) { 0, 0, 1, 0.5 }, 0,
                                 20, 100, 300, 140));
  draw(composer, frame, decoded, &place, objects);

  for (int half = 0; half < 2; half++) {
    const int x = half ? 240 : 80;
    //half see-through blue over nothing stays that blue, over half see-through white it is two parts to one
    const int blended[][4] = { { 0, 0, 255, 128 }, { 85, 85, 255, 192 } };

    for (int c = 0; c < 4; c++) {
      const int solid[] = { 255, 0, 0, 255 };

      g_assert_cmpint(abs(*pixel_at(&planes[c], x, 40) - solid[c]), <=, 1);
      g_assert_cmpint(abs(*pixel_at(&planes[c], x, 120) - blended[half][c]), <=, 2);
    }
    g_assert_cmpint(*pixel_at(&planes[3], x, 80), ==, half ? 128 : 0);
  }
  av_frame_free(&frame);
  av_frame_free(&decoded);
}

//the drawing made for one frame is used for the next only as long as the same things show in the same place
static void
test_changes(void)
{
  g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
  AVFrame *decoded = make_decoded(AV_PIX_FMT_NV12, SOURCE_WIDTH, SOURCE_HEIGHT, AVCOL_SPC_BT709, AVCOL_RANGE_MPEG);
  g_autoptr(GArray) nothing = waytator_video_objects_new();
  g_autoptr(GArray) one = waytator_video_objects_new();
  g_autoptr(GArray) two = NULL;

  add_fill(one, (GdkRGBA) { 1, 1, 1, 1 }, 10, 10, 60, 60);
  two = waytator_video_objects_copy(one);
  add_fill(two, (GdkRGBA) { 0, 0, 0, 1 }, 200, 150, 280, 200);

  for (int step = 0; step < 8; step++) {
    const GArray *shown[] = { one, one, two, nothing, two, one, one, NULL };
    //mirrored from the seventh on, which takes the first one to the other side
    const gboolean mirrored = step >= 6;
    const WaytatorVideoPlace place = make_place(0, mirrored ? 1 : 0, NULL, SOURCE_WIDTH, SOURCE_HEIGHT);
    g_autoptr(WaytatorVideoComposer) fresh = waytator_video_composer_new();
    AVFrame *frame = make_frame(AV_PIX_FMT_NV12, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
    AVFrame *before = copy_frame(frame);
    AVFrame *expected = copy_frame(frame);

    draw(composer, frame, decoded, &place, shown[step]);
    draw(fresh, expected, decoded, &place, shown[step]);
    g_assert_cmpint(count_changes(frame, expected), ==, 0);
    if (shown[step] == NULL || shown[step]->len == 0)
      g_assert_cmpint(count_changes(frame, before), ==, 0);
    else
      g_assert_cmpint(frame->data[0][35 * frame->linesize[0] + (mirrored ? 285 : 35)], ==, 235);
    av_frame_free(&frame);
    av_frame_free(&before);
    av_frame_free(&expected);
  }
  av_frame_free(&decoded);
}

//----- blurs

//what a blur makes of a frame by its own definition: the cell a pixel is in is found by going back to the source with
//it, and is the average of every pixel there is in it
static void
check_blur(enum AVPixelFormat       format,
           gboolean                 upward,
           gboolean                 mosaic,
           double                   strength,
           const WaytatorVideoCrop *crop,
           int                      rotation,
           int                      flips,
           const double             box[4])
{
  const int across = crop != NULL ? crop->width : SOURCE_WIDTH;
  const int down = crop != NULL ? crop->height : SOURCE_HEIGHT;
  //smaller than the source and not by the same amount each way, by which no pixel's middle lies just where two cells
  //meet: it could be in either, and which one is only down to rounding
  const int width = ((rotation % 2 == 1 ? down : across) * 4 / 5) & ~1;
  const int height = ((rotation % 2 == 1 ? across : down) * 3 / 4) & ~1;
  const WaytatorVideoPlace place = make_place(rotation, flips, crop, width, height);
  g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
  g_autoptr(GArray) objects = waytator_video_objects_new();
  AVFrame *decoded = make_decoded(AV_PIX_FMT_NV12, SOURCE_WIDTH, SOURCE_HEIGHT, AVCOL_SPC_BT709, AVCOL_RANGE_MPEG);
  AVFrame *frame = make_frame(format, width, height, upward);
  AVFrame *before = copy_frame(frame);
  double x1 = box[0];
  double y1 = box[1];
  double x2 = box[2];
  double y2 = box[3];
  int columns;
  int rows;
  Plane planes[4];
  Plane old[4];
  guint n_planes;

  add_blur(objects, strength, mosaic, box[0], box[1], box[2], box[3]);
  waytator_video_blur_get_cells(waytator_video_blur_get_level(waytator_video_object_get_stroke(
                                  waytator_video_objects_get(objects, 0)->object)),
                                SOURCE_WIDTH, SOURCE_HEIGHT, &columns, &rows);
  draw(composer, frame, decoded, &place, objects);

  waytator_video_place_point_to_target(&place, &x1, &y1);
  waytator_video_place_point_to_target(&place, &x2, &y2);
  n_planes = get_planes(frame, planes);
  get_planes(before, old);
  for (guint i = 0; i < n_planes; i++) {
    const int sub = planes[i].sub;
    g_autofree double *sums = g_new0(double, (gsize) columns * rows);
    g_autofree guint *counts = g_new0(guint, (gsize) columns * rows);
    guint n_covered = 0;

    for (int pass = 0; pass < 2; pass++) {
      for (int y = 0; y < planes[i].height; y++) {
        for (int x = 0; x < planes[i].width; x++) {
          double column = (x + 0.5) * sub;
          double row = (y + 0.5) * sub;
          double expected = 0.0;
          double weight = 0.0;
          int cell;

          waytator_video_place_point_to_source(&place, &column, &row);
          column = CLAMP(column * columns / SOURCE_WIDTH, 0.0, columns - 0.0001);
          row = CLAMP(row * rows / SOURCE_HEIGHT, 0.0, rows - 0.0001);
          cell = (int) row * columns + (int) column;
          if (pass == 0) {
            sums[cell] += *pixel_at(&old[i], x, y);
            counts[cell]++;
            continue;
          }

          //any part of the pixel in the box is enough
          if ((x + 1) * sub <= MIN(x1, x2) + 1e-5 || x * sub >= MAX(x1, x2) - 1e-5
              || (y + 1) * sub <= MIN(y1, y2) + 1e-5 || y * sub >= MAX(y1, y2) - 1e-5) {
            g_assert_cmpint(*pixel_at(&planes[i], x, y), ==, *pixel_at(&old[i], x, y));
            continue;
          }
          n_covered++;

          if (mosaic) {
            expected = sums[cell] / counts[cell];
            weight = 1.0;
          } else {
            const int left = (int) floor(column - 0.5);
            const int top = (int) floor(row - 0.5);

            for (int n = 0; n < 4; n++) {
              //past the last cell that shows, that one carries on
              int near_column = CLAMP(left + n % 2, 0, columns - 1);
              int near_row = CLAMP(top + n / 2, 0, rows - 1);
              const double part = (n % 2 ? column - 0.5 - left : 1.0 - (column - 0.5 - left))
                                * (n / 2 ? row - 0.5 - top : 1.0 - (row - 0.5 - top));

              if (counts[near_row * columns + near_column] == 0) {
                if (counts[(int) row * columns + near_column] == 0)
                  near_column = (int) column;
                if (counts[near_row * columns + near_column] == 0)
                  near_row = (int) row;
              }
              expected += part * sums[near_row * columns + near_column] / counts[near_row * columns + near_column];
              weight += part;
            }
          }
          g_assert_cmpfloat(fabs(weight - 1.0), <, 1e-6);
          g_assert_cmpfloat(fabs(expected - *pixel_at(&planes[i], x, y)), <, 2.0);
        }
      }
    }
    g_assert_cmpint(n_covered, >, 0);
  }

  av_frame_free(&frame);
  av_frame_free(&before);
  av_frame_free(&decoded);
}

static void
test_blur(gconstpointer data)
{
  const gboolean mosaic = GPOINTER_TO_INT(data);
  static const WaytatorVideoCrop crop = { 38, 22, 250, 170 };
  //in the middle, on each edge of the picture and out past it, all of it, and drawn from the bottom right
  static const double boxes[][4] = {
    { 100.3, 80.7, 203.9, 151.2 },
    { -30, 60, 70, 130 },
    { 250, 60, 400, 130 },
    { 90, -30, 200, 40 },
    { 90, 180, 200, 300 },
    { 0, 0, SOURCE_WIDTH, SOURCE_HEIGHT },
    { 211, 163, 131, 101 },
  };

  for (int rotation = 0; rotation < 4; rotation++) {
    for (int flips = 0; flips < 4; flips++) {
      for (guint i = 0; i < G_N_ELEMENTS(boxes); i++) {
        const enum AVPixelFormat format = formats[(rotation + flips + i) % G_N_ELEMENTS(formats)];

        check_blur(format, flips & 1, mosaic, 16, NULL, rotation, flips, boxes[i]);
        check_blur(format, FALSE, mosaic, 32, &crop, rotation, flips, boxes[i]);
      }
    }
  }
}

//a strong blur on a video that is saved a lot smaller, where a cell can be less than a pixel
static void
test_blur_small(void)
{
  static const int sizes[][2] = { { 40, 30 }, { 16, 12 }, { 6, 4 }, { 2, 2 } };

  for (guint i = 0; i < G_N_ELEMENTS(sizes); i++) {
    for (int mosaic = 0; mosaic < 2; mosaic++) {
      for (int rotation = 0; rotation < 4; rotation++) {
        const WaytatorVideoPlace place = make_place(rotation, i % 4, NULL, sizes[i][0], sizes[i][1]);
        g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
        g_autoptr(GArray) objects = waytator_video_objects_new();
        AVFrame *frame = make_frame(AV_PIX_FMT_NV12, sizes[i][0], sizes[i][1], FALSE);

        memset(frame->data[0], 100, (gsize) frame->linesize[0] * frame->height);
        add_blur(objects, 16, mosaic, 0, 0, SOURCE_WIDTH, SOURCE_HEIGHT);
        draw(composer, frame, frame, &place, objects);
        for (int y = 0; y < frame->height; y++) {
          for (int x = 0; x < frame->width; x++)
            g_assert_cmpint(frame->data[0][y * frame->linesize[0] + x], ==, 100);
        }
        av_frame_free(&frame);
      }
    }
  }
}

//where blurs overlap the coarsest one shows, whatever lies on top, or a weak one drawn later would uncover what a strong
//one hides. of two as coarse as each other the upper one shows. each is made of the bare picture, and a drawing goes over
//all of them
static void
test_order(void)
{
  //at odd places, so that a color can lie half in a box and half outside
  static const struct {
    double width;
    gboolean mosaic;
    double box[4];
  } blurs[] = {
    { 16, TRUE, { 40, 40, 161, 161 } },
    { 32, FALSE, { 101, 83, 223, 181 } },
    { 64, TRUE, { 87, 101, 189, 205 } },
    { 32, TRUE, { 121, 61, 257, 147 } },
  };
  static const int orders[][4] = {
    { 0, 1, 2, 3 }, { 3, 2, 1, 0 }, { 2, 0, 3, 1 }, { 1, 3, 0, 2 }, { 2, 3, 1, 0 }, { 0, 3, 1, 2 },
  };
  const WaytatorVideoPlace place = make_place(0, 0, NULL, SOURCE_WIDTH, SOURCE_HEIGHT);

  for (guint i = 0; i < G_N_ELEMENTS(orders) * G_N_ELEMENTS(formats); i++) {
    const enum AVPixelFormat format = formats[i % G_N_ELEMENTS(formats)];
    const int *order = orders[i / G_N_ELEMENTS(formats)];
    g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
    g_autoptr(GArray) all = waytator_video_objects_new();
    AVFrame *bare = make_frame(format, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
    AVFrame *frame = copy_frame(bare);
    AVFrame *alone[4];
    const int white = format == AV_PIX_FMT_NV12 || format == AV_PIX_FMT_YUV420P ? 235 : 255;
    Plane planes[4];
    Plane expected[4][4];
    Plane before[4];
    guint n_planes;

    for (guint n = 0; n < 4; n++) {
      const double *box = blurs[order[n]].box;
      g_autoptr(GArray) one = waytator_video_objects_new();

      add_blur(one, blurs[order[n]].width, blurs[order[n]].mosaic, box[0], box[1], box[2], box[3]);
      add_blur(all, blurs[order[n]].width, blurs[order[n]].mosaic, box[0], box[1], box[2], box[3]);
      alone[n] = copy_frame(bare);
      draw(composer, alone[n], alone[n], &place, one);
      get_planes(alone[n], expected[n]);
    }
    draw(composer, frame, frame, &place, all);

    n_planes = get_planes(frame, planes);
    get_planes(bare, before);
    for (guint c = 0; c < n_planes; c++) {
      const int sub = planes[c].sub;

      for (int y = 0; y < planes[c].height; y++) {
        for (int x = 0; x < planes[c].width; x++) {
          const Plane *shown = &before[c];
          double coarsest = 0;

          for (guint n = 0; n < 4; n++) {
            const double *box = blurs[order[n]].box;

            if ((x + 1) * sub > box[0] && x * sub < box[2] && (y + 1) * sub > box[1] && y * sub < box[3]
                && blurs[order[n]].width >= coarsest) {
              coarsest = blurs[order[n]].width;
              shown = &expected[n][c];
            }
          }
          g_assert_cmpint(*pixel_at(&planes[c], x, y), ==, *pixel_at(shown, x, y));
        }
      }
    }

    add_fill(all, (GdkRGBA) { 1, 1, 1, 1 }, 120, 120, 140, 140);
    draw(composer, bare, bare, &place, all);
    g_assert_cmpint(*pixel_at(&before[0], 130, 130), ==, white);

    for (guint n = 0; n < 4; n++)
      av_frame_free(&alone[n]);
    av_frame_free(&frame);
    av_frame_free(&bare);
  }
}

//a frame something else still holds isn't touched, nor one in a format that isn't known
static void
test_refused(void)
{
  g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
  const WaytatorVideoPlace place = make_place(0, 0, NULL, SOURCE_WIDTH, SOURCE_HEIGHT);
  g_autoptr(GArray) objects = waytator_video_objects_new();
  AVFrame *frame = make_frame(AV_PIX_FMT_NV12, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
  AVFrame *before = copy_frame(frame);
  AVFrame *held = av_frame_clone(frame);
  g_autoptr(GError) error = NULL;

  add_blur(objects, 16, FALSE, 0, 0, SOURCE_WIDTH, SOURCE_HEIGHT);
  g_assert_false(waytator_video_composer_draw(composer, frame, frame, &place, objects, &error));
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_FAILED);
  g_assert_cmpint(count_changes(held, before), ==, 0);
  g_clear_error(&error);
  av_frame_free(&held);
  av_frame_free(&frame);
  av_frame_free(&before);

  frame = make_frame(AV_PIX_FMT_YUV422P, SOURCE_WIDTH, SOURCE_HEIGHT, FALSE);
  g_assert_false(waytator_video_composer_draw(composer, frame, frame, &place, objects, &error));
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
  av_frame_free(&frame);
}

//an annotation that can't be drawn is an error, every time, and not one that has nothing to show. a picture wider than
//cairo makes any stands in for running out of memory
static void
test_too_big(void)
{
  g_autoptr(WaytatorVideoComposer) composer = waytator_video_composer_new();
  const WaytatorVideoPlace place = make_place(0, 0, NULL, 33000, 8);
  g_autoptr(GArray) objects = waytator_video_objects_new();
  AVFrame *frame = make_frame(AV_PIX_FMT_NV12, 33000, 8, FALSE);

  add_fill(objects, (GdkRGBA) { 1, 1, 1, 1 }, 0, 0, SOURCE_WIDTH, SOURCE_HEIGHT);
  for (int i = 0; i < 2; i++) {
    g_autoptr(GError) error = NULL;

    g_assert_false(waytator_video_composer_draw(composer, frame, frame, &place, objects, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_FAILED);
  }
  av_frame_free(&frame);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/video-compose/blend", test_blend);
  for (guint i = 0; i < G_N_ELEMENTS(color_cases); i++) {
    g_autofree char *path = g_strconcat("/video-compose/colors/", color_cases[i].name, NULL);

    g_test_add_data_func(path, &color_cases[i], test_colors);
  }
  g_test_add_func("/video-compose/colors/change", test_colors_change);
  g_test_add_func("/video-compose/see-through", test_see_through);
  g_test_add_func("/video-compose/changes", test_changes);
  g_test_add_data_func("/video-compose/blur/smooth", GINT_TO_POINTER(FALSE), test_blur);
  g_test_add_data_func("/video-compose/blur/mosaic", GINT_TO_POINTER(TRUE), test_blur);
  g_test_add_func("/video-compose/blur/small", test_blur_small);
  g_test_add_func("/video-compose/order", test_order);
  g_test_add_func("/video-compose/refused", test_refused);
  g_test_add_func("/video-compose/too-big", test_too_big);

  return g_test_run();
}
