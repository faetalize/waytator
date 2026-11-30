//how every tool works with a mouse and with a pen
#include <glib.h>

#include "waytator-tool-behaviour.h"

static void
check(WaytatorTool        tool,
      WaytatorToolCursor  mouse_cursor,
      gboolean            mouse_preview,
      WaytatorToolCursor  pen_cursor,
      gboolean            pen_preview,
      WaytatorPenPressure pen_pressure)
{
  const WaytatorToolBehaviour behaviour = waytator_tool_behaviour(tool);

  g_test_message("tool %d", tool);
  g_assert_cmpint(behaviour.mouse.cursor, ==, mouse_cursor);
  g_assert_cmpint(behaviour.mouse.preview, ==, mouse_preview);
  g_assert_cmpint(behaviour.pen.cursor, ==, pen_cursor);
  g_assert_cmpint(behaviour.pen.preview, ==, pen_preview);
  g_assert_cmpint(behaviour.pen.pressure, ==, pen_pressure);
  //nothing uses tilt yet
  g_assert_cmpint(behaviour.pen.tilt, ==, WAYTATOR_PEN_TILT_NONE);
}

static void
test_drawing_tools(void)
{
  //the pen's preview is its cursor, the mouse keeps its arrow over it
  check(WAYTATOR_TOOL_BRUSH,
        WAYTATOR_TOOL_CURSOR_ARROW, TRUE, WAYTATOR_TOOL_CURSOR_NONE, TRUE, WAYTATOR_PEN_PRESSURE_WIDTH);
  check(WAYTATOR_TOOL_MARKER,
        WAYTATOR_TOOL_CURSOR_ARROW, TRUE, WAYTATOR_TOOL_CURSOR_NONE, TRUE, WAYTATOR_PEN_PRESSURE_NONE);
  check(WAYTATOR_TOOL_ERASER,
        WAYTATOR_TOOL_CURSOR_ARROW, TRUE, WAYTATOR_TOOL_CURSOR_NONE, TRUE, WAYTATOR_PEN_PRESSURE_WIDTH);
}

static void
test_blur(void)
{
  //its size is a strength, not a width, so a circle of it would preview nothing
  check(WAYTATOR_TOOL_BLUR,
        WAYTATOR_TOOL_CURSOR_CROSSHAIR, FALSE, WAYTATOR_TOOL_CURSOR_CROSSHAIR, FALSE, WAYTATOR_PEN_PRESSURE_NONE);
}

static void
test_shapes(void)
{
  const WaytatorTool shapes[] = {
    WAYTATOR_TOOL_RECTANGLE, WAYTATOR_TOOL_CIRCLE, WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_ARROW,
  };

  //a shape starts at an exact point, which the pen's dot shows and a width circle would cover
  for (guint i = 0; i < G_N_ELEMENTS(shapes); i++)
    check(shapes[i],
          WAYTATOR_TOOL_CURSOR_ARROW, TRUE, WAYTATOR_TOOL_CURSOR_DOT, FALSE, WAYTATOR_PEN_PRESSURE_NONE);
}

static void
test_text(void)
{
  check(WAYTATOR_TOOL_TEXT,
        WAYTATOR_TOOL_CURSOR_ARROW, TRUE, WAYTATOR_TOOL_CURSOR_NONE, TRUE, WAYTATOR_PEN_PRESSURE_NONE);
}

static void
test_tools_with_their_own_cursors(void)
{
  const WaytatorTool tools[] = {
    WAYTATOR_TOOL_PAN, WAYTATOR_TOOL_SELECT, WAYTATOR_TOOL_CROP, WAYTATOR_TOOL_OCR,
  };

  for (guint i = 0; i < G_N_ELEMENTS(tools); i++)
    check(tools[i],
          WAYTATOR_TOOL_CURSOR_OWN, FALSE, WAYTATOR_TOOL_CURSOR_OWN, FALSE, WAYTATOR_PEN_PRESSURE_NONE);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/tool-behaviour/drawing-tools", test_drawing_tools);
  g_test_add_func("/tool-behaviour/blur", test_blur);
  g_test_add_func("/tool-behaviour/shapes", test_shapes);
  g_test_add_func("/tool-behaviour/text", test_text);
  g_test_add_func("/tool-behaviour/own-cursors", test_tools_with_their_own_cursors);

  return g_test_run();
}
