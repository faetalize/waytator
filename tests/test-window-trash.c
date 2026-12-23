//the button that moves the shown file to the trash: which file goes, when it can be used, and what becomes of the
//window when the file goes, and when it doesn't
#include <glib/gstdio.h>

#include "window-test.h"

#define TRASH_LABEL "Move to trash"
//wide enough for every button, and a phone, the narrowest window there is
#define WIDE 1600
#define PHONE 360

//the errors to turn a trashing and a deleting down with, -1 to let it through
static struct {
  int trash;
  int remove;
} refuse;

gboolean __real_g_file_trash(GFile *file, GCancellable *cancellable, GError **error);
gboolean __wrap_g_file_trash(GFile *file, GCancellable *cancellable, GError **error);
gboolean __real_g_file_delete(GFile *file, GCancellable *cancellable, GError **error);
gboolean __wrap_g_file_delete(GFile *file, GCancellable *cancellable, GError **error);

gboolean
__wrap_g_file_trash(GFile         *file,
                    GCancellable  *cancellable,
                    GError       **error)
{
  if (refuse.trash < 0)
    return __real_g_file_trash(file, cancellable, error);

  g_set_error_literal(error, G_IO_ERROR, refuse.trash, "turned down by the test");
  return FALSE;
}

gboolean
__wrap_g_file_delete(GFile         *file,
                     GCancellable  *cancellable,
                     GError       **error)
{
  if (refuse.remove < 0)
    return __real_g_file_delete(file, cancellable, error);

  g_set_error_literal(error, G_IO_ERROR, refuse.remove, "turned down by the test");
  return FALSE;
}

typedef struct {
  char *folder;
  //of the picture the window shows
  char *path;
  //held on to, so it can be looked at once it has closed
  WaytatorWindow *window;
} Fixture;

static char *
make_picture(Fixture    *fixture,
             const char *name)
{
  g_autoptr(GdkTexture) texture = test_big_texture();
  char *path = g_build_filename(fixture->folder, name, NULL);

  g_assert_true(gdk_texture_save_to_png(texture, path));
  return path;
}

static void
open_picture(Fixture    *fixture,
             const char *path)
{
  g_autoptr(GFile) file = g_file_new_for_path(path);
  g_autoptr(GError) error = NULL;

  g_assert_true(waytator_window_open_file(fixture->window, file, &error));
  g_assert_no_error(error);
}

static char *
trash_folder(void)
{
  return g_build_filename(g_get_user_data_dir(), "Trash", NULL);
}

//a window with nothing open yet
static void
set_up_empty(Fixture      *fixture,
             gconstpointer data)
{
  g_autofree char *trash = trash_folder();

  (void) data;

  refuse.trash = -1;
  refuse.remove = -1;
  //never the trash of whoever runs this
  g_assert_true(g_str_has_prefix(trash, g_getenv("XDG_RUNTIME_DIR")));
  test_remove_tree(trash);
  //in the home folder, as a file on another file system would go to a trash there
  fixture->folder = g_build_filename(g_get_home_dir(), "pictures-XXXXXX", NULL);
  g_assert_nonnull(g_mkdtemp(fixture->folder));
  fixture->path = g_build_filename(fixture->folder, "shot.png", NULL);
  fixture->window = g_object_ref(waytator_window_new(test_app));
}

static void
draw(Fixture *fixture)
{
  test_begin_stroke(fixture->window);
  fixture->window->drawing = FALSE;
  fixture->window->current_stroke = NULL;
  waytator_window_reset_save_button(fixture->window);
}

//a picture with an edit that isn't saved
static void
set_up(Fixture      *fixture,
       gconstpointer data)
{
  set_up_empty(fixture, data);
  g_free(fixture->path);
  fixture->path = make_picture(fixture, "shot.png");
  open_picture(fixture, fixture->path);
  test_show(fixture->window);
  draw(fixture);
}

static void
tear_down(Fixture      *fixture,
          gconstpointer data)
{
  (void) data;

  gtk_window_destroy(GTK_WINDOW(fixture->window));
  g_object_unref(fixture->window);
  test_remove_tree(fixture->folder);
  g_free(fixture->folder);
  g_free(fixture->path);
}

static gboolean
exists(const char *path)
{
  return g_file_test(path, G_FILE_TEST_EXISTS) || g_file_test(path, G_FILE_TEST_IS_SYMLINK);
}

static gboolean
is_open(Fixture *fixture)
{
  return gtk_widget_get_mapped(GTK_WIDGET(fixture->window));
}

