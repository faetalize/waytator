//which saves put the edits into the file being edited, and where a first save goes
#include <gio/gio.h>

#include "waytator-save.h"

//a copy leaves the open file without the edits, so the image is still unsaved
static void
test_copy_is_not_document(void)
{
  g_autoptr(GFile) original = g_file_new_for_path("/tmp/waytator-test/shot.png");
  g_autoptr(GFile) copy = g_file_new_for_path("/tmp/waytator-test/shot (copy).png");

  g_assert_false(waytator_save_target_is_document(original, copy));
}

//picking the open file itself in the dialog overwrites it
static void
test_open_file_is_document(void)
{
  g_autoptr(GFile) original = g_file_new_for_path("/tmp/waytator-test/shot.png");
  g_autoptr(GFile) same = g_file_new_for_path("/tmp/waytator-test/shot.png");

  g_assert_true(waytator_save_target_is_document(original, same));
}

//an image with no file yet takes on the one it is saved to
static void
test_first_save_is_document(void)
{
  g_autoptr(GFile) file = g_file_new_for_path("/tmp/waytator-test/shot.png");

  g_assert_true(waytator_save_target_is_document(NULL, file));
}

//a piped image given --save-path saves there, without asking
static void
test_first_save_target(void)
{
  g_assert_cmpint(waytator_save_first_destination(TRUE, FALSE, TRUE), ==, WAYTATOR_FIRST_SAVE_TARGET);
  g_assert_cmpint(waytator_save_first_destination(TRUE, FALSE, FALSE), ==, WAYTATOR_FIRST_SAVE_TARGET);
}

//a piped image without one is asked about, the screenshot folder is only for captures
static void
test_first_save_piped_asks(void)
{
  g_assert_cmpint(waytator_save_first_destination(FALSE, FALSE, TRUE), ==, WAYTATOR_FIRST_SAVE_DIALOG);
}

//a capture goes to the screenshot folder when one is set, and is asked about when not
static void
test_first_save_capture(void)
{
  g_assert_cmpint(waytator_save_first_destination(FALSE, TRUE, TRUE), ==, WAYTATOR_FIRST_SAVE_FOLDER);
  g_assert_cmpint(waytator_save_first_destination(FALSE, TRUE, FALSE), ==, WAYTATOR_FIRST_SAVE_DIALOG);
}

//a capture that was neither saved nor copied exists nowhere else, as when only the clipboard was to have it and
//wl-copy failed, so it goes to the editor
static void
test_capture_that_went_nowhere_is_edited(void)
{
  g_assert_cmpint(waytator_save_after_capture(FALSE, FALSE, FALSE, FALSE), ==, WAYTATOR_AFTER_CAPTURE_EDIT);
}

//one that is somewhere needs nothing more, unless it was to be announced or the folder didn't take it
static void
test_capture_that_was_kept(void)
{
  g_assert_cmpint(waytator_save_after_capture(TRUE, FALSE, FALSE, FALSE), ==, WAYTATOR_AFTER_CAPTURE_DONE);
  g_assert_cmpint(waytator_save_after_capture(FALSE, TRUE, FALSE, FALSE), ==, WAYTATOR_AFTER_CAPTURE_DONE);
  g_assert_cmpint(waytator_save_after_capture(TRUE, TRUE, FALSE, TRUE), ==, WAYTATOR_AFTER_CAPTURE_NOTIFY);
  g_assert_cmpint(waytator_save_after_capture(FALSE, TRUE, TRUE, FALSE), ==, WAYTATOR_AFTER_CAPTURE_NOTIFY);
  g_assert_cmpint(waytator_save_after_capture(FALSE, FALSE, FALSE, TRUE), ==, WAYTATOR_AFTER_CAPTURE_NOTIFY);
}

//a menu takes _ for the key that picks an entry, so a path's own underscores are doubled to show as they are
static void
test_menu_label_keeps_underscores(void)
{
  g_autofree char *label = waytator_save_menu_label("~/bug_report_1.png");

  g_assert_cmpstr(label, ==, "Save to ~/bug__report__1.png");
}

//an image with edits that aren't in a file asks before it closes, one without closes straight away
static void
test_close_asks_about_edits(void)
{
  WaytatorLeaveQuestion question = { 0 };

  g_assert_true(waytator_save_close_question(TRUE, &question));
  g_assert_nonnull(question.heading);
  g_assert_nonnull(question.keep);
  g_assert_nonnull(question.leave);
  g_assert_false(waytator_save_close_question(FALSE, &question));
}

//Ctrl+Q closes every window at once, so it asks when any of them, or a capture still being written, would be lost
static void
test_quit_asks_about_anything_to_lose(void)
{
  WaytatorLeaveQuestion question = { 0 };

  g_assert_true(waytator_save_quit_question(1, FALSE, &question));
  g_assert_nonnull(question.heading);
  g_assert_nonnull(question.keep);
  g_assert_nonnull(question.leave);
  g_assert_true(waytator_save_quit_question(0, TRUE, &question));
  g_assert_true(waytator_save_quit_question(3, TRUE, &question));
  g_assert_false(waytator_save_quit_question(0, FALSE, &question));
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/save/copy-is-not-document", test_copy_is_not_document);
  g_test_add_func("/save/open-file-is-document", test_open_file_is_document);
  g_test_add_func("/save/first-save-is-document", test_first_save_is_document);
  g_test_add_func("/save/first-save-target", test_first_save_target);
  g_test_add_func("/save/first-save-piped-asks", test_first_save_piped_asks);
  g_test_add_func("/save/first-save-capture", test_first_save_capture);
  g_test_add_func("/save/capture-that-went-nowhere-is-edited", test_capture_that_went_nowhere_is_edited);
  g_test_add_func("/save/capture-that-was-kept", test_capture_that_was_kept);
  g_test_add_func("/save/menu-label-keeps-underscores", test_menu_label_keeps_underscores);
  g_test_add_func("/save/close-asks-about-edits", test_close_asks_about_edits);
  g_test_add_func("/save/quit-asks-about-anything-to-lose", test_quit_asks_about_anything_to_lose);
  return g_test_run();
}
