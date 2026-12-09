#include "waytator-color.h"

#include <math.h>
#include <string.h>

//how much of each colour counts towards how light a pixel looks, Rec. 709 as used for sRGB
#define WAYTATOR_LUMA_R 0.2126
#define WAYTATOR_LUMA_G 0.7152
#define WAYTATOR_LUMA_B 0.0722

//how much of a channel Auto lets go dark or light at either end, so a few stray pixels don't hold it back
#define WAYTATOR_AUTO_CLIP 0.005

static void
waytator_color_matrix_identity(WaytatorColorMatrix *matrix)
{
  memset(matrix, 0, sizeof *matrix);
  for (int i = 0; i < 3; i++)
    matrix->matrix[i][i] = 1.0;
}

//first then second, as one matrix
static void
waytator_color_matrix_then(WaytatorColorMatrix       *first,
                           const WaytatorColorMatrix *second)
{
  WaytatorColorMatrix result;

  for (int i = 0; i < 3; i++) {
    result.offset[i] = second->offset[i];
    for (int j = 0; j < 3; j++) {
      result.matrix[i][j] = 0.0;
      for (int k = 0; k < 3; k++)
        result.matrix[i][j] += second->matrix[i][k] * first->matrix[k][j];
      result.offset[i] += second->matrix[i][j] * first->offset[j];
    }
  }

  *first = result;
}

static void
waytator_color_matrix_rows(WaytatorColorMatrix *matrix,
                           const double         rows[3][3])
{
  waytator_color_matrix_identity(matrix);
  memcpy(matrix->matrix, rows, sizeof matrix->matrix);
}

gboolean
waytator_color_adjust_is_identity(const WaytatorColorAdjust *adjust)
{
  return adjust->brightness == 0.0
      && adjust->contrast == 0.0
      && adjust->saturation == 0.0
      && adjust->temperature == 0.0
      && adjust->tint == 0.0
      && adjust->hue == 0.0;
}

gboolean
waytator_color_matrix_is_identity(const WaytatorColorMatrix *matrix)
{
  WaytatorColorMatrix identity;

  waytator_color_matrix_identity(&identity);
  for (int i = 0; i < 3; i++) {
    if (fabs(matrix->offset[i]) > 1e-9)
      return FALSE;
    for (int j = 0; j < 3; j++) {
      if (fabs(matrix->matrix[i][j] - identity.matrix[i][j]) > 1e-9)
        return FALSE;
    }
  }

  return TRUE;
}

