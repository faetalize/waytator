#include "waytator-color.h"

#include <math.h>
#include <string.h>

//how much of each colour counts towards how light a pixel looks, Rec. 709 as used for sRGB
#define WAYTATOR_LUMA_R 0.2126
#define WAYTATOR_LUMA_G 0.7152
#define WAYTATOR_LUMA_B 0.0722

//how much of a channel Auto lets go dark or light at either end, so a few stray pixels don't hold it back
#define WAYTATOR_AUTO_CLIP 0.005

//GSK draws posterize and black and white itself from GTK 4.20. before that the preview works them out on the CPU,
//the tests build both ways
#if GTK_CHECK_VERSION(4, 20, 0) && !defined(WAYTATOR_COLOR_CPU_PREVIEW)
#define WAYTATOR_COLOR_GPU_STEPS 1
#endif

//the most entries GSK's GL and Vulkan renderers take in a discrete table. a bigger one is dropped with "tables too
//big in component transfer" and the image comes out wrong, while the cairo renderer the tests draw with takes any
#define WAYTATOR_COLOR_GPU_TABLE_MAX 10
G_STATIC_ASSERT(WAYTATOR_COLOR_LEVELS_MAX <= WAYTATOR_COLOR_GPU_TABLE_MAX);

//black and white as a straight line steep enough to be a step: lightness from the cut up is white, and anything
//more than 1/2000 below it black. that is far finer than the 1/255 between two shades, and needs no table
#define WAYTATOR_COLOR_THRESHOLD_SLOPE 2000.0f

static inline float
waytator_color_threshold_offset(int threshold)
{
  return 1.0f - WAYTATOR_COLOR_THRESHOLD_SLOPE * (float) threshold / 100.0f;
}

static const double waytator_color_grayscale[3][3] = {
  { WAYTATOR_LUMA_R, WAYTATOR_LUMA_G, WAYTATOR_LUMA_B },
  { WAYTATOR_LUMA_R, WAYTATOR_LUMA_G, WAYTATOR_LUMA_B },
  { WAYTATOR_LUMA_R, WAYTATOR_LUMA_G, WAYTATOR_LUMA_B },
};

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

static void
waytator_color_matrix_invert(WaytatorColorMatrix *matrix)
{
  waytator_color_matrix_identity(matrix);
  for (int i = 0; i < 3; i++) {
    matrix->matrix[i][i] = -1.0;
    matrix->offset[i] = 1.0;
  }
}

//the matrix only part of the way from leaving the image alone, fraction from 0 to 1
static void
waytator_color_matrix_mix(WaytatorColorMatrix *matrix,
                          double               fraction)
{
  for (int i = 0; i < 3; i++) {
    matrix->offset[i] *= fraction;
    for (int j = 0; j < 3; j++)
      matrix->matrix[i][j] = (i == j ? 1.0 - fraction : 0.0) + matrix->matrix[i][j] * fraction;
  }
}

void
waytator_color_edit_init(WaytatorColorEdit *edit)
{
  memset(edit, 0, sizeof *edit);
  edit->look = WAYTATOR_COLOR_LOOK_ORIGINAL;
  edit->strength = 100;
  edit->threshold = WAYTATOR_COLOR_THRESHOLD_DEFAULT;
  edit->levels = WAYTATOR_COLOR_LEVELS_DEFAULT;
}

static gboolean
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
waytator_color_edit_is_default(const WaytatorColorEdit *edit)
{
  if (edit->automatic || edit->look != WAYTATOR_COLOR_LOOK_ORIGINAL || !waytator_color_adjust_is_identity(&edit->adjust))
    return FALSE;

  for (int i = 0; i < WAYTATOR_COLOR_N_EFFECTS; i++) {
    if (edit->effects[i])
      return FALSE;
  }

  return TRUE;
}

gboolean
waytator_color_matrix_is_identity(const WaytatorColorMatrix *matrix)
{
  for (int i = 0; i < 3; i++) {
    if (fabs(matrix->offset[i]) > 1e-9)
      return FALSE;
    for (int j = 0; j < 3; j++) {
      if (fabs(matrix->matrix[i][j] - (i == j ? 1.0 : 0.0)) > 1e-9)
        return FALSE;
    }
  }

  return TRUE;
}

