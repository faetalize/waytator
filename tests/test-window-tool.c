//a real window on a Broadway display of the test's own: changing tool in the middle of a drag, which a second
//finger on the toolbar does, the Color tool: when what it is set to becomes part of the image, and its ruler, and the
//pinned colors.
//skips where gtk4-broadwayd isn't installed
#include <adwaita.h>
#include <math.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/un.h>

#include "waytator-capture.h"
#include "waytator-color-widgets.h"
#include "waytator-last-tool.h"
#include "waytator-stroke.h"
#include "waytator-window-private.h"

static AdwApplication *test_app;

//a window open on a 64 by 48 image all of one pixel, as cairo keeps it
static WaytatorWindow *
test_window_open(guint32 pixel)
{
  guint32 *data = g_new(guint32, 64 * 48);
  g_autoptr(GBytes) pixels = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  g_autoptr(GBytes) png = NULL;
  g_autoptr(GError) error = NULL;
  WaytatorWindow *window = waytator_window_new(test_app);

  for (guint i = 0; i < 64 * 48; i++)
    data[i] = pixel;
  pixels = g_bytes_new_take(data, 64 * 48 * 4);
  texture = gdk_memory_texture_new(64, 48, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, pixels, 64 * 4);
  png = gdk_texture_save_to_png_bytes(texture);
  g_assert_true(waytator_window_open_bytes(window, png, "test.png", NULL, &error));
  g_assert_no_error(error);
  return window;
}

static WaytatorWindow *
test_window_with_image(void)
{
  WaytatorWindow *window = test_window_open(0);

  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_BRUSH);
  return window;
}

//where a brush drag leaves things after its first moves: drawing, with the stroke it draws into in the document
static WaytatorStroke *
test_begin_stroke(WaytatorWindow *window)
{
  const GdkRGBA red = { 1.0, 0.0, 0.0, 1.0 };
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_BRUSH, 8.0, &red, &red, 0);

  waytator_stroke_add_point(stroke, 10.0, 10.0);
  waytator_stroke_add_point(stroke, 30.0, 20.0);
  g_ptr_array_add(waytator_window_strokes(window), stroke);
  window->current_stroke = stroke;
  window->drawing = TRUE;
  window->last_draw_x = 30.0;
  window->last_draw_y = 20.0;
  return stroke;
}

//picking the eraser mid-stroke calls the stroke off. left to the eraser, its next move erased the stroke still
//being drawn into, and picking the brush again wrote into the freed stroke
static void
test_tool_change_calls_off_the_stroke(void)
{
  WaytatorWindow *window = test_window_with_image();

  test_begin_stroke(window);
  gtk_toggle_button_set_active(window->eraser_tool_button, TRUE);

  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_ERASER);
  g_assert_false(window->drawing);
  g_assert_null(window->current_stroke);
  g_assert_cmpuint(waytator_window_strokes(window)->len, ==, 0);

  gtk_window_destroy(GTK_WINDOW(window));
}

//shows the window and waits until its image has been laid out, for tests that say where on it something happens
static void
test_show(WaytatorWindow *window)
{
  gtk_window_present(GTK_WINDOW(window));
  while (!gtk_widget_get_mapped(GTK_WIDGET(window->drawing_area))
         || gtk_widget_get_width(GTK_WIDGET(window->drawing_area)) == 0)
    g_main_context_iteration(NULL, TRUE);
}

//what a press of another button does to a drag under way. GTK takes the drag's point away before it says the drag
//is over, so the gesture has no start point by then, which is how one that never saw an event is here
static void
test_end_without_point(GtkGesture *gesture)
{
  g_assert_false(gtk_gesture_drag_get_start_point(GTK_GESTURE_DRAG(gesture), NULL, NULL));
  g_signal_emit_by_name(gesture, "drag-end", 0.0, 0.0);
}

//a drag of a drawing tool from its press on, moved once
static void
test_begin_drag(WaytatorWindow *window)
{
  g_signal_emit_by_name(window->draw_gesture, "drag-begin", 5.0, 5.0);
  g_assert_true(window->drawing);
  g_assert_nonnull(window->current_stroke);
  waytator_stroke_add_point(window->current_stroke, 30.0, 20.0);
  window->last_draw_x = 30.0;
  window->last_draw_y = 20.0;
}

//a brush stroke cut off by another button is a finished stroke: auto-copy copies it
static void
test_button_mid_stroke_finishes_brush(void)
{
  WaytatorWindow *window = test_window_with_image();

  test_show(window);
  window->auto_copy_latest_change = TRUE;
  test_begin_drag(window);
  test_end_without_point(window->draw_gesture);

  g_assert_false(window->drawing);
  g_assert_null(window->current_stroke);
  g_assert_cmpuint(waytator_window_strokes(window)->len, ==, 1);
  g_assert_true(window->copy_in_progress);

  while (window->copy_in_progress)
    g_main_context_iteration(NULL, TRUE);
  gtk_window_destroy(GTK_WINDOW(window));
}

