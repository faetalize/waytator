#pragma once

//a shortcut that is pressed rather than typed: while it listens every key goes into the shortcut, whatever it would do
//otherwise, until a whole one was pressed and all of it let go of. the desktop is asked for its own shortcuts meanwhile, but
//may keep some of them for itself

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef struct _WaytatorKeyCatcher WaytatorKeyCatcher;

//what is held down so far, "Super+Ctrl+", or the whole shortcut as waytator_keys_from_press writes it once there is one.
//done comes last, when all of it was let go of, and it has stopped listening by then
typedef void (*WaytatorKeyCatcherFunc)(const char *text,
                                       gboolean    done,
                                       gpointer    user_data);

//listens to the keys of everything in root, a dialog or a popover, ahead of all of it. focus is what has the keyboard
//meanwhile, which can't be an entry: its input method would have the keys first. it lasts as long as root
WaytatorKeyCatcher *waytator_key_catcher_new(GtkWidget             *root,
                                             GtkWidget             *focus,
                                             WaytatorKeyCatcherFunc func,
                                             gpointer               user_data);
//starts over when it is listening already
void waytator_key_catcher_listen(WaytatorKeyCatcher *catcher);
//without a word to func
void waytator_key_catcher_stop(WaytatorKeyCatcher *catcher);
gboolean waytator_key_catcher_is_listening(const WaytatorKeyCatcher *catcher);
//it is listening and there is a whole shortcut, which only has to be let go of
gboolean waytator_key_catcher_has_caught(const WaytatorKeyCatcher *catcher);

G_END_DECLS