static gboolean
is_usable(Fixture *fixture)
{
  return gtk_widget_get_visible(GTK_WIDGET(fixture->window->trash_button))
      && gtk_widget_get_sensitive(GTK_WIDGET(fixture->window->trash_button));
}

//a click, which a button that can't be used doesn't take
static void
press(Fixture *fixture)
{
  if (is_usable(fixture))
    test_click(GTK_WIDGET(fixture->window->trash_button));
}

//every way there is to it, for when none of them may do anything
static void
press_everything(Fixture *fixture)
{
  press(fixture);
  gtk_widget_activate_action(GTK_WIDGET(fixture->window), WAYTATOR_TRASH_ACTION, NULL);
}

static void
wait_for_save(Fixture *fixture)
{
  while (fixture->window->save_in_progress)
    g_main_context_iteration(NULL, TRUE);
}

static AdwDialog *
question(Fixture *fixture)
{
  return adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(fixture->window));
}

static GtkWidget *
find_button(GtkWidget  *widget,
            const char *label)
{
  if (GTK_IS_BUTTON(widget) && g_strcmp0(gtk_button_get_label(GTK_BUTTON(widget)), label) == 0)
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    GtkWidget *button = find_button(child, label);

    if (button != NULL)
      return button;
  }
  return NULL;
}

static void
answer(Fixture    *fixture,
       const char *label)
{
  GtkWidget *button;

  g_assert_nonnull(question(fixture));
  button = find_button(GTK_WIDGET(question(fixture)), label);
  g_assert_nonnull(button);
  test_click(button);
}

//the window closing says the file is gone, so it does one exactly when it does the other
static void
assert_closed_with_file_gone(Fixture *fixture)
{
  g_assert_false(exists(fixture->path));
  g_assert_false(is_open(fixture));
}

static void
assert_open_with_file_kept(Fixture *fixture)
{
  g_assert_true(exists(fixture->path));
  g_assert_true(is_open(fixture));
}

static void
assert_edit_kept(Fixture *fixture)
{
  assert_open_with_file_kept(fixture);
  g_assert_cmpuint(waytator_window_strokes(fixture->window)->len, ==, 1);
  g_assert_true(waytator_document_has_unsaved_changes(fixture->window->document));
}

static void
set_width(Fixture *fixture,
          int      width)
{
  fixture->window->chrome_width = width;
  waytator_window_update_chrome_layout(fixture->window);
}

static gboolean
menu_has(GMenuModel *menu,
         const char *action)
{
  for (int i = 0; i < g_menu_model_get_n_items(menu); i++) {
    g_autoptr(GMenuModel) section = g_menu_model_get_item_link(menu, i, G_MENU_LINK_SECTION);
    g_autofree char *item_action = NULL;

    if (g_menu_model_get_item_attribute(menu, i, G_MENU_ATTRIBUTE_ACTION, "s", &item_action)
        && g_str_equal(item_action, action))
      return TRUE;
    if (section != NULL && menu_has(section, action))
      return TRUE;
  }
  return FALSE;
}

static gboolean
in_menu(Fixture *fixture)
{
  return menu_has(G_MENU_MODEL(fixture->window->app_menu), WAYTATOR_TRASH_ACTION);
}

//from where it can be put back: the trash keeps the picture, and where it came from. edits don't hold it up
static void
test_goes_to_trash(Fixture      *fixture,
                   gconstpointer data)
{
  g_autofree char *trash = trash_folder();
  g_autofree char *trashed = g_build_filename(trash, "files", "shot.png", NULL);
  g_autofree char *info_path = g_build_filename(trash, "info", "shot.png.trashinfo", NULL);
  g_autofree char *other = make_picture(fixture, "other.png");
  g_autofree char *info = NULL;

  (void) data;

  press(fixture);
  assert_closed_with_file_gone(fixture);
  g_assert_true(exists(trashed));
  g_assert_true(g_file_get_contents(info_path, &info, NULL, NULL));
  g_assert_nonnull(strstr(info, fixture->path));
  g_assert_true(exists(other));
}

//a pasted or piped image, and a screenshot that isn't saved by itself, are in no file
static void
test_needs_a_file(Fixture      *fixture,
                  gconstpointer data)
{
  g_autoptr(GdkTexture) texture = test_big_texture();
  g_autoptr(GBytes) png = gdk_texture_save_to_png_bytes(texture);

  (void) data;

  g_assert_true(waytator_window_open_bytes(fixture->window, png, "pasted.png", NULL, NULL));
  test_show(fixture->window);
  g_assert_false(is_usable(fixture));
  press_everything(fixture);
  g_assert_true(is_open(fixture));
}