gboolean
waytator_color_stage_is_identity(const WaytatorColorStage *stage)
{
  return stage->levels == 0
      && stage->threshold == 0
      && !stage->invert
      && waytator_color_matrix_is_identity(&stage->matrix);
}

static void
waytator_color_adjust_matrix(const WaytatorColorAdjust *adjust,
                             WaytatorColorMatrix       *matrix)
{
  const double temperature = CLAMP(adjust->temperature, -100.0, 100.0) / 100.0;
  const double tint = CLAMP(adjust->tint, -100.0, 100.0) / 100.0;
  const double brightness = CLAMP(adjust->brightness, -100.0, 100.0) / 100.0;
  //a quarter to four times the spread either side of the middle, so each end of the dial goes as far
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

//the look at full strength
static void
waytator_color_look_matrix(WaytatorColorLook    look,
                           WaytatorColorMatrix *matrix)
{
  //the usual one, from Microsoft's old sepia filter
  static const double sepia[3][3] = {
    { 0.393, 0.769, 0.189 },
    { 0.349, 0.686, 0.168 },
    { 0.272, 0.534, 0.131 },
  };
  WaytatorColorAdjust adjust = { 0 };
  WaytatorColorMatrix step;

  switch (look) {
  case WAYTATOR_COLOR_LOOK_ORIGINAL:
  case WAYTATOR_COLOR_N_LOOKS:
    waytator_color_matrix_identity(matrix);
    return;
  case WAYTATOR_COLOR_LOOK_VIVID:
    adjust.saturation = 35.0;
    adjust.contrast = 15.0;
    break;
  case WAYTATOR_COLOR_LOOK_WARM:
    adjust.temperature = 40.0;
    adjust.saturation = 6.0;
    break;
  case WAYTATOR_COLOR_LOOK_COOL:
    adjust.temperature = -40.0;
    break;
  case WAYTATOR_COLOR_LOOK_FADE:
    adjust.contrast = -35.0;
    adjust.brightness = 8.0;
    adjust.saturation = -25.0;
    break;
  case WAYTATOR_COLOR_LOOK_NOIR:
    waytator_color_matrix_rows(matrix, waytator_color_grayscale);
    adjust.contrast = 45.0;
    adjust.brightness = -6.0;
    waytator_color_adjust_matrix(&adjust, &step);
    waytator_color_matrix_then(matrix, &step);
    return;
  case WAYTATOR_COLOR_LOOK_SEPIA:
    waytator_color_matrix_rows(matrix, sepia);
    return;
  }

  waytator_color_adjust_matrix(&adjust, matrix);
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

        //nearly every pixel of a screenshot is opaque, and needs no unpremultiplying
        counts[channel][alpha == 255 ? value : MIN(255u, (value * 255 + alpha / 2) / alpha)]++;
      }
      (*total)++;
    }
  }
}

