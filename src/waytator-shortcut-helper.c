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
//  2. it opens the keyboards in /dev/input to read, which is what has a modifier or a key of one of the shortcuts, and leaves
//     every key to whatever else is reading it
//  3. it gives root's rights up for good, before it reads the first key, and makes sure they are gone. from then on it runs as
//     the user who started it, whom pkexec names in PKEXEC_UID, and in a group none of that user's programs are in
//  4. it prints "ready", and the shortcuts as they are pressed
//  5. it ends with its input, so it is gone when waytator is, and doesn't wait for anybody to read what it said before that
//
//it starts no program, writes no file, takes no arguments and looks at nothing else in its environment. started by somebody
//who may read the keyboards anyway it does the same without step 3 having anything to give up, and it doesn't run for a root
//that has nobody to become. a keyboard plugged in while it runs isn't read. what it exits with is in
//waytator-shortcut-rules.h, with a line on stderr that says why

//for setresuid and its like
#define _GNU_SOURCE

#include "waytator-shortcut-rules.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

//the group that owns nothing, which the kernel uses for one it has no number for
#define NOBODYS_GROUP 65534

static int
fail(WaytatorShortcutExit code, const char *why)
{
  fprintf(stderr, "waytator-shortcut-helper: %s\n", why);
  return code;
}

//one byte at a time, so nothing after the last order is read. what was refused isn't repeated, since it can come from a file
//only root may read
static WaytatorShortcutRefusal
read_orders(WaytatorShortcutOrders *orders)
{
  WaytatorShortcutRefusal refusal = WAYTATOR_SHORTCUT_ALLOWED;
  char line[WAYTATOR_SHORTCUT_MAX_LINE];
  size_t length = 0;

  waytator_shortcut_orders_init(orders);
  while (refusal == WAYTATOR_SHORTCUT_ALLOWED && !orders->complete) {
    if (length == sizeof line || read(STDIN_FILENO, &line[length], 1) != 1)
      return WAYTATOR_SHORTCUT_MALFORMED;
    if (line[length++] == '\n') {
      refusal = waytator_shortcut_orders_read(orders, line, length - 1);
      length = 0;
    }
  }
  return refusal;
}

//one line of what it has to tell. stdin ending goes before a reader that takes its time or has stopped reading, and leaves the
//line unsaid. there is room for a line in any pipe that has any
static void
say(const char *line)
{
  struct pollfd fds[] = { { .fd = STDOUT_FILENO, .events = POLLOUT }, { .fd = STDIN_FILENO, .events = POLLIN } };

  while (poll(fds, 2, -1) < 0 && errno == EINTR)
    ;
  if (fds[1].revents == 0 && write(STDOUT_FILENO, line, strlen(line)) < 0)
    exit(fail(WAYTATOR_SHORTCUT_EXIT_FAILED, "nobody hears what it has to say"));
}

//asks the kernel which modifiers are down
static bool
sync_held(WaytatorShortcutHeld *held, unsigned keyboard, int fd)
{
  WaytatorShortcutKeys keys = { 0 };

  if (ioctl(fd, EVIOCGKEY(sizeof keys), &keys) < 0)
    return false;
  waytator_shortcut_held_sync(held, keyboard, &keys);
  return true;
}

//puts every keyboard there is any use for in fds, and how many in n_keyboards
static WaytatorShortcutExit
open_keyboards(const WaytatorShortcutOrders *orders,
               WaytatorShortcutHeld         *held,
               struct pollfd                *fds,
               unsigned                     *n_keyboards)
{
  const int clock = CLOCK_MONOTONIC;
  struct dirent *entry;
  DIR *folder = opendir("/dev/input");

  if (folder == NULL)
    return errno == EACCES ? WAYTATOR_SHORTCUT_EXIT_NO_ACCESS : WAYTATOR_SHORTCUT_EXIT_NO_KEYBOARD;

  while (*n_keyboards < WAYTATOR_SHORTCUT_MAX_KEYBOARDS && (entry = readdir(folder)) != NULL) {
    WaytatorShortcutKeys keys = { 0 };
    int fd;

    if (strncmp(entry->d_name, "event", strlen("event")) != 0)
      continue;
    fd = openat(dirfd(folder), entry->d_name, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if (fd < 0 && (errno == EACCES || errno == EPERM))
      return WAYTATOR_SHORTCUT_EXIT_NO_ACCESS;
    if (fd < 0)
      continue;

    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), &keys) < 0 || !waytator_shortcut_orders_need(orders, &keys) ||
        ioctl(fd, EVIOCSCLOCKID, &clock) < 0 || !sync_held(held, *n_keyboards, fd)) {
      close(fd);
      continue;
    }
    fds[*n_keyboards] = (struct pollfd) { .fd = fd, .events = POLLIN };
    (*n_keyboards)++;
  }

  closedir(folder);
  return *n_keyboards > 0 ? WAYTATOR_SHORTCUT_EXIT_DONE : WAYTATOR_SHORTCUT_EXIT_NO_KEYBOARD;
}

