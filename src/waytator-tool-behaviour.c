#include "waytator-tool-behaviour.h"

//a tool without a case below is a build error, so a new tool can't be added without saying how it works with a
//mouse and with a pen. there's no default for the same reason
#pragma GCC diagnostic error "-Wswitch"

//every field is an argument, so none can be left out the way a struct literal would let it be
static WaytatorMouseBehaviour
waytator_mouse(WaytatorToolCursor cursor,
               gboolean           preview)
{
  return (WaytatorMouseBehaviour){ cursor, preview };
}

static WaytatorPenBehaviour
waytator_pen(WaytatorToolCursor  cursor,
             gboolean            preview,
             WaytatorPenPressure pressure,
             WaytatorPenTilt     tilt)
{
  return (WaytatorPenBehaviour){ cursor, preview, pressure, tilt };
}

static WaytatorToolBehaviour
waytator_both(WaytatorMouseBehaviour mouse,
              WaytatorPenBehaviour   pen)
{
  return (WaytatorToolBehaviour){ mouse, pen };
}

WaytatorToolBehaviour
waytator_tool_behaviour(WaytatorTool tool)
{
  switch (tool) {
  //the pen's preview is its cursor. the mouse keeps its arrow over it
  case WAYTATOR_TOOL_BRUSH:
  case WAYTATOR_TOOL_ERASER:
    return waytator_both(waytator_mouse(WAYTATOR_TOOL_CURSOR_ARROW, TRUE),
                         waytator_pen(WAYTATOR_TOOL_CURSOR_NONE, TRUE, WAYTATOR_PEN_PRESSURE_WIDTH,
                                      WAYTATOR_PEN_TILT_NONE));
  //a highlighter keeps an even width, like the pen it stands for
  case WAYTATOR_TOOL_MARKER:
  case WAYTATOR_TOOL_TEXT:
    return waytator_both(waytator_mouse(WAYTATOR_TOOL_CURSOR_ARROW, TRUE),
                         waytator_pen(WAYTATOR_TOOL_CURSOR_NONE, TRUE, WAYTATOR_PEN_PRESSURE_NONE,
                                      WAYTATOR_PEN_TILT_NONE));
  //a shape starts at an exact point, which the dot shows and a circle as wide as the line would cover
  case WAYTATOR_TOOL_RECTANGLE:
  case WAYTATOR_TOOL_CIRCLE:
  case WAYTATOR_TOOL_LINE:
  case WAYTATOR_TOOL_ARROW:
    return waytator_both(waytator_mouse(WAYTATOR_TOOL_CURSOR_ARROW, TRUE),
                         waytator_pen(WAYTATOR_TOOL_CURSOR_DOT, FALSE, WAYTATOR_PEN_PRESSURE_NONE,
                                      WAYTATOR_PEN_TILT_NONE));
  //a rectangle dragged out from a corner. its size is a strength, so a circle of it would preview nothing
  case WAYTATOR_TOOL_BLUR:
  //put down by its middle, and its caps show on the picture themselves
  case WAYTATOR_TOOL_KEYS:
    return waytator_both(waytator_mouse(WAYTATOR_TOOL_CURSOR_CROSSHAIR, FALSE),
                         waytator_pen(WAYTATOR_TOOL_CURSOR_CROSSHAIR, FALSE, WAYTATOR_PEN_PRESSURE_NONE,
                                      WAYTATOR_PEN_TILT_NONE));
  //not drawing tools, they keep the cursors they set for themselves
  case WAYTATOR_TOOL_PAN:
  case WAYTATOR_TOOL_SELECT:
  case WAYTATOR_TOOL_CROP:
  case WAYTATOR_TOOL_OCR:
  case WAYTATOR_TOOL_COLOR:
    return waytator_both(waytator_mouse(WAYTATOR_TOOL_CURSOR_OWN, FALSE),
                         waytator_pen(WAYTATOR_TOOL_CURSOR_OWN, FALSE, WAYTATOR_PEN_PRESSURE_NONE,
                                      WAYTATOR_PEN_TILT_NONE));
  }

  g_return_val_if_reached(waytator_both(waytator_mouse(WAYTATOR_TOOL_CURSOR_ARROW, FALSE),
                                        waytator_pen(WAYTATOR_TOOL_CURSOR_ARROW, FALSE,
                                                     WAYTATOR_PEN_PRESSURE_NONE, WAYTATOR_PEN_TILT_NONE)));
}

