#include "waytator-capture-area.h"

#include <math.h>

//the widest and tallest picture cairo makes
#define WAYTATOR_CAPTURE_AREA_MAX_SIDE 32767

//how far off a whole number a product of a size and a scale may come out and still be that number
#define WAYTATOR_CAPTURE_AREA_SLACK 1e-6

double
waytator_capture_keep_on_screen(double value,
                                double size)
{
  return CLAMP(value, 0.0, nextafter(size, 0.0));
}

void
waytator_capture_outputs_get_bounds(GPtrArray    *outputs,
                                    GdkRectangle *bounds)
{
  *bounds = (GdkRectangle) { 0, 0, 0, 0 };

  for (guint i = 0; i < outputs->len; i++) {
    const WaytatorCaptureOutput *output = g_ptr_array_index(outputs, i);
    const GdkRectangle rect = { output->x, output->y, output->width, output->height };

    if (i == 0)
      *bounds = rect;
    else
      gdk_rectangle_union(bounds, &rect, bounds);
  }
}

//device pixels per logical one
static double
waytator_capture_output_scale_x(const WaytatorCaptureOutput *output)
{
  return cairo_image_surface_get_width(output->surface) / (double) MAX(output->width, 1);
}

static double
waytator_capture_output_scale_y(const WaytatorCaptureOutput *output)
{
  return cairo_image_surface_get_height(output->surface) / (double) MAX(output->height, 1);
}

//a screen's right and bottom edges belong to whatever is next to it
static gboolean
waytator_capture_output_touches(const WaytatorCaptureOutput *output,
                                double                       left,
                                double                       top,
                                double                       right,
                                double                       bottom)
{
  return output->x <= right
         && left < output->x + output->width
         && output->y <= bottom
         && top < output->y + output->height;
}

//the pixels, counted from the edge of a screen, that two corners are on, kept to the ones inside the bounds
static void
waytator_capture_area_snap(double  start,
                           double  end,
                           double  origin,
                           double  scale,
                           double  bounds_start,
                           double  bounds_end,
                           int    *first,
                           int    *last)
{
  const int lowest = (int) ceil((bounds_start - origin) * scale - WAYTATOR_CAPTURE_AREA_SLACK);
  const int highest = (int) floor((bounds_end - origin) * scale + WAYTATOR_CAPTURE_AREA_SLACK) - 1;
  const int a = CLAMP((int) floor((start - origin) * scale), lowest, MAX(highest, lowest));
  const int b = CLAMP((int) floor((end - origin) * scale), lowest, MAX(highest, lowest));

  *first = MIN(a, b);
  *last = MAX(a, b);
}

gboolean
waytator_capture_area_from_corners(GPtrArray           *outputs,
                                   double               start_x,
                                   double               start_y,
                                   double               end_x,
                                   double               end_y,
                                   WaytatorCaptureArea *area)
{
  const WaytatorCaptureOutput *sharpest = NULL;
  GdkRectangle bounds;
  double left;
  double top;
  double right;
  double bottom;
  int first_x;
  int last_x;
  int first_y;
  int last_y;

  if (outputs->len == 0)
    return FALSE;

  //a corner on the far edge is on the last pixel before it, as nothing is past it
  waytator_capture_outputs_get_bounds(outputs, &bounds);
  left = CLAMP(MIN(start_x, end_x), bounds.x, nextafter(bounds.x + bounds.width, bounds.x));
  right = CLAMP(MAX(start_x, end_x), bounds.x, nextafter(bounds.x + bounds.width, bounds.x));
  top = CLAMP(MIN(start_y, end_y), bounds.y, nextafter(bounds.y + bounds.height, bounds.y));
  bottom = CLAMP(MAX(start_y, end_y), bounds.y, nextafter(bounds.y + bounds.height, bounds.y));

  //the first of the sharpest, so screens of one density keep the grid of whichever comes first
  for (guint i = 0; i < outputs->len; i++) {
    const WaytatorCaptureOutput *output = g_ptr_array_index(outputs, i);

    if (waytator_capture_output_touches(output, left, top, right, bottom)
        && (sharpest == NULL
            || waytator_capture_output_scale_x(output) > waytator_capture_output_scale_x(sharpest)))
      sharpest = output;
  }

  if (sharpest == NULL)
    return FALSE;

  waytator_capture_area_snap(left,
                             right,
                             sharpest->x,
                             waytator_capture_output_scale_x(sharpest),
                             bounds.x,
                             bounds.x + bounds.width,
                             &first_x,
                             &last_x);
  waytator_capture_area_snap(top,
                             bottom,
                             sharpest->y,
                             waytator_capture_output_scale_y(sharpest),
                             bounds.y,
                             bounds.y + bounds.height,
                             &first_y,
                             &last_y);

  area->pixel_width = last_x - first_x + 1;
  area->pixel_height = last_y - first_y + 1;
  area->x = sharpest->x + first_x / waytator_capture_output_scale_x(sharpest);
  area->y = sharpest->y + first_y / waytator_capture_output_scale_y(sharpest);
  area->width = area->pixel_width / waytator_capture_output_scale_x(sharpest);
  area->height = area->pixel_height / waytator_capture_output_scale_y(sharpest);
  return TRUE;
}