static bool
give_up_rights(void)
{
  if (geteuid() == 0) {
    const char *text = getenv("PKEXEC_UID");
    unsigned long uid;
    char *end;

    //a plain number, which can't be root's own. the largest one would mean "leave it as it is" below
    if (text == NULL || *text < '1')
      return false;
    uid = strtoul(text, &end, 10);
    if (*end != '\0' || uid >= UINT32_MAX)
      return false;

    //groups first, while it still may. the group isn't the user's own, because no program can look into another that is in a
    //group it isn't in itself: that holds from the moment the user is changed, before the prctl below
    if (setgroups(0, NULL) != 0 ||
        setresgid(NOBODYS_GROUP, NOBODYS_GROUP, NOBODYS_GROUP) != 0 ||
        setresuid((uid_t) uid, (uid_t) uid, (uid_t) uid) != 0)
      return false;
  }

  //no dumps, and none of the user's own programs can take the open keyboards out of this one
  return setuid(0) != 0 && setgid(0) != 0 &&
         prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 &&
         prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) == 0;
}

//takes what a keyboard has to say. FALSE when it is gone
static bool
read_keyboard(const WaytatorShortcutOrders *orders,
              WaytatorShortcutHeld         *held,
              unsigned                      keyboard,
              int                           fd)
{
  struct input_event events[64];
  const ssize_t size = read(fd, events, sizeof events);

  if (size <= 0)
    return size < 0 && (errno == EAGAIN || errno == EINTR);

  for (size_t i = 0; i < (size_t) size / sizeof *events; i++) {
    const struct input_event *event = &events[i];
    int index;

    //some were lost, a modifier coming up perhaps. what is down now is newer than the rest of these
    if (event->type == EV_SYN && event->code == SYN_DROPPED)
      return sync_held(held, keyboard, fd);
    if (event->type != EV_KEY)
      continue;

    index = waytator_shortcut_press(orders, held, keyboard, event->code, event->value);
    if (index >= 0) {
      char line[64];

      snprintf(line, sizeof line, "%lld %d\n", event->input_event_sec * 1000000LL + event->input_event_usec, index);
      say(line);
    }
  }
  return true;
}

//until there is anything on stdin, which is its end. FALSE when it had to stop before
static bool
listen_for_shortcuts(const WaytatorShortcutOrders *orders,
                     WaytatorShortcutHeld         *held,
                     struct pollfd                *fds,
                     unsigned                      n_keyboards)
{
  //stdin comes after the keyboards
  fds[n_keyboards] = (struct pollfd) { .fd = STDIN_FILENO, .events = POLLIN };

  say("ready\n");
  for (;;) {
    if (poll(fds, n_keyboards + 1, -1) < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (fds[n_keyboards].revents != 0)
      return true;

    for (unsigned i = 0; i < n_keyboards; i++) {
      if (fds[i].revents != 0 && !read_keyboard(orders, held, i, fds[i].fd)) {
        //poll leaves a number below 0 out
        close(fds[i].fd);
        fds[i].fd = -1;
        waytator_shortcut_held_forget(held, i);
      }
    }
  }
}

int
main(void)
{
  WaytatorShortcutOrders orders;
  WaytatorShortcutHeld held;
  struct pollfd fds[WAYTATOR_SHORTCUT_MAX_KEYBOARDS + 1];
  unsigned n_keyboards = 0;
  const WaytatorShortcutRefusal refusal = read_orders(&orders);
  WaytatorShortcutExit code;

  if (refusal != WAYTATOR_SHORTCUT_ALLOWED)
    return fail(WAYTATOR_SHORTCUT_EXIT_REFUSED, waytator_shortcut_refusal_describe(refusal));

  waytator_shortcut_held_init(&held);
  code = open_keyboards(&orders, &held, fds, &n_keyboards);
  if (code == WAYTATOR_SHORTCUT_EXIT_NO_ACCESS)
    return fail(code, "not allowed to read the keyboards");
  if (code == WAYTATOR_SHORTCUT_EXIT_NO_KEYBOARD)
    return fail(code, "no keyboard to read");

  if (!give_up_rights())
    return fail(WAYTATOR_SHORTCUT_EXIT_FAILED, "couldn't give up root's rights");

  if (!listen_for_shortcuts(&orders, &held, fds, n_keyboards))
    return fail(WAYTATOR_SHORTCUT_EXIT_FAILED, "couldn't listen any longer");
  return WAYTATOR_SHORTCUT_EXIT_DONE;
}
