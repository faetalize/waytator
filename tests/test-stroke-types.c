//copies of a stroke stand on their own, and two strokes are only equal when they are drawn the same
#include <glib.h>

#include "waytator-stroke-types.h"

static WaytatorStroke *
waytator_test_stroke(void)
{
  const WaytatorPoint points[] = { { 10.0, 20.0, 1.0 }, { 60.0, 80.0, 0.5 } };
  WaytatorStroke *stroke = g_new0(WaytatorStroke, 1);

  stroke->tool = WAYTATOR_TOOL_RECTANGLE;
  stroke->width = 8.0;
  stroke->r = 0.9;
  stroke->g = 0.2;
  stroke->b = 0.3;
  stroke->a = 1.0;
  stroke->fill_r = 0.1;
  stroke->fill_g = 0.4;
  stroke->fill_b = 0.7;
  stroke->fill_a = 0.5;
  stroke->rotation = 0.25;
  stroke->points = g_array_new(FALSE, FALSE, sizeof(WaytatorPoint));
  g_array_append_vals(stroke->points, points, G_N_ELEMENTS(points));
  stroke->text = g_strdup("text");
  return stroke;
}

//each change on a copy of its own, or a second one would hide that the first isn't seen
#define assert_seen(change) \
  G_STMT_START { \
    g_autoptr(WaytatorStroke) other = waytator_stroke_copy(stroke); \
    g_test_message(#change); \
    change; \
    g_assert_false(waytator_stroke_equal(stroke, other)); \
    g_assert_false(waytator_stroke_equal(other, stroke)); \
  } G_STMT_END

static void
test_copy(void)
{
  g_autoptr(WaytatorStroke) stroke = waytator_test_stroke();
  g_autoptr(WaytatorStroke) copy = waytator_stroke_copy(stroke);

  g_assert_true(waytator_stroke_equal(stroke, copy));

  //changing the copy leaves the stroke it came from alone
  g_array_index(copy->points, WaytatorPoint, 1).x = 61.0;
  copy->text[0] = 'n';
  g_assert_cmpfloat(g_array_index(stroke->points, WaytatorPoint, 1).x, ==, 60.0);
  g_assert_cmpstr(stroke->text, ==, "text");
}

static void
test_equal(void)
{
  g_autoptr(WaytatorStroke) stroke = waytator_test_stroke();
  const WaytatorPoint third = { 1.0, 2.0, 1.0 };

  assert_seen(other->tool = WAYTATOR_TOOL_CIRCLE);
  assert_seen(other->width = 9.0);
  assert_seen(other->r = 0.0);
  assert_seen(other->g = 0.0);
  assert_seen(other->b = 0.0);
  assert_seen(other->a = 0.0);
  assert_seen(other->blur_type = 1);
  assert_seen(other->pressure = TRUE);
  assert_seen(other->rotation = 0.5);
  assert_seen(other->text[0] = 'n');
  assert_seen(g_clear_pointer(&other->text, g_free));
  assert_seen(g_array_append_val(other->points, third));
  assert_seen(g_array_index(other->points, WaytatorPoint, 1).x = 61.0);
  assert_seen(g_array_index(other->points, WaytatorPoint, 1).pressure = 0.4);

  g_assert_false(waytator_stroke_equal(stroke, NULL));
  g_assert_true(waytator_stroke_equal(stroke, stroke));
}

//restyling a shape can change nothing but its fill, which is still something to save and to undo
static void
test_equal_sees_the_fill(void)
{
  g_autoptr(WaytatorStroke) stroke = waytator_test_stroke();

  assert_seen(other->fill_r = 0.0);
  assert_seen(other->fill_g = 0.0);
  assert_seen(other->fill_b = 0.0);
  assert_seen(other->fill_a = 0.0);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/stroke-types/copy", test_copy);
  g_test_add_func("/stroke-types/equal", test_equal);
  g_test_add_func("/stroke-types/equal-sees-the-fill", test_equal_sees_the_fill);

  return g_test_run();
}
