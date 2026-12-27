#include "waytator-stroke-types.h"

#include <string.h>

gboolean
waytator_tool_has_words(WaytatorTool tool)
{
  return tool == WAYTATOR_TOOL_TEXT || tool == WAYTATOR_TOOL_KEYS;
}

gboolean
waytator_tool_is_freehand(WaytatorTool tool)
{
  return tool == WAYTATOR_TOOL_BRUSH || tool == WAYTATOR_TOOL_MARKER;
}

WaytatorStroke *
waytator_stroke_copy(const WaytatorStroke *stroke)
{
  WaytatorStroke *copy = g_new0(WaytatorStroke, 1);

  copy->tool = stroke->tool;
  copy->width = stroke->width;
  copy->r = stroke->r;
  copy->g = stroke->g;
  copy->b = stroke->b;
  copy->a = stroke->a;
  copy->fill_r = stroke->fill_r;
  copy->fill_g = stroke->fill_g;
  copy->fill_b = stroke->fill_b;
  copy->fill_a = stroke->fill_a;
  copy->blur_type = stroke->blur_type;
  copy->pressure = stroke->pressure;
  copy->rotation = stroke->rotation;
  copy->points = g_array_sized_new(FALSE, FALSE, sizeof(WaytatorPoint), stroke->points->len);
  g_array_append_vals(copy->points, stroke->points->data, stroke->points->len);
  if (stroke->text != NULL)
    copy->text = g_strdup(stroke->text);
  return copy;
}

void
waytator_stroke_free(WaytatorStroke *stroke)
{
  if (stroke == NULL)
    return;

  g_clear_pointer(&stroke->points, g_array_unref);
  g_free(stroke->text);
  g_free(stroke);
}

gboolean
waytator_stroke_equal(const WaytatorStroke *left,
                      const WaytatorStroke *right)
{
  if (left == right)
    return TRUE;

  if (left == NULL || right == NULL)
    return FALSE;

  if (left->tool != right->tool
      || left->width != right->width
      || left->r != right->r
      || left->g != right->g
      || left->b != right->b
      || left->a != right->a
      || left->fill_r != right->fill_r
      || left->fill_g != right->fill_g
      || left->fill_b != right->fill_b
      || left->fill_a != right->fill_a
      || left->blur_type != right->blur_type
      || left->pressure != right->pressure
      || left->rotation != right->rotation
      || left->points->len != right->points->len
      || g_strcmp0(left->text, right->text) != 0)
    return FALSE;

  return left->points->len == 0
      || memcmp(left->points->data, right->points->data, left->points->len * sizeof(WaytatorPoint)) == 0;
}