//a blur is merged into the image like any other, rather than left behind as a stroke
static void
test_button_mid_stroke_merges_blur(void)
{
  WaytatorWindow *window = test_window_with_image();

  test_show(window);
  gtk_toggle_button_set_active(window->blur_tool_button, TRUE);
  window->blur_commit_warning_accepted = TRUE;
  test_begin_drag(window);
  test_end_without_point(window->draw_gesture);

  g_assert_null(window->current_stroke);
  g_assert_cmpuint(waytator_window_strokes(window)->len, ==, 0);
  g_assert_true(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

static GtkWidget *
test_find_popover(WaytatorWindow *window)
{
  for (GtkWidget *child = gtk_widget_get_first_child(window->canvas_surface); child != NULL;
       child = gtk_widget_get_next_sibling(child)) {
    if (GTK_IS_POPOVER(child))
      return child;
  }
  return NULL;
}

//a text asks for its words, and closing that leaves nothing for the next stroke to be added to
static void
test_button_mid_stroke_asks_for_text(void)
{
  WaytatorWindow *window = test_window_with_image();
  GtkWidget *popover;

  test_show(window);
  gtk_toggle_button_set_active(window->text_tool_button, TRUE);
  test_begin_drag(window);
  test_end_without_point(window->draw_gesture);

  popover = test_find_popover(window);
  g_assert_nonnull(popover);
  gtk_popover_popdown(GTK_POPOVER(popover));
  //closing takes it off the canvas
  while (test_find_popover(window) != NULL)
    g_main_context_iteration(NULL, TRUE);
  g_assert_null(window->current_stroke);
  g_assert_cmpuint(waytator_window_strokes(window)->len, ==, 0);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//a finger's end reaches the pan gestures too, whatever the tool. called off, its blur takes its undo step along
static void
test_finger_blur_called_off_leaves_no_step(void)
{
  WaytatorWindow *window = test_window_with_image();
  GListModel *toplevels = gtk_window_get_toplevels();
  GtkWindow *dialog = NULL;

  test_show(window);
  gtk_toggle_button_set_active(window->blur_tool_button, TRUE);
  test_begin_drag(window);
  test_end_without_point(window->draw_gesture);
  test_end_without_point(window->touch_pan_gesture);
  test_end_without_point(window->view_pan_gesture);
  g_assert_true(window->blur_commit_warning_showing);

  for (guint i = 0; i < g_list_model_get_n_items(toplevels); i++) {
    g_autoptr(GtkWindow) toplevel = g_list_model_get_item(toplevels, i);

    if (gtk_window_get_transient_for(toplevel) == GTK_WINDOW(window))
      dialog = toplevel;
  }
  g_assert_nonnull(dialog);
  gtk_window_close(dialog);
  while (window->blur_commit_warning_showing)
    g_main_context_iteration(NULL, TRUE);

  g_assert_cmpuint(waytator_window_strokes(window)->len, ==, 0);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//a drag of the select tool that has moved a stroke, the point it began at given in the canvas view
static void
test_begin_select_drag(WaytatorWindow *window)
{
  graphene_point_t start;
  double scale;

  test_begin_stroke(window);
  window->drawing = FALSE;
  window->current_stroke = NULL;
  gtk_toggle_button_set_active(window->select_tool_button, TRUE);
  test_show(window);

  scale = gtk_widget_get_width(GTK_WIDGET(window->drawing_area)) / 64.0;
  g_assert_true(gtk_widget_compute_point(GTK_WIDGET(window->drawing_area), GTK_WIDGET(window->canvas_view),
                                         &GRAPHENE_POINT_INIT(10.0 * scale, 10.0 * scale), &start));
  g_signal_emit_by_name(window->select_gesture, "drag-begin", (double) start.x, (double) start.y);
  g_signal_emit_by_name(window->select_gesture, "drag-update", 40.0, 0.0);
  g_assert_true(window->select_moved);
  g_assert_true(waytator_document_can_undo(window->document));
}

//a finger's drag that comes back to where it began changed nothing. the pan gestures hear of its end first
static void
test_finger_select_back_leaves_no_step(void)
{
  WaytatorWindow *window = test_window_with_image();

  test_begin_select_drag(window);
  test_end_without_point(window->touch_pan_gesture);
  test_end_without_point(window->select_gesture);
  g_assert_false(window->drawing);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

static double
test_stroke_x(WaytatorWindow *window)
{
  WaytatorStroke *stroke = g_ptr_array_index(waytator_window_strokes(window), 0);

  return g_array_index(stroke->points, WaytatorPoint, 0).x;
}

//the select tool's drag covers the space around the image as well, where the canvas view alone hears of the finger
static void
test_pen_calls_off_select_drag_beside_image(void)
{
  WaytatorWindow *window = test_window_with_image();
  const gint64 now = g_get_monotonic_time();

  g_assert_false(waytator_window_canvas_touch_begin(window, GINT_TO_POINTER(1), now));
  test_begin_select_drag(window);
  g_assert_cmpfloat(test_stroke_x(window), !=, 10.0);

  g_assert_true(waytator_palm_rejection_pen_in(&window->palm_rejection, now));
  waytator_window_call_off_touches(window);
  g_assert_false(window->drawing);
  g_assert_null(window->select_original);
  g_assert_cmpfloat(test_stroke_x(window), ==, 10.0);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//with no touch down the drag is the mouse's, and a pen coming near leaves it alone
static void
test_pen_leaves_mouse_select_drag(void)
{
  WaytatorWindow *window = test_window_with_image();
  const gint64 now = g_get_monotonic_time();

  g_assert_false(waytator_window_canvas_touch_begin(window, GINT_TO_POINTER(1), now));
  g_assert_false(waytator_palm_rejection_touch_event(&window->palm_rejection, GINT_TO_POINTER(1), TRUE));
  test_begin_select_drag(window);

  g_assert_true(waytator_palm_rejection_pen_in(&window->palm_rejection, now));
  waytator_window_call_off_touches(window);
  g_assert_true(window->drawing);
  g_assert_nonnull(window->select_original);

  gtk_window_destroy(GTK_WINDOW(window));
}

//a second finger calls the drag off, also one beside the image
static void
test_second_finger_calls_off_select_drag_beside_image(void)
{
  WaytatorWindow *window = test_window_with_image();
  const gint64 now = g_get_monotonic_time();

  g_assert_false(waytator_window_canvas_touch_begin(window, GINT_TO_POINTER(1), now));
  test_begin_select_drag(window);
  g_assert_false(waytator_window_canvas_touch_begin(window, GINT_TO_POINTER(2), now));
  g_assert_false(window->drawing);
  g_assert_null(window->select_original);
  g_assert_cmpfloat(test_stroke_x(window), ==, 10.0);

  gtk_window_destroy(GTK_WINDOW(window));
}

//Save a copy is still writing when an edit and an overwrite follow, and the overwrite fails: the edit is in no file
static void
test_failed_overwrite_during_copy_stays_unsaved(void)
{
  g_autofree char *dir = g_dir_make_tmp("waytator-save-XXXXXX", NULL);
  g_autofree char *copy_path = g_build_filename(dir, "copy.png", NULL);
  g_autofree char *missing_path = g_build_filename(dir, "gone", "image.png", NULL);
  g_autoptr(GFile) copy = g_file_new_for_path(copy_path);
  WaytatorWindow *window = test_window_with_image();

  //a file whose folder has gone, which no save can write to
  g_clear_object(&window->current_file);
  window->current_file = g_file_new_for_path(missing_path);
  waytator_document_mark_saved(window->document);

  test_begin_stroke(window);
  window->drawing = FALSE;
  window->current_stroke = NULL;
  g_assert_true(waytator_window_save_to_file(window, copy));
  //the copy is over before the overwrite is, but the window only hears of it once the main loop runs
  while (!g_file_query_exists(copy, NULL))
    g_usleep(1000);
  g_usleep(20000);

  waytator_window_record_undo_step(window);
  test_begin_stroke(window);
  window->drawing = FALSE;
  window->current_stroke = NULL;
  gtk_widget_activate_action(GTK_WIDGET(window), "win.save", NULL);

  for (gint64 until = g_get_monotonic_time() + 300 * G_TIME_SPAN_MILLISECOND; g_get_monotonic_time() < until;) {
    if (!g_main_context_iteration(NULL, FALSE))
      g_usleep(1000);
  }
  g_assert_false(window->save_in_progress);
  g_assert_true(waytator_document_has_unsaved_changes(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
  g_remove(copy_path);
  g_rmdir(dir);
}

//an opaque orange image in the Color tool
static WaytatorWindow *
test_window_in_color_tool(void)
{
  WaytatorWindow *window = test_window_open(0xffc06020);

  gtk_toggle_button_set_active(window->color_tool_button, TRUE);
  g_assert_cmpint(window->active_tool, ==, WAYTATOR_TOOL_COLOR);
  return window;
}

//the document's first pixel, as cairo keeps it
static guint32
test_document_pixel(WaytatorWindow *window)
{
  g_autoptr(GBytes) pixels = NULL;
  int width;
  int height;
  gsize stride;

  g_assert_true(waytator_document_get_image(window->document, &pixels, &width, &height, &stride));
  return *(const guint32 *) g_bytes_get_data(pixels, NULL);
}

//a click on a button. gtk_widget_activate would only click it after GtkButton's short pressed-down look
static void
test_click(GtkWidget *button)
{
  g_signal_emit_by_name(button, "clicked");
}

//turns a dial the way the wheel over it does, the dials counted from Brightness
static void
test_turn_dial(WaytatorWindow *window,
               int             dial,
               int             steps)
{
  g_signal_emit_by_name(window->color_dials[dial + 1], "step", steps);
}

//a key as the window's own key controller hears it, TRUE when a press was taken
static gboolean
test_key(WaytatorWindow *window,
         const char     *signal,
         guint           keyval,
         guint           keycode,
         GdkModifierType state)
{
  g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(GTK_WIDGET(window));

  for (guint i = 0; i < g_list_model_get_n_items(controllers); i++) {
    g_autoptr(GObject) controller = g_list_model_get_item(controllers, i);
    gboolean handled = FALSE;

    if (!GTK_IS_EVENT_CONTROLLER_KEY(controller))
      continue;

    if (g_str_equal(signal, "key-pressed"))
      g_signal_emit_by_name(controller, signal, keyval, keycode, state, &handled);
    else
      g_signal_emit_by_name(controller, signal, keyval, keycode, state);
    return handled;
  }

  g_assert_not_reached();
  return FALSE;
}

//a dial shows on the image without changing it, and leaving the tool makes it one step that undo takes back
static void
test_color_applies_on_leaving(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const guint32 before = test_document_pixel(window);

  test_turn_dial(window, 0, 50);
  g_assert_cmpfloat(window->color_edit.adjust.brightness, ==, 50.0);
  g_assert_true(waytator_window_color_pending(window));
  g_assert_nonnull(window->color_preview);
  g_assert_true(gtk_picture_get_paintable(window->picture) == GDK_PAINTABLE(window->color_preview));
  g_assert_cmphex(test_document_pixel(window), ==, before);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_false(waytator_window_color_pending(window));
  g_assert_null(window->color_preview);
  g_assert_true(gtk_picture_get_paintable(window->picture) == GDK_PAINTABLE(window->texture));
  g_assert_cmphex(test_document_pixel(window), !=, before);
  g_assert_cmpfloat(window->color_edit.adjust.brightness, ==, 0.0);

  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmphex(test_document_pixel(window), ==, before);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//undo and Reset put everything back without touching the image or its history
static void
test_color_undo_resets(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const guint32 before = test_document_pixel(window);

  test_turn_dial(window, 2, -100);
  test_click(window->color_effect_buttons[WAYTATOR_COLOR_EFFECT_INVERT]);
  g_assert_true(gtk_widget_get_sensitive(GTK_WIDGET(window->undo_button)));
  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_false(waytator_window_color_pending(window));
  g_assert_cmpfloat(window->color_edit.adjust.saturation, ==, 0.0);
  g_assert_false(window->color_edit.effects[WAYTATOR_COLOR_EFFECT_INVERT]);

  test_turn_dial(window, 2, -100);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.color-reset", NULL);
  g_assert_false(waytator_window_color_pending(window));

  //nothing was applied, so leaving the tool leaves the image as it was
  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_cmphex(test_document_pixel(window), ==, before);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//a dial, a look and an effect from all three tabs are applied together, as one step
static void
test_color_applies_as_one_step(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  guint32 pixel;

  test_turn_dial(window, 2, -100);
  gtk_toggle_button_set_active(window->color_tabs[1], TRUE);
  test_click(window->color_look_buttons[WAYTATOR_COLOR_LOOK_SEPIA]);
  gtk_toggle_button_set_active(window->color_tabs[2], TRUE);
  test_click(window->color_effect_buttons[WAYTATOR_COLOR_EFFECT_INVERT]);
  g_assert_cmpint(window->color_edit.look, ==, WAYTATOR_COLOR_LOOK_SEPIA);
  g_assert_true(window->color_edit.effects[WAYTATOR_COLOR_EFFECT_INVERT]);

  gtk_widget_activate_action(GTK_WIDGET(window), "win.color-apply", NULL);
  g_assert_false(waytator_window_color_pending(window));
  pixel = test_document_pixel(window);
  //grey, then sepia makes it warm, then invert makes it cool: more blue than red
  g_assert_cmpuint(pixel & 0xff, >, (pixel >> 16) & 0xff);

  gtk_widget_activate_action(GTK_WIDGET(window), "win.undo", NULL);
  g_assert_cmphex(test_document_pixel(window), ==, 0xffc06020);
  g_assert_false(waytator_document_can_undo(window->document));

  gtk_window_destroy(GTK_WINDOW(window));
}

//the ruler is there only when it has something to set
static void
test_color_ruler_only_when_needed(void)
{
  WaytatorWindow *window = test_window_in_color_tool();

  g_assert_true(gtk_revealer_get_reveal_child(window->color_ruler_revealer));

  gtk_toggle_button_set_active(window->color_tabs[1], TRUE);
  g_assert_false(gtk_revealer_get_reveal_child(window->color_ruler_revealer));
  test_click(window->color_look_buttons[WAYTATOR_COLOR_LOOK_WARM]);
  g_assert_true(gtk_revealer_get_reveal_child(window->color_ruler_revealer));
  test_click(window->color_look_buttons[WAYTATOR_COLOR_LOOK_ORIGINAL]);
  g_assert_false(gtk_revealer_get_reveal_child(window->color_ruler_revealer));

  gtk_toggle_button_set_active(window->color_tabs[2], TRUE);
  test_click(window->color_effect_buttons[WAYTATOR_COLOR_EFFECT_GRAYSCALE]);
  g_assert_false(gtk_revealer_get_reveal_child(window->color_ruler_revealer));
  test_click(window->color_effect_buttons[WAYTATOR_COLOR_EFFECT_BLACK_WHITE]);
  g_assert_true(gtk_revealer_get_reveal_child(window->color_ruler_revealer));

  gtk_window_destroy(GTK_WINDOW(window));
}

//with Black & white and Posterize on, a click on the one not on the ruler moves the ruler to it, the next one
//switches it off and gives the ruler back to the other
static void
test_color_effect_ruler_moves(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  GtkWidget *black_white = window->color_effect_buttons[WAYTATOR_COLOR_EFFECT_BLACK_WHITE];
  GtkWidget *posterize = window->color_effect_buttons[WAYTATOR_COLOR_EFFECT_POSTERIZE];

  gtk_toggle_button_set_active(window->color_tabs[2], TRUE);
  test_click(black_white);
  test_click(posterize);
  g_assert_cmpint(window->color_effect, ==, WAYTATOR_COLOR_EFFECT_POSTERIZE);
  g_assert_true(gtk_widget_has_css_class(posterize, "ruled"));

  test_click(black_white);
  g_assert_true(window->color_edit.effects[WAYTATOR_COLOR_EFFECT_BLACK_WHITE]);
  g_assert_cmpint(window->color_effect, ==, WAYTATOR_COLOR_EFFECT_BLACK_WHITE);

  test_click(black_white);
  g_assert_false(window->color_edit.effects[WAYTATOR_COLOR_EFFECT_BLACK_WHITE]);
  g_assert_cmpint(window->color_effect, ==, WAYTATOR_COLOR_EFFECT_POSTERIZE);
  g_assert_false(gtk_widget_has_css_class(posterize, "ruled"));

  gtk_window_destroy(GTK_WINDOW(window));
}

static gboolean
test_has_visible(GtkWidget *widget,
                 GType      type)
{
  if (!gtk_widget_get_visible(widget))
    return FALSE;
  if (g_type_is_a(G_OBJECT_TYPE(widget), type))
    return TRUE;
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    if (test_has_visible(child, type))
      return TRUE;
  }
  return FALSE;
}

static int
test_find_shortcut(const char *title)
{
  for (int i = 0; i < WAYTATOR_N_SHORTCUTS; i++) {
    if (g_strcmp0(waytator_window_shortcut_title(i), title) == 0)
      return i;
  }
  return -1;
}

//the key that holds compare is a shortcut like the tools' ones: in the list on \ to start with, shown in the corner
//of its button, and flagged when another shortcut is put on the same key. it was a key of its own, which none of
//that knew about
static void
test_color_compare_is_a_shortcut(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const int brush = WAYTATOR_SHORTCUT_TOOL_FIRST + WAYTATOR_TOOL_BRUSH;
  const int compare = test_find_shortcut("Compare with original");

  g_assert_cmpint(compare, >=, 0);
  g_assert_cmpstr(waytator_window_shortcut_accel(window, compare), ==, "backslash");
  g_assert_true(test_has_visible(window->color_compare_button, g_type_from_name("WaytatorKeyHint")));

  g_free(window->shortcut_accels[brush]);
  window->shortcut_accels[brush] = g_strdup("backslash");
  g_assert_cmpint(waytator_window_shortcut_conflict(window, compare, FALSE), ==, brush);

  gtk_window_destroy(GTK_WINDOW(window));
}

//compare acts while held: on at the press, off only when that key, or the click or button it is on, is let go. it is
//nothing outside the Color tool, where its key does what it would otherwise
static void
test_color_compare_shortcut_holds(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const WaytatorShortcut compare = WAYTATOR_SHORTCUT_COMPARE_ORIGINAL;

  test_turn_dial(window, 0, 40);
  g_assert_true(waytator_window_shortcut_is_active(window, compare));
  g_assert_cmpstr(gtk_widget_get_tooltip_text(window->color_compare_button), ==,
                  "Hold to compare with the original (Backslash)");

  g_assert_true(test_key(window, "key-pressed", GDK_KEY_backslash, 51, 0));
  g_assert_true(window->color_comparing);
  test_key(window, "key-released", GDK_KEY_a, 38, 0);
  g_assert_true(window->color_comparing);
  test_key(window, "key-released", GDK_KEY_backslash, 51, 0);
  g_assert_false(window->color_comparing);

  g_free(window->shortcut_accels[compare]);
  window->shortcut_accels[compare] = g_strdup("right-click");
  waytator_window_activate_shortcut(window, compare);
  g_assert_true(window->color_comparing);
  waytator_window_release_shortcut(window, 0, "right-click");
  g_assert_false(window->color_comparing);

  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_false(waytator_window_shortcut_is_active(window, compare));

  gtk_window_destroy(GTK_WINDOW(window));
}

//compare on a shifted key ends when that key comes up, whichever came up first. with Shift gone, the key comes up as
//what it types without it: bar as backslash
static void
test_color_compare_shifted_key(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const WaytatorShortcut compare = WAYTATOR_SHORTCUT_COMPARE_ORIGINAL;

  test_turn_dial(window, 0, 40);
  g_free(window->shortcut_accels[compare]);
  window->shortcut_accels[compare] = g_strdup("<Shift>bar");
  g_assert_true(test_key(window, "key-pressed", GDK_KEY_bar, 51, GDK_SHIFT_MASK));
  g_assert_true(window->color_comparing);
  test_key(window, "key-released", GDK_KEY_Shift_L, 50, GDK_SHIFT_MASK);
  g_assert_true(window->color_comparing);
  test_key(window, "key-released", GDK_KEY_backslash, 51, 0);
  g_assert_false(window->color_comparing);

  gtk_window_destroy(GTK_WINDOW(window));
}

//Enter applies the sliders, but not from inside a dialog such as Preferences, where the key is the dialog's
static void
test_color_enter_not_in_dialog(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  AdwDialog *dialog = adw_dialog_new();
  GtkWidget *check = gtk_check_button_new_with_label("Something");

  test_turn_dial(window, 0, 40);
  adw_dialog_set_child(dialog, check);
  adw_dialog_present(dialog, GTK_WIDGET(window));
  gtk_window_set_focus(GTK_WINDOW(window), check);
  g_assert_true(gtk_root_get_focus(GTK_ROOT(window)) == check);
  test_key(window, "key-pressed", GDK_KEY_Return, 36, 0);
  g_assert_true(waytator_window_color_pending(window));

  adw_dialog_force_close(dialog);
  gtk_window_set_focus(GTK_WINDOW(window), NULL);
  test_key(window, "key-pressed", GDK_KEY_Return, 36, 0);
  g_assert_false(waytator_window_color_pending(window));

  gtk_window_destroy(GTK_WINDOW(window));
}

//a flip from the keyboard while something is set applies it first, so the flipped image keeps it
static void
test_color_applies_before_flip(void)
{
  WaytatorWindow *window = test_window_in_color_tool();
  const guint32 before = test_document_pixel(window);

  test_turn_dial(window, 0, -60);
  gtk_widget_activate_action(GTK_WIDGET(window), "win.flip-horizontal", NULL);
  g_assert_false(waytator_window_color_pending(window));
  g_assert_cmphex(test_document_pixel(window), !=, before);

  gtk_window_destroy(GTK_WINDOW(window));
}

//what a test saved, so the next one starts from the defaults
static void
test_forget_settings(void)
{
  g_autofree char *path = waytator_settings_path();

  g_remove(path);
}

//drawing tools start on the first pinned color, and a color's key or its circle picks it for the tool in use
static void
test_palette_picks(void)
{
  WaytatorWindow *window = test_window_with_image();

  g_assert_cmpuint(window->palette_built, ==, window->n_palette_colors);
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &window->palette_colors[0]));

  waytator_window_activate_shortcut(window, WAYTATOR_SHORTCUT_COLOR_FIRST + 2);
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &window->palette_colors[2]));
  g_signal_emit_by_name(window->palette_buttons[1], "clicked");
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &window->palette_colors[1]));

  //the highlighter keeps its own transparency
  gtk_toggle_button_set_active(window->highlighter_tool_button, TRUE);
  {
    const double alpha = window->tool_colors[WAYTATOR_TOOL_MARKER].alpha;

    waytator_window_activate_shortcut(window, WAYTATOR_SHORTCUT_COLOR_FIRST);
    g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_MARKER], &window->palette_colors[0]));
    g_assert_cmpfloat(window->tool_colors[WAYTATOR_TOOL_MARKER].alpha, ==, alpha);
  }

  gtk_window_destroy(GTK_WINDOW(window));
}