double
waytator_tool_event_pressure(WaytatorTool tool,
                             gboolean     has_axis,
                             double       value,
                             GdkAxisFlags tool_axes)
{
  if (waytator_tool_behaviour(tool).pen.pressure != WAYTATOR_PEN_PRESSURE_WIDTH
      || !has_axis
      || (tool_axes & GDK_AXIS_FLAG_PRESSURE) == 0)
    return -1.0;

  return value;
}

double
waytator_tool_get_pressure(WaytatorTool        tool,
                           GtkEventController *controller)
{
  GdkEvent *event = gtk_event_controller_get_current_event(controller);
  GdkDeviceTool *pen;
  double pressure = 0.0;
  gboolean has_axis;

  if (event == NULL)
    return -1.0;

  has_axis = gdk_event_get_axis(event, GDK_AXIS_PRESSURE, &pressure);
  pen = gdk_event_get_device_tool(event);
  return waytator_tool_event_pressure(tool,
                                      has_axis,
                                      pressure,
                                      pen != NULL ? gdk_device_tool_get_axes(pen) : GDK_AXIS_FLAG_PRESSURE);
}

gboolean
waytator_tool_uses_draw_gesture(WaytatorTool tool)
{
  switch (tool) {
  case WAYTATOR_TOOL_PAN:
  case WAYTATOR_TOOL_SELECT:
  case WAYTATOR_TOOL_CROP:
  case WAYTATOR_TOOL_OCR:
  case WAYTATOR_TOOL_COLOR:
    return FALSE;
  case WAYTATOR_TOOL_BRUSH:
  case WAYTATOR_TOOL_MARKER:
  case WAYTATOR_TOOL_ERASER:
  case WAYTATOR_TOOL_RECTANGLE:
  case WAYTATOR_TOOL_CIRCLE:
  case WAYTATOR_TOOL_LINE:
  case WAYTATOR_TOOL_ARROW:
  case WAYTATOR_TOOL_TEXT:
  case WAYTATOR_TOOL_BLUR:
  case WAYTATOR_TOOL_KEYS:
    return TRUE;
  }

  g_return_val_if_reached(TRUE);
}

gboolean
waytator_tool_works_on_images(WaytatorTool tool)
{
  switch (tool) {
  case WAYTATOR_TOOL_PAN:
  case WAYTATOR_TOOL_SELECT:
  case WAYTATOR_TOOL_CROP:
  case WAYTATOR_TOOL_BRUSH:
  case WAYTATOR_TOOL_MARKER:
  case WAYTATOR_TOOL_ERASER:
  case WAYTATOR_TOOL_RECTANGLE:
  case WAYTATOR_TOOL_CIRCLE:
  case WAYTATOR_TOOL_LINE:
  case WAYTATOR_TOOL_ARROW:
  case WAYTATOR_TOOL_OCR:
  case WAYTATOR_TOOL_TEXT:
  case WAYTATOR_TOOL_BLUR:
  case WAYTATOR_TOOL_COLOR:
    return TRUE;
  //shows which keys are pressed as a video goes along, a picture has no such moment
  case WAYTATOR_TOOL_KEYS:
    return FALSE;
  }

  g_return_val_if_reached(FALSE);
}

gboolean
waytator_tool_works_on_videos(WaytatorTool tool)
{
  switch (tool) {
  case WAYTATOR_TOOL_SELECT:
  case WAYTATOR_TOOL_BRUSH:
  case WAYTATOR_TOOL_MARKER:
  case WAYTATOR_TOOL_RECTANGLE:
  case WAYTATOR_TOOL_CIRCLE:
  case WAYTATOR_TOOL_LINE:
  case WAYTATOR_TOOL_ARROW:
  case WAYTATOR_TOOL_TEXT:
  case WAYTATOR_TOOL_BLUR:
  case WAYTATOR_TOOL_KEYS:
    return TRUE;
  //the video editor fits the picture to its view and crops and turns it itself. an eraser would take out an annotation
  //for all of its time, which Delete does where it can be seen
  case WAYTATOR_TOOL_PAN:
  case WAYTATOR_TOOL_CROP:
  case WAYTATOR_TOOL_ERASER:
  case WAYTATOR_TOOL_OCR:
  case WAYTATOR_TOOL_COLOR:
    return FALSE;
  }

  g_return_val_if_reached(FALSE);
}
