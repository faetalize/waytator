#pragma once

//what annotating an image and annotating a video have in common, apart from the strokes themselves: the tools' icons and
//sizes, how a shape snaps while it is drawn, and how a selected stroke looks and is taken hold of. none of it knows of a
//window. the arithmetic of selecting is in waytator-select.h

#include "waytator-select.h"
#include "waytator-types.h"

G_BEGIN_DECLS

//a press that moves less than this on screen is a click
#define WAYTATOR_ANNOTATE_DRAG_THRESHOLD 3.0
//between the box of a selected stroke and the buttons that go with it, on screen
#define WAYTATOR_ANNOTATE_ACTIONS_GAP 10.0

//how big the words of a text or keys on a video start out, before waytator_annotate_get_size_scale: big enough to read on a
//video that is scaled down
#define WAYTATOR_ANNOTATE_VIDEO_WORDS_SIZE 48.0
//how far down the picture of a video the middle of a text or keys goes that nothing says a place for, and what stays free
//below
#define WAYTATOR_ANNOTATE_VIDEO_LOW 0.86
#define WAYTATOR_ANNOTATE_VIDEO_LOW_MARGIN 0.04

//the icon on a tool's button
const char *waytator_annotate_get_icon_name(WaytatorTool tool);
//what the button of a tool that makes an object of a video calls it
const char *waytator_annotate_get_tool_name(WaytatorTool tool);

//whether a tool has a size to set at all, whether that is one to read by, with a spinner and more room to grow, and
//whether it is one of thin, medium and thick. never the last two together
gboolean waytator_annotate_has_size(WaytatorTool tool);
gboolean waytator_annotate_has_text_size(WaytatorTool tool);
gboolean waytator_annotate_has_size_presets(WaytatorTool tool);
//whether what it draws can be filled in: the two shapes with an inside, and on a video a text, whose fill is the plate
//under it
gboolean waytator_annotate_has_fill(WaytatorTool tool,
                                    gboolean     on_video);
//index from 0 to WAYTATOR_N_SIZE_PRESETS - 1, in pixels of an image
double waytator_annotate_get_size_preset(WaytatorTool tool,
                                         guint        index);
//the smallest and the biggest size the tool's controls go to
void waytator_annotate_get_size_limits(WaytatorTool tool,
                                       double      *min,
                                       double      *max);
//a size the tool can have, whole and within its limits
double waytator_annotate_clamp_size(WaytatorTool tool,
                                    double       size);

//what a size in the options is multiplied by to get a stroke's width in pixels of a video of that size, so it looks the
//same on every video: the shorter side over 1080. sizes here are always the ones in the options, before this
double waytator_annotate_get_size_scale(int source_width,
                                        int source_height);

//moves the end of a shape that is being drawn from start to where the snap key holds it: a line or an arrow to every 45
//degrees, a rectangle or an ellipse to as wide as it is tall. leaves other tools' alone
void waytator_annotate_snap_end(WaytatorTool tool,
                                double       start_x,
                                double       start_y,
                                double      *x,
                                double      *y);

//the cursor over a handle, or while it is held. NULL for no handle
const char *waytator_annotate_get_cursor_name(WaytatorHandle handle,
                                              gboolean       held);
//the sizes a selection has on screen, in pixels of a picture that takes scale of the screen's for each of its own.
//a finger reaches further than a pointer
WaytatorSelectMetrics waytator_annotate_get_metrics(double   scale,
                                                    gboolean is_touch);
//whether a drag left a stroke as it was. it looks at what a drag can change and at nothing else
gboolean waytator_annotate_is_unchanged(const WaytatorStroke *stroke,
                                        const WaytatorStroke *original);

//both take where the picture is as the matrix from its pixels to the ones drawn on, turned and mirrored too

//how far the box, the handles and the knob reach, for putting the buttons beside them. FALSE for a stroke without ink
gboolean waytator_annotate_get_selection_area(const WaytatorStroke *stroke,
                                              const cairo_matrix_t *to_screen,
                                              WaytatorSelectArea   *area);
//the dashed box, the knob and the handles, light over dark so they show on any picture
void waytator_annotate_draw_selection(cairo_t              *cr,
                                      const WaytatorStroke *stroke,
                                      const cairo_matrix_t *to_screen);
//the same two for several strokes selected together, like the ones of a word written by hand. they only have a box
//around them all, straight on screen, since they move as one and don't turn or resize. area is that box, padding
//included, so a press inside it takes hold of them. FALSE when none of them has ink
gboolean waytator_annotate_get_group_area(const WaytatorStroke *const *strokes,
                                          guint                        n_strokes,
                                          const cairo_matrix_t        *to_screen,
                                          WaytatorSelectArea          *area);
void waytator_annotate_draw_group(cairo_t                  *cr,
                                  const WaytatorSelectArea *area);

//the buttons beside what is selected, hidden at first
GtkWidget *waytator_annotate_new_selection_actions(void);
//adds one to them, which leaves the keyboard with the picture: Delete, Escape and Enter go on working after a click
GtkWidget *waytator_annotate_add_selection_action(GtkWidget  *actions,
                                                  const char *icon_name,
                                                  const char *tooltip,
                                                  GCallback   clicked,
                                                  gpointer    user_data);

G_END_DECLS