void
waytator_color_adjust_matrix(const WaytatorColorAdjust *adjust,
                             WaytatorColorMatrix       *matrix)
{
  const double temperature = CLAMP(adjust->temperature, -100.0, 100.0) / 100.0;
  const double tint = CLAMP(adjust->tint, -100.0, 100.0) / 100.0;
  const double brightness = CLAMP(adjust->brightness, -100.0, 100.0) / 100.0;
  //a quarter to four times the spread either side of the middle, so each end of the slider goes as far
  const double contrast = pow(4.0, CLAMP(adjust->contrast, -100.0, 100.0) / 100.0);
  const double saturation = 1.0 + CLAMP(adjust->saturation, -100.0, 100.0) / 100.0;
  const double hue = CLAMP(adjust->hue, -180.0, 180.0) * G_PI / 180.0;
  const double cos_hue = cos(hue);
  const double sin_hue = sin(hue);
  WaytatorColorMatrix step;

  //white balance first, as a camera would: warmer is more red and less blue, a positive tint is less green
  waytator_color_matrix_identity(matrix);
  matrix->matrix[0][0] = 1.0 + 0.25 * temperature;
  matrix->matrix[1][1] = 1.0 - 0.25 * tint;
  matrix->matrix[2][2] = 1.0 - 0.25 * temperature;

  //brightness lifts or lowers every channel by the same amount, contrast spreads them about mid grey
  waytator_color_matrix_identity(&step);
  for (int i = 0; i < 3; i++) {
    step.matrix[i][i] = contrast;
    step.offset[i] = 0.5 - 0.5 * contrast + 0.5 * brightness;
  }
  waytator_color_matrix_then(matrix, &step);

  //towards or away from the pixel's own grey, which keeps how light it looks
  {
    const double luma[3] = { WAYTATOR_LUMA_R, WAYTATOR_LUMA_G, WAYTATOR_LUMA_B };

    waytator_color_matrix_identity(&step);
    for (int i = 0; i < 3; i++) {
      for (int j = 0; j < 3; j++)
        step.matrix[i][j] = (1.0 - saturation) * luma[j] + (i == j ? saturation : 0.0);
    }
    waytator_color_matrix_then(matrix, &step);
  }

  //turns the colours round the grey axis, the same matrix as SVG's hueRotate
  {
    const double rows[3][3] = {
      { 0.213 + cos_hue * 0.787 - sin_hue * 0.213,
        0.715 - cos_hue * 0.715 - sin_hue * 0.715,
        0.072 - cos_hue * 0.072 + sin_hue * 0.928 },
      { 0.213 - cos_hue * 0.213 + sin_hue * 0.143,
        0.715 + cos_hue * 0.285 + sin_hue * 0.140,
        0.072 - cos_hue * 0.072 - sin_hue * 0.283 },
      { 0.213 - cos_hue * 0.213 - sin_hue * 0.787,
        0.715 - cos_hue * 0.715 + sin_hue * 0.715,
        0.072 + cos_hue * 0.928 + sin_hue * 0.072 },
    };

    if (hue != 0.0) {
      waytator_color_matrix_rows(&step, rows);
      waytator_color_matrix_then(matrix, &step);
    }
  }
}

//each channel's value with alpha taken out, counted over every pixel that isn't wholly see-through
static void
waytator_color_histogram(cairo_surface_t *source,
                         guint64          counts[3][256],
                         guint64         *total)
{
  const int width = cairo_image_surface_get_width(source);
  const int height = cairo_image_surface_get_height(source);
  const int stride = cairo_image_surface_get_stride(source);
  const guchar *data;

  memset(counts, 0, sizeof(guint64) * 3 * 256);
  *total = 0;
  cairo_surface_flush(source);
  data = cairo_image_surface_get_data(source);
  if (data == NULL)
    return;

  for (int y = 0; y < height; y++) {
    const guint32 *row = (const guint32 *) (data + (gsize) y * stride);

    for (int x = 0; x < width; x++) {
      const guint32 pixel = row[x];
      const guint alpha = pixel >> 24;

      if (alpha == 0)
        continue;

      for (int channel = 0; channel < 3; channel++) {
        const guint value = (pixel >> (16 - 8 * channel)) & 0xff;

        counts[channel][MIN(255u, (value * 255 + alpha / 2) / alpha)]++;
      }
      (*total)++;
    }
  }
}

static void
waytator_color_auto_matrix(cairo_surface_t     *source,
                           WaytatorColorMatrix *matrix)
{
  guint64 counts[3][256];
  guint64 total;
  guint64 clip;

  waytator_color_matrix_identity(matrix);
  waytator_color_histogram(source, counts, &total);
  if (total == 0)
    return;

  clip = (guint64) floor(total * WAYTATOR_AUTO_CLIP);
  for (int channel = 0; channel < 3; channel++) {
    guint64 seen = 0;
    int low = 0;
    int high = 255;

    for (low = 0; low < 255; low++) {
      seen += counts[channel][low];
      if (seen > clip)
        break;
    }

    seen = 0;
    for (high = 255; high > 0; high--) {
      seen += counts[channel][high];
      if (seen > clip)
        break;
    }

    //one flat colour has no range to stretch
    if (high <= low)
      continue;

    matrix->matrix[channel][channel] = 255.0 / (high - low);
    matrix->offset[channel] = -low / (double) (high - low);
  }
}

