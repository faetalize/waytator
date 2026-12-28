//the program that reads the keyboard with root's rights, as whoever starts it sees it. all of it but the devices is the real
//thing: the program itself is built into this test, where /dev/input is a folder of pipes that carry the kernel's events, and
//the kernel's answers about a keyboard come from here. the installed program only ever gets orders it refuses, since any others
//would have it open the keyboards of whoever runs this
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <grp.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "waytator-shortcut-rules.h"

#define MAX_DEVICES 80
#define TEST_TIMEOUT 20000

//what the kernel knows about a device
typedef struct {
  ino_t inode;
  gboolean denied;
  gboolean gone;
  WaytatorShortcutKeys keys;
  WaytatorShortcutKeys held;
  //what the helper asked its times to be in, plus one
  int clock;
  gboolean closed;
} TestDevice;

typedef struct {
  char folder[64];
  int n_devices;
  TestDevice devices[MAX_DEVICES];
} TestWorld;

//seen by the helper too, which runs in a process of its own
static TestWorld *world;

static TestDevice *
test_find_device(int fd)
{
  struct stat info;

  g_assert_cmpint(fstat(fd, &info), ==, 0);
  for (int i = 0; i < world->n_devices; i++) {
    if (world->devices[i].inode == info.st_ino)
      return &world->devices[i];
  }
  g_assert_not_reached();
}

static DIR *
test_opendir(const char *path)
{
  g_assert_cmpstr(path, ==, "/dev/input");
  return opendir(world->folder);
}

static int
test_openat(int         folder,
            const char *name,
            int         flags)
{
  const int fd = openat(folder, name, flags);

  g_assert_cmpint(flags & (O_ACCMODE | O_NONBLOCK | O_CLOEXEC), ==, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0 || !test_find_device(fd)->denied)
    return fd;
  close(fd);
  errno = EACCES;
  return -1;
}

static int
test_ioctl(int           fd,
           unsigned long request,
           void         *data)
{
  TestDevice *device = test_find_device(fd);

  if (device->gone) {
    errno = ENODEV;
    return -1;
  }
  if (request == EVIOCGBIT(EV_KEY, sizeof(WaytatorShortcutKeys)))
    memcpy(data, &device->keys, sizeof device->keys);
  else if (request == EVIOCGKEY(sizeof(WaytatorShortcutKeys)))
    memcpy(data, &device->held, sizeof device->held);
  else if (request == EVIOCSCLOCKID)
    device->clock = *(int *) data + 1;
  else
    g_assert_not_reached();
  return 0;
}

#define opendir test_opendir
#define openat test_openat
#define ioctl(fd, request, data) test_ioctl((fd), (request), (void *) (data))
#define main waytator_shortcut_helper_main
#include "waytator-shortcut-helper.c"
#undef main
#undef ioctl
#undef openat
#undef opendir

typedef struct {
  GPid pid;
  int input;
  int output;
  int errors;
  //the ends the kernel writes to
  int keyboards[MAX_DEVICES];
  GString *said;
} TestHelper;

static void
test_set_key(WaytatorShortcutKeys *keys,
             guint                 code)
{
  keys->bits[code / (8 * sizeof(long))] |= 1ul << code % (8 * sizeof(long));
}

static void
test_new_world(void)
{
  memset(world, 0, sizeof *world);
  g_strlcpy(world->folder, "/tmp/wtshXXXXXX", sizeof world->folder);
  g_assert_nonnull(g_mkdtemp(world->folder));
}

static TestDevice *
test_add_device(const char *name)
{
  g_autofree char *path = g_build_filename(world->folder, name, NULL);
  TestDevice *device = &world->devices[world->n_devices++];
  struct stat info;

  g_assert_cmpint(mkfifo(path, 0600), ==, 0);
  g_assert_cmpint(stat(path, &info), ==, 0);
  device->inode = info.st_ino;
  return device;
}

