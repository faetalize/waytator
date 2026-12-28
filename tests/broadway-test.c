#include "broadway-test.h"

#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/un.h>

void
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

static void
test_die_with_us(gpointer user_data)
{
  (void) user_data;

  prctl(PR_SET_PDEATHSIG, SIGKILL);
}

char *
test_broadway_folder(void)
{
  const gsize longest = sizeof ((struct sockaddr_un *) NULL)->sun_path - 1;
  g_autofree char *folder = g_dir_make_tmp("waytator-test-XXXXXX", NULL);

  if (folder != NULL && strlen(folder) + strlen("/broadway6.socket") <= longest)
    return g_steal_pointer(&folder);
  if (folder != NULL)
    g_rmdir(folder);
  g_free(folder);
  folder = g_strdup("/tmp/waytator-test-XXXXXX");
  return g_mkdtemp(folder) != NULL ? g_steal_pointer(&folder) : NULL;
}

GSubprocess *
test_broadway_start(const char *program,
                    const char *folder)
{
  g_autofree char *http = g_build_filename(folder, "http", NULL);
  g_autofree char *socket_path = g_build_filename(folder, "broadway6.socket", NULL);
  g_autoptr(GSubprocessLauncher) launcher = NULL;
  GSubprocess *broadway;

  launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  g_subprocess_launcher_set_child_setup(launcher, test_die_with_us, NULL, NULL);
  g_subprocess_launcher_setenv(launcher, "XDG_RUNTIME_DIR", folder, TRUE);
  broadway = g_subprocess_launcher_spawn(launcher, NULL, program, "--unixsocket", http, ":5", NULL);
  for (int i = 0; broadway != NULL && i < 500; i++) {
    if (g_file_test(socket_path, G_FILE_TEST_EXISTS))
      return broadway;
    g_usleep(10000);
  }

  g_clear_object(&broadway);
  return NULL;
}

void
test_broadway_stop(GSubprocess *broadway)
{
  if (broadway == NULL)
    return;

  g_subprocess_force_exit(broadway);
  g_subprocess_wait(broadway, NULL, NULL);
}

void
test_broadway_environment(const char *folder)
{
  g_autofree char *config = g_build_filename(folder, "config", NULL);

  g_unsetenv("WAYLAND_DISPLAY");
  g_unsetenv("DISPLAY");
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
}
