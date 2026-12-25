//tells waytator when one of the shortcuts it was given is pressed, for the recordings that show them. a Wayland desktop lets
//no program see the keys meant for another one, so this reads the keyboards from the kernel. it is the only part of waytator
//that ever runs as root, started through pkexec after the password was asked for, and it is made to be read in one go: this
//file and waytator-shortcut-rules.c are all of it, with nothing but the C library.
//
//it reads what to listen for from its input, a few lines of text described in waytator-shortcut-rules.h, and prints which of
//those was pressed and when. it never prints any other key, and refuses orders that would have it report what is typed, see
//the top of that file.
//
//  1. the orders are read and every one is checked. a single one that isn't allowed ends it, with nothing opened
//  2. it opens the keyboards in /dev/input to read, and leaves every key to whatever else is reading it
//  3. it gives root's rights up for good, before it reads the first key, and makes sure they are gone. from then on it runs as
//     the user who started it, whom pkexec names in PKEXEC_UID
//  4. it prints "ready", and the shortcuts as they are pressed
//  5. it ends with its input, so it is gone when waytator is
//
//it starts no program, writes no file, takes no arguments and looks at nothing else in its environment. started by somebody
//who may read the keyboards anyway it does the same without step 3 having anything to give up. a keyboard plugged in while it
//runs isn't read. what it exits with is in waytator-shortcut-rules.h, with a line on stderr that says why

#include "waytator-shortcut-rules.h"

#include <stdio.h>

int
main(void)
{
  fputs("waytator-shortcut-helper: can't listen for shortcuts yet\n", stderr);
  return WAYTATOR_SHORTCUT_EXIT_FAILED;
}