static TestDevice *
test_add_keyboard(void)
{
  g_autofree char *name = g_strdup_printf("event%d", world->n_devices);
  TestDevice *device = test_add_device(name);

  for (guint code = KEY_ESC; code < KEY_MICMUTE; code++)
    test_set_key(&device->keys, code);
  return device;
}

//program is the installed one, or NULL for the one in here
static TestHelper *
test_start(const char *program,
           const char *orders,
           gssize      length)
{
  TestHelper *helper = g_new0(TestHelper, 1);
  int input[2];
  int output[2];
  int errors[2];

  helper->said = g_string_new(NULL);
  g_assert_cmpint(pipe2(input, O_CLOEXEC), ==, 0);
  g_assert_cmpint(pipe2(output, O_CLOEXEC), ==, 0);
  g_assert_cmpint(pipe2(errors, O_CLOEXEC), ==, 0);
  for (int i = 0; i < world->n_devices; i++) {
    g_autoptr(GDir) folder = g_dir_open(world->folder, 0, NULL);
    const char *name;

    while ((name = g_dir_read_name(folder)) != NULL) {
      g_autofree char *path = g_build_filename(world->folder, name, NULL);
      struct stat info;

      if (stat(path, &info) == 0 && info.st_ino == world->devices[i].inode)
        helper->keyboards[i] = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    }
    g_assert_cmpint(helper->keyboards[i], >, 0);
  }

  helper->pid = fork();
  g_assert_cmpint(helper->pid, >=, 0);
  if (helper->pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    dup2(input[0], STDIN_FILENO);
    dup2(output[1], STDOUT_FILENO);
    dup2(errors[1], STDERR_FILENO);
    if (program != NULL) {
      execl(program, program, NULL);
      _exit(99);
    }
    //none of the test's own ends, which would keep the pipes open
    close(input[1]);
    close(output[0]);
    close(errors[0]);
    for (int i = 0; i < world->n_devices; i++)
      close(helper->keyboards[i]);
    exit(waytator_shortcut_helper_main());
  }

  close(input[0]);
  close(output[1]);
  close(errors[1]);
  helper->input = input[1];
  helper->output = output[0];
  helper->errors = errors[0];
  signal(SIGPIPE, SIG_IGN);
  if (length < 0)
    length = (gssize) strlen(orders);
  g_assert_cmpint(write(helper->input, orders, (gsize) length), ==, length);
  return helper;
}

//once it has said something it has every keyboard open, and none is left behind by a test that fails from then on
static void
test_remove_folder(void)
{
  g_autoptr(GDir) folder = world->folder[0] != '\0' ? g_dir_open(world->folder, 0, NULL) : NULL;
  const char *name;

  if (folder == NULL)
    return;
  while ((name = g_dir_read_name(folder)) != NULL) {
    g_autofree char *path = g_build_filename(world->folder, name, NULL);

    g_unlink(path);
  }
  g_assert_cmpint(g_rmdir(world->folder), ==, 0);
  world->folder[0] = '\0';
}

//what it says next, or NULL when it says no more
static char *
test_read_line(TestHelper *helper)
{
  for (;;) {
    char *end = strchr(helper->said->str, '\n');
    struct pollfd wait = { .fd = helper->output, .events = POLLIN };
    char buffer[4096];
    gssize size;

    if (end != NULL) {
      char *line = g_strndup(helper->said->str, (gsize) (end - helper->said->str));

      g_string_erase(helper->said, 0, end - helper->said->str + 1);
      return line;
    }
    g_assert_cmpint(poll(&wait, 1, TEST_TIMEOUT), ==, 1);
    test_remove_folder();
    size = read(helper->output, buffer, sizeof buffer);
    g_assert_cmpint(size, >=, 0);
    if (size == 0) {
      g_assert_cmpstr(helper->said->str, ==, "");
      return NULL;
    }
    g_string_append_len(helper->said, buffer, size);
  }
}

static void
test_expect(TestHelper *helper,
            const char *expected)
{
  g_autofree char *line = test_read_line(helper);

  g_assert_cmpstr(line, ==, expected);
}