//changing a pinned color changes it for the tools drawing with it, and only for those. another color can be pinned
static void
test_palette_change_and_pin(void)
{
  WaytatorWindow *window = test_window_with_image();
  const GdkRGBA teal = { 0.0, 0.5, 0.5, 1.0 };
  const GdkRGBA brown = { 0.5, 0.3, 0.1, 1.0 };
  const guint pinned = window->n_palette_colors;

  waytator_window_activate_shortcut(window, WAYTATOR_SHORTCUT_COLOR_FIRST + 1);
  gtk_toggle_button_set_active(window->highlighter_tool_button, TRUE);
  waytator_window_activate_shortcut(window, WAYTATOR_SHORTCUT_COLOR_FIRST + 2);
  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);

  waytator_window_change_pinned_color(window, 1, &teal);
  g_assert_true(waytator_window_same_color(&window->palette_colors[1], &teal));
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &teal));
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_RECTANGLE], &teal));
  g_assert_false(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_MARKER], &teal));

  waytator_window_set_stroke_color(window, &brown);
  g_assert_true(waytator_window_pin_color(window, &brown));
  g_assert_cmpuint(window->n_palette_colors, ==, pinned + 1);
  g_assert_cmpuint(window->palette_built, ==, pinned + 1);
  g_assert_true(waytator_window_same_color(&window->palette_colors[pinned], &brown));

  gtk_window_destroy(GTK_WINDOW(window));
  test_forget_settings();
}

