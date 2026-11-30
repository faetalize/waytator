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

G_END_DECLS