//closes its input and waits for it to be gone. gives what it ended with, and in why what it had to say about that
static int
test_end(TestHelper *helper,
         char      **why)
{
  char errors[512] = "";
  int status = 0;

  close(helper->input);
  test_expect(helper, NULL);
  g_assert_cmpint(read(helper->errors, errors, sizeof errors - 1), >=, 0);
  g_assert_cmpint(waitpid(helper->pid, &status, 0), ==, helper->pid);
  if (why != NULL)
    *why = g_strdup(errors);

  close(helper->output);
  close(helper->errors);
  for (int i = 0; i < world->n_devices; i++) {
    if (helper->keyboards[i] > 0)
      close(helper->keyboards[i]);
  }
  g_string_free(helper->said, TRUE);
  g_free(helper);

  return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
}

//one event, at a time counted from 5000 seconds
static struct input_event
test_event(guint  microseconds,
           guint  type,
           guint  code,
           int    value)
{
  struct input_event event = { .type = (__u16) type, .code = (__u16) code, .value = value };

  event.input_event_sec = 5000 + microseconds / G_USEC_PER_SEC;
  event.input_event_usec = microseconds % G_USEC_PER_SEC;
  return event;
}

static void
test_send(TestHelper               *helper,
          int                       keyboard,
          const struct input_event *events,
          gsize                     n_events)
{
  const gsize size = n_events * sizeof *events;

  g_assert_cmpint(write(helper->keyboards[keyboard], events, size), ==, (gssize) size);
}

#define SEND(helper, keyboard, ...) \
  test_send((helper), (keyboard), (const struct input_event[]) { __VA_ARGS__ }, \
            G_N_ELEMENTS(((const struct input_event[]) { __VA_ARGS__ })))
#define KEY(microseconds, code, value) test_event((microseconds), EV_KEY, (code), (value))

//presses a key until it is heard, for when the helper may have thrown the first ones away. they are at microseconds, and all
//of them are read
static void
test_press_until_heard(TestHelper *helper,
                       guint       microseconds,
                       guint       code,
                       int         index)
{
  const guint last = microseconds + 1;
  g_autofree char *expected = g_strdup_printf("%" G_GINT64_FORMAT " %d", G_GINT64_CONSTANT(5000000000) + microseconds, index);
  g_autofree char *expected_last = g_strdup_printf("%" G_GINT64_FORMAT " %d", G_GINT64_CONSTANT(5000000000) + last, index);
  struct pollfd wait = { .fd = helper->output, .events = POLLIN };

  do
    SEND(helper, 0, KEY(microseconds, code, 1));
  while (poll(&wait, 1, 50) == 0);
  SEND(helper, 0, KEY(last, code, 1));

  test_expect(helper, expected);
  while (TRUE) {
    g_autofree char *line = test_read_line(helper);

    if (g_strcmp0(line, expected_last) == 0)
      return;
    g_assert_cmpstr(line, ==, expected);
  }
}

static const char test_orders[] =
  "modifier ctrl 29 97\nmodifier shift 42 54\nmodifier super 125 126\n"
  "shortcut 3 super 20\nshortcut 200 super+shift 20\nshortcut 9 - 88\nshortcut 4 super 103\ngo\n";