int
waytator_capture_area_label_output(GPtrArray                 *outputs,
                                   const WaytatorCaptureArea *area,
                                   double                     end_x,
                                   double                     end_y)
{
  int nearest = -1;
  double nearest_distance = G_MAXDOUBLE;

  for (guint i = 0; i < outputs->len; i++) {
    const WaytatorCaptureOutput *output = g_ptr_array_index(outputs, i);
    const double right = output->x + output->width;
    const double bottom = output->y + output->height;
    double distance;

    if (end_x >= output->x && end_x < right && end_y >= output->y && end_y < bottom)
      return (int) i;

    if (area->x >= right || area->x + area->width <= output->x
        || area->y >= bottom || area->y + area->height <= output->y)
      continue;

    distance = hypot(MAX(MAX(output->x - end_x, end_x - right), 0.0), MAX(MAX(output->y - end_y, end_y - bottom), 0.0));
    if (distance < nearest_distance) {
      nearest = (int) i;
      nearest_distance = distance;
    }
  }

  return nearest;
}

//a whole number when it is one give or take the slack
static gboolean
waytator_capture_area_is_whole(double value)
{
  return fabs(value - round(value)) < WAYTATOR_CAPTURE_AREA_SLACK;
}

static void
waytator_capture_area_paint_output(cairo_t                     *cr,
                                   const WaytatorCaptureOutput *output,
                                   const WaytatorCaptureArea   *area,
                                   double                       scale_x,
                                   double                       scale_y)
{
  //each screen's edges rounded to whole pixels of the picture, so two that meet share an edge with no seam
  const double left = round((output->x - area->x) * scale_x);
  const double top = round((output->y - area->y) * scale_y);
  const double right = round((output->x + output->width - area->x) * scale_x);
  const double bottom = round((output->y + output->height - area->y) * scale_y);
  const double ratio_x = scale_x / waytator_capture_output_scale_x(output);
  const double ratio_y = scale_y / waytator_capture_output_scale_y(output);
  double offset_x = (output->x - area->x) * scale_x;
  double offset_y = (output->y - area->y) * scale_y;
  //one at the picture's density, or a whole number of times less, is copied pixel for pixel: each of its pixels
  //becomes a block of the picture's, as it looked on its screen. a ratio in between has to be smoothed
  const gboolean whole = waytator_capture_area_is_whole(ratio_x) && waytator_capture_area_is_whole(ratio_y);
  cairo_pattern_t *pattern;

  if (right <= 0.0 || bottom <= 0.0 || left >= area->pixel_width || top >= area->pixel_height)
    return;

  //on the grid give or take the slack is on it
  if (waytator_capture_area_is_whole(offset_x))
    offset_x = round(offset_x);
  if (waytator_capture_area_is_whole(offset_y))
    offset_y = round(offset_y);

  cairo_save(cr);
  cairo_rectangle(cr, left, top, right - left, bottom - top);
  cairo_clip(cr);
  cairo_translate(cr, offset_x, offset_y);
  cairo_scale(cr, whole ? round(ratio_x) : ratio_x, whole ? round(ratio_y) : ratio_y);
  cairo_set_source_surface(cr, output->surface, 0.0, 0.0);
  pattern = cairo_get_source(cr);
  //past its edge a screen goes on as its last row of pixels, rather than fading into whatever is next to it
  cairo_pattern_set_extend(pattern, CAIRO_EXTEND_PAD);
  cairo_pattern_set_filter(pattern, whole ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
  cairo_paint(cr);
  cairo_restore(cr);
}

GdkTexture *
waytator_capture_area_create_texture(GPtrArray                 *outputs,
                                     const WaytatorCaptureArea *area)
{
  //cairo makes no picture wider or taller than this, so a desktop too big for one at the sharpest screen's
  //density comes out at the density that fits
  const double fit = MIN(1.0,
                         MIN(WAYTATOR_CAPTURE_AREA_MAX_SIDE / (double) area->pixel_width,
                             WAYTATOR_CAPTURE_AREA_MAX_SIDE / (double) area->pixel_height));
  WaytatorCaptureArea fitted = *area;
  cairo_surface_t *surface;
  g_autoptr(GBytes) bytes = NULL;
  double scale_x;
  double scale_y;
  cairo_t *cr;

  if (fit < 1.0) {
    fitted.pixel_width = CLAMP((int) floor(area->pixel_width * fit), 1, WAYTATOR_CAPTURE_AREA_MAX_SIDE);
    fitted.pixel_height = CLAMP((int) floor(area->pixel_height * fit), 1, WAYTATOR_CAPTURE_AREA_MAX_SIDE);
  }

  //out of memory, with a picture this big
  surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, fitted.pixel_width, fitted.pixel_height);
  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    return NULL;
  }

  scale_x = fitted.pixel_width / fitted.width;
  scale_y = fitted.pixel_height / fitted.height;
  cr = cairo_create(surface);

  //the ones at the picture's density last, so where screens overlap the sharp one is what shows
  for (guint pass = 0; pass < 2; pass++) {
    for (guint i = 0; i < outputs->len; i++) {
      const WaytatorCaptureOutput *output = g_ptr_array_index(outputs, i);
      const gboolean sharpest = waytator_capture_output_scale_x(output) >= scale_x - WAYTATOR_CAPTURE_AREA_SLACK;

      if (sharpest == (pass == 1))
        waytator_capture_area_paint_output(cr, output, &fitted, scale_x, scale_y);
    }
  }

  cairo_destroy(cr);
  cairo_surface_flush(surface);
  bytes = g_bytes_new_with_free_func(cairo_image_surface_get_data(surface),
                                     (gsize) cairo_image_surface_get_stride(surface) * fitted.pixel_height,
                                     (GDestroyNotify) cairo_surface_destroy,
                                     surface);
  //GDK_MEMORY_DEFAULT is laid out as cairo's ARGB32
  return gdk_memory_texture_new(fitted.pixel_width,
                                fitted.pixel_height,
                                GDK_MEMORY_DEFAULT,
                                bytes,
                                cairo_image_surface_get_stride(surface));
}

GdkTexture *
waytator_capture_outputs_create_texture(GPtrArray *outputs)
{
  GdkRectangle bounds;
  WaytatorCaptureArea area;

  waytator_capture_outputs_get_bounds(outputs, &bounds);
  if (!waytator_capture_area_from_corners(outputs,
                                          bounds.x,
                                          bounds.y,
                                          bounds.x + bounds.width,
                                          bounds.y + bounds.height,
                                          &area))
    return NULL;

  return waytator_capture_area_create_texture(outputs, &area);
}