void
waytator_color_auto_matrix(cairo_surface_t     *source,
                           WaytatorColorMatrix *matrix)
{
  guint64 counts[3][256];
  guint64 total;
  guint64 clip;

  waytator_color_matrix_identity(matrix);
  if (source == NULL)
    return;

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
waytator_color_edit_stage(const WaytatorColorEdit   *edit,
                          const WaytatorColorMatrix *auto_matrix,
                          WaytatorColorStage        *stage)
{
  WaytatorColorMatrix step;

  memset(stage, 0, sizeof *stage);
  if (edit->automatic && auto_matrix != NULL)
    stage->matrix = *auto_matrix;
  else
    waytator_color_matrix_identity(&stage->matrix);

  waytator_color_adjust_matrix(&edit->adjust, &step);
  waytator_color_matrix_then(&stage->matrix, &step);

  waytator_color_look_matrix(edit->look, &step);
  waytator_color_matrix_mix(&step, CLAMP(edit->strength, 0, 100) / 100.0);
  waytator_color_matrix_then(&stage->matrix, &step);

  if (edit->effects[WAYTATOR_COLOR_EFFECT_GRAYSCALE]) {
    waytator_color_matrix_rows(&step, waytator_color_grayscale);
    waytator_color_matrix_then(&stage->matrix, &step);
  }

  if (edit->effects[WAYTATOR_COLOR_EFFECT_POSTERIZE])
    stage->levels = CLAMP(edit->levels, WAYTATOR_COLOR_LEVELS_MIN, WAYTATOR_COLOR_LEVELS_MAX);
  if (edit->effects[WAYTATOR_COLOR_EFFECT_BLACK_WHITE])
    stage->threshold = CLAMP(edit->threshold, WAYTATOR_COLOR_THRESHOLD_MIN, WAYTATOR_COLOR_THRESHOLD_MAX);

  //nothing that isn't a straight line comes between, so invert is one more matrix
  if (edit->effects[WAYTATOR_COLOR_EFFECT_INVERT]) {
    if (stage->levels == 0 && stage->threshold == 0) {
      waytator_color_matrix_invert(&step);
      waytator_color_matrix_then(&stage->matrix, &step);
    } else {
      stage->invert = TRUE;
    }
  }
}

//the steps after the matrix on one pixel, each channel from 0 to 1. the same as the component transfers the preview
//hands to GSK: a discrete table looks up floor(value × entries), the last entry for 1, and a linear one is held to
//0 to 1
static inline void
waytator_color_after_matrix(const WaytatorColorStage *stage,
                            float                     value[3])
{
  if (stage->levels > 0) {
    for (int i = 0; i < 3; i++) {
      const int step = MIN((int) floorf(value[i] * stage->levels), stage->levels - 1);

      value[i] = (float) step / (float) (stage->levels - 1);
    }
  }

  if (stage->threshold > 0) {
    float grey = (float) WAYTATOR_LUMA_R * value[0] + (float) WAYTATOR_LUMA_G * value[1] + (float) WAYTATOR_LUMA_B * value[2];

    grey = CLAMP(grey, 0.0f, 1.0f);
    grey = WAYTATOR_COLOR_THRESHOLD_SLOPE * grey + waytator_color_threshold_offset(stage->threshold);
    value[0] = value[1] = value[2] = CLAMP(grey, 0.0f, 1.0f);
  }

  if (stage->invert) {
    for (int i = 0; i < 3; i++)
      value[i] = 1.0f - value[i];
  }
}

cairo_surface_t *
waytator_color_apply(cairo_surface_t          *source,
                     const WaytatorColorStage *stage)
{
  const int width = cairo_image_surface_get_width(source);
  const int height = cairo_image_surface_get_height(source);
  const int source_stride = cairo_image_surface_get_stride(source);
  const gboolean has_steps = stage->levels > 0 || stage->threshold > 0 || stage->invert;
  cairo_surface_t *result = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  const int result_stride = cairo_image_surface_get_stride(result);
  const guchar *source_data;
  guchar *result_data;
  float m[3][3];
  float offset[3];

  for (int i = 0; i < 3; i++) {
    offset[i] = (float) stage->matrix.offset[i];
    for (int j = 0; j < 3; j++)
      m[i][j] = (float) stage->matrix.matrix[i][j];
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
      float value[3];
      guint32 out = (guint32) alpha << 24;

      //see-through stays see-through, whatever an offset would have added
      if (alpha == 0) {
        to[x] = 0;
        continue;
      }

      {
        const float unpremultiply = 1.0f / (float) alpha;

        for (int i = 0; i < 3; i++)
          in[i] = (float) ((pixel >> (16 - 8 * i)) & 0xff) * unpremultiply;
      }

      for (int i = 0; i < 3; i++) {
        value[i] = m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2] + offset[i];
        value[i] = CLAMP(value[i], 0.0f, 1.0f);
      }

      if (has_steps)
        waytator_color_after_matrix(stage, value);

      for (int i = 0; i < 3; i++)
        out |= (guint32) lrintf(value[i] * (float) alpha) << (16 - 8 * i);
      to[x] = out;
    }
  }

  cairo_surface_mark_dirty(result);
  return result;
}

