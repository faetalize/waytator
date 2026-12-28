#pragma once

//what a drawing is made of, with nothing of GTK in it, so the video edit can hold strokes and be tested on its own.
//drawing and measuring them is in waytator-stroke.h

#include <glib.h>

G_BEGIN_DECLS

typedef enum {
  WAYTATOR_TOOL_PAN,
  WAYTATOR_TOOL_SELECT,
  WAYTATOR_TOOL_CROP,
  WAYTATOR_TOOL_BRUSH,
  WAYTATOR_TOOL_MARKER,
  WAYTATOR_TOOL_ERASER,
  WAYTATOR_TOOL_RECTANGLE,
  WAYTATOR_TOOL_CIRCLE,
  WAYTATOR_TOOL_LINE,
  WAYTATOR_TOOL_ARROW,
  WAYTATOR_TOOL_OCR,
  WAYTATOR_TOOL_TEXT,
  WAYTATOR_TOOL_BLUR,
  WAYTATOR_TOOL_COLOR,
  //a keyboard shortcut drawn as key caps
  WAYTATOR_TOOL_KEYS,
} WaytatorTool;

#define WAYTATOR_N_TOOLS (WAYTATOR_TOOL_KEYS + 1)

//a text or a shortcut, which begins at one point and is as big as what it says
gboolean waytator_tool_has_words(WaytatorTool tool);
//a line that goes wherever the pointer does
gboolean waytator_tool_is_freehand(WaytatorTool tool);

typedef struct {
  double x;
  double y;
  //0 to 1, only read when the stroke has pressure
  double pressure;
} WaytatorPoint;

typedef struct {
  WaytatorTool tool;
  double width;
  double r;
  double g;
  double b;
  double a;
  double fill_r;
  double fill_g;
  double fill_b;
  double fill_a;
  int blur_type;
  //a pen stroke drawn with a stylus, its width follows each point's pressure
  gboolean pressure;
  //how far it is turned about its pivot, in radians, clockwise on screen. lines and arrows keep it at 0 and
  //move their ends instead, see waytator_stroke_get_pivot
  double rotation;
  //WaytatorPoint
  GArray *points;
  //what a text says, or the shortcut of a keys stroke as waytator-keys.h writes it
  char *text;
} WaytatorStroke;

WaytatorStroke *waytator_stroke_copy(const WaytatorStroke *stroke);
//any thread can free a stroke nothing else uses
void waytator_stroke_free(WaytatorStroke *stroke);
//whether two strokes are drawn the same
gboolean waytator_stroke_equal(const WaytatorStroke *left,
                               const WaytatorStroke *right);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorStroke, waytator_stroke_free)

G_END_DECLS
