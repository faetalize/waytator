//what the tests of the two places that record a shortcut share: keys for the one that listens, and a stand-in for the part
//of the compositor that leaves its own shortcuts to a window. a test that links this wraps both of GDK's calls for it
#pragma once

#include <gtk/gtk.h>

//a key as the controller that listens in root hears it. on Broadway a key's code is what it types
void test_listen_key(GtkWidget      *root,
                     const char     *signal,
                     guint           keyval,
                     GdkModifierType state);

//whether window has the compositor's shortcuts, which is none of the others' business
gboolean test_has_system_shortcuts(GtkWindow *window);
//how often they were asked for so far
guint test_n_system_shortcuts_asked(void);
