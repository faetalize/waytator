//stands in for waytator-shortcut-helper in the tests of what starts it, and never opens a keyboard. it reads its orders and
//goes by the same rules as the real one, but the keys that are pressed are the ones in WAYTATOR_TEST_PRESSES: codes joined
//by +, held down in that order and let go of again, with a space between one press and the next. what it does besides is in
//WAYTATOR_TEST_HELPER, a word or none:
//
//  locked        it may only read the keyboards when the stand-in for pkexec started it
//  no-keyboard   there is none
//  broken        it ends before it listens
//  dying         it ends right after the presses
//  garbage       it says other things in between
//  waiting       the presses only come once it gets SIGUSR1
//
//its number goes to the file named by WAYTATOR_TEST_PID, for the test to see whether it is still there
//clock_gettime, strtok_r and the signals
#define _GNU_SOURCE

#include "waytator-shortcut-rules.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

static WaytatorShortcutOrders orders;

static bool
is_mode(const char *mode)
{
  const char *given = getenv("WAYTATOR_TEST_HELPER");

  return given != NULL && strcmp(given, mode) == 0;
}

static long long
now(void)
{
  struct timespec time;

  clock_gettime(CLOCK_MONOTONIC, &time);
  return time.tv_sec * 1000000LL + time.tv_nsec / 1000;
}

//all of it written in one go, so what comes after "ready" is there as soon as that is
static void
say(char       *text,
    const char *line)
{
  strcat(text, line);
}

static void
press(char *text)
{
  const char *given = getenv("WAYTATOR_TEST_PRESSES");
  char *presses = strdup(given != NULL ? given : "");
  WaytatorShortcutHeld held;

  waytator_shortcut_held_init(&held);
  for (char *next, *chord = strtok_r(presses, " ", &next); chord != NULL; chord = strtok_r(NULL, " ", &next)) {
    unsigned codes[8];
    int n_codes = 0;

    for (char *rest, *code = strtok_r(chord, "+", &rest); code != NULL && n_codes < 8; code = strtok_r(NULL, "+", &rest)) {
      char line[64];
      int index;

      codes[n_codes] = (unsigned) atoi(code);
      index = waytator_shortcut_press(&orders, &held, 0, codes[n_codes++], 1);
      if (index < 0)
        continue;
      snprintf(line, sizeof line, "%lld %d\n", now(), index);
      say(text, line);
    }
    while (n_codes > 0)
      waytator_shortcut_press(&orders, &held, 0, codes[--n_codes], 0);
  }
  free(presses);
}

static void
flush(char *text)
{
  if (write(STDOUT_FILENO, text, strlen(text)) < 0)
    exit(WAYTATOR_SHORTCUT_EXIT_FAILED);
  *text = '\0';
}

static void
leave_note(void)
{
  const char *path = getenv("WAYTATOR_TEST_PID");
  FILE *file = path != NULL ? fopen(path, "w") : NULL;

  if (file == NULL)
    return;
  fprintf(file, "%d", (int) getpid());
  fclose(file);
}

int
main(void)
{
  static char text[65536];
  char line[WAYTATOR_SHORTCUT_MAX_LINE + 1];
  sigset_t signals;

  prctl(PR_SET_PDEATHSIG, SIGKILL);
  leave_note();
  waytator_shortcut_orders_init(&orders);
  while (!orders.complete) {
    WaytatorShortcutRefusal refusal;

    if (fgets(line, sizeof line, stdin) == NULL)
      return WAYTATOR_SHORTCUT_EXIT_REFUSED;
    refusal = waytator_shortcut_orders_read(&orders, line, strcspn(line, "\n"));
    if (refusal != WAYTATOR_SHORTCUT_ALLOWED) {
      fprintf(stderr, "refused \"%.*s\": %s\n", (int) strcspn(line, "\n"), line, waytator_shortcut_refusal_describe(refusal));
      return WAYTATOR_SHORTCUT_EXIT_REFUSED;
    }
  }

  if (is_mode("locked") && getenv("WAYTATOR_TEST_ROOT") == NULL) {
    fputs("a complaint nobody needs to see\n", stderr);
    return WAYTATOR_SHORTCUT_EXIT_NO_ACCESS;
  }
  if (is_mode("no-keyboard"))
    return WAYTATOR_SHORTCUT_EXIT_NO_KEYBOARD;
  if (is_mode("broken"))
    return WAYTATOR_SHORTCUT_EXIT_FAILED;

  sigemptyset(&signals);
  sigaddset(&signals, SIGUSR1);
  sigprocmask(SIG_BLOCK, &signals, NULL);
  if (is_mode("garbage"))
    say(text, "hello\n");
  say(text, "ready\n");
  if (is_mode("garbage")) {
    //a line without an end is the last thing it says
    say(text, "ready\n12\n-5 0\n5 -1\n5 9999\n5 0 0\n5  0\nsome 0\n99999999999999999999 0\n\n");
    //longer than any line of the helper's, though it would be one if it weren't
    say(text, "5 ");
    for (int i = 0; i < 5000; i++)
      say(text, "0");
    say(text, "\n");
  }
  if (is_mode("waiting")) {
    int signal;

    flush(text);
    sigwait(&signals, &signal);
  }
  press(text);
  if (is_mode("garbage"))
    say(text, "7 0");
  flush(text);
  if (is_mode("dying"))
    return WAYTATOR_SHORTCUT_EXIT_FAILED;

  //its input ending is what ends it
  while (fgetc(stdin) != EOF)
    ;
  return WAYTATOR_SHORTCUT_EXIT_DONE;
}