void
waytator_color_look_matrix(WaytatorColorLook    look,
                           cairo_surface_t     *source,
                           WaytatorColorMatrix *matrix)
{
  static const double grayscale[3][3] = {
    { WAYTATOR_LUMA_R, WAYTATOR_LUMA_G, WAYTATOR_LUMA_B },
    { WAYTATOR_LUMA_R, WAYTATOR_LUMA_G, WAYTATOR_LUMA_B },
    { WAYTATOR_LUMA_R, WAYTATOR_LUMA_G, WAYTATOR_LUMA_B },
  };
  //the usual one, from Microsoft's old sepia filter
  static const double sepia[3][3] = {
    { 0.393, 0.769, 0.189 },
    { 0.349, 0.686, 0.168 },
    { 0.272, 0.534, 0.131 },
  };

  switch (look) {
  case WAYTATOR_COLOR_LOOK_AUTO:
    waytator_color_auto_matrix(source, matrix);
    return;
  case WAYTATOR_COLOR_LOOK_GRAYSCALE:
    waytator_color_matrix_rows(matrix, grayscale);
    return;
  case WAYTATOR_COLOR_LOOK_SEPIA:
    waytator_color_matrix_rows(matrix, sepia);
    return;
  case WAYTATOR_COLOR_LOOK_INVERT:
    waytator_color_matrix_identity(matrix);
    for (int i = 0; i < 3; i++) {
      matrix->matrix[i][i] = -1.0;
      matrix->offset[i] = 1.0;
    }
    return;
  }

  g_return_if_reached();
}

cairo_surface_t *
waytator_color_apply(cairo_surface_t           *source,
                     const WaytatorColorMatrix *matrix)
{
  const int width = cairo_image_surface_get_width(source);
  const int height = cairo_image_surface_get_height(source);
  const int source_stride = cairo_image_surface_get_stride(source);
  cairo_surface_t *result = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  const int result_stride = cairo_image_surface_get_stride(result);
  const guchar *source_data;
  guchar *result_data;
  float m[3][3];
  float offset[3];

  for (int i = 0; i < 3; i++) {
    offset[i] = (float) matrix->offset[i];
    for (int j = 0; j < 3; j++)
      m[i][j] = (float) matrix->matrix[i][j];
  }

  cairo_surface_flush(source);
  source_data = cairo_image_surface_get_data(source);
  result_data = cairo_image_surface_get_data(result);
  if (source_data == NULL || result_data == NULL)
    return result;

  for (int y = 0; y < height; y++) {
    const guint32 *from = (const guint32 *) (source_data + (gsize) y * source_stride);
    guint32 *to = (guint32 *) (result_data + (gsize) y * result_stride);

    for (int x = 0; x < width; x++) {
      const guint32 pixel = from[x];
      const guint alpha = pixel >> 24;
      float in[3];
      guint32 out = (guint32) alpha << 24;

      //see-through stays see-through, whatever an offset would have added
      if (alpha == 0) {
        to[x] = 0;
        continue;
      }

      for (int i = 0; i < 3; i++)
        in[i] = (float) ((pixel >> (16 - 8 * i)) & 0xff) / (float) alpha;

      for (int i = 0; i < 3; i++) {
        float value = m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2] + offset[i];

        value = CLAMP(value, 0.0f, 1.0f);
        out |= (guint32) lrintf(value * (float) alpha) << (16 - 8 * i);
      }
      to[x] = out;
    }
  }

  cairo_surface_mark_dirty(result);
  return result;
}

void
waytator_color_matrix_to_graphene(const WaytatorColorMatrix *matrix,
                                  graphene_matrix_t         *color_matrix,
                                  graphene_vec4_t           *color_offset)
{
  float values[16] = { 0.0f };

  //GTK multiplies the pixel by the transpose, so each output channel is a column here
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++)
      values[j * 4 + i] = (float) matrix->matrix[i][j];
  }
  values[15] = 1.0f;

  graphene_matrix_init_from_float(color_matrix, values);
  graphene_vec4_init(color_offset,
                     (float) matrix->offset[0],
                     (float) matrix->offset[1],
                     (float) matrix->offset[2],
                     0.0f);
}

