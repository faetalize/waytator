#include "waytator-video-compose.h"

#include <libavutil/csp.h>
#include <libavutil/pixdesc.h>
#include <math.h>
#include <string.h>

#include "waytator-video-overlay.h"

//the drawing is marked in runs of this many pixels that have ink in them, and the rest of a row is passed over. a pen
//stroke all over the picture leaves most of it empty
#define WAYTATOR_COMPOSE_RUN 16
//weights of the two cells a pixel of a Blur lies between
#define WAYTATOR_COMPOSE_WEIGHT_BITS 8
#define WAYTATOR_COMPOSE_WEIGHT (1 << WAYTATOR_COMPOSE_WEIGHT_BITS)

//how the frame's pixels follow from red, green and blue
typedef struct {
  //FALSE for a frame that holds red, green and blue itself
  gboolean yuv;
  double red;
  double blue;
  gboolean full_range;
} WaytatorComposeColors;

//everything that is drawn at one time, as one picture, so a frame costs the same however many objects show. it goes on
//the frame at x and y, which are even so that its halved colors lie on the frame's
typedef struct {
  int x;
  int y;
  int width;
  int height;
  //for a frame in red, green and blue. cairo's ARGB32, multiplied by the alpha already
  cairo_surface_t *surface;
  //for one in YUV, multiplied by the alpha too: the brightness of every pixel, and the colors of every four
  guint8 *luma;
  guint8 *luma_alpha;
  guint8 *u;
  guint8 *v;
  guint8 *chroma_alpha;
  //for every run of a row, whether it has any ink
  guint8 *luma_inked;
  guint8 *chroma_inked;
} WaytatorComposeDrawing;

struct _WaytatorVideoComposer {
  WaytatorVideoOverlay *overlay;
  //what drawing was made for, which is NULL when none of it leaves any ink. objects is NULL before the first
  GArray *objects;
  WaytatorVideoPlace place;
  WaytatorComposeColors colors;
  int width;
  int height;
  WaytatorComposeDrawing *drawing;
};

//one color of the frame, or its alpha. sub is 2 for the colors of YUV, which are halved each way
typedef struct {
  guint8 *data;
  ptrdiff_t stride;
  int step;
  int sub;
  int width;
  int height;
} WaytatorComposePlane;

//the cells of a blur across a plane or down it. cells lie on the source, so along the frame they can run backwards, and
//begin and end between two pixels
typedef struct {
  //the pixels to cover
  int start;
  int end;
  //the first of the cells that are needed for those, and how many there are
  int first;
  int n_cells;
  //for each of them the pixels it is the average of
  int *from;
  int *to;
  //for each pixel to cover, counted from first: the cell it is in, the two it lies between, and how far it is from the
  //first of those to the second
  int *cell;
  int *near;
  int *far;
  guint16 *weight;
} WaytatorComposeAxis;

//the averages of a blur on one plane
typedef struct {
  WaytatorComposePlane plane;
  WaytatorComposeAxis across;
  WaytatorComposeAxis down;
  guint8 *cells;
  gboolean smooth;
  //how coarse it is, see waytator_video_blur_get_level
  guint level;
} WaytatorComposeBlur;

//----- colors

static WaytatorComposeColors
waytator_compose_get_colors(const AVFrame *frame,
                            const AVFrame *decoded)
{
  WaytatorComposeColors colors = { 0 };
  const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(decoded->format);
  const AVLumaCoefficients *coefficients = NULL;
  enum AVColorSpace space = decoded->colorspace;

  if (frame->format == AV_PIX_FMT_RGBA || frame->format == AV_PIX_FMT_RGB24)
    return colors;

  colors.yuv = TRUE;
  if (descriptor != NULL && (descriptor->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_PAL)) != 0) {
    //the scale filter makes this of red, green and blue, whatever its size
    space = AVCOL_SPC_SMPTE170M;
  } else {
    colors.full_range = decoded->color_range == AVCOL_RANGE_JPEG
                     || decoded->format == AV_PIX_FMT_YUVJ420P
                     || decoded->format == AV_PIX_FMT_YUVJ422P
                     || decoded->format == AV_PIX_FMT_YUVJ444P;
    //the same guess the preview makes of a video that doesn't say
    if (space == AVCOL_SPC_UNSPECIFIED || space == AVCOL_SPC_RGB || space == AVCOL_SPC_YCGCO)
      space = decoded->width >= 1280 || decoded->height > 576 ? AVCOL_SPC_BT709 : AVCOL_SPC_SMPTE170M;
  }

  coefficients = av_csp_luma_coeffs_from_avcsp(space);
  if (coefficients == NULL)
    coefficients = av_csp_luma_coeffs_from_avcsp(AVCOL_SPC_BT709);
  colors.red = av_q2d(coefficients->cr);
  colors.blue = av_q2d(coefficients->cb);
  return colors;
}

