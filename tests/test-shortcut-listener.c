//shortcuts turned into the codes of a keyboard, and what comes back from the helper that is listening for them
#include <glib.h>

#include "waytator-shortcut-listener.h"

//there is nothing to test so far, which has to count as skipped rather than passed
#define SKIPPED 77

int
main(void)
{
  g_print("Skipped: nothing is listened for yet\n");
  return SKIPPED;
}