//the drawing tools draw in one color, so a color picked with one stays picked with the others, and the shapes share
//their fill. the highlighter keeps its own
static void
test_palette_shared(void)
{
  WaytatorWindow *window = test_window_with_image();
  const GdkRGBA highlighter = window->tool_colors[WAYTATOR_TOOL_MARKER];
  const GdkRGBA teal = { 0.0, 0.5, 0.5, 1.0 };

  waytator_window_activate_shortcut(window, WAYTATOR_SHORTCUT_COLOR_FIRST + 2);
  gtk_toggle_button_set_active(window->arrow_tool_button, TRUE);
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_ARROW], &window->palette_colors[2]));

  gtk_toggle_button_set_active(window->text_tool_button, TRUE);
  waytator_window_activate_shortcut(window, WAYTATOR_SHORTCUT_COLOR_FIRST + 1);
  gtk_toggle_button_set_active(window->highlighter_tool_button, TRUE);
  g_assert_true(gdk_rgba_equal(&window->tool_colors[WAYTATOR_TOOL_MARKER], &highlighter));
  waytator_window_activate_shortcut(window, WAYTATOR_SHORTCUT_COLOR_FIRST + 3);
  gtk_toggle_button_set_active(window->brush_tool_button, TRUE);
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &window->palette_colors[1]));

  gtk_toggle_button_set_active(window->rectangle_tool_button, TRUE);
  gtk_color_dialog_button_set_rgba(window->fill_color_button, &teal);
  gtk_toggle_button_set_active(window->circle_tool_button, TRUE);
  g_assert_true(gdk_rgba_equal(&window->tool_fill_colors[WAYTATOR_TOOL_CIRCLE], &teal));

  gtk_window_destroy(GTK_WINDOW(window));
}

