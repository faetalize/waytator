#include "waytator-dot-cursor.h"

#include <math.h>

GdkTexture *
waytator_dot_cursor_texture(double scale)
{
  const int size = (int) ceil(WAYTATOR_DOT_CURSOR_SIZE * scale);
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
  cairo_t *cr = cairo_create(surface);
  g_autoptr(GBytes) bytes = NULL;
  GdkTexture *texture;

  //drawn in application pixels, at the screen's own pixel density
  cairo_scale(cr, size / (double) WAYTATOR_DOT_CURSOR_SIZE, size / (double) WAYTATOR_DOT_CURSOR_SIZE);
  cairo_arc(cr, WAYTATOR_DOT_CURSOR_SIZE / 2.0, WAYTATOR_DOT_CURSOR_SIZE / 2.0, 3.5, 0.0, 2.0 * G_PI);
  cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
  cairo_fill(cr);
  cairo_arc(cr, WAYTATOR_DOT_CURSOR_SIZE / 2.0, WAYTATOR_DOT_CURSOR_SIZE / 2.0, 2.5, 0.0, 2.0 * G_PI);
  cairo_set_source_rgb(cr, 0.45, 0.45, 0.45);
  cairo_fill(cr);
  cairo_destroy(cr);
  cairo_surface_flush(surface);

  bytes = g_bytes_new(cairo_image_surface_get_data(surface),
                      (gsize) cairo_image_surface_get_stride(surface) * size);
  //cairo's ARGB32 is GDK's default memory layout on every machine
  texture = gdk_memory_texture_new(size, size, GDK_MEMORY_DEFAULT, bytes, cairo_image_surface_get_stride(surface));
  cairo_surface_destroy(surface);
  return texture;
}

//asked for by the compositor's side of GTK whenever the dot is shown on a screen, with that screen's scale. the
//dot keeps its size whatever the cursor theme's size is: it marks a point, it isn't a pointer to find
static GdkTexture *
waytator_dot_cursor_draw(GdkCursor *cursor,
                         int        cursor_size,
                         double     scale,
                         int       *width,
                         int       *height,
                         int       *hotspot_x,
                         int       *hotspot_y,
                         gpointer   data)
{
  (void) cursor;
  (void) cursor_size;
  (void) data;

  *width = WAYTATOR_DOT_CURSOR_SIZE;
  *height = WAYTATOR_DOT_CURSOR_SIZE;
  *hotspot_x = WAYTATOR_DOT_CURSOR_SIZE / 2;
  *hotspot_y = WAYTATOR_DOT_CURSOR_SIZE / 2;
  return waytator_dot_cursor_texture(scale);
}

GdkCursor *
waytator_dot_cursor_new(void)
{
  return gdk_cursor_new_from_callback(waytator_dot_cursor_draw, NULL, NULL, NULL);
}