static void
test_refuses(void)
{
  static const struct {
    const char *orders;
    gssize length;
  } refused[] = {
    { "", 0 },
    { "\n", -1 },
    { "go\n", -1 },
    //letters without a modifier, and with only Shift or the right Alt key
    { "shortcut 0 - 30\ngo\n", -1 },
    { "modifier shift 42\nshortcut 0 shift 30\ngo\n", -1 },
    { "modifier alt 100\nshortcut 0 alt 30\ngo\n", -1 },
    { "modifier ctrl 30\nshortcut 0 ctrl 31\ngo\n", -1 },
    //one bad one among good ones
    { "modifier ctrl 29\nshortcut 0 ctrl 30\nshortcut 1 - 31\nshortcut 2 ctrl 32\ngo\n", -1 },
    //ends before it is complete
    { "shortcut 0 - 1", -1 },
    { "shortcut 0 - 1\n", -1 },
    { "shortcut 0 - 1\ngo", -1 },
    { "shortcut 0 - 1\ngo\0\n", 19 },
  };
  g_autoptr(GString) longest = g_string_new("shortcut 0 - 1");

  memset(world, 0, sizeof *world);
  for (gsize i = 0; i <= G_N_ELEMENTS(refused); i++) {
    const gboolean last = i == G_N_ELEMENTS(refused);

    if (last) {
      //a line that never ends
      while (longest->len < 60000)
        g_string_append(longest, " 1");
    }
    for (int installed = 0; installed < 2; installed++) {
      TestHelper *helper = test_start(installed ? WAYTATOR_SHORTCUT_HELPER : NULL,
                                      last ? longest->str : refused[i].orders, last ? -1 : refused[i].length);
      g_autofree char *why = NULL;

      g_assert_cmpint(test_end(helper, &why), ==, WAYTATOR_SHORTCUT_EXIT_REFUSED);
      g_assert_true(g_str_has_prefix(why, "waytator-shortcut-helper: "));
      g_assert_true(strchr(why, '\n') == why + strlen(why) - 1);
      //what it read isn't repeated
      g_assert_null(strstr(why, "30"));
    }
  }
}

static void
test_reports_presses(void)
{
  TestHelper *helper;

  test_new_world();
  test_add_keyboard();
  test_add_keyboard();
  //Super is held as it starts
  test_set_key(&world->devices[1].held, KEY_LEFTMETA);
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");
  g_assert_cmpint(world->devices[0].clock, ==, CLOCK_MONOTONIC + 1);
  g_assert_cmpint(world->devices[1].clock, ==, CLOCK_MONOTONIC + 1);

  SEND(helper, 1, test_event(1, EV_MSC, MSC_SCAN, KEY_T), KEY(1, KEY_T, 1), test_event(1, EV_SYN, SYN_REPORT, 0),
       KEY(250000, KEY_T, 2), KEY(300000, KEY_T, 0), KEY(400000, KEY_RIGHTSHIFT, 1), KEY(1999999, KEY_T, 1),
       KEY(2000000, KEY_Y, 1), KEY(2100000, KEY_LEFTMETA, 0), KEY(2200000, KEY_T, 1), KEY(2300000, KEY_RIGHTSHIFT, 0));
  test_expect(helper, "5000000001 3");
  test_expect(helper, "5001999999 200");

  //the number of F12 means something else in an event that isn't a key's
  SEND(helper, 0, test_event(2900000, EV_REL, KEY_F12, 1), KEY(3000000, KEY_F12, 1));
  test_expect(helper, "5003000000 9");
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);
}

//a sentence with capitals and an @, while a keyboard somebody made up holds Ctrl, Super and Caps Lock
static void
test_keeps_typing_to_itself(void)
{
  g_autoptr(GString) orders = g_string_new("modifier ctrl 29\nmodifier alt 100\nmodifier shift 42\nmodifier super 125 58\n");
  TestHelper *helper;

  for (guint code = KEY_1; code < KEY_SPACE; code++) {
    static const char *const modifiers[] = { "ctrl", "super", "ctrl+super", "ctrl+shift", "ctrl+alt" };

    if (waytator_shortcut_code_types(code) && !waytator_shortcut_code_can_modify(code))
      g_string_append_printf(orders, "shortcut 1 %s %u\n", modifiers[code % G_N_ELEMENTS(modifiers)], code);
  }
  g_string_append(orders, "shortcut 2 ctrl 30\nshortcut 2 ctrl+super 30\nshortcut 2 ctrl+super+shift 30\n"
                          "shortcut 3 ctrl+super 88\ngo\n");

  test_new_world();
  test_add_keyboard();
  test_set_key(&test_add_keyboard()->held, KEY_LEFTCTRL);
  test_set_key(&world->devices[1].held, KEY_LEFTMETA);
  test_set_key(&world->devices[1].held, KEY_CAPSLOCK);
  helper = test_start(NULL, orders->str, -1);
  test_expect(helper, "ready");

  for (int held = -1; held < 3; held++) {
    static const guint16 typing[] = { KEY_LEFTSHIFT, KEY_RIGHTSHIFT, KEY_RIGHTALT };

    if (held >= 0)
      SEND(helper, 0, KEY(1, typing[held], 1));
    for (guint code = KEY_1; code <= KEY_KPDOT; code++) {
      if (waytator_shortcut_code_types(code) && !waytator_shortcut_code_can_modify(code))
        SEND(helper, 0, KEY(2, code, 1), KEY(3, code, 0));
    }
    if (held >= 0)
      SEND(helper, 0, KEY(4, typing[held], 0));
  }
  SEND(helper, 0, KEY(5, KEY_F12, 1));
  test_expect(helper, "5000000005 3");

  //the same letter with Ctrl on its own keyboard is a shortcut
  SEND(helper, 0, KEY(6, KEY_LEFTCTRL, 1), KEY(7, KEY_A, 1));
  test_expect(helper, "5000000007 2");
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);
}