//a tool remembered from when each one had a color of its own comes back with the others drawing in its color and
//filling with its fill
static void
test_palette_shared_from_last_tool(void)
{
  g_autofree char *path = waytator_settings_path();
  g_autofree char *folder = g_path_get_dirname(path);
  g_autofree char *contents = g_strdup_printf("[preferences]\nremember_last_tool=true\n\n"
                                              "[" WAYTATOR_LAST_TOOL_GROUP "]\ntool=%s\n"
                                              "%s_color=rgb(255,0,0)\n%s_color=rgb(0,0,255)\n"
                                              "%s_fill_color=rgb(0,255,0)\n%s_fill_color=rgb(255,255,0)\n",
                                              waytator_last_tool_name(WAYTATOR_TOOL_RECTANGLE),
                                              waytator_last_tool_name(WAYTATOR_TOOL_BRUSH),
                                              waytator_last_tool_name(WAYTATOR_TOOL_RECTANGLE),
                                              waytator_last_tool_name(WAYTATOR_TOOL_RECTANGLE),
                                              waytator_last_tool_name(WAYTATOR_TOOL_CIRCLE));
  const GdkRGBA blue = { 0.0, 0.0, 1.0, 1.0 };
  const GdkRGBA green = { 0.0, 1.0, 0.0, 1.0 };
  WaytatorWindow *window;

  g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
  g_assert_true(g_file_set_contents(path, contents, -1, NULL));
  window = test_window_with_image();
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &blue));
  g_assert_true(waytator_window_same_color(&window->tool_fill_colors[WAYTATOR_TOOL_CIRCLE], &green));
  gtk_window_destroy(GTK_WINDOW(window));
  test_forget_settings();
}

//changing a pinned color leaves the blur's and the eraser's own colors alone, black and white as two pins are
static void
test_palette_change_leaves_fixed_colors(void)
{
  WaytatorWindow *window = test_window_with_image();
  const GdkRGBA black = { 0.0, 0.0, 0.0, 1.0 };
  const GdkRGBA white = { 1.0, 1.0, 1.0, 1.0 };
  const GdkRGBA blue = { 0.0, 0.0, 1.0, 1.0 };
  const GdkRGBA blur = window->tool_colors[WAYTATOR_TOOL_BLUR];
  const GdkRGBA eraser = window->tool_colors[WAYTATOR_TOOL_ERASER];

  waytator_window_change_pinned_color(window, 1, &black);
  waytator_window_change_pinned_color(window, 1, &blue);
  waytator_window_change_pinned_color(window, 2, &white);
  waytator_window_change_pinned_color(window, 2, &blue);
  g_assert_true(gdk_rgba_equal(&window->tool_colors[WAYTATOR_TOOL_BLUR], &blur));
  g_assert_true(gdk_rgba_equal(&window->tool_colors[WAYTATOR_TOOL_ERASER], &eraser));

  gtk_window_destroy(GTK_WINDOW(window));
  test_forget_settings();
}

