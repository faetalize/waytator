#pragma once

#include <cairo.h>
#include <gtk/gtk.h>

G_BEGIN_DECLS

//the Color tool's sliders. each one leaves the image as it is at 0. hue goes from -180 to 180 degrees, the rest
//from -100 to 100
typedef struct {
  double brightness;
  double contrast;
  double saturation;
  double temperature;
  double tint;
  double hue;
} WaytatorColorAdjust;

#define WAYTATOR_COLOR_N_SLIDERS 6

//the Color tool's one-click changes
typedef enum {
  WAYTATOR_COLOR_LOOK_AUTO,
  WAYTATOR_COLOR_LOOK_GRAYSCALE,
  WAYTATOR_COLOR_LOOK_SEPIA,
  WAYTATOR_COLOR_LOOK_INVERT,
} WaytatorColorLook;

//what a pixel's red, green and blue become, each from 0 to 1 with alpha taken out: out = matrix × in + offset,
//then held to 0 to 1. alpha stays as it is. every slider and look is one of these, so the preview can hand it to
//the GPU and applying it gives the same pixels
typedef struct {
  double matrix[3][3];
  double offset[3];
} WaytatorColorMatrix;

gboolean waytator_color_adjust_is_identity(const WaytatorColorAdjust *adjust);
void waytator_color_adjust_matrix(const WaytatorColorAdjust *adjust,
                                  WaytatorColorMatrix       *matrix);
//Auto reads the image: each channel is stretched so its darkest and lightest bits reach black and white
void waytator_color_look_matrix(WaytatorColorLook    look,
                                cairo_surface_t     *source,
                                WaytatorColorMatrix *matrix);
gboolean waytator_color_matrix_is_identity(const WaytatorColorMatrix *matrix);
//an ARGB32 image with the matrix applied, a new surface
cairo_surface_t *waytator_color_apply(cairo_surface_t           *source,
                                      const WaytatorColorMatrix *matrix);
//the matrix the way gtk_snapshot_push_color_matrix takes it
void waytator_color_matrix_to_graphene(const WaytatorColorMatrix *matrix,
                                       graphene_matrix_t         *color_matrix,
                                       graphene_vec4_t           *color_offset);

//draws a texture with a color matrix on top, for showing the sliders on the image before they are applied
#define WAYTATOR_TYPE_COLOR_PREVIEW (waytator_color_preview_get_type())
G_DECLARE_FINAL_TYPE(WaytatorColorPreview, waytator_color_preview, WAYTATOR, COLOR_PREVIEW, GObject)

WaytatorColorPreview *waytator_color_preview_new(GdkTexture                *texture,
                                                 const WaytatorColorMatrix *matrix);
void waytator_color_preview_set_matrix(WaytatorColorPreview      *preview,
                                       const WaytatorColorMatrix *matrix);
GdkTexture *waytator_color_preview_get_texture(WaytatorColorPreview *preview);

G_END_DECLS