GdkTexture *
waytator_color_apply_texture(cairo_surface_t          *source,
                             const WaytatorColorStage *stage)
{
  cairo_surface_t *result = waytator_color_apply(source, stage);
  const int height = cairo_image_surface_get_height(result);
  const int stride = cairo_image_surface_get_stride(result);
  g_autoptr(GBytes) bytes = NULL;

  cairo_surface_flush(result);
  //the texture keeps the surface rather than a copy of its pixels. GDK_MEMORY_DEFAULT is cairo's own ARGB32
  bytes = g_bytes_new_with_free_func(cairo_image_surface_get_data(result),
                                     (gsize) stride * height,
                                     (GDestroyNotify) cairo_surface_destroy,
                                     result);
  return gdk_memory_texture_new(cairo_image_surface_get_width(result), height, GDK_MEMORY_DEFAULT, bytes, stride);
}

//the matrix the way gtk_snapshot_push_color_matrix takes it
static void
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
  WaytatorColorStage stage;
  gboolean bypass;
#ifndef WAYTATOR_COLOR_GPU_STEPS
  //the stage worked out on the CPU, for the steps GSK can't draw before 4.20. made when first drawn
  GdkTexture *steps_texture;
  //the texture's pixels, read back once for every stage after
  cairo_surface_t *steps_source;
#endif
};

static void waytator_color_preview_paintable_init(GdkPaintableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(WaytatorColorPreview, waytator_color_preview, G_TYPE_OBJECT,
                              G_IMPLEMENT_INTERFACE(GDK_TYPE_PAINTABLE, waytator_color_preview_paintable_init))

static void
waytator_color_preview_push_matrix(GtkSnapshot               *snapshot,
                                   const WaytatorColorMatrix *matrix)
{
  graphene_matrix_t color_matrix;
  graphene_vec4_t color_offset;

  waytator_color_matrix_to_graphene(matrix, &color_matrix, &color_offset);
  gtk_snapshot_push_color_matrix(snapshot, &color_matrix, &color_offset);
}

#ifdef WAYTATOR_COLOR_GPU_STEPS
//the same transfer three times over, alpha left alone. takes the transfer
static void
waytator_color_preview_push_transfer(GtkSnapshot          *snapshot,
                                     GskComponentTransfer *channel)
{
  g_autoptr(GskComponentTransfer) alpha = gsk_component_transfer_new_identity();

  gtk_snapshot_push_component_transfer(snapshot, channel, channel, channel, alpha);
  gsk_component_transfer_free(channel);
}

//the stage as GSK nodes around the texture: the innermost is done first, so they are pushed last step first
static void
waytator_color_preview_snapshot_stage(WaytatorColorPreview *self,
                                      GtkSnapshot          *snapshot,
                                      double                width,
                                      double                height)
{
  const WaytatorColorStage *stage = &self->stage;
  guint pushed = 0;

  if (stage->invert) {
    WaytatorColorMatrix invert;

    waytator_color_matrix_invert(&invert);
    waytator_color_preview_push_matrix(snapshot, &invert);
    pushed++;
  }

  if (stage->threshold > 0) {
    WaytatorColorMatrix grey;

    waytator_color_preview_push_transfer(snapshot,
                                         gsk_component_transfer_new_linear(WAYTATOR_COLOR_THRESHOLD_SLOPE,
                                                                           waytator_color_threshold_offset(stage->threshold)));
    waytator_color_matrix_rows(&grey, waytator_color_grayscale);
    waytator_color_preview_push_matrix(snapshot, &grey);
    pushed += 2;
  }

  if (stage->levels > 0) {
    float table[WAYTATOR_COLOR_LEVELS_MAX];

    for (int i = 0; i < stage->levels; i++)
      table[i] = (float) i / (float) (stage->levels - 1);
    waytator_color_preview_push_transfer(snapshot, gsk_component_transfer_new_discrete(stage->levels, table));
    pushed++;
  }

  if (!waytator_color_matrix_is_identity(&stage->matrix)) {
    waytator_color_preview_push_matrix(snapshot, &stage->matrix);
    pushed++;
  }

  gdk_paintable_snapshot(GDK_PAINTABLE(self->texture), snapshot, width, height);
  for (guint i = 0; i < pushed; i++)
    gtk_snapshot_pop(snapshot);
}
#else
static GdkTexture *
waytator_color_preview_cpu_texture(WaytatorColorPreview *self)
{
  if (self->steps_source == NULL) {
    self->steps_source = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                    gdk_texture_get_width(self->texture),
                                                    gdk_texture_get_height(self->texture));
    //GDK_MEMORY_DEFAULT is cairo's own ARGB32
    gdk_texture_download(self->texture,
                         cairo_image_surface_get_data(self->steps_source),
                         cairo_image_surface_get_stride(self->steps_source));
    cairo_surface_mark_dirty(self->steps_source);
  }

  return waytator_color_apply_texture(self->steps_source, &self->stage);
}