//the kernel threw events away, and with them how Super came up
static void
test_lost_events(void)
{
  TestHelper *helper;

  test_new_world();
  test_add_keyboard();
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");

  SEND(helper, 0, KEY(1, KEY_LEFTMETA, 1), KEY(2, KEY_T, 1));
  test_expect(helper, "5000000002 3");
  //what follows in the same go is from before the kernel was asked
  SEND(helper, 0, test_event(3, EV_SYN, SYN_DROPPED, 0), KEY(4, KEY_LEFTMETA, 1), KEY(4, KEY_T, 1));
  test_press_until_heard(helper, 5, KEY_F12, 9);
  SEND(helper, 0, KEY(7, KEY_T, 1), KEY(8, KEY_F12, 1));
  test_expect(helper, "5000000008 9");

  //and the other way round, a Super that went down unseen
  test_set_key(&world->devices[0].held, KEY_RIGHTMETA);
  SEND(helper, 0, test_event(9, EV_SYN, SYN_DROPPED, 0));
  test_press_until_heard(helper, 10, KEY_T, 3);
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);
}

static void
test_unplugged(void)
{
  TestHelper *helper;

  test_new_world();
  test_add_keyboard();
  test_add_keyboard();
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");

  SEND(helper, 1, KEY(1, KEY_LEFTMETA, 1), KEY(2, KEY_UP, 1));
  test_expect(helper, "5000000002 4");
  //its Super goes with it, without which F12 isn't pressed on its own
  close(helper->keyboards[1]);
  helper->keyboards[1] = 0;
  test_press_until_heard(helper, 3, KEY_F12, 9);

  //it isn't kept busy by the one that is gone, or by having none left
  close(helper->keyboards[0]);
  helper->keyboards[0] = 0;
  g_usleep(200000);
  {
    g_autofree char *path = g_strdup_printf("/proc/%d/stat", helper->pid);
    g_autofree char *text = NULL;

    g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
    //asleep
    g_assert_cmpint(strrchr(text, ')')[2], ==, 'S');
  }
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);
}