static gboolean
waytator_compose_colors_equal(const WaytatorComposeColors *first,
                              const WaytatorComposeColors *second)
{
  return first->yuv == second->yuv
      && first->red == second->red
      && first->blue == second->blue
      && first->full_range == second->full_range;
}

//----- the drawing

static void
waytator_compose_drawing_free(WaytatorComposeDrawing *drawing)
{
  if (drawing == NULL)
    return;

  g_clear_pointer(&drawing->surface, cairo_surface_destroy);
  g_free(drawing->luma);
  g_free(drawing->luma_alpha);
  g_free(drawing->u);
  g_free(drawing->v);
  g_free(drawing->chroma_alpha);
  g_free(drawing->luma_inked);
  g_free(drawing->chroma_inked);
  g_free(drawing);
}

static int
waytator_compose_runs(int width)
{
  return (width + WAYTATOR_COMPOSE_RUN - 1) / WAYTATOR_COMPOSE_RUN;
}

//the drawing's pixels as the frame has them, multiplied by the alpha, what black and gray start from included: so what a
//clear pixel adds to the frame is nothing
static void
waytator_compose_drawing_to_yuv(WaytatorComposeDrawing      *drawing,
                                const WaytatorComposeColors *colors)
{
  const int width = drawing->width;
  const int height = drawing->height;
  const int half_width = (width + 1) / 2;
  const int half_height = (height + 1) / 2;
  const int runs = waytator_compose_runs(width);
  const int half_runs = waytator_compose_runs(half_width);
  const guint8 *pixels = cairo_image_surface_get_data(drawing->surface);
  const int stride = cairo_image_surface_get_stride(drawing->surface);
  const double green = 1.0 - colors->red - colors->blue;
  const double luma_scale = colors->full_range ? 1.0 : 219.0 / 255.0;
  const double chroma_scale = (colors->full_range ? 1.0 : 224.0 / 255.0) / 2.0;
  const double u_scale = chroma_scale / (1.0 - colors->blue);
  const double v_scale = chroma_scale / (1.0 - colors->red);
  //in 1/65536, for red, green, blue and alpha
  const gint32 y_of[] = {
    (gint32) lrint(colors->red * luma_scale * 65536.0),
    (gint32) lrint(green * luma_scale * 65536.0),
    (gint32) lrint(colors->blue * luma_scale * 65536.0),
    (gint32) lrint(colors->full_range ? 0.0 : 16.0 / 255.0 * 65536.0),
  };
  const gint32 u_of[] = {
    (gint32) lrint(-colors->red * u_scale * 65536.0),
    (gint32) lrint(-green * u_scale * 65536.0),
    (gint32) lrint((1.0 - colors->blue) * u_scale * 65536.0),
    (gint32) lrint(128.0 / 255.0 * 65536.0),
  };
  const gint32 v_of[] = {
    (gint32) lrint((1.0 - colors->red) * v_scale * 65536.0),
    (gint32) lrint(-green * v_scale * 65536.0),
    (gint32) lrint(-colors->blue * v_scale * 65536.0),
    (gint32) lrint(128.0 / 255.0 * 65536.0),
  };

  drawing->luma = g_malloc0((gsize) width * height);
  drawing->luma_alpha = g_malloc0((gsize) width * height);
  drawing->luma_inked = g_malloc0((gsize) runs * height);
  drawing->u = g_malloc0((gsize) half_width * half_height);
  drawing->v = g_malloc0((gsize) half_width * half_height);
  drawing->chroma_alpha = g_malloc0((gsize) half_width * half_height);
  drawing->chroma_inked = g_malloc0((gsize) half_runs * half_height);

  for (int y = 0; y < height; y++) {
    const guint32 *row = (const guint32 *) (pixels + (gsize) y * stride);
    guint8 *luma = drawing->luma + (gsize) y * width;
    guint8 *alpha = drawing->luma_alpha + (gsize) y * width;
    guint8 *inked = drawing->luma_inked + (gsize) y * runs;

    for (int x = 0; x < width; x++) {
      const guint32 pixel = row[x];
      const gint32 a = (gint32) (pixel >> 24);

      if (a == 0)
        continue;
      inked[x / WAYTATOR_COMPOSE_RUN] = 1;
      alpha[x] = (guint8) a;
      luma[x] = (guint8) ((y_of[0] * (gint32) ((pixel >> 16) & 0xff)
                           + y_of[1] * (gint32) ((pixel >> 8) & 0xff)
                           + y_of[2] * (gint32) (pixel & 0xff)
                           + y_of[3] * a + 32768) >> 16);
    }
  }

  for (int y = 0; y < half_height; y++) {
    //a frame with an odd size has only half of the last four pixels, which count twice
    const guint32 *rows[] = {
      (const guint32 *) (pixels + (gsize) (2 * y) * stride),
      (const guint32 *) (pixels + (gsize) MIN(2 * y + 1, height - 1) * stride),
    };
    guint8 *u = drawing->u + (gsize) y * half_width;
    guint8 *v = drawing->v + (gsize) y * half_width;
    guint8 *alpha = drawing->chroma_alpha + (gsize) y * half_width;
    guint8 *inked = drawing->chroma_inked + (gsize) y * half_runs;

    for (int x = 0; x < half_width; x++) {
      const int next = MIN(2 * x + 1, width - 1);
      const guint32 four[] = { rows[0][2 * x], rows[0][next], rows[1][2 * x], rows[1][next] };
      gint64 sums[4] = { 0 };
      //half, to round. the sums are of four pixels, in 1/65536
      gint64 u_sum = 131072;
      gint64 v_sum = 131072;

      if (((four[0] | four[1] | four[2] | four[3]) >> 24) == 0)
        continue;
      for (int i = 0; i < 4; i++) {
        sums[0] += (four[i] >> 16) & 0xff;
        sums[1] += (four[i] >> 8) & 0xff;
        sums[2] += four[i] & 0xff;
        sums[3] += four[i] >> 24;
      }
      inked[x / WAYTATOR_COMPOSE_RUN] = 1;
      alpha[x] = (guint8) ((sums[3] + 2) / 4);
      for (int i = 0; i < 4; i++) {
        u_sum += u_of[i] * sums[i];
        v_sum += v_of[i] * sums[i];
      }
      u[x] = (guint8) CLAMP(u_sum >> 18, 0, 255);
      v[x] = (guint8) CLAMP(v_sum >> 18, 0, 255);
    }
  }

  g_clear_pointer(&drawing->surface, cairo_surface_destroy);
}

