#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

//the Color tool's ruler: ticks that slide under a fixed mark, with what it sets and its value above. a drag anywhere
//on it, the wheel or the arrow keys change it, a double click puts it back where it starts. "value-changed" only
//comes from the person using it, never from setting it
#define WAYTATOR_TYPE_COLOR_RULER (waytator_color_ruler_get_type())
G_DECLARE_FINAL_TYPE(WaytatorColorRuler, waytator_color_ruler, WAYTATOR, COLOR_RULER, GtkWidget)

GtkWidget *waytator_color_ruler_new(void);
//whole steps from min to max, and where a double click puts it. a range either side of 0 marks it and gives a drag
//a small catch there
void waytator_color_ruler_set_range(WaytatorColorRuler *ruler,
                                    int                 min,
                                    int                 max,
                                    int                 reset_to);
//animate glides the ticks to the new place
void waytator_color_ruler_set_value(WaytatorColorRuler *ruler,
                                    int                 value,
                                    gboolean            animate);
void waytator_color_ruler_set_text(WaytatorColorRuler *ruler,
                                   const char         *name,
                                   const char         *value);

//one of the Color tool's round buttons: an icon, a ring with an arc for how far its setting is from 0, filled white
//while picked or yellow while lit. "clicked", "reset" on a double click and "step" for the wheel, with the steps
//to go up or down
#define WAYTATOR_TYPE_COLOR_DIAL (waytator_color_dial_get_type())
G_DECLARE_FINAL_TYPE(WaytatorColorDial, waytator_color_dial, WAYTATOR, COLOR_DIAL, GtkWidget)

GtkWidget *waytator_color_dial_new(const char *icon_name,
                                   const char *name);
//from -1 to 1, the arc runs clockwise from the top for more and the other way for less
void waytator_color_dial_set_fraction(WaytatorColorDial *dial,
                                      double             fraction);
void waytator_color_dial_set_selected(WaytatorColorDial *dial,
                                      gboolean           selected);
void waytator_color_dial_set_lit(WaytatorColorDial *dial,
                                 gboolean           lit);

//a look's picture: a texture shown at a fixed size whatever its pixels, so a doubled one stays sharp on a doubled
//display without asking for twice the room. rounded by its CSS
#define WAYTATOR_TYPE_COLOR_THUMB (waytator_color_thumb_get_type())
G_DECLARE_FINAL_TYPE(WaytatorColorThumb, waytator_color_thumb, WAYTATOR, COLOR_THUMB, GtkWidget)

GtkWidget *waytator_color_thumb_new(int width,
                                    int height);
void waytator_color_thumb_set_texture(WaytatorColorThumb *thumb,
                                      GdkTexture         *texture);

//a color as a round dot. picked, a white ring goes round it with a gap. as the rainbow ring of the button for any
//other color, it shows that color in its middle once it has one
#define WAYTATOR_TYPE_COLOR_SWATCH (waytator_color_swatch_get_type())
G_DECLARE_FINAL_TYPE(WaytatorColorSwatch, waytator_color_swatch, WAYTATOR, COLOR_SWATCH, GtkWidget)

//diameter is the dot's, margin the room round it for the ring
GtkWidget *waytator_color_swatch_new(int diameter,
                                     int margin);
//alpha is left out, a pinned color is always shown whole
void waytator_color_swatch_set_color(WaytatorColorSwatch *swatch,
                                     const GdkRGBA       *color);
void waytator_color_swatch_set_selected(WaytatorColorSwatch *swatch,
                                        gboolean             selected);
//the rainbow ring, with color in its middle or nothing, NULL
void waytator_color_swatch_set_rainbow(WaytatorColorSwatch *swatch,
                                       const GdkRGBA       *middle);

//holds one child and fades it out over the given width at either end, for a row that is cut off there
#define WAYTATOR_TYPE_FADE_BIN (waytator_fade_bin_get_type())
G_DECLARE_FINAL_TYPE(WaytatorFadeBin, waytator_fade_bin, WAYTATOR, FADE_BIN, GtkWidget)

GtkWidget *waytator_fade_bin_new(double fade);
void waytator_fade_bin_set_child(WaytatorFadeBin *bin,
                                 GtkWidget       *child);
void waytator_fade_bin_set_fades(WaytatorFadeBin *bin,
                                 gboolean         start,
                                 gboolean         end);

//a drag along a row of buttons scrolled sideways moves it, once it goes further than a click's wobble: then it
//claims the press, so the button under it never clicks, and stops the glide that would pull the row elsewhere
GtkGesture *waytator_drag_scroll_new(GtkScrolledWindow *scroller,
                                     AdwAnimation      *glide);
//on "drag-end": whether that drag moved the row
gboolean waytator_drag_scroll_moved(GtkGesture *drag);

G_END_DECLS
