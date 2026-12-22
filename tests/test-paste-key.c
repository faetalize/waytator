//Ctrl+V held down. the model: a held key repeats as more presses with no release in between, which is how GTK
//makes the repeats on Wayland, and a window that loses the keyboard hears nothing of a release after that
#include "waytator-paste-key.h"

#include <gtk/gtk.h>

//how many of presses presses of a held key paste
static int
test_hold(WaytatorPasteKey *key,
          int               presses)
{
  int pasted = 0;

  for (int i = 0; i < presses; i++)
    pasted += waytator_paste_key_press(key) ? 1 : 0;

  return pasted;
}

static void
test_matches(void)
{
  g_assert_true(waytator_paste_key_matches(GDK_KEY_v, GDK_CONTROL_MASK));
  //with Caps Lock on, which the shortcut doesn't care about
  g_assert_true(waytator_paste_key_matches(GDK_KEY_V, GDK_CONTROL_MASK | GDK_LOCK_MASK));
  g_assert_false(waytator_paste_key_matches(GDK_KEY_v, 0));
  //Shift+Ctrl+V flips the image
  g_assert_false(waytator_paste_key_matches(GDK_KEY_V, GDK_CONTROL_MASK | GDK_SHIFT_MASK));
}

//a slow press is the first press and a few repeats, it opens one window, not one each
static void
test_held_pastes_once(void)
{
  WaytatorPasteKey key = { 0 };

  g_assert_cmpint(test_hold(&key, 5), ==, 1);
  waytator_paste_key_release(&key, GDK_KEY_v);
  g_assert_cmpint(test_hold(&key, 3), ==, 1);
}

//Ctrl let go first and v after, or Shift caught on the way, still lets go of it
static void
test_release_of_v_whatever_case(void)
{
  WaytatorPasteKey key = { 0 };

  g_assert_cmpint(test_hold(&key, 2), ==, 1);
  waytator_paste_key_release(&key, GDK_KEY_Control_L);
  g_assert_cmpint(test_hold(&key, 1), ==, 0);
  waytator_paste_key_release(&key, GDK_KEY_V);
  g_assert_cmpint(test_hold(&key, 1), ==, 1);
}

//the paste opened a window of its own, which took the keyboard before v was let go
static void
test_reset_after_losing_keyboard(void)
{
  WaytatorPasteKey key = { 0 };

  g_assert_cmpint(test_hold(&key, 1), ==, 1);
  waytator_paste_key_reset(&key);
  g_assert_cmpint(test_hold(&key, 1), ==, 1);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/paste-key/matches", test_matches);
  g_test_add_func("/paste-key/held-pastes-once", test_held_pastes_once);
  g_test_add_func("/paste-key/release-of-v-whatever-case", test_release_of_v_whatever_case);
  g_test_add_func("/paste-key/reset-after-losing-keyboard", test_reset_after_losing_keyboard);
  return g_test_run();
}