//the first save gives it one, and it can be used as soon as that is written
static void
test_works_after_first_save(Fixture      *fixture,
                            gconstpointer data)
{
  g_autoptr(GFile) file = g_file_new_for_path(fixture->path);
  g_autoptr(GdkTexture) texture = test_big_texture();
  g_autoptr(GBytes) png = gdk_texture_save_to_png_bytes(texture);

  (void) data;

  g_assert_true(waytator_window_open_bytes(fixture->window, png, "pasted.png", NULL, NULL));
  test_show(fixture->window);
  g_assert_true(waytator_window_save_to_file(fixture->window, file));
  wait_for_save(fixture);
  g_assert_true(exists(fixture->path));
  g_assert_true(is_usable(fixture));
  press(fixture);
  assert_closed_with_file_gone(fixture);
}

//a new screenshot is written to its folder in the background, and would still land there after it was deleted
static void
test_waits_for_capture(Fixture      *fixture,
                       gconstpointer data)
{
  g_autoptr(GdkTexture) texture = test_big_texture();
  WaytatorWindow *window = fixture->window;

  (void) data;

  g_free(window->settings.screenshot_save_dir);
  window->settings.screenshot_save_dir = g_strdup(fixture->folder);
  window->settings.screenshot_copy = FALSE;
  waytator_window_open_capture(window, texture, "shot.png", TRUE);
  test_show(window);

  waytator_window_store_capture(window, texture, "shot.png");
  g_assert_true(window->capture_storing);
  press_everything(fixture);
  while (!exists(fixture->path) || window->capture_storing)
    g_main_context_iteration(NULL, FALSE);
  assert_open_with_file_kept(fixture);

  g_assert_true(is_usable(fixture));
  press(fixture);
  assert_closed_with_file_gone(fixture);
}

//a save still being written would put the file back
static void
test_waits_for_save(Fixture      *fixture,
                    gconstpointer data)
{
  (void) data;

  gtk_widget_activate_action(GTK_WIDGET(fixture->window), "win.save", NULL);
  g_assert_true(fixture->window->save_in_progress);
  press_everything(fixture);
  wait_for_save(fixture);
  assert_open_with_file_kept(fixture);

  g_assert_true(is_usable(fixture));
  press(fixture);
  assert_closed_with_file_gone(fixture);
}

static void
test_works_after_failed_save(Fixture      *fixture,
                             gconstpointer data)
{
  g_autofree char *nowhere = g_build_filename(fixture->folder, "gone", "copy.png", NULL);
  g_autoptr(GFile) file = g_file_new_for_path(nowhere);

  (void) data;

  g_assert_true(waytator_window_save_to_file(fixture->window, file));
  g_assert_false(is_usable(fixture));
  wait_for_save(fixture);
  g_assert_nonnull(test_find_alert(fixture->window));
  g_assert_true(is_usable(fixture));
  press(fixture);
  assert_closed_with_file_gone(fixture);
}

//the window goes on showing the original, so that is the one to go
static void
test_leaves_a_copy(Fixture      *fixture,
                   gconstpointer data)
{
  g_autofree char *copy_path = g_build_filename(fixture->folder, "shot_copy.png", NULL);
  g_autoptr(GFile) copy = g_file_new_for_path(copy_path);

  (void) data;

  g_assert_true(waytator_window_save_to_file(fixture->window, copy));
  wait_for_save(fixture);
  press(fixture);
  assert_closed_with_file_gone(fixture);
  g_assert_true(exists(copy_path));
}

static void
test_leaves_other_windows(Fixture      *fixture,
                          gconstpointer data)
{
  Fixture other = { .folder = fixture->folder, .window = waytator_window_new(test_app) };

  (void) data;

  other.path = make_picture(fixture, "other.png");
  open_picture(&other, other.path);
  test_show(other.window);

  press(fixture);
  assert_closed_with_file_gone(fixture);
  assert_open_with_file_kept(&other);

  gtk_window_destroy(GTK_WINDOW(other.window));
  g_free(other.path);
}

static void
test_deletes_a_link_only(Fixture      *fixture,
                         gconstpointer data)
{
  g_autofree char *target = g_steal_pointer(&fixture->path);
  g_autoptr(GFile) link = g_file_new_build_filename(fixture->folder, "link.png", NULL);

  (void) data;

  fixture->path = g_file_get_path(link);
  g_assert_true(g_file_make_symbolic_link(link, target, NULL, NULL));
  open_picture(fixture, fixture->path);
  press(fixture);
  assert_closed_with_file_gone(fixture);
  g_assert_true(exists(target));
}