//what the color picker gives goes to the pinned color it was opened on. one taken away in another window moves the
//others up, and the picked color then goes nowhere rather than onto the one that moved into its place
static void
test_palette_picker_after_unpin(void)
{
  WaytatorWindow *window = test_window_with_image();
  const GdkRGBA purple = { 0.5, 0.0, 0.5, 1.0 };
  const GdkRGBA was = window->palette_colors[1];
  const GdkRGBA moved = window->palette_colors[2];

  //what the other window's save brings here: the first one gone, the rest moved up
  for (guint i = 0; i + 1 < window->n_palette_colors; i++)
    window->palette_colors[i] = window->palette_colors[i + 1];
  window->n_palette_colors--;
  waytator_window_palette_rebuild(window);

  waytator_window_take_picked_color(window, 1, &was, &purple);
  g_assert_true(waytator_window_same_color(&window->palette_colors[1], &moved));

  gtk_window_destroy(GTK_WINDOW(window));
  test_forget_settings();
}

//a pinned color's menu goes once closed, also when its circle is rebuilt away before then, as another window
//changing how many there are does. the circle stays until the menu has gone from it
static void
test_palette_menu_outlives_rebuild(void)
{
  WaytatorWindow *window = test_window_with_image();
  const GdkRGBA brown = { 0.5, 0.3, 0.1, 1.0 };
  GtkWidget *button = window->palette_buttons[0];
  GtkWidget *popover = NULL;
  g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(button);

  for (guint i = 0; i < g_list_model_get_n_items(controllers); i++) {
    g_autoptr(GObject) controller = g_list_model_get_item(controllers, i);

    if (GTK_IS_GESTURE_CLICK(controller)
        && gtk_gesture_single_get_button(GTK_GESTURE_SINGLE(controller)) == GDK_BUTTON_SECONDARY)
      g_signal_emit_by_name(controller, "pressed", 1, 10.0, 10.0);
  }
  for (GtkWidget *child = gtk_widget_get_first_child(button); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    if (GTK_IS_POPOVER(child))
      popover = child;
  }
  g_assert_nonnull(popover);
  g_object_add_weak_pointer(G_OBJECT(button), (gpointer *) &button);
  g_object_add_weak_pointer(G_OBJECT(popover), (gpointer *) &popover);

  g_signal_emit_by_name(popover, "closed");
  window->palette_colors[window->n_palette_colors++] = brown;
  waytator_window_palette_rebuild(window);
  g_assert_true(button != NULL || popover == NULL);

  for (int i = 0; i < 100 && (button != NULL || popover != NULL); i++)
    g_main_context_iteration(NULL, FALSE);
  g_assert_null(popover);
  g_assert_null(button);

  gtk_window_destroy(GTK_WINDOW(window));
  test_forget_settings();
}

//four circles at most, with half of the next showing, until the chevron shows them all. a window too narrow for that
//gets fewer and no chevron, there being nothing more it could show
static void
test_palette_fit(void)
{
  WaytatorWindow *window = test_window_with_image();
  const GdkRGBA grey = { 0.5, 0.5, 0.5, 1.0 };

  while (window->n_palette_colors < WAYTATOR_MAX_PALETTE_COLORS)
    waytator_window_pin_color(window, &grey);
  g_assert_cmpuint(window->palette_built, ==, 9);

  window->chrome_width = 1200;
  waytator_window_palette_fit(window);
  g_assert_cmpfloat(window->palette_width_to, ==, 4 * 34 + 15);
  g_assert_true(gtk_widget_get_visible(window->palette_expand));

  window->palette_expanded = TRUE;
  waytator_window_palette_fit(window);
  g_assert_cmpfloat(window->palette_width_to, ==, 9 * 34 - 2);

  window->chrome_width = 360;
  waytator_window_palette_fit(window);
  g_assert_cmpfloat(window->palette_width_to, <, 4 * 34 + 15);
  g_assert_false(gtk_widget_get_visible(window->palette_expand));

  window->palette_expanded = FALSE;
  gtk_window_destroy(GTK_WINDOW(window));
  test_forget_settings();
}

//a Primary that was changed becomes the first pinned color, the one drawing tools start on now. it doesn't when the
//pinned colors were changed too
static void
test_palette_takes_over_primary(void)
{
  g_autofree char *path = waytator_settings_path();
  g_autofree char *folder = g_path_get_dirname(path);
  const GdkRGBA purple = { 0.5, 0.0, 0.5, 1.0 };
  const GdkRGBA green = { 0.0, 1.0, 0.0, 1.0 };
  WaytatorWindow *window;

  g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
  g_assert_true(g_file_set_contents(path, "[preferences]\ndefault_primary_color=rgb(128,0,128)\n", -1, NULL));
  window = test_window_with_image();
  g_assert_true(waytator_window_same_color(&window->palette_colors[0], &purple));
  g_assert_true(waytator_window_same_color(&window->tool_colors[WAYTATOR_TOOL_BRUSH], &purple));
  gtk_window_destroy(GTK_WINDOW(window));

  g_assert_true(g_file_set_contents(path,
                                    "[preferences]\ndefault_primary_color=rgb(128,0,128)\n"
                                    "palette_colors=rgb(0,255,0);rgb(0,0,255);\n",
                                    -1, NULL));
  window = test_window_with_image();
  g_assert_true(waytator_window_same_color(&window->palette_colors[0], &green));
  gtk_window_destroy(GTK_WINDOW(window));
  test_forget_settings();
}

