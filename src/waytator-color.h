#pragma once

#include <cairo.h>
#include <gtk/gtk.h>

G_BEGIN_DECLS

//the Color tool's dials. each one leaves the image as it is at 0. hue goes from -180 to 180 degrees, the rest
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

//a picture's whole mood, which can be dialled back towards the original
typedef enum {
  WAYTATOR_COLOR_LOOK_ORIGINAL,
  WAYTATOR_COLOR_LOOK_VIVID,
  WAYTATOR_COLOR_LOOK_WARM,
  WAYTATOR_COLOR_LOOK_COOL,
  WAYTATOR_COLOR_LOOK_FADE,
  WAYTATOR_COLOR_LOOK_NOIR,
  WAYTATOR_COLOR_LOOK_SEPIA,
  WAYTATOR_COLOR_N_LOOKS,
} WaytatorColorLook;

//exact changes that add up, in this order. half of one makes no sense, so they have no strength
typedef enum {
  WAYTATOR_COLOR_EFFECT_GRAYSCALE,
  WAYTATOR_COLOR_EFFECT_BLACK_WHITE,
  WAYTATOR_COLOR_EFFECT_POSTERIZE,
  WAYTATOR_COLOR_EFFECT_INVERT,
  WAYTATOR_COLOR_N_EFFECTS,
} WaytatorColorEffect;

#define WAYTATOR_COLOR_THRESHOLD_MIN 1
#define WAYTATOR_COLOR_THRESHOLD_MAX 99
#define WAYTATOR_COLOR_THRESHOLD_DEFAULT 50
#define WAYTATOR_COLOR_LEVELS_MIN 2
#define WAYTATOR_COLOR_LEVELS_MAX 8
#define WAYTATOR_COLOR_LEVELS_DEFAULT 4

//everything the Color tool can be set to before it is applied
typedef struct {
  //Auto: each channel stretched to the full range, worked out from the image
  gboolean automatic;
  WaytatorColorAdjust adjust;
  WaytatorColorLook look;
  //how much of the look, 0 to 100
  int strength;
  gboolean effects[WAYTATOR_COLOR_N_EFFECTS];
  //Black & white's cut between black and white, in percent of full lightness
  int threshold;
  //Posterize's levels per channel
  int levels;
} WaytatorColorEdit;

//what a pixel's red, green and blue become, each from 0 to 1 with alpha taken out: out = matrix × in + offset,
//then held to 0 to 1. alpha stays as it is
typedef struct {
  double matrix[3][3];
  double offset[3];
} WaytatorColorMatrix;

//what an edit does to the pixels, in this order: the matrix, then posterize, then black and white, then invert.
//every step is something GSK can draw, so the preview on the GPU and applying on the CPU give the same image
typedef struct {
  WaytatorColorMatrix matrix;
  //levels per channel, 0 for none
  int levels;
  //the cut in percent, 0 for none
  int threshold;
  //after the steps above. without them it is folded into the matrix and this stays FALSE
  gboolean invert;
} WaytatorColorStage;

void waytator_color_edit_init(WaytatorColorEdit *edit);
//nothing switched on and every dial at 0
gboolean waytator_color_edit_is_default(const WaytatorColorEdit *edit);
gboolean waytator_color_adjust_is_identity(const WaytatorColorAdjust *adjust);
void waytator_color_adjust_matrix(const WaytatorColorAdjust *adjust,
                                  WaytatorColorMatrix       *matrix);
//the look at full strength
void waytator_color_look_matrix(WaytatorColorLook    look,
                                WaytatorColorMatrix *matrix);
//each channel stretched so its darkest and lightest bits reach black and white
void waytator_color_auto_matrix(cairo_surface_t     *source,
                                WaytatorColorMatrix *matrix);
//auto_matrix is what waytator_color_auto_matrix gave for the image, only read with Auto on
void waytator_color_edit_stage(const WaytatorColorEdit   *edit,
                               const WaytatorColorMatrix *auto_matrix,
                               WaytatorColorStage        *stage);
gboolean waytator_color_matrix_is_identity(const WaytatorColorMatrix *matrix);
gboolean waytator_color_stage_is_identity(const WaytatorColorStage *stage);
//an ARGB32 image with the stage applied, a new surface
cairo_surface_t *waytator_color_apply(cairo_surface_t          *source,
                                      const WaytatorColorStage *stage);
//the matrix the way gtk_snapshot_push_color_matrix takes it
void waytator_color_matrix_to_graphene(const WaytatorColorMatrix *matrix,
                                       graphene_matrix_t         *color_matrix,
                                       graphene_vec4_t           *color_offset);

//draws a texture with a stage on top, for showing the Color tool on the image before it is applied
#define WAYTATOR_TYPE_COLOR_PREVIEW (waytator_color_preview_get_type())
G_DECLARE_FINAL_TYPE(WaytatorColorPreview, waytator_color_preview, WAYTATOR, COLOR_PREVIEW, GObject)

WaytatorColorPreview *waytator_color_preview_new(GdkTexture               *texture,
                                                 const WaytatorColorStage *stage);
void waytator_color_preview_set_stage(WaytatorColorPreview     *preview,
                                      const WaytatorColorStage *stage);
//TRUE draws the texture as it is, for holding down to compare
void waytator_color_preview_set_bypass(WaytatorColorPreview *preview,
                                       gboolean              bypass);
GdkTexture *waytator_color_preview_get_texture(WaytatorColorPreview *preview);

G_END_DECLS
