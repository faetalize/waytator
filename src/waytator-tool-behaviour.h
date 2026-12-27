#pragma once

#include "waytator-types.h"

G_BEGIN_DECLS

//what the pointer looks like over the image
typedef enum {
  //the desktop's own arrow
  WAYTATOR_TOOL_CURSOR_ARROW,
  //hidden, the tool's preview stands in for it
  WAYTATOR_TOOL_CURSOR_NONE,
  //a small gray dot, for a tool that starts at an exact point
  WAYTATOR_TOOL_CURSOR_DOT,
  WAYTATOR_TOOL_CURSOR_CROSSHAIR,
  //whatever the tool sets for itself, like select over a handle
  WAYTATOR_TOOL_CURSOR_OWN,
} WaytatorToolCursor;

typedef enum {
  WAYTATOR_PEN_PRESSURE_NONE,
  //the line or the eraser is as wide as the tool's size times the pressure
  WAYTATOR_PEN_PRESSURE_WIDTH,
} WaytatorPenPressure;

typedef enum {
  WAYTATOR_PEN_TILT_NONE,
} WaytatorPenTilt;

typedef struct {
  WaytatorToolCursor cursor;
  //the tool's preview under the pointer: its size, the eraser's ring, the "T"
  gboolean preview;
} WaytatorMouseBehaviour;

typedef struct {
  WaytatorToolCursor cursor;
  //the preview, shown while the pen hovers
  gboolean preview;
  WaytatorPenPressure pressure;
  WaytatorPenTilt tilt;
} WaytatorPenBehaviour;

//how a tool works with a mouse and with a pen. every tool says both, see waytator-tool-behaviour.c
typedef struct {
  WaytatorMouseBehaviour mouse;
  WaytatorPenBehaviour pen;
} WaytatorToolBehaviour;

WaytatorToolBehaviour waytator_tool_behaviour(WaytatorTool tool);

//whether the draw gesture works for this tool. the crop, select and pan gestures see the same finger and do the
//work of the tools it doesn't, so its handlers leave their state alone
gboolean waytator_tool_uses_draw_gesture(WaytatorTool tool);

typedef enum {
  WAYTATOR_TOOL_PLACE_IMAGES = 1 << 0,
  WAYTATOR_TOOL_PLACE_VIDEOS = 1 << 1,
  WAYTATOR_TOOL_PLACE_ANY = WAYTATOR_TOOL_PLACE_IMAGES | WAYTATOR_TOOL_PLACE_VIDEOS,
} WaytatorToolPlaces;

//what a tool is there for. where it isn't it has no button, and its key does whatever it would do without the tool
WaytatorToolPlaces waytator_tool_get_places(WaytatorTool tool);

//the pressure a tool draws with from one event, or -1 for none. has_axis and value are what gdk_event_get_axis
//gave, tool_axes the axes the pen says it has, or GDK_AXIS_FLAG_PRESSURE when there is no pen to ask
double waytator_tool_event_pressure(WaytatorTool tool,
                                    gboolean     has_axis,
                                    double       value,
                                    GdkAxisFlags tool_axes);
//the same for the event a gesture is at, -1 too when there is none
double waytator_tool_get_pressure(WaytatorTool        tool,
                                  GtkEventController *controller);

G_END_DECLS