//Delete removes the file the window is showing and the picture it holds, then closes, edits or not
static void
test_delete_removes_file_and_closes(void)
{
  g_autoptr(GBytes) pixels = g_bytes_new_take(g_malloc0(16 * 16 * 4), 16 * 16 * 4);
  g_autoptr(GdkTexture) texture = gdk_memory_texture_new(16, 16, GDK_MEMORY_DEFAULT, pixels, 16 * 4);
  g_autofree char *folder = g_dir_make_tmp("waytator-delete-XXXXXX", NULL);
  g_autofree char *path = g_build_filename(folder, "shot.png", NULL);
  g_autofree char *other_path = g_build_filename(folder, "other.png", NULL);
  g_autoptr(GFile) file = g_file_new_for_path(path);
  g_autoptr(GError) error = NULL;
  WaytatorWindow *window;
  const GdkRGBA red = { 1.0, 0.0, 0.0, 1.0 };
  WaytatorStroke *stroke;

  g_assert_nonnull(folder);
  g_assert_true(gdk_texture_save_to_png(texture, path));
  g_assert_true(gdk_texture_save_to_png(texture, other_path));
  window = waytator_window_new(test_app);
  g_assert_true(waytator_window_open_file(window, file, &error));
  g_assert_no_error(error);
  g_assert_true(gtk_widget_get_sensitive(GTK_WIDGET(window->delete_button)));
  g_assert_cmpstr(gtk_button_get_icon_name(window->delete_button), ==, "user-trash-symbolic");
  g_assert_true(gtk_widget_get_next_sibling(GTK_WIDGET(window->copy_button)) == GTK_WIDGET(window->delete_button));

  stroke = waytator_stroke_new(WAYTATOR_TOOL_BRUSH, 4.0, &red, &red, 0);
  waytator_stroke_add_point(stroke, 1.0, 1.0);
  g_ptr_array_add(waytator_window_strokes(window), stroke);

  gtk_window_present(GTK_WINDOW(window));
  while (!gtk_widget_get_mapped(GTK_WIDGET(window)))
    g_main_context_iteration(NULL, TRUE);
  g_object_add_weak_pointer(G_OBJECT(window), (gpointer *) &window);
  g_signal_emit_by_name(window->delete_button, "clicked");
  for (int i = 0; window != NULL && i < 20; i++)
    g_main_context_iteration(NULL, FALSE);
  g_assert_null(window);
  g_assert_false(g_file_query_exists(file, NULL));
  g_assert_true(g_file_test(other_path, G_FILE_TEST_EXISTS));
  g_remove(other_path);
  g_rmdir(folder);
}

static void
test_die_with_us(gpointer user_data)
{
  (void) user_data;

  prctl(PR_SET_PDEATHSIG, SIGKILL);
}

//a folder of the test's own for broadwayd's sockets, short enough for a socket's path
static char *
test_make_folder(void)
{
  const gsize longest = sizeof ((struct sockaddr_un *) NULL)->sun_path - 1;
  g_autofree char *folder = g_dir_make_tmp("waytator-window-XXXXXX", NULL);

  if (folder != NULL && strlen(folder) + strlen("/broadway6.socket") <= longest)
    return g_steal_pointer(&folder);
  if (folder != NULL)
    g_rmdir(folder);
  g_free(folder);
  folder = g_strdup("/tmp/waytator-window-XXXXXX");
  return g_mkdtemp(folder) != NULL ? g_steal_pointer(&folder) : NULL;
}

static GSubprocess *
test_start_broadway(const char *program,
                    const char *folder)
{
  g_autofree char *http = g_build_filename(folder, "http", NULL);
  g_autofree char *socket_path = g_build_filename(folder, "broadway6.socket", NULL);
  g_autoptr(GSubprocessLauncher) launcher = NULL;
  GSubprocess *broadway;

  launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  g_subprocess_launcher_set_child_setup(launcher, test_die_with_us, NULL, NULL);
  broadway = g_subprocess_launcher_spawn(launcher, NULL, program, "--unixsocket", http, ":5", NULL);
  for (int i = 0; broadway != NULL && i < 500; i++) {
    if (g_file_test(socket_path, G_FILE_TEST_EXISTS))
      return broadway;
    g_usleep(10000);
  }

  g_clear_object(&broadway);
  return NULL;
}

static void
test_remove_tree(const char *path)
{
  g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
  const char *name;

  while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
    g_autofree char *child = g_build_filename(path, name, NULL);

    if (g_file_test(child, G_FILE_TEST_IS_DIR))
      test_remove_tree(child);
    else
      g_remove(child);
  }
  g_rmdir(path);
}

//the row of Preferences with this title, NULL when there is none under widget
static GtkWidget *
test_find_row(GtkWidget  *widget,
              const char *title)
{
  if (ADW_IS_PREFERENCES_ROW(widget)
      && g_strcmp0(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(widget)), title) == 0)
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    GtkWidget *row = test_find_row(child, title);

    if (row != NULL)
      return row;
  }
  return NULL;
}

//with no screenshot folder there is nowhere to save to on its own, so the switch for it can't be used
static void
test_autosave_needs_a_folder(void)
{
  WaytatorWindow *window = test_window_with_image();
  AdwDialog *dialog;
  GtkWidget *folder_row;
  GtkWidget *autosave_row;

  if (waytator_capture_uses_gnome_ui()) {
    g_test_skip("GNOME's screenshot tool does the saving here");
    gtk_window_destroy(GTK_WINDOW(window));
    return;
  }

  g_free(window->settings.screenshot_save_dir);
  window->settings.screenshot_save_dir = g_strdup("/tmp/waytator-test-screenshots");
  gtk_widget_activate_action(GTK_WIDGET(window), "win.preferences", NULL);
  dialog = adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(window));
  g_assert_nonnull(dialog);
  folder_row = test_find_row(GTK_WIDGET(dialog), "Save folder");
  autosave_row = test_find_row(GTK_WIDGET(dialog), "Save automatically");
  g_assert_nonnull(folder_row);
  g_assert_nonnull(autosave_row);
  g_assert_true(gtk_widget_get_sensitive(autosave_row));
  g_assert_true(adw_switch_row_get_active(ADW_SWITCH_ROW(autosave_row)));

  g_signal_emit_by_name(g_object_get_data(G_OBJECT(folder_row), "clear-button"), "clicked");
  g_assert_false(gtk_widget_get_sensitive(autosave_row));

  gtk_window_destroy(GTK_WINDOW(window));
}

//a pinned color's dot is edged in the color of the text around it, so a white one still shows on the light
//Preferences page as a black one does on the dark toolbar
static void
test_swatch_edge_follows_text(void)
{
  const GdkRGBA white = { 1.0, 1.0, 1.0, 1.0 };
  g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();
  g_autoptr(GskRenderer) renderer = gsk_cairo_renderer_new();
  g_autoptr(GdkPaintable) paintable = NULL;
  g_autoptr(GskRenderNode) node = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  g_autofree guchar *data = NULL;
  GtkWidget *window = gtk_window_new();
  GtkWidget *swatch = waytator_color_swatch_new(12, 0);
  GtkSnapshot *snapshot = gtk_snapshot_new();
  guint darkest = 255;
  guint opaque = 0;
  int width;
  int height;

  gtk_css_provider_load_from_string(provider, "colorswatch.test-dark-text { color: black; }");
  gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                                             GTK_STYLE_PROVIDER_PRIORITY_USER);
  gtk_widget_add_css_class(swatch, "test-dark-text");
  waytator_color_swatch_set_color(WAYTATOR_COLOR_SWATCH(swatch), &white);
  gtk_window_set_child(GTK_WINDOW(window), swatch);
  gtk_window_present(GTK_WINDOW(window));
  while (!gtk_widget_get_mapped(swatch) || gtk_widget_get_width(swatch) == 0)
    g_main_context_iteration(NULL, TRUE);

  width = gtk_widget_get_width(swatch);
  height = gtk_widget_get_height(swatch);
  paintable = gtk_widget_paintable_new(swatch);
  gdk_paintable_snapshot(paintable, snapshot, width, height);
  node = gtk_snapshot_free_to_node(snapshot);
  g_assert_nonnull(node);
  g_assert_true(gsk_renderer_realize_for_display(renderer, gdk_display_get_default(), NULL));
  texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, width, height));
  data = g_malloc((gsize) width * height * 4);
  gdk_texture_download(texture, data, (gsize) width * 4);
  for (int i = 0; i < width * height; i++) {
    const guint32 pixel = ((guint32 *) data)[i];

    if (pixel >> 24 == 0xff) {
      opaque++;
      darkest = MIN(darkest, (pixel >> 16) & 0xff);
    }
  }
  g_assert_cmpuint(opaque, >, 0);
  g_assert_cmpuint(darkest, <, 230);

  gsk_renderer_unrealize(renderer);
  gtk_style_context_remove_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider));
  gtk_window_destroy(GTK_WINDOW(window));
}