static void
waytator_color_preview_snapshot_stage(WaytatorColorPreview *self,
                                      GtkSnapshot          *snapshot,
                                      double                width,
                                      double                height)
{
  //a matrix alone still goes to the GPU, it is what dragging a dial changes
  if (self->stage.levels == 0 && self->stage.threshold == 0 && !self->stage.invert) {
    waytator_color_preview_push_matrix(snapshot, &self->stage.matrix);
    gdk_paintable_snapshot(GDK_PAINTABLE(self->texture), snapshot, width, height);
    gtk_snapshot_pop(snapshot);
    return;
  }

  if (self->steps_texture == NULL)
    self->steps_texture = waytator_color_preview_cpu_texture(self);
  gdk_paintable_snapshot(GDK_PAINTABLE(self->steps_texture), snapshot, width, height);
}
#endif

static void
waytator_color_preview_snapshot(GdkPaintable *paintable,
                                GdkSnapshot  *snapshot,
                                double        width,
                                double        height)
{
  WaytatorColorPreview *self = WAYTATOR_COLOR_PREVIEW(paintable);

  if (self->bypass || waytator_color_stage_is_identity(&self->stage)) {
    gdk_paintable_snapshot(GDK_PAINTABLE(self->texture), snapshot, width, height);
    return;
  }

  waytator_color_preview_snapshot_stage(self, GTK_SNAPSHOT(snapshot), width, height);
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

//the texture never changes size, only the stage on it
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
#ifndef WAYTATOR_COLOR_GPU_STEPS
  g_clear_object(&self->steps_texture);
  g_clear_pointer(&self->steps_source, cairo_surface_destroy);
#endif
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
  waytator_color_matrix_identity(&self->stage.matrix);
}

WaytatorColorPreview *
waytator_color_preview_new(GdkTexture               *texture,
                           const WaytatorColorStage *stage)
{
  WaytatorColorPreview *self = g_object_new(WAYTATOR_TYPE_COLOR_PREVIEW, NULL);

  self->texture = g_object_ref(texture);
  self->stage = *stage;
  return self;
}

void
waytator_color_preview_set_stage(WaytatorColorPreview     *preview,
                                 const WaytatorColorStage *stage)
{
  if (memcmp(&preview->stage, stage, sizeof *stage) == 0)
    return;

  preview->stage = *stage;
#ifndef WAYTATOR_COLOR_GPU_STEPS
  g_clear_object(&preview->steps_texture);
#endif
  gdk_paintable_invalidate_contents(GDK_PAINTABLE(preview));
}

void
waytator_color_preview_set_bypass(WaytatorColorPreview *preview,
                                  gboolean              bypass)
{
  if (preview->bypass == bypass)
    return;

  preview->bypass = bypass;
  gdk_paintable_invalidate_contents(GDK_PAINTABLE(preview));
}

GdkTexture *
waytator_color_preview_get_texture(WaytatorColorPreview *preview)
{
  return preview->texture;
}