//everything but the blurs as one picture, no bigger than its ink. *drawing is NULL when there is none
static gboolean
waytator_compose_drawing_new(WaytatorVideoOverlay        *overlay,
                             const GArray                *objects,
                             const WaytatorVideoPlace    *place,
                             const WaytatorComposeColors *colors,
                             int                          width,
                             int                          height,
                             WaytatorComposeDrawing     **drawing,
                             GError                     **error)
{
  g_autoptr(GPtrArray) layers = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_video_layer_unref);
  int left = width;
  int top = height;
  int right = 0;
  int bottom = 0;
  cairo_surface_t *surface;
  cairo_status_t status;
  cairo_t *cr;

  *drawing = NULL;
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);
    WaytatorVideoLayer *layer;

    if (waytator_video_object_is_blur(placed->object))
      continue;
    //a video saved without one of its annotations would look like it worked
    if (!waytator_video_overlay_draw(overlay, placed->object, place, &layer, error))
      return FALSE;
    if (layer == NULL)
      continue;
    g_ptr_array_add(layers, layer);
    left = MIN(left, layer->x);
    top = MIN(top, layer->y);
    right = MAX(right, layer->x + cairo_image_surface_get_width(layer->surface));
    bottom = MAX(bottom, layer->y + cairo_image_surface_get_height(layer->surface));
  }

  //out to whole groups of four pixels, which share their color
  left = MAX(left, 0) & ~1;
  top = MAX(top, 0) & ~1;
  right = MIN((right + 1) & ~1, width);
  bottom = MIN((bottom + 1) & ~1, height);
  if (left >= right || top >= bottom)
    return TRUE;

  surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, right - left, bottom - top);
  cr = cairo_create(surface);
  for (guint i = 0; i < layers->len; i++) {
    const WaytatorVideoLayer *layer = g_ptr_array_index(layers, i);

    cairo_set_source_surface(cr, layer->surface, layer->x - left, layer->y - top);
    cairo_paint(cr);
  }
  status = cairo_status(cr);
  cairo_destroy(cr);
  if (status != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Could not draw the annotations: %s",
                cairo_status_to_string(status));
    return FALSE;
  }

  cairo_surface_flush(surface);
  *drawing = g_new0(WaytatorComposeDrawing, 1);
  (*drawing)->x = left;
  (*drawing)->y = top;
  (*drawing)->width = right - left;
  (*drawing)->height = bottom - top;
  (*drawing)->surface = surface;
  if (colors->yuv)
    waytator_compose_drawing_to_yuv(*drawing, colors);
  return TRUE;
}