int
main(int   argc,
     char *argv[])
{
  g_autofree char *program = g_find_program_in_path("gtk4-broadwayd");
  g_autofree char *folder = test_make_folder();
  g_autofree char *config = NULL;
  g_autoptr(GSubprocess) broadway = NULL;
  int result;

  g_assert_nonnull(folder);
  config = g_build_filename(folder, "config", NULL);
  //set before anything of GTK or GLib reads them. no portals, accessibility bus, settings or session from outside
  g_setenv("XDG_RUNTIME_DIR", folder, TRUE);
  g_setenv("XDG_CONFIG_HOME", config, TRUE);
  g_setenv("XDG_DATA_HOME", folder, TRUE);
  g_setenv("XDG_CACHE_HOME", folder, TRUE);
  g_setenv("HOME", folder, TRUE);
  g_setenv("GDK_BACKEND", "broadway", TRUE);
  g_setenv("BROADWAY_DISPLAY", ":5", TRUE);
  g_setenv("GDK_DEBUG", "no-portals", TRUE);
  g_setenv("GTK_USE_PORTAL", "0", TRUE);
  g_setenv("ADW_DISABLE_PORTAL", "1", TRUE);
  g_setenv("GTK_A11Y", "none", TRUE);
  g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
  g_setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);

  g_test_init(&argc, &argv, NULL);
  broadway = program != NULL ? test_start_broadway(program, folder) : NULL;
  if (program == NULL) {
    g_print("1..0 # SKIP gtk4-broadwayd isn't installed\n");
    result = 77;
  } else if (broadway == NULL || !gtk_init_check()) {
    g_print("Bail out! %s didn't bring up a display with its sockets in %s\n", program, folder);
    result = 1;
  } else {
    //Broadway warns about frame timings and the window about the session bus it has none of here
    g_log_set_always_fatal(G_LOG_FATAL_MASK);
    test_app = adw_application_new("dev.faetalize.waytator.test", G_APPLICATION_NON_UNIQUE);
    g_application_set_resource_base_path(G_APPLICATION(test_app), "/dev/faetalize/waytator");
    g_assert_true(g_application_register(G_APPLICATION(test_app), NULL, NULL));
    g_test_add_func("/window-tool/tool-change-calls-off-the-stroke", test_tool_change_calls_off_the_stroke);
    g_test_add_func("/window-tool/delete-removes-file-and-closes", test_delete_removes_file_and_closes);
    g_test_add_func("/window-tool/button-mid-stroke-finishes-brush", test_button_mid_stroke_finishes_brush);
    g_test_add_func("/window-tool/button-mid-stroke-merges-blur", test_button_mid_stroke_merges_blur);
    g_test_add_func("/window-tool/button-mid-stroke-asks-for-text", test_button_mid_stroke_asks_for_text);
    g_test_add_func("/window-tool/finger-blur-called-off-leaves-no-step", test_finger_blur_called_off_leaves_no_step);
    g_test_add_func("/window-tool/finger-select-back-leaves-no-step", test_finger_select_back_leaves_no_step);
    g_test_add_func("/window-tool/pen-calls-off-select-drag-beside-image", test_pen_calls_off_select_drag_beside_image);
    g_test_add_func("/window-tool/pen-leaves-mouse-select-drag", test_pen_leaves_mouse_select_drag);
    g_test_add_func("/window-tool/second-finger-calls-off-select-drag-beside-image",
                    test_second_finger_calls_off_select_drag_beside_image);
    g_test_add_func("/window-tool/failed-overwrite-during-copy-stays-unsaved",
                    test_failed_overwrite_during_copy_stays_unsaved);
    g_test_add_func("/window-tool/color-applies-on-leaving", test_color_applies_on_leaving);
    g_test_add_func("/window-tool/color-undo-resets", test_color_undo_resets);
    g_test_add_func("/window-tool/color-applies-as-one-step", test_color_applies_as_one_step);
    g_test_add_func("/window-tool/color-ruler-only-when-needed", test_color_ruler_only_when_needed);
    g_test_add_func("/window-tool/color-effect-ruler-moves", test_color_effect_ruler_moves);
    g_test_add_func("/window-tool/color-applies-before-flip", test_color_applies_before_flip);
    g_test_add_func("/window-tool/color-compare-is-a-shortcut", test_color_compare_is_a_shortcut);
    g_test_add_func("/window-tool/color-compare-shortcut-holds", test_color_compare_shortcut_holds);
    g_test_add_func("/window-tool/color-compare-shifted-key", test_color_compare_shifted_key);
    g_test_add_func("/window-tool/color-enter-not-in-dialog", test_color_enter_not_in_dialog);
    g_test_add_func("/window-tool/palette-picks", test_palette_picks);
    g_test_add_func("/window-tool/palette-change-and-pin", test_palette_change_and_pin);
    g_test_add_func("/window-tool/palette-change-leaves-fixed-colors", test_palette_change_leaves_fixed_colors);
    g_test_add_func("/window-tool/palette-picker-after-unpin", test_palette_picker_after_unpin);
    g_test_add_func("/window-tool/palette-menu-outlives-rebuild", test_palette_menu_outlives_rebuild);
    g_test_add_func("/window-tool/palette-shared", test_palette_shared);
    g_test_add_func("/window-tool/palette-shared-from-last-tool", test_palette_shared_from_last_tool);
    g_test_add_func("/window-tool/palette-fit", test_palette_fit);
    g_test_add_func("/window-tool/palette-takes-over-primary", test_palette_takes_over_primary);
    g_test_add_func("/window-tool/autosave-needs-a-folder", test_autosave_needs_a_folder);
    g_test_add_func("/window-tool/swatch-edge-follows-text", test_swatch_edge_follows_text);
    result = g_test_run();
    g_clear_object(&test_app);
  }

  if (broadway != NULL) {
    g_subprocess_force_exit(broadway);
    g_subprocess_wait(broadway, NULL, NULL);
  }
  test_remove_tree(folder);

  return result;
}
