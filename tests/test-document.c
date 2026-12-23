//what a save marks as saved is what went into the file
#include <glib.h>

#include "waytator-document.h"
#include "waytator-stroke.h"

static void
waytator_test_document_draw(WaytatorDocument *document,
                            double            x)
{
  const GdkRGBA red = {1.0, 0.0, 0.0, 1.0};
  const GdkRGBA clear = {0.0, 0.0, 0.0, 0.0};
  WaytatorStroke *stroke = waytator_stroke_new(WAYTATOR_TOOL_BRUSH, 8.0, &red, &clear, 0);

  waytator_stroke_add_point(stroke, x, 10.0);
  waytator_stroke_add_point(stroke, x + 20.0, 30.0);
  g_ptr_array_add(waytator_document_get_strokes(document), stroke);
}

static WaytatorDocument *
waytator_test_document_new(void)
{
  WaytatorDocument *document = waytator_document_new();
  g_autoptr(GBytes) pixels = g_bytes_new_static("\0\0\0\0", 4);

  waytator_document_set_image(document, pixels, 1, 1, 4);
  waytator_document_mark_saved(document);
  return document;
}

static void
test_save_marks_saved(void)
{
  WaytatorDocument *document = waytator_test_document_new();
  WaytatorDocumentSnapshot *written;

  waytator_test_document_draw(document, 0.0);
  g_assert_true(waytator_document_has_unsaved_changes(document));

  written = waytator_document_begin_save(document);
  waytator_document_finish_save(document, written, TRUE);
  g_assert_false(waytator_document_has_unsaved_changes(document));

  waytator_document_free(document);
}

//the save writes the strokes it started with, so one drawn while it runs is still unsaved after it
static void
test_stroke_during_save_stays_unsaved(void)
{
  WaytatorDocument *document = waytator_test_document_new();
  WaytatorDocumentSnapshot *written;

  waytator_test_document_draw(document, 0.0);
  written = waytator_document_begin_save(document);
  waytator_test_document_draw(document, 50.0);
  waytator_document_finish_save(document, written, TRUE);
  g_assert_true(waytator_document_has_unsaved_changes(document));

  waytator_document_free(document);
}

static void
test_failed_save_keeps_saved_state(void)
{
  WaytatorDocument *document = waytator_test_document_new();
  WaytatorDocumentSnapshot *written;

  waytator_test_document_draw(document, 0.0);
  written = waytator_document_begin_save(document);
  waytator_document_finish_save(document, written, FALSE);
  g_assert_true(waytator_document_has_unsaved_changes(document));

  waytator_document_free(document);
}

//of two saves under way at once, the one that ends first says nothing about what the other wrote
static void
test_overlapping_saves_keep_apart(void)
{
  WaytatorDocument *document = waytator_test_document_new();
  WaytatorDocumentSnapshot *first;
  WaytatorDocumentSnapshot *second;

  waytator_test_document_draw(document, 0.0);
  first = waytator_document_begin_save(document);
  waytator_test_document_draw(document, 50.0);
  second = waytator_document_begin_save(document);

  waytator_document_finish_save(document, first, TRUE);
  g_assert_true(waytator_document_has_unsaved_changes(document));
  waytator_document_finish_save(document, second, FALSE);
  g_assert_true(waytator_document_has_unsaved_changes(document));

  waytator_document_free(document);
}

//turning a stroke changes the picture, so it is something to save and something undo brings back
static void
test_turning_is_a_change(void)
{
  WaytatorDocument *document = waytator_test_document_new();
  WaytatorStroke *stroke;

  waytator_test_document_draw(document, 0.0);
  waytator_document_mark_saved(document);
  g_assert_false(waytator_document_has_unsaved_changes(document));

  waytator_document_record_undo_step(document);
  stroke = g_ptr_array_index(waytator_document_get_strokes(document), 0);
  stroke->rotation = 0.5;
  g_assert_true(waytator_document_has_unsaved_changes(document));

  waytator_document_undo(document);
  stroke = g_ptr_array_index(waytator_document_get_strokes(document), 0);
  g_assert_cmpfloat(stroke->rotation, ==, 0.0);
  g_assert_false(waytator_document_has_unsaved_changes(document));

  waytator_document_redo(document);
  stroke = g_ptr_array_index(waytator_document_get_strokes(document), 0);
  g_assert_cmpfloat(stroke->rotation, ==, 0.5);

  waytator_document_free(document);
}