//what is left of a value under a color with that alpha, which is multiplied by it already
static inline guint8
waytator_compose_over(guint8 under,
                      guint8 color,
                      guint8 alpha)
{
  guint value = under * (255u - alpha) + 128;

  //divided by 255
  value = (value + (value >> 8)) >> 8;
  value += color;
  return (guint8) (value > 255 ? 255 : value);
}

//a plane by itself
static void
waytator_compose_blend_row(guint8       *restrict pixels,
                           const guint8 *restrict colors,
                           const guint8 *restrict alpha,
                           int                    n)
{
  //compilers make wide instructions of a loop with a fixed length more readily
  for (; n >= WAYTATOR_COMPOSE_RUN; n -= WAYTATOR_COMPOSE_RUN) {
    for (int i = 0; i < WAYTATOR_COMPOSE_RUN; i++)
      pixels[i] = waytator_compose_over(pixels[i], colors[i], alpha[i]);
    pixels += WAYTATOR_COMPOSE_RUN;
    colors += WAYTATOR_COMPOSE_RUN;
    alpha += WAYTATOR_COMPOSE_RUN;
  }
  for (int i = 0; i < n; i++)
    pixels[i] = waytator_compose_over(pixels[i], colors[i], alpha[i]);
}

//the two colors of nv12, which take turns
static void
waytator_compose_blend_pairs(guint8       *restrict pixels,
                             const guint8 *restrict u,
                             const guint8 *restrict v,
                             const guint8 *restrict alpha,
                             int                    n)
{
  for (; n >= WAYTATOR_COMPOSE_RUN; n -= WAYTATOR_COMPOSE_RUN) {
    for (int i = 0; i < WAYTATOR_COMPOSE_RUN; i++) {
      pixels[2 * i] = waytator_compose_over(pixels[2 * i], u[i], alpha[i]);
      pixels[2 * i + 1] = waytator_compose_over(pixels[2 * i + 1], v[i], alpha[i]);
    }
    pixels += 2 * WAYTATOR_COMPOSE_RUN;
    u += WAYTATOR_COMPOSE_RUN;
    v += WAYTATOR_COMPOSE_RUN;
    alpha += WAYTATOR_COMPOSE_RUN;
  }
  for (int i = 0; i < n; i++) {
    pixels[2 * i] = waytator_compose_over(pixels[2 * i], u[i], alpha[i]);
    pixels[2 * i + 1] = waytator_compose_over(pixels[2 * i + 1], v[i], alpha[i]);
  }
}

//the next stretch of a row with ink in it, from *end on, which is 0 to begin with. FALSE when there is no more
static gboolean
waytator_compose_next_inked(const guint8 *inked,
                            int           width,
                            int          *start,
                            int          *end)
{
  const int n_runs = waytator_compose_runs(width);
  int run = (*end + WAYTATOR_COMPOSE_RUN - 1) / WAYTATOR_COMPOSE_RUN;

  while (run < n_runs && !inked[run])
    run++;
  if (run >= n_runs)
    return FALSE;

  *start = run * WAYTATOR_COMPOSE_RUN;
  while (run < n_runs && inked[run])
    run++;
  *end = MIN(run * WAYTATOR_COMPOSE_RUN, width);
  return TRUE;
}

static void
waytator_compose_blend_yuv(AVFrame                      *frame,
                           const WaytatorComposeDrawing *drawing)
{
  const int half_width = (drawing->width + 1) / 2;
  const int half_height = (drawing->height + 1) / 2;
  int start;
  int end;

  for (int y = 0; y < drawing->height; y++) {
    const gsize offset = (gsize) y * drawing->width;
    guint8 *pixels = frame->data[0] + (ptrdiff_t) (drawing->y + y) * frame->linesize[0] + drawing->x;

    for (end = 0; waytator_compose_next_inked(drawing->luma_inked + (gsize) y * waytator_compose_runs(drawing->width),
                                              drawing->width, &start, &end);)
      waytator_compose_blend_row(pixels + start, drawing->luma + offset + start, drawing->luma_alpha + offset + start,
                                 end - start);
  }

  for (int y = 0; y < half_height; y++) {
    const gsize offset = (gsize) y * half_width;
    const guint8 *u = drawing->u + offset;
    const guint8 *v = drawing->v + offset;
    const guint8 *alpha = drawing->chroma_alpha + offset;
    const ptrdiff_t row = drawing->y / 2 + y;

    for (end = 0; waytator_compose_next_inked(drawing->chroma_inked + (gsize) y * waytator_compose_runs(half_width),
                                              half_width, &start, &end);) {
      const int x = drawing->x / 2 + start;

      if (frame->format == AV_PIX_FMT_NV12) {
        waytator_compose_blend_pairs(frame->data[1] + row * frame->linesize[1] + 2 * x,
                                     u + start, v + start, alpha + start, end - start);
      } else {
        waytator_compose_blend_row(frame->data[1] + row * frame->linesize[1] + x, u + start, alpha + start,
                                   end - start);
        waytator_compose_blend_row(frame->data[2] + row * frame->linesize[2] + x, v + start, alpha + start,
                                   end - start);
      }
    }
  }
}