struct _WaytatorColorPreview {
  GObject parent_instance;

  GdkTexture *texture;
  WaytatorColorMatrix matrix;
};

static void waytator_color_preview_paintable_init(GdkPaintableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(WaytatorColorPreview, waytator_color_preview, G_TYPE_OBJECT,
                              G_IMPLEMENT_INTERFACE(GDK_TYPE_PAINTABLE, waytator_color_preview_paintable_init))

static void
waytator_color_preview_snapshot(GdkPaintable *paintable,
                                GdkSnapshot  *snapshot,
                                double        width,
                                double        height)
{
  WaytatorColorPreview *self = WAYTATOR_COLOR_PREVIEW(paintable);
  const gboolean identity = waytator_color_matrix_is_identity(&self->matrix);

  if (!identity) {
    graphene_matrix_t color_matrix;
    graphene_vec4_t color_offset;

    waytator_color_matrix_to_graphene(&self->matrix, &color_matrix, &color_offset);
    gtk_snapshot_push_color_matrix(GTK_SNAPSHOT(snapshot), &color_matrix, &color_offset);
  }

  gdk_paintable_snapshot(GDK_PAINTABLE(self->texture), snapshot, width, height);

  if (!identity)
    gtk_snapshot_pop(GTK_SNAPSHOT(snapshot));
}

static int
waytator_color_preview_get_intrinsic_width(GdkPaintable *paintable)
{
  return gdk_paintable_get_intrinsic_width(GDK_PAINTABLE(WAYTATOR_COLOR_PREVIEW(paintable)->texture));
}

static int
waytator_color_preview_get_intrinsic_height(GdkPaintable *paintable)
{
  return gdk_paintable_get_intrinsic_height(GDK_PAINTABLE(WAYTATOR_COLOR_PREVIEW(paintable)->texture));
}

//the texture never changes size, only the matrix on it
static GdkPaintableFlags
waytator_color_preview_get_flags(GdkPaintable *paintable)
{
  (void) paintable;

  return GDK_PAINTABLE_STATIC_SIZE;
}

static void
waytator_color_preview_paintable_init(GdkPaintableInterface *iface)
{
  iface->snapshot = waytator_color_preview_snapshot;
  iface->get_intrinsic_width = waytator_color_preview_get_intrinsic_width;
  iface->get_intrinsic_height = waytator_color_preview_get_intrinsic_height;
  iface->get_flags = waytator_color_preview_get_flags;
}

static void
waytator_color_preview_dispose(GObject *object)
{
  WaytatorColorPreview *self = WAYTATOR_COLOR_PREVIEW(object);

  g_clear_object(&self->texture);
  G_OBJECT_CLASS(waytator_color_preview_parent_class)->dispose(object);
}

static void
waytator_color_preview_class_init(WaytatorColorPreviewClass *klass)
{
  G_OBJECT_CLASS(klass)->dispose = waytator_color_preview_dispose;
}

static void
waytator_color_preview_init(WaytatorColorPreview *self)
{
  waytator_color_matrix_identity(&self->matrix);
}

WaytatorColorPreview *
waytator_color_preview_new(GdkTexture                *texture,
                           const WaytatorColorMatrix *matrix)
{
  WaytatorColorPreview *self = g_object_new(WAYTATOR_TYPE_COLOR_PREVIEW, NULL);

  self->texture = g_object_ref(texture);
  self->matrix = *matrix;
  return self;
}

void
waytator_color_preview_set_matrix(WaytatorColorPreview      *preview,
                                  const WaytatorColorMatrix *matrix)
{
  preview->matrix = *matrix;
  gdk_paintable_invalidate_contents(GDK_PAINTABLE(preview));
}

GdkTexture *
waytator_color_preview_get_texture(WaytatorColorPreview *preview)
{
  return preview->texture;
}