static void
test_picks_keyboards(void)
{
  TestHelper *helper;
  int n_read = 0;
  g_autofree char *why = NULL;

  //a mouse with one key nobody asked for, a joystick by another name, and one that is gone as soon as it is open
  test_new_world();
  test_set_key(&test_add_device("event0")->keys, BTN_LEFT);
  test_set_key(&world->devices[0].keys, KEY_CALC);
  test_add_device("js0")->keys = world->devices[0].keys;
  test_set_key(&world->devices[1].keys, KEY_LEFTCTRL);
  test_add_keyboard()->gone = TRUE;
  helper = test_start(NULL, test_orders, -1);
  g_assert_cmpint(test_end(helper, &why), ==, WAYTATOR_SHORTCUT_EXIT_NO_KEYBOARD);
  g_assert_cmpstr(why, ==, "waytator-shortcut-helper: no keyboard to read\n");

  //the same with a remote control that has a key of a shortcut
  test_new_world();
  test_set_key(&test_add_device("event0")->keys, BTN_LEFT);
  test_set_key(&test_add_device("event1")->keys, KEY_F12);
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");
  g_assert_cmpint(world->devices[0].clock, ==, 0);
  g_assert_cmpint(world->devices[1].clock, ==, CLOCK_MONOTONIC + 1);
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);

  //one that may be read and one that may not
  test_new_world();
  test_add_keyboard();
  test_add_keyboard()->denied = TRUE;
  helper = test_start(NULL, test_orders, -1);
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_NO_ACCESS);

  //more than it can follow
  test_new_world();
  for (int i = 0; i < WAYTATOR_SHORTCUT_MAX_KEYBOARDS + 5; i++)
    test_add_keyboard();
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");
  for (int i = 0; i < world->n_devices; i++)
    SEND(helper, i, KEY(1, KEY_F12, 1));
  for (int i = 0; i < WAYTATOR_SHORTCUT_MAX_KEYBOARDS; i++)
    test_expect(helper, "5000000001 9");
  for (int i = 0; i < world->n_devices; i++)
    n_read += world->devices[i].clock != 0;
  g_assert_cmpint(n_read, ==, WAYTATOR_SHORTCUT_MAX_KEYBOARDS);
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);
}

static void
test_ends(void)
{
  TestHelper *helper;
  siginfo_t info;

  //anything after the last order is as good as the end
  test_new_world();
  test_add_keyboard();
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");
  g_assert_cmpint(write(helper->input, "s", 1), ==, 1);
  test_expect(helper, NULL);
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);

  //nobody reads what it has to say
  test_new_world();
  test_add_keyboard();
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");
  close(helper->output);
  helper->output = open("/dev/null", O_RDONLY | O_CLOEXEC);
  SEND(helper, 0, KEY(1, KEY_F12, 1));
  g_assert_cmpint(waitid(P_PID, (id_t) helper->pid, &info, WEXITED | WNOWAIT), ==, 0);
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_FAILED);
}

//whoever started it can stop reading what it says and keep the pipe open. it still ends with its input
static void
test_ends_unread(void)
{
  struct input_event presses[64];
  TestHelper *helper;
  int waited = 0;
  int status = 0;
  int full = 0;

  test_new_world();
  test_add_keyboard();
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");
  g_assert_cmpint(fcntl(helper->output, F_SETPIPE_SZ, 4096), >, 0);

  //more than fits, until it doesn't read the keyboard any more either
  for (guint i = 0; i < G_N_ELEMENTS(presses); i++)
    presses[i] = test_event(i, EV_KEY, KEY_F12, 1);
  while (full < 200) {
    if (write(helper->keyboards[0], presses, sizeof presses) < 0) {
      g_assert_cmpint(errno, ==, EAGAIN);
      g_usleep(1000);
      full++;
    } else {
      full = 0;
    }
  }

  close(helper->input);
  while (waitpid(helper->pid, &status, WNOHANG) == 0 && waited++ < 5000)
    g_usleep(1000);
  if (waited > 5000)
    kill(helper->pid, SIGKILL);
  g_assert_cmpint(waited, <=, 5000);
  g_assert_true(WIFEXITED(status));
  g_assert_cmpint(WEXITSTATUS(status), ==, WAYTATOR_SHORTCUT_EXIT_DONE);

  close(helper->output);
  close(helper->errors);
  close(helper->keyboards[0]);
  g_string_free(helper->said, TRUE);
  g_free(helper);
}

static char *
test_read_status(GPid        pid,
                 const char *name)
{
  g_autofree char *path = g_strdup_printf("/proc/%d/status", pid);
  g_autofree char *text = NULL;
  g_autofree char *start = g_strdup_printf("\n%s:", name);
  char *found;

  g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
  found = strstr(text, start);
  g_assert_nonnull(found);
  found += strlen(start);
  return g_strstrip(g_strndup(found, strcspn(found, "\n")));
}