static void
waytator_compose_blend_rgb(AVFrame                      *frame,
                           const WaytatorComposeDrawing *drawing)
{
  const gboolean has_alpha = frame->format == AV_PIX_FMT_RGBA;
  const int step = has_alpha ? 4 : 3;
  const guint8 *data = cairo_image_surface_get_data(drawing->surface);
  const int stride = cairo_image_surface_get_stride(drawing->surface);

  for (int y = 0; y < drawing->height; y++) {
    const guint32 *row = (const guint32 *) (data + (gsize) y * stride);
    guint8 *pixel = frame->data[0] + (ptrdiff_t) (drawing->y + y) * frame->linesize[0] + (ptrdiff_t) drawing->x * step;

    for (int x = 0; x < drawing->width; x++, pixel += step) {
      const guint8 color[] = { (row[x] >> 16) & 0xff, (row[x] >> 8) & 0xff, row[x] & 0xff };
      const guint8 alpha = row[x] >> 24;

      if (alpha == 0)
        continue;
      if (!has_alpha || pixel[3] == 255) {
        for (int i = 0; i < 3; i++)
          pixel[i] = waytator_compose_over(pixel[i], color[i], alpha);
      } else {
        //a GIF is see-through in places. these colors aren't multiplied by their alpha, so they are put together
        //with it and taken apart again
        const guint under = pixel[3] * (255u - alpha);
        const guint both = alpha * 255u + under;

        for (int i = 0; i < 3; i++)
          pixel[i] = (guint8) MIN((color[i] * 255u * 255u + pixel[i] * under + both / 2) / both, 255u);
        pixel[3] = (guint8) ((both + 127) / 255);
      }
    }
  }
}

//----- the blurs

//how a frame's pixels lie in memory
static guint
waytator_compose_get_planes(const AVFrame        *frame,
                            WaytatorComposePlane  planes[4])
{
  const int width = frame->width;
  const int height = frame->height;
  const int half_width = (width + 1) / 2;
  const int half_height = (height + 1) / 2;
  guint n = 0;

  switch (frame->format) {
  case AV_PIX_FMT_NV12:
    planes[n++] = (WaytatorComposePlane) { frame->data[0], frame->linesize[0], 1, 1, width, height };
    planes[n++] = (WaytatorComposePlane) { frame->data[1], frame->linesize[1], 2, 2, half_width, half_height };
    planes[n++] = (WaytatorComposePlane) { frame->data[1] + 1, frame->linesize[1], 2, 2, half_width, half_height };
    break;
  case AV_PIX_FMT_YUV420P:
    planes[n++] = (WaytatorComposePlane) { frame->data[0], frame->linesize[0], 1, 1, width, height };
    planes[n++] = (WaytatorComposePlane) { frame->data[1], frame->linesize[1], 1, 2, half_width, half_height };
    planes[n++] = (WaytatorComposePlane) { frame->data[2], frame->linesize[2], 1, 2, half_width, half_height };
    break;
  default: {
    const int step = frame->format == AV_PIX_FMT_RGBA ? 4 : 3;

    for (int i = 0; i < step; i++)
      planes[n++] = (WaytatorComposePlane) { frame->data[0] + i, frame->linesize[0], step, 1, width, height };
  }
  }

  return n;
}

