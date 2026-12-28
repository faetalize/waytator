//a Broadway display of a test's own, for what needs one to draw or to open a window on. it needs nothing of waytator
#pragma once

#include <gio/gio.h>

//a new folder for its sockets, short enough for the path of one. NULL when there can be none
char *test_broadway_folder(void);
//has GTK use that display and keeps everything else of whoever runs the test out of reach: the desktop, the home folder,
//the settings, portals and the session bus. before anything of GTK or GLib reads any of it
void test_broadway_environment(const char *folder);
//program is a gtk4-broadwayd, which listens on no network port and dies with the test. NULL when it doesn't come up
GSubprocess *test_broadway_start(const char *program,
                                 const char *folder);
//takes NULL too
void test_broadway_stop(GSubprocess *broadway);
void test_remove_tree(const char *path);