static void
test_rights(void)
{
  TestHelper *helper;
  g_autofree char *new_privileges = NULL;
  g_autofree char *path = NULL;
  struct stat info;

  test_new_world();
  test_add_keyboard();
  g_setenv("PKEXEC_UID", "4321", TRUE);
  helper = test_start(NULL, test_orders, -1);
  test_expect(helper, "ready");

  new_privileges = test_read_status(helper->pid, "NoNewPrivs");
  g_assert_cmpstr(new_privileges, ==, "1");
  //only root may look into it, which is what its files not belonging to whoever it runs as say. they are root's, but a build
  //sandbox can have no root to name
  path = g_strdup_printf("/proc/%d/fd", helper->pid);
  g_assert_cmpint(stat(path, &info), ==, 0);
  g_assert_cmpint(info.st_uid, !=, geteuid() == 0 ? 4321 : geteuid());

  if (geteuid() == 0) {
    g_autofree char *user = test_read_status(helper->pid, "Uid");
    g_autofree char *group = test_read_status(helper->pid, "Gid");
    g_autofree char *groups = test_read_status(helper->pid, "Groups");
    g_autofree char *permitted = test_read_status(helper->pid, "CapPrm");
    g_autofree char *effective = test_read_status(helper->pid, "CapEff");

    g_assert_cmpstr(user, ==, "4321\t4321\t4321\t4321");
    g_assert_cmpstr(group, ==, "65534\t65534\t65534\t65534");
    g_assert_cmpstr(groups, ==, "");
    g_assert_cmpstr(permitted, ==, "0000000000000000");
    g_assert_cmpstr(effective, ==, "0000000000000000");
  }
  SEND(helper, 0, KEY(1, KEY_F12, 1));
  test_expect(helper, "5000000001 9");
  g_assert_cmpint(test_end(helper, NULL), ==, WAYTATOR_SHORTCUT_EXIT_DONE);
}

//root that has nobody to become
static void
test_bad_users(void)
{
  static const char *const users[] = {
    NULL, "", "0", "00", "-1", " 4321", "+4321", "4321 ", "4321x", "root", "0x10", "4294967295", "4294967296",
    //4321 once it no longer fits
    "4294971617",
    "18446744073709551616", "99999999999999999999999999",
  };

  if (geteuid() != 0) {
    g_test_skip("only root has rights to give up");
    return;
  }
  for (gsize i = 0; i < G_N_ELEMENTS(users); i++) {
    TestHelper *helper;
    g_autofree char *why = NULL;

    test_new_world();
    test_add_keyboard();
    if (users[i] != NULL)
      g_setenv("PKEXEC_UID", users[i], TRUE);
    else
      g_unsetenv("PKEXEC_UID");
    helper = test_start(NULL, test_orders, -1);
    //without a "ready"
    test_expect(helper, NULL);
    g_assert_cmpint(test_end(helper, &why), ==, WAYTATOR_SHORTCUT_EXIT_FAILED);
    g_assert_cmpstr(why, ==, "waytator-shortcut-helper: couldn't give up root's rights\n");
  }
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);

  world = mmap(NULL, sizeof *world, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  g_assert_true(world != MAP_FAILED);
  //one that hangs has to fail
  alarm(120);
  //whoever builds packages is root in a container
  g_setenv("PKEXEC_UID", "4321", TRUE);

  g_test_add_func("/shortcut-helper/refuses", test_refuses);
  g_test_add_func("/shortcut-helper/reports-presses", test_reports_presses);
  g_test_add_func("/shortcut-helper/keeps-typing-to-itself", test_keeps_typing_to_itself);
  g_test_add_func("/shortcut-helper/lost-events", test_lost_events);
  g_test_add_func("/shortcut-helper/unplugged", test_unplugged);
  g_test_add_func("/shortcut-helper/picks-keyboards", test_picks_keyboards);
  g_test_add_func("/shortcut-helper/ends", test_ends);
  g_test_add_func("/shortcut-helper/ends-unread", test_ends_unread);
  g_test_add_func("/shortcut-helper/rights", test_rights);
  g_test_add_func("/shortcut-helper/bad-users", test_bad_users);

  return g_test_run();
}