//start and end are the box on the frame. a pixel at p of the frame is at offset + p * scale, counted in cells. size is
//that of the plane, and n_cells is how many cells the whole source has that way
static void
waytator_compose_axis_init(WaytatorComposeAxis *axis,
                           int                  start,
                           int                  end,
                           double               offset,
                           double               scale,
                           int                  sub,
                           int                  size,
                           int                  n_cells,
                           gboolean             smooth)
{
  int low;
  int high;

  //the box is always covered whole, so also a color it only has a part of
  axis->start = start / sub;
  axis->end = MIN((end + sub - 1) / sub, size);
  //to the middles of the plane's own pixels
  offset += scale * sub * 0.5;
  scale *= sub;

  //the cells that show anywhere on the frame. the ones a crop took off have no pixels here to be the average of
  low = CLAMP((int) floor(MIN(offset, offset + scale * (size - 1))), 0, n_cells - 1);
  high = CLAMP((int) floor(MAX(offset, offset + scale * (size - 1))), low, n_cells - 1);

  axis->cell = g_new(int, axis->end - axis->start);
  axis->near = g_new(int, axis->end - axis->start);
  axis->far = g_new(int, axis->end - axis->start);
  axis->weight = g_new(guint16, axis->end - axis->start);
  axis->first = high;
  for (int i = axis->start; i < axis->end; i++) {
    const double at = offset + scale * i;
    const double between = CLAMP(at - 0.5, low, high);
    const int n = i - axis->start;

    axis->cell[n] = CLAMP((int) floor(at), low, high);
    axis->near[n] = (int) between;
    axis->far[n] = MIN(axis->near[n] + 1, high);
    axis->weight[n] = (guint16) lrint((between - axis->near[n]) * WAYTATOR_COMPOSE_WEIGHT);
    axis->first = MIN(axis->first, smooth ? axis->near[n] : axis->cell[n]);
  }

  axis->n_cells = 0;
  for (int n = 0; n < axis->end - axis->start; n++) {
    axis->n_cells = MAX(axis->n_cells, (smooth ? axis->far[n] : axis->cell[n]) - axis->first + 1);
    axis->cell[n] -= axis->first;
    axis->near[n] -= axis->first;
    axis->far[n] -= axis->first;
  }

  axis->from = g_new(int, axis->n_cells);
  axis->to = g_new(int, axis->n_cells);
  for (int i = 0; i < axis->n_cells; i++) {
    const double one = (axis->first + i - offset) / scale;
    const double other = (axis->first + i + 1 - offset) / scale;

    //a pixel belongs to the cell its middle is in. shrunk a lot, a cell can lie between two of them and takes the
    //nearest one
    axis->from[i] = CLAMP((int) ceil(MIN(one, other)), 0, size - 1);
    axis->to[i] = CLAMP((int) ceil(MAX(one, other)), axis->from[i] + 1, size);
  }
}

static void
waytator_compose_axis_clear(WaytatorComposeAxis *axis)
{
  g_free(axis->from);
  g_free(axis->to);
  g_free(axis->cell);
  g_free(axis->near);
  g_free(axis->far);
  g_free(axis->weight);
}

static void
waytator_compose_blur_clear(gpointer data)
{
  WaytatorComposeBlur *blur = data;

  waytator_compose_axis_clear(&blur->across);
  waytator_compose_axis_clear(&blur->down);
  g_free(blur->cells);
}

static guint32
waytator_compose_sum(const guint8 *pixels,
                     int           step,
                     int           n)
{
  guint32 sum = 0;

  if (step == 1) {
    for (; n >= WAYTATOR_COMPOSE_RUN; n -= WAYTATOR_COMPOSE_RUN, pixels += WAYTATOR_COMPOSE_RUN) {
      for (int i = 0; i < WAYTATOR_COMPOSE_RUN; i++)
        sum += pixels[i];
    }
  }
  for (int i = 0; i < n; i++)
    sum += pixels[(ptrdiff_t) i * step];
  return sum;
}

//averages the cells a blur needs, before anything is written to the frame
static void
waytator_compose_blur_measure(WaytatorComposeBlur *blur)
{
  const WaytatorComposePlane *plane = &blur->plane;
  const WaytatorComposeAxis *across = &blur->across;
  const WaytatorComposeAxis *down = &blur->down;
  g_autofree guint32 *sums = g_new(guint32, across->n_cells);

  blur->cells = g_malloc((gsize) across->n_cells * down->n_cells);
  for (int row = 0; row < down->n_cells; row++) {
    memset(sums, 0, across->n_cells * sizeof *sums);
    for (int y = down->from[row]; y < down->to[row]; y++) {
      const guint8 *pixels = plane->data + y * plane->stride;

      for (int i = 0; i < across->n_cells; i++)
        sums[i] += waytator_compose_sum(pixels + (ptrdiff_t) across->from[i] * plane->step, plane->step,
                                        across->to[i] - across->from[i]);
    }
    for (int i = 0; i < across->n_cells; i++) {
      const guint32 n = (guint32) (across->to[i] - across->from[i]) * (guint32) (down->to[row] - down->from[row]);

      blur->cells[(gsize) row * across->n_cells + i] = (guint8) ((sums[i] + n / 2) / n);
    }
  }
}

