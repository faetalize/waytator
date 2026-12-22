//a shortcut new in this version starts on its default key, unless the user already put that key on something else
#include <glib.h>

#include "waytator-shortcut-defaults.h"

enum { PAN, SELECT, BRUSH, N_SHORTCUTS };

//v1.6.0 had no Select, and this user moved the brush to v
static void
test_users_own_key_wins_over_a_new_default(void)
{
  const char *accels[N_SHORTCUTS] = { "p", "v", "v" };
  const gboolean from_file[N_SHORTCUTS] = { TRUE, FALSE, TRUE };
  gboolean unbind[N_SHORTCUTS];

  waytator_shortcut_defaults_resolve(accels, from_file, N_SHORTCUTS, g_str_equal, unbind);
  g_assert_false(unbind[PAN]);
  g_assert_true(unbind[SELECT]);
  g_assert_false(unbind[BRUSH]);
}

//with nothing in the way the new shortcut keeps its default
static void
test_free_default_is_kept(void)
{
  const char *accels[N_SHORTCUTS] = { "p", "v", "b" };
  const gboolean from_file[N_SHORTCUTS] = { TRUE, FALSE, TRUE };
  gboolean unbind[N_SHORTCUTS];

  waytator_shortcut_defaults_resolve(accels, from_file, N_SHORTCUTS, g_str_equal, unbind);
  g_assert_false(unbind[SELECT]);
}

//two defaults never clash with each other, and the user's own clashes are theirs to keep
static void
test_only_defaults_give_way(void)
{
  const char *defaults[N_SHORTCUTS] = { "p", "v", "b" };
  const gboolean none_from_file[N_SHORTCUTS] = { FALSE, FALSE, FALSE };
  const char *own[N_SHORTCUTS] = { "x", "x", "b" };
  const gboolean all_from_file[N_SHORTCUTS] = { TRUE, TRUE, TRUE };
  gboolean unbind[N_SHORTCUTS];

  waytator_shortcut_defaults_resolve(defaults, none_from_file, N_SHORTCUTS, g_str_equal, unbind);
  for (guint i = 0; i < N_SHORTCUTS; i++)
    g_assert_false(unbind[i]);

  waytator_shortcut_defaults_resolve(own, all_from_file, N_SHORTCUTS, g_str_equal, unbind);
  for (guint i = 0; i < N_SHORTCUTS; i++)
    g_assert_false(unbind[i]);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/shortcut-defaults/users-own-key-wins-over-a-new-default", test_users_own_key_wins_over_a_new_default);
  g_test_add_func("/shortcut-defaults/free-default-is-kept", test_free_default_is_kept);
  g_test_add_func("/shortcut-defaults/only-defaults-give-way", test_only_defaults_give_way);

  return g_test_run();
}
