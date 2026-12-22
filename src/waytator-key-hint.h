#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

//the key a shortcut is on, small in the corner of its button. any key and any script, as the user binds it
GtkWidget *waytator_key_hint_new(void);
void waytator_key_hint_set_text(GtkWidget  *hint,
                                const char *text);
//child in an overlay with a new hint over its bottom right corner, which the pointer goes through
GtkWidget *waytator_key_hint_wrap(GtkWidget  *child,
                                  GtkWidget **hint);

G_END_DECLS