static void
waytator_compose_blur_draw(const WaytatorComposeBlur *blur)
{
  const WaytatorComposePlane *plane = &blur->plane;
  const WaytatorComposeAxis *across = &blur->across;
  const WaytatorComposeAxis *down = &blur->down;
  const int width = across->end - across->start;
  g_autofree guint8 *line = g_malloc(width);
  //for a smooth blur, two rows of cells spread out over the pixels. the rows of pixels between them are mixed from those
  g_autofree guint16 *spread = blur->smooth ? g_new(guint16, 2 * (gsize) width) : NULL;
  guint16 *rows[] = { spread, blur->smooth ? spread + width : NULL };
  int have[] = { -1, -1 };

  for (int n = 0; n < down->end - down->start; n++) {
    guint8 *pixels = plane->data + (down->start + n) * plane->stride + (ptrdiff_t) across->start * plane->step;

    if (blur->smooth) {
      const int need[] = { down->near[n], down->far[n] };
      const guint weight = down->weight[n];
      const guint16 *restrict above;
      const guint16 *restrict below;

      //the rows move on by one, whichever way they go
      if (have[1] == need[0] || have[0] == need[1]) {
        guint16 *row = rows[0];
        const int cells = have[0];

        rows[0] = rows[1];
        rows[1] = row;
        have[0] = have[1];
        have[1] = cells;
      }
      for (int i = 0; i < 2; i++) {
        const guint8 *cells = blur->cells + (gsize) need[i] * across->n_cells;

        if (have[i] == need[i])
          continue;
        for (int x = 0; x < width; x++)
          rows[i][x] = (guint16) (cells[across->near[x]] * (WAYTATOR_COMPOSE_WEIGHT - across->weight[x])
                                  + cells[across->far[x]] * across->weight[x]);
        have[i] = need[i];
      }
      above = rows[0];
      below = rows[1];
      for (int x = 0; x < width; x++)
        line[x] = (guint8) ((above[x] * (WAYTATOR_COMPOSE_WEIGHT - weight) + below[x] * weight
                             + (1u << (2 * WAYTATOR_COMPOSE_WEIGHT_BITS - 1))) >> (2 * WAYTATOR_COMPOSE_WEIGHT_BITS));
    } else if (have[0] != down->cell[n]) {
      const guint8 *cells = blur->cells + (gsize) down->cell[n] * across->n_cells;

      for (int x = 0; x < width; x++)
        line[x] = cells[across->cell[x]];
      have[0] = down->cell[n];
    }

    if (plane->step == 1) {
      memcpy(pixels, line, width);
    } else {
      for (int x = 0; x < width; x++)
        pixels[(ptrdiff_t) x * plane->step] = line[x];
    }
  }
}

//adds a blur's part in each plane, unless its box isn't on the frame
static void
waytator_compose_add_blur(GArray                   *blurs,
                          const AVFrame            *frame,
                          const WaytatorVideoPlace *place,
                          const WaytatorStroke     *stroke)
{
  const cairo_matrix_t *to_source = &place->to_source;
  //a quarter turn swaps which way of the source runs across the frame
  const gboolean turned = fabs(to_source->xy) > fabs(to_source->xx);
  const guint level = waytator_video_blur_get_level(stroke);
  const WaytatorPoint *first;
  const WaytatorPoint *last;
  WaytatorComposePlane planes[4];
  guint n_planes;
  int columns;
  int rows;
  double x1;
  double y1;
  double x2;
  double y2;
  int left;
  int top;
  int right;
  int bottom;

  if (stroke->points == NULL || stroke->points->len == 0)
    return;

  first = &g_array_index(stroke->points, WaytatorPoint, 0);
  last = &g_array_index(stroke->points, WaytatorPoint, stroke->points->len - 1);
  x1 = first->x;
  y1 = first->y;
  x2 = last->x;
  y2 = last->y;
  waytator_video_place_point_to_target(place, &x1, &y1);
  waytator_video_place_point_to_target(place, &x2, &y2);
  //out to whole pixels, save for what is only rounding
  left = (int) CLAMP(floor(MIN(x1, x2) + 1e-6), 0, frame->width);
  top = (int) CLAMP(floor(MIN(y1, y2) + 1e-6), 0, frame->height);
  right = (int) CLAMP(ceil(MAX(x1, x2) - 1e-6), 0, frame->width);
  bottom = (int) CLAMP(ceil(MAX(y1, y2) - 1e-6), 0, frame->height);
  if (left >= right || top >= bottom)
    return;

  waytator_video_blur_get_cells(level, place->source_width, place->source_height, &columns, &rows);
  n_planes = waytator_compose_get_planes(frame, planes);
  for (guint i = 0; i < n_planes; i++) {
    WaytatorComposeBlur blur = { .plane = planes[i], .smooth = stroke->blur_type != 1, .level = level };
    const double column = (double) columns / place->source_width;
    const double row = (double) rows / place->source_height;

    waytator_compose_axis_init(&blur.across, left, right,
                               turned ? to_source->y0 * row : to_source->x0 * column,
                               turned ? to_source->yx * row : to_source->xx * column,
                               planes[i].sub, planes[i].width, turned ? rows : columns, blur.smooth);
    waytator_compose_axis_init(&blur.down, top, bottom,
                               turned ? to_source->x0 * column : to_source->y0 * row,
                               turned ? to_source->xy * column : to_source->yy * row,
                               planes[i].sub, planes[i].height, turned ? columns : rows, blur.smooth);
    g_array_append_val(blurs, blur);
  }
}

