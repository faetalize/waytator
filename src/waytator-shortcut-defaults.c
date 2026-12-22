#include "waytator-shortcut-defaults.h"

void
waytator_shortcut_defaults_resolve(const char *const *accels,
                                   const gboolean    *from_file,
                                   guint              n_shortcuts,
                                   GEqualFunc         same_key,
                                   gboolean          *unbind)
{
  for (guint i = 0; i < n_shortcuts; i++) {
    unbind[i] = FALSE;
    if (from_file[i] || accels[i] == NULL || *accels[i] == '\0')
      continue;

    for (guint j = 0; j < n_shortcuts && !unbind[i]; j++) {
      if (from_file[j] && accels[j] != NULL && same_key(accels[i], accels[j]))
        unbind[i] = TRUE;
    }
  }
}
