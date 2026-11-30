#pragma once

#include <glib.h>

G_BEGIN_DECLS

//a shortcut the settings file doesn't name, like one added in a newer version, starts on its default key. when a
//shortcut the file does name already uses that key, the user's own choice keeps it and the new one starts unbound.
//accels holds every shortcut's key, from_file says which came from the file, unbind is set for those to clear
void waytator_shortcut_defaults_resolve(const char *const *accels,
                                        const gboolean    *from_file,
                                        guint              n_shortcuts,
                                        GEqualFunc         same_key,
                                        gboolean          *unbind);

G_END_DECLS