static gint
waytator_compose_blur_compare(gconstpointer first,
                              gconstpointer second)
{
  const WaytatorComposeBlur *first_blur = first;
  const WaytatorComposeBlur *second_blur = second;

  return (first_blur->level > second_blur->level) - (first_blur->level < second_blur->level);
}

static void
waytator_compose_draw_blurs(AVFrame                  *frame,
                            const WaytatorVideoPlace *place,
                            const GArray             *objects)
{
  g_autoptr(GArray) blurs = g_array_new(FALSE, FALSE, sizeof(WaytatorComposeBlur));

  g_array_set_clear_func(blurs, waytator_compose_blur_clear);
  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    if (waytator_video_object_is_blur(placed->object))
      waytator_compose_add_blur(blurs, frame, place, waytator_video_object_get_stroke(placed->object));
  }

  //the coarsest last, as in the preview, or a weak blur over a strong one would uncover what that one hides. the sort
  //leaves two that are as coarse as each other in their order. all of them are made from the bare picture, so where two
  //overlap one of them shows and not a blur of a blur
  g_array_sort(blurs, waytator_compose_blur_compare);
  for (guint i = 0; i < blurs->len; i++)
    waytator_compose_blur_measure(&g_array_index(blurs, WaytatorComposeBlur, i));
  for (guint i = 0; i < blurs->len; i++)
    waytator_compose_blur_draw(&g_array_index(blurs, WaytatorComposeBlur, i));
}

//----- the composer

WaytatorVideoComposer *
waytator_video_composer_new(void)
{
  WaytatorVideoComposer *composer = g_new0(WaytatorVideoComposer, 1);

  composer->overlay = waytator_video_overlay_new(WAYTATOR_VIDEO_OVERLAY_BUDGET);
  return composer;
}

static void
waytator_video_composer_forget(WaytatorVideoComposer *composer)
{
  g_clear_pointer(&composer->objects, g_array_unref);
  g_clear_pointer(&composer->drawing, waytator_compose_drawing_free);
}

void
waytator_video_composer_free(WaytatorVideoComposer *composer)
{
  if (composer == NULL)
    return;

  waytator_video_composer_forget(composer);
  g_clear_pointer(&composer->overlay, waytator_video_overlay_free);
  g_free(composer);
}

gboolean
waytator_video_composer_draw(WaytatorVideoComposer    *composer,
                             AVFrame                  *frame,
                             const AVFrame            *decoded,
                             const WaytatorVideoPlace *place,
                             const GArray             *objects,
                             GError                  **error)
{
  WaytatorComposeColors colors;

  if (objects == NULL || objects->len == 0)
    return TRUE;

  if (frame->format != AV_PIX_FMT_NV12
      && frame->format != AV_PIX_FMT_YUV420P
      && frame->format != AV_PIX_FMT_RGBA
      && frame->format != AV_PIX_FMT_RGB24) {
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Could not draw the annotations on a %s picture",
                av_get_pix_fmt_name(frame->format));
    return FALSE;
  }
  if (!av_frame_is_writable(frame)) {
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Could not draw the annotations on a picture in use");
    return FALSE;
  }

  colors = waytator_compose_get_colors(frame, decoded);
  if (composer->objects == NULL
      || composer->width != frame->width
      || composer->height != frame->height
      || !waytator_compose_colors_equal(&composer->colors, &colors)
      || !waytator_video_place_equal(&composer->place, place)
      || !waytator_video_objects_same(composer->objects, objects)) {
    waytator_video_composer_forget(composer);
    if (!waytator_compose_drawing_new(composer->overlay, objects, place, &colors, frame->width, frame->height,
                                      &composer->drawing, error))
      return FALSE;
    composer->objects = waytator_video_objects_copy(objects);
    composer->place = *place;
    composer->colors = colors;
    composer->width = frame->width;
    composer->height = frame->height;
  }

  waytator_compose_draw_blurs(frame, place, objects);
  if (composer->drawing != NULL && colors.yuv)
    waytator_compose_blend_yuv(frame, composer->drawing);
  else if (composer->drawing != NULL)
    waytator_compose_blend_rgb(frame, composer->drawing);
  return TRUE;
}