//gone is what it was meant to be, so there is nothing to complain about
static void
test_file_already_gone(Fixture      *fixture,
                       gconstpointer data)
{
  (void) data;

  g_assert_cmpint(g_remove(fixture->path), ==, 0);
  press(fixture);
  assert_closed_with_file_gone(fixture);
  g_assert_null(test_find_alert(fixture->window));
}

//what the Color tool is set to is an edit too, which is thrown away rather than asked about or written
static void
test_throws_colors_away(Fixture      *fixture,
                        gconstpointer data)
{
  g_autofree char *trash = trash_folder();
  g_autofree char *trashed = g_build_filename(trash, "files", "shot.png", NULL);
  g_autofree char *before = NULL;
  g_autofree char *after = NULL;
  gsize before_length;
  gsize after_length;

  (void) data;

  g_assert_true(g_file_get_contents(fixture->path, &before, &before_length, NULL));
  gtk_toggle_button_set_active(fixture->window->color_tool_button, TRUE);
  test_turn_dial(fixture->window, 0, 50);
  g_assert_true(waytator_window_color_pending(fixture->window));

  press(fixture);
  assert_closed_with_file_gone(fixture);
  g_assert_true(g_file_get_contents(trashed, &after, &after_length, NULL));
  g_assert_cmpmem(before, before_length, after, after_length);
}

//a copy goes on without the window, and the picture still reaches the clipboard
static void
test_lets_a_copy_finish(Fixture      *fixture,
                        gconstpointer data)
{
  GdkClipboard *clipboard = gdk_display_get_clipboard(gdk_display_get_default());

  (void) data;

  g_assert_true(gdk_clipboard_set_content(clipboard, NULL));
  gtk_widget_activate_action(GTK_WIDGET(fixture->window), "win.copy-keep-open", NULL);
  g_assert_true(fixture->window->copy_in_progress);
  press(fixture);
  assert_closed_with_file_gone(fixture);

  while (fixture->window->copy_in_progress)
    g_main_context_iteration(NULL, TRUE);
  g_assert_true(gdk_content_formats_contain_gtype(gdk_clipboard_get_formats(clipboard), GDK_TYPE_TEXTURE));
}

//some places have no trash. deleting there is for good, so that is asked first
static void
test_asks_without_trash(Fixture      *fixture,
                        gconstpointer data)
{
  (void) data;

  refuse.trash = G_IO_ERROR_NOT_SUPPORTED;
  press(fixture);
  g_assert_nonnull(question(fixture));
  assert_edit_kept(fixture);
  //Enter and Escape are the safe way out
  g_assert_cmpstr(adw_alert_dialog_get_default_response(ADW_ALERT_DIALOG(question(fixture))), ==, "cancel");
  g_assert_cmpstr(adw_alert_dialog_get_close_response(ADW_ALERT_DIALOG(question(fixture))), ==, "cancel");

  answer(fixture, "_Cancel");
  g_assert_null(question(fixture));
  assert_edit_kept(fixture);

  press(fixture);
  answer(fixture, "_Delete");
  assert_closed_with_file_gone(fixture);
}

//a file that can't be moved is left alone and said so, without offering to delete it for good
static void
test_failed_trash_keeps_window(Fixture      *fixture,
                               gconstpointer data)
{
  (void) data;

  refuse.trash = G_IO_ERROR_PERMISSION_DENIED;
  refuse.remove = G_IO_ERROR_PERMISSION_DENIED;
  press(fixture);
  assert_edit_kept(fixture);
  g_assert_null(question(fixture));
  g_assert_nonnull(test_find_alert(fixture->window));

  //whatever was in the way may be gone by the next try
  refuse.trash = -1;
  g_assert_true(is_usable(fixture));
  press(fixture);
  assert_closed_with_file_gone(fixture);
}

static void
test_failed_delete_keeps_window(Fixture      *fixture,
                                gconstpointer data)
{
  (void) data;

  refuse.trash = G_IO_ERROR_NOT_SUPPORTED;
  refuse.remove = G_IO_ERROR_PERMISSION_DENIED;
  press(fixture);
  answer(fixture, "_Delete");
  assert_edit_kept(fixture);
  g_assert_nonnull(test_find_alert(fixture->window));

  refuse.remove = -1;
  press(fixture);
  answer(fixture, "_Delete");
  assert_closed_with_file_gone(fixture);
}