//a note copied and then deleted again leaves the picture as it was saved, which still isn't what the clipboard holds
static void
test_deleting_back_to_saved_is_a_change_to_copy(void)
{
  WaytatorDocument *document = waytator_test_document_new();
  GPtrArray *strokes = waytator_document_get_strokes(document);

  g_assert_false(waytator_document_changed_since_copy(document));
  waytator_test_document_draw(document, 0.0);
  g_assert_true(waytator_document_changed_since_copy(document));

  waytator_document_mark_copied(document);
  g_assert_false(waytator_document_changed_since_copy(document));

  g_ptr_array_remove_index(strokes, strokes->len - 1);
  g_assert_false(waytator_document_has_unsaved_changes(document));
  g_assert_true(waytator_document_changed_since_copy(document));

  waytator_document_free(document);
}

//a copy that failed changed nothing on the clipboard, so the next change is measured against the saved picture again
static void
test_failed_copy_is_forgotten(void)
{
  WaytatorDocument *document = waytator_test_document_new();
  GPtrArray *strokes = waytator_document_get_strokes(document);

  waytator_test_document_draw(document, 0.0);
  waytator_document_mark_copied(document);
  waytator_document_forget_copy(document);
  g_assert_true(waytator_document_changed_since_copy(document));
  g_ptr_array_remove_index(strokes, strokes->len - 1);
  g_assert_false(waytator_document_changed_since_copy(document));

  waytator_document_free(document);
}

//a drag that is called off takes its undo step away again, and what could be redone before it still can be
static void
test_discarded_step_keeps_redo(void)
{
  WaytatorDocument *document = waytator_test_document_new();

  waytator_document_record_undo_step(document);
  waytator_test_document_draw(document, 0.0);
  waytator_document_record_undo_step(document);
  waytator_test_document_draw(document, 50.0);
  waytator_document_undo(document);
  waytator_document_undo(document);
  g_assert_cmpuint(waytator_document_get_strokes(document)->len, ==, 0);

  waytator_document_record_undo_step(document);
  g_assert_false(waytator_document_can_redo(document));
  waytator_document_discard_undo_step(document);
  g_assert_false(waytator_document_can_undo(document));
  g_assert_true(waytator_document_can_redo(document));

  waytator_document_redo(document);
  waytator_document_redo(document);
  g_assert_cmpuint(waytator_document_get_strokes(document)->len, ==, 2);
  g_assert_false(waytator_document_can_redo(document));

  waytator_document_free(document);
}

//a change that stays ends what could be redone for good, a later one that is called off doesn't bring it back
static void
test_kept_step_drops_redo(void)
{
  WaytatorDocument *document = waytator_test_document_new();

  waytator_document_record_undo_step(document);
  waytator_test_document_draw(document, 0.0);
  waytator_document_undo(document);

  waytator_document_record_undo_step(document);
  waytator_test_document_draw(document, 50.0);
  waytator_document_record_undo_step(document);
  waytator_document_discard_undo_step(document);
  g_assert_false(waytator_document_can_redo(document));

  //nor does one taken away after an undo, which has a redo of its own
  waytator_document_record_undo_step(document);
  waytator_document_undo(document);
  waytator_document_discard_undo_step(document);
  g_assert_cmpuint(waytator_document_get_strokes(document)->len, ==, 0);
  waytator_document_redo(document);
  g_assert_false(waytator_document_can_redo(document));

  waytator_document_free(document);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/document/save-marks-saved", test_save_marks_saved);
  g_test_add_func("/document/deleting-back-to-saved-is-a-change-to-copy",
                  test_deleting_back_to_saved_is_a_change_to_copy);
  g_test_add_func("/document/failed-copy-is-forgotten", test_failed_copy_is_forgotten);
  g_test_add_func("/document/stroke-during-save-stays-unsaved", test_stroke_during_save_stays_unsaved);
  g_test_add_func("/document/failed-save-keeps-saved-state", test_failed_save_keeps_saved_state);
  g_test_add_func("/document/overlapping-saves-keep-apart", test_overlapping_saves_keep_apart);
  g_test_add_func("/document/turning-is-a-change", test_turning_is_a_change);
  g_test_add_func("/document/discarded-step-keeps-redo", test_discarded_step_keeps_redo);
  g_test_add_func("/document/kept-step-drops-redo", test_kept_step_drops_redo);
  return g_test_run();
}
