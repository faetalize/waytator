//what can be listened for and what never can, and which shortcut a key press is
#include <glib.h>

#include "waytator-shortcut-rules.h"

//there is nothing to test so far, which has to count as skipped rather than passed
#define SKIPPED 77

int
main(void)
{
  g_print("Skipped: the rules allow nothing yet\n");
  return SKIPPED;
}