//Ctrl+S gets past the question, and the save it starts would put the file back
static void
test_save_during_question(Fixture      *fixture,
                          gconstpointer data)
{
  (void) data;

  refuse.trash = G_IO_ERROR_NOT_SUPPORTED;
  press(fixture);
  gtk_widget_activate_action(GTK_WIDGET(fixture->window), "win.save", NULL);
  g_assert_true(fixture->window->save_in_progress);
  answer(fixture, "_Delete");
  wait_for_save(fixture);
  assert_open_with_file_kept(fixture);
}

//the two copy buttons belong together
static void
test_button_is_after_copy(Fixture      *fixture,
                          gconstpointer data)
{
  WaytatorWindow *window = fixture->window;

  (void) data;

  g_assert_true(gtk_widget_get_next_sibling(GTK_WIDGET(window->copy_button)) == GTK_WIDGET(window->copy_keep_open_button));
  g_assert_true(gtk_widget_get_next_sibling(GTK_WIDGET(window->copy_keep_open_button)) == GTK_WIDGET(window->trash_button));
  //the select tool has a Delete with the same icon, for one annotation
  g_assert_cmpstr(gtk_widget_get_tooltip_text(GTK_WIDGET(window->trash_button)), ==, TRASH_LABEL);
}

//a window too narrow for the button has it in the menu, where it does the same
static void
test_moves_into_menu(Fixture      *fixture,
                     gconstpointer data)
{
  (void) data;

  set_width(fixture, WIDE);
  g_assert_true(is_usable(fixture));
  g_assert_false(in_menu(fixture));

  set_width(fixture, PHONE);
  g_assert_false(is_usable(fixture));
  g_assert_true(in_menu(fixture));

  set_width(fixture, WIDE);
  g_assert_true(is_usable(fixture));
  g_assert_false(in_menu(fixture));

  set_width(fixture, PHONE);
  gtk_widget_activate_action(GTK_WIDGET(fixture->window), WAYTATOR_TRASH_ACTION, NULL);
  assert_closed_with_file_gone(fixture);
}

//videos have no such button for now, nor the menu entry
static void
test_not_for_videos(Fixture      *fixture,
                    gconstpointer data)
{
  g_autofree char *video = g_build_filename(fixture->folder, "clip.mp4", NULL);
  g_autoptr(GFile) file = g_file_new_for_path(video);

  (void) data;

  //nothing that plays, but a video as far as the window knows until it has tried to read it
  g_assert_true(g_file_set_contents(video, "", 0, NULL));
  g_assert_true(waytator_window_open_video(fixture->window, file));
  g_assert_true(waytator_window_is_video(fixture->window));
  gtk_window_present(GTK_WINDOW(fixture->window));
  for (int i = 0; i < 2; i++) {
    set_width(fixture, i == 0 ? WIDE : PHONE);
    g_assert_false(is_usable(fixture));
    g_assert_false(in_menu(fixture));
  }
  press_everything(fixture);
  g_assert_true(is_open(fixture));
  g_assert_true(exists(video));
}

#define ADD(path, set_up_func, test) \
  g_test_add("/window-trash/" path, Fixture, NULL, set_up_func, test, tear_down)

static void
add_tests(void)
{
  ADD("goes-to-trash", set_up, test_goes_to_trash);
  ADD("needs-a-file", set_up_empty, test_needs_a_file);
  ADD("works-after-first-save", set_up_empty, test_works_after_first_save);
  ADD("waits-for-capture", set_up_empty, test_waits_for_capture);
  ADD("waits-for-save", set_up, test_waits_for_save);
  ADD("works-after-failed-save", set_up, test_works_after_failed_save);
  ADD("leaves-a-copy", set_up, test_leaves_a_copy);
  ADD("leaves-other-windows", set_up, test_leaves_other_windows);
  ADD("deletes-a-link-only", set_up, test_deletes_a_link_only);
  ADD("file-already-gone", set_up, test_file_already_gone);
  ADD("throws-colors-away", set_up, test_throws_colors_away);
  ADD("lets-a-copy-finish", set_up, test_lets_a_copy_finish);
  ADD("asks-without-trash", set_up, test_asks_without_trash);
  ADD("failed-trash-keeps-window", set_up, test_failed_trash_keeps_window);
  ADD("failed-delete-keeps-window", set_up, test_failed_delete_keeps_window);
  ADD("save-during-question", set_up, test_save_during_question);
  ADD("button-is-after-copy", set_up, test_button_is_after_copy);
  ADD("moves-into-menu", set_up, test_moves_into_menu);
  ADD("not-for-videos", set_up_empty, test_not_for_videos);
}

int
main(int   argc,
     char *argv[])
{
  return window_test_main(argc, argv, add_tests);
}
