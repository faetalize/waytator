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

//put down by the middle of its caps, which show for themselves
static void
test_keys(void)
{
  check(WAYTATOR_TOOL_KEYS,
        WAYTATOR_TOOL_CURSOR_CROSSHAIR, FALSE, WAYTATOR_TOOL_CURSOR_CROSSHAIR, FALSE, WAYTATOR_PEN_PRESSURE_NONE);
}

static void
test_images_and_videos(void)
{
  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    const gboolean only_images = tool == WAYTATOR_TOOL_PAN
                              || tool == WAYTATOR_TOOL_CROP
                              || tool == WAYTATOR_TOOL_ERASER
                              || tool == WAYTATOR_TOOL_OCR
                              || tool == WAYTATOR_TOOL_COLOR;

    g_test_message("tool %d", tool);
    g_assert_cmpint(waytator_tool_get_places(tool), ==,
                    only_images ? WAYTATOR_TOOL_PLACE_IMAGES
                    : tool == WAYTATOR_TOOL_KEYS ? WAYTATOR_TOOL_PLACE_VIDEOS
                                                 : WAYTATOR_TOOL_PLACE_ANY);
  }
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

//gdk says an axis is there for every tablet event, also when the pen can't sense pressure and the slot holds 0
static void
test_pressure_needs_a_pen_that_senses_it(void)
{
  g_assert_cmpfloat(waytator_tool_event_pressure(WAYTATOR_TOOL_BRUSH, TRUE, 0.0, GDK_AXIS_FLAG_X | GDK_AXIS_FLAG_Y),
                    ==, -1.0);
  g_assert_cmpfloat(waytator_tool_event_pressure(WAYTATOR_TOOL_ERASER, TRUE, 0.0, GDK_AXIS_FLAG_X | GDK_AXIS_FLAG_Y),
                    ==, -1.0);
}

static void
test_pressure_from_a_pen_that_senses_it(void)
{
  g_assert_cmpfloat(waytator_tool_event_pressure(WAYTATOR_TOOL_BRUSH, TRUE, 0.4, GDK_AXIS_FLAG_PRESSURE), ==, 0.4);
  //a tool whose width doesn't follow pressure ignores it
  g_assert_cmpfloat(waytator_tool_event_pressure(WAYTATOR_TOOL_ARROW, TRUE, 0.4, GDK_AXIS_FLAG_PRESSURE), ==, -1.0);
  //a mouse gives no axis
  g_assert_cmpfloat(waytator_tool_event_pressure(WAYTATOR_TOOL_BRUSH, FALSE, 0.0, GDK_AXIS_FLAG_PRESSURE), ==, -1.0);
}

//#105: the draw gesture sees a finger meant for the crop too, and its end cleared the drag before the crop's end
//looked at it
static void
test_draw_gesture_leaves_other_tools_alone(void)
{
  const WaytatorTool theirs[] = {
    WAYTATOR_TOOL_PAN, WAYTATOR_TOOL_SELECT, WAYTATOR_TOOL_CROP, WAYTATOR_TOOL_OCR,
  };
  const WaytatorTool its[] = {
    WAYTATOR_TOOL_BRUSH, WAYTATOR_TOOL_MARKER, WAYTATOR_TOOL_ERASER, WAYTATOR_TOOL_RECTANGLE,
    WAYTATOR_TOOL_CIRCLE, WAYTATOR_TOOL_LINE, WAYTATOR_TOOL_ARROW, WAYTATOR_TOOL_TEXT, WAYTATOR_TOOL_BLUR,
    WAYTATOR_TOOL_KEYS,
  };

  for (guint i = 0; i < G_N_ELEMENTS(theirs); i++)
    g_assert_false(waytator_tool_uses_draw_gesture(theirs[i]));
  for (guint i = 0; i < G_N_ELEMENTS(its); i++)
    g_assert_true(waytator_tool_uses_draw_gesture(its[i]));
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/tool-behaviour/draw-gesture-leaves-other-tools-alone", test_draw_gesture_leaves_other_tools_alone);
  g_test_add_func("/tool-behaviour/pressure-needs-a-pen-that-senses-it", test_pressure_needs_a_pen_that_senses_it);
  g_test_add_func("/tool-behaviour/pressure-from-a-pen-that-senses-it", test_pressure_from_a_pen_that_senses_it);

  g_test_add_func("/tool-behaviour/drawing-tools", test_drawing_tools);
  g_test_add_func("/tool-behaviour/blur", test_blur);
  g_test_add_func("/tool-behaviour/shapes", test_shapes);
  g_test_add_func("/tool-behaviour/text", test_text);
  g_test_add_func("/tool-behaviour/keys", test_keys);
  g_test_add_func("/tool-behaviour/images-and-videos", test_images_and_videos);
  g_test_add_func("/tool-behaviour/own-cursors", test_tools_with_their_own_cursors);

  return g_test_run();
}
