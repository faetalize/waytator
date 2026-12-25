//what the program that runs as root does with orders it doesn't take. it is never given any others here, which would have it
//open the keyboards of whoever runs this
#include <glib.h>

#include "waytator-shortcut-rules.h"

//there is nothing to test so far, which has to count as skipped rather than passed
#define SKIPPED 77

int
main(void)
{
  g_print("Skipped: the helper reads no orders yet\n");
  return SKIPPED;
}
