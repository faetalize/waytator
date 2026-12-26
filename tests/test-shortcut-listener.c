//shortcuts turned into the codes of a keyboard, and what comes back from the helper that is listening for them. the helper is
//tests/shortcut-test-helper.c, which has the real rules and no keyboard, and pkexec is a script of the test's own that is
//first on the PATH, so no password is ever asked for. the keyboard is a table: it stands in for what GDK says of the real one,
//which is taken to have every key on every layout it is on, with the codes of X, 8 more than the kernel's

//kill and F_SETPIPE_SZ
#define _GNU_SOURCE

//the names of the codes
#include <linux/input-event-codes.h>

#include <fcntl.h>
#include <gdk/gdk.h>
#include <glib/gstdio.h>
#include <signal.h>

#include "waytator-recorded-keys.h"
#include "waytator-shortcut-listener.h"

typedef struct {
  guint code;
  int group;
  int level;
  guint keyval;
} Key;

#define LETTER(code, group, small, capital) { code, group, 0, small }, { code, group, 1, capital }

//an American layout and a French one, with Ctrl on Caps Lock
static const Key keyboard[] = {
  LETTER(KEY_T, 0, GDK_KEY_t, GDK_KEY_T),
  LETTER(KEY_T, 1, GDK_KEY_t, GDK_KEY_T),
  //the two trade places on a French one
  LETTER(KEY_Q, 0, GDK_KEY_q, GDK_KEY_Q),
  LETTER(KEY_Q, 1, GDK_KEY_a, GDK_KEY_A),
  LETTER(KEY_A, 0, GDK_KEY_a, GDK_KEY_A),
  LETTER(KEY_A, 1, GDK_KEY_q, GDK_KEY_Q),
  { KEY_1, 0, 0, GDK_KEY_1 },
  { KEY_1, 0, 1, GDK_KEY_exclam },
  { KEY_1, 1, 0, GDK_KEY_ampersand },
  { KEY_1, 1, 1, GDK_KEY_1 },
  //a layout can have the Latin letters only with Shift, as a Hebrew one does
  { KEY_W, 0, 0, GDK_KEY_hebrew_shin },
  { KEY_W, 0, 1, GDK_KEY_W },
  { KEY_SLASH, 0, 0, GDK_KEY_slash },
  { KEY_SLASH, 0, 1, GDK_KEY_question },
  { KEY_EQUAL, 0, 0, GDK_KEY_equal },
  { KEY_EQUAL, 0, 1, GDK_KEY_plus },
  { KEY_2, 1, 2, GDK_KEY_asciitilde },
  { KEY_KPPLUS, 0, 0, GDK_KEY_KP_Add },
  { KEY_KP7, 0, 0, GDK_KEY_KP_Home },
  { KEY_KP7, 0, 1, GDK_KEY_KP_7 },
  { KEY_HOME, 0, 0, GDK_KEY_Home },
  { KEY_SPACE, 0, 0, GDK_KEY_space },
  { KEY_TAB, 0, 0, GDK_KEY_Tab },
  { KEY_TAB, 0, 1, GDK_KEY_ISO_Left_Tab },
  { KEY_ESC, 0, 0, GDK_KEY_Escape },
  { KEY_F5, 0, 0, GDK_KEY_F5 },
  { KEY_SYSRQ, 0, 0, GDK_KEY_Print },
  { KEY_VOLUMEUP, 0, 0, GDK_KEY_AudioRaiseVolume },
  { KEY_LEFTCTRL, 0, 0, GDK_KEY_Control_L },
  { KEY_RIGHTCTRL, 0, 0, GDK_KEY_Control_R },
  { KEY_CAPSLOCK, 0, 0, GDK_KEY_Control_L },
  { KEY_LEFTALT, 0, 0, GDK_KEY_Alt_L },
  { KEY_LEFTALT, 0, 1, GDK_KEY_Meta_L },
  { KEY_RIGHTALT, 0, 0, GDK_KEY_ISO_Level3_Shift },
  { KEY_LEFTSHIFT, 0, 0, GDK_KEY_Shift_L },
  { KEY_RIGHTSHIFT, 0, 0, GDK_KEY_Shift_R },
  { KEY_LEFTMETA, 0, 0, GDK_KEY_Super_L },
  { KEY_RIGHTMETA, 0, 0, GDK_KEY_Super_R },
  //one of the made up keys XKB has for each modifier, which no keyboard has
  { 196, 0, 0, GDK_KEY_Alt_L },
};

//what three of the modifiers are on a second layout that types with them, as Canadian Multix, one from Sri Lanka and Neo do
static const Key typing_modifiers[] = {
  { KEY_RIGHTCTRL, 1, 0, GDK_KEY_ISO_Level5_Shift },
  { KEY_LEFTALT, 1, 0, GDK_KEY_ISO_Level3_Shift },
  { KEY_CAPSLOCK, 1, 0, GDK_KEY_ISO_Level3_Shift },
  //a Brazilian ThinkPad has a slash there
  { KEY_RIGHTMETA, 1, 0, GDK_KEY_slash },
};
static gboolean types_with_modifiers;

static guint
count_keys(void)
{
  return G_N_ELEMENTS(keyboard) + (types_with_modifiers ? G_N_ELEMENTS(typing_modifiers) : 0);
}

static const Key *
get_key(guint index)
{
  return index < G_N_ELEMENTS(keyboard) ? &keyboard[index] : &typing_modifiers[index - G_N_ELEMENTS(keyboard)];
}

gboolean __wrap_gdk_display_map_keyval(GdkDisplay *display, guint keyval, GdkKeymapKey **keys, int *n_keys);
gboolean __wrap_gdk_display_map_keycode(GdkDisplay *display, guint keycode, GdkKeymapKey **keys, guint **keyvals, int *n_entries);

static GdkKeymapKey
place_of(const Key *key)
{
  return (GdkKeymapKey) { .keycode = key->code + 8, .group = key->group, .level = key->level };
}

gboolean
__wrap_gdk_display_map_keyval(GdkDisplay    *display,
                              guint          keyval,
                              GdkKeymapKey **keys,
                              int           *n_keys)
{
  GArray *found = g_array_new(FALSE, FALSE, sizeof(GdkKeymapKey));

  (void) display;

  for (guint i = 0; i < count_keys(); i++) {
    const GdkKeymapKey place = place_of(get_key(i));

    if (get_key(i)->keyval == keyval)
      g_array_append_val(found, place);
  }
  *n_keys = (int) found->len;
  *keys = (GdkKeymapKey *) g_array_free(found, found->len == 0);
  return *n_keys > 0;
}

gboolean
__wrap_gdk_display_map_keycode(GdkDisplay    *display,
                               guint          keycode,
                               GdkKeymapKey **keys,
                               guint        **keyvals,
                               int           *n_entries)
{
  GArray *places = g_array_new(FALSE, FALSE, sizeof(GdkKeymapKey));
  GArray *symbols = g_array_new(FALSE, FALSE, sizeof(guint));

  (void) display;

  for (guint i = 0; i < count_keys(); i++) {
    const GdkKeymapKey place = place_of(get_key(i));

    if (place.keycode != keycode)
      continue;
    g_array_append_val(places, place);
    g_array_append_val(symbols, get_key(i)->keyval);
  }
  *n_entries = (int) places->len;
  *keys = (GdkKeymapKey *) g_array_free(places, places->len == 0);
  *keyvals = (guint *) g_array_free(symbols, symbols->len == 0);
  return *n_entries > 0;
}

//whoever has many pipes open already gets small ones, which don't hold the orders for a long list
static gboolean small_pipes;

int __real_pipe2(int fds[2], int flags);
int __wrap_pipe2(int fds[2], int flags);

int
__wrap_pipe2(int fds[2],
             int flags)
{
  const int result = __real_pipe2(fds, flags);

  if (result == 0 && small_pipes)
    g_assert_cmpint(fcntl(fds[1], F_SETPIPE_SZ, 4096), ==, 4096);
  return result;
}

//the folder with the stand-in for pkexec and the notes the programs leave
static char *folder;

static char *
in_folder(const char *name)
{
  return g_build_filename(folder, name, NULL);
}

//what the programs do in this test. presses is what is pressed on the keyboard, codes joined by +
static void
set_up(const char *helper,
       const char *pkexec,
       const char *presses)
{
  g_autofree char *pid = in_folder("pid");
  g_autofree char *asked = in_folder("asked");

  g_unlink(pid);
  g_unlink(asked);
  g_setenv("WAYTATOR_TEST_HELPER", helper, TRUE);
  g_setenv("WAYTATOR_TEST_PKEXEC", pkexec, TRUE);
  g_setenv("WAYTATOR_TEST_PRESSES", presses, TRUE);
}

typedef struct {
  gboolean done;
  WaytatorShortcutListener *listener;
  GError *error;
} Started;

static void
started_ready(GObject      *source_object,
              GAsyncResult *result,
              gpointer      user_data)
{
  Started *started = user_data;

  (void) source_object;

  started->listener = waytator_shortcut_listener_start_finish(result, &started->error);
  started->done = TRUE;
}

//long enough for a slow machine, and only ever waited out by a test that fails
#define WAIT_SECONDS 20

static void
wait_until(const gboolean *done)
{
  const gint64 end = g_get_monotonic_time() + WAIT_SECONDS * G_TIME_SPAN_SECOND;

  while (!*done) {
    g_assert_cmpint(g_get_monotonic_time(), <, end);
    if (!g_main_context_iteration(NULL, FALSE))
      g_usleep(1000);
  }
}

static WaytatorShortcutListener *
start(const char *const *shortcuts,
      GError           **error)
{
  Started started = { FALSE, NULL, NULL };

  waytator_shortcut_listener_start_async(shortcuts, NULL, started_ready, &started);
  wait_until(&started.done);
  g_assert_true((started.listener == NULL) == (started.error != NULL));
  if (started.error != NULL)
    g_propagate_error(error, started.error);
  return started.listener;
}

//the texts of what was pressed, with a line for each
static char *
describe(const GArray *pressed)
{
  GString *text = g_string_new(NULL);

  for (guint i = 0; i < pressed->len; i++)
    g_string_append_printf(text, "%s%s", i > 0 ? "\n" : "", waytator_recorded_keys_get(pressed, i)->text);
  return g_string_free_and_steal(text);
}

//starts listening, has the keys pressed, and checks what was heard
static void
check_heard(const char *shortcuts,
            const char *presses,
            const char *expected)
{
  g_auto(GStrv) list = g_strsplit(shortcuts, "\n", -1);
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorShortcutListener) listener = NULL;
  g_autoptr(GArray) pressed = NULL;
  g_autofree char *heard = NULL;

  set_up("", "", presses);
  listener = start((const char *const *) list, &error);
  g_assert_no_error(error);
  pressed = waytator_shortcut_listener_stop(listener);
  heard = describe(pressed);
  g_assert_cmpstr(heard, ==, expected);
}

#define SUPER G_STRINGIFY(KEY_LEFTMETA)
#define CTRL G_STRINGIFY(KEY_LEFTCTRL)
#define ALT G_STRINGIFY(KEY_LEFTALT)
#define SHIFT G_STRINGIFY(KEY_LEFTSHIFT)
#define CAPS G_STRINGIFY(KEY_CAPSLOCK)
#define K(name) G_STRINGIFY(KEY_##name)

static void
test_heard(void)
{
  const gint64 before = g_get_monotonic_time();
  const char *const shortcuts[] = { "super + t: Open terminal", "Ctrl+Alt+Escape", NULL };
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorShortcutListener) listener = NULL;
  g_autoptr(GArray) pressed = NULL;
  g_autoptr(GArray) again = NULL;
  g_autofree char *heard = NULL;

  //the last two are nobody's: one modifier too many, and one missing
  set_up("", "", SUPER "+" K(T) " " CTRL "+" ALT "+" K(ESC) " " SUPER "+" K(T) " " SUPER "+" SHIFT "+" K(T) " " K(T));
  listener = start(shortcuts, &error);
  g_assert_no_error(error);
  //nothing was waited for since it began, so this is what stopping itself collects
  pressed = waytator_shortcut_listener_stop(listener);
  heard = describe(pressed);
  g_assert_cmpstr(heard, ==, "Super+T: Open terminal\nCtrl+Alt+Escape\nSuper+T: Open terminal");
  for (guint i = 0; i < pressed->len; i++) {
    g_assert_cmpint(waytator_recorded_keys_get(pressed, i)->time, >=, before);
    g_assert_cmpint(waytator_recorded_keys_get(pressed, i)->time, <=, g_get_monotonic_time());
  }

  again = waytator_shortcut_listener_stop(listener);
  g_assert_nonnull(again);
  g_assert_cmpuint(again->len, ==, 0);
}

//what each is on the keyboard
static void
test_places(void)
{
  //both Supers, and either Ctrl or the Caps Lock that is one here
  check_heard("Super+T", K(RIGHTMETA) "+" K(T), "Super+T");
  check_heard("Ctrl+T", CAPS "+" K(T) " " K(RIGHTCTRL) "+" K(T), "Ctrl+T\nCtrl+T");
  //the right Alt is AltGr here
  check_heard("Alt+T", K(RIGHTALT) "+" K(T) " " ALT "+" K(T), "Alt+T");
  //a character that takes Shift, written as itself or as its key
  check_heard("Ctrl+?", CTRL "+" K(SLASH), "");
  check_heard("Ctrl+?", CTRL "+" SHIFT "+" K(SLASH), "Ctrl+?");
  check_heard("Ctrl+Shift+/", CTRL "+" K(SLASH), "");
  check_heard("Ctrl+Shift+/", CTRL "+" SHIFT "+" K(SLASH), "Ctrl+Shift+/");
  check_heard("Ctrl+Plus", CTRL "+" SHIFT "+" K(EQUAL) " " CTRL "+" K(KPPLUS) " " CTRL "+" K(EQUAL), "Ctrl+Plus\nCtrl+Plus");
  //a digit is its key, though a French one types it with Shift
  check_heard("Super+1", SUPER "+" K(1), "Super+1");
  check_heard("Super+1", SUPER "+" SHIFT "+" K(1), "");
  check_heard("Super+Shift+1", SUPER "+" K(1), "");
  check_heard("Super+Shift+1", SUPER "+" SHIFT "+" K(1), "Super+Shift+1");
  check_heard("Super+W", SUPER "+" K(W), "Super+W");
  //what Shift makes of Tab is Tab
  check_heard("Alt+Tab\nAlt+Shift+Tab", ALT "+" SHIFT "+" K(TAB) " " ALT "+" K(TAB), "Alt+Shift+Tab\nAlt+Tab");
  //on the keypad only with a modifier, since it types digits there
  check_heard("Home", K(HOME) " " K(KP7), "Home");
  check_heard("Super+Home", SUPER "+" K(HOME) " " SUPER "+" K(KP7), "Super+Home\nSuper+Home");
  check_heard("F5\nPrintScreen\nVolumeUp", K(VOLUMEUP) " " K(F5) " " K(SYSRQ), "VolumeUp\nF5\nPrintScreen");
}

//the key of the A is the Q of the other layout. it is what the first layout has it as while both are asked for
static void
test_layouts(void)
{
  check_heard("Super+Q\nSuper+A", SUPER "+" K(A) " " SUPER "+" K(Q), "Super+A\nSuper+Q");
  check_heard("Super+Q", SUPER "+" K(A) " " SUPER "+" K(Q), "Super+Q\nSuper+Q");
}

//a key that types on any of the layouts is no modifier on the others: the helper goes by the key and doesn't know which layout
//is in use, and would tell what is typed with it on that one
static void
test_typing_modifiers(void)
{
  static const char presses[] = K(RIGHTCTRL) "+" K(T) " " K(LEFTALT) "+" K(T) " " K(CAPSLOCK) "+" K(T) " " K(RIGHTMETA) "+" K(T)
                                " " K(LEFTCTRL) "+" K(T) " " K(LEFTMETA) "+" K(T);

  check_heard("Ctrl+T\nAlt+T\nSuper+T", presses, "Ctrl+T\nAlt+T\nCtrl+T\nSuper+T\nCtrl+T\nSuper+T");
  types_with_modifiers = TRUE;
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*Alt+T*doesn't have every key*");
  check_heard("Ctrl+T\nAlt+T\nSuper+T", presses, "Ctrl+T\nSuper+T");
  g_test_assert_expected_messages();
  types_with_modifiers = FALSE;
}

static void
check_unusable(const char *shortcut,
               const char *says)
{
  g_autoptr(GError) error = NULL;

  g_test_message("%s", shortcut);
  g_assert_false(waytator_shortcut_listener_check(shortcut, &error));
  g_assert_error(error, WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE);
  g_assert_nonnull(strstr(error->message, says));
  g_assert_false(g_str_has_suffix(error->message, "."));
}

static void
test_check(void)
{
  static const char *const usable[] = {
    "Super+T", "Super+T: Open terminal", "Ctrl+Space", "Escape", "F5: Reload", "Alt+Shift+Tab", "Shift+Home", "PrintScreen",
    //from the settings of compositors
    "Mod+T", "$mod+question", "Mod4+Shift+slash", "Win+T", "Print", "XF86AudioRaiseVolume",
  };
  g_autofree char *label = g_strnfill(WAYTATOR_RECORDED_KEYS_MAX_TEXT, 'a');
  g_autofree char *longest = g_strdup_printf("Super+T: %s", label + strlen("Super+T: "));
  g_autofree char *too_long = g_strdup_printf("Super+T: %s", label + strlen("Super+T: ") - 1);

  for (guint i = 0; i < G_N_ELEMENTS(usable); i++) {
    g_autoptr(GError) error = NULL;

    waytator_shortcut_listener_check(usable[i], &error);
    g_assert_no_error(error);
  }

  check_unusable("", "Press or type");
  check_unusable("T", "Add Ctrl, Alt or Super. waytator never listens to plain typing");
  check_unusable("Shift+T", "Add Ctrl, Alt or Super");
  check_unusable("Space: Jump", "Add Ctrl, Alt or Super");
  check_unusable("Ctrl+", "Add a key");
  check_unusable("Ctrl+Shift", "Add a key");
  check_unusable("Ctrl+Click", "mouse");
  check_unusable("Super+ScrollUp", "mouse");
  check_unusable("Mod+WheelScrollLeft", "mouse");
  check_unusable("Mod+MouseBack", "mouse");
  check_unusable("Ctrl+K Ctrl+S", "one after the other");
  check_unusable("Super+Q+T", "Only one key");
  check_unusable("AltGr+Q", "Only one key");
  check_unusable("Super+F13", "no F13 key");
  check_unusable("XF86ScreenSaver", "no Screen Saver key");
  //it takes AltGr
  check_unusable("Super+~", "no ~ key");
  check_unusable(too_long, "too long");
  g_assert_true(waytator_shortcut_listener_check(longest, NULL));
}

static void
test_same(void)
{
  g_assert_true(waytator_shortcut_listener_is_same("Ctrl+Shift+P", "shift + control + p: Palette"));
  g_assert_true(waytator_shortcut_listener_is_same("F5", "F5: Reload"));
  g_assert_false(waytator_shortcut_listener_is_same("Ctrl+P", "Ctrl+Shift+P"));
  g_assert_false(waytator_shortcut_listener_is_same("Ctrl+P", "Alt+P"));
  g_assert_false(waytator_shortcut_listener_is_same("Ctrl+P: Print", "Ctrl+Q: Print"));
  g_assert_false(waytator_shortcut_listener_is_same("", ""));
}

//one that can't be used doesn't take the others along, and the others keep their own texts
static void
test_left_out(void)
{
  const char *const none[] = { "T", "Super+F13", NULL };
  g_autoptr(GError) error = NULL;

  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*\"T\"*plain typing*");
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*\"Super+F13\"*no F13 key*");
  check_heard("T\nSuper+F13\nSuper+T", K(T) " " SUPER "+" K(T), "Super+T");
  g_test_assert_expected_messages();

  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*\"T\"*");
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*\"Super+F13\"*");
  g_assert_null(start(none, &error));
  g_test_assert_expected_messages();
  g_assert_error(error, WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE);
}

//more than the helper takes orders for: the ones that fit are heard, the last of them too
static void
test_many(void)
{
  static const char *const modifiers[] = { "Super+", "Ctrl+", "Alt+", "Super+Ctrl+", "Super+Alt+", "Ctrl+Alt+" };
  static const char *const keys[] = { "T", "Q", "A", "1", "Home", "Tab", "F5" };
  g_autoptr(GString) list = g_string_new(NULL);
  guint n = 0;

  //42 that are each on two or three places, over and over
  while (n < 255) {
    g_string_append_printf(list, "%s%s: %u\n", modifiers[n / G_N_ELEMENTS(keys) % G_N_ELEMENTS(modifiers)],
                           keys[n % G_N_ELEMENTS(keys)], n);
    n++;
  }
  g_string_append(list, "VolumeUp\nVolumeUp: One more");
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*One more*too many*");
  check_heard(list->str, SUPER "+" K(T) " " K(VOLUMEUP), "Super+T: 0\nVolumeUp");
  g_test_assert_expected_messages();

  small_pipes = TRUE;
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*One more*too many*");
  check_heard(list->str, SUPER "+" K(T) " " K(VOLUMEUP), "Super+T: 0\nVolumeUp");
  g_test_assert_expected_messages();
  small_pipes = FALSE;
}

static const char *const super_t[] = { "Super+T", NULL };

static gboolean
is_asked(void)
{
  g_autofree char *asked = in_folder("asked");

  return g_file_test(asked, G_FILE_TEST_EXISTS);
}

//the password is only asked for when the keyboards can't be read without, by a pkexec that never asks in a terminal
static void
test_pkexec(void)
{
  g_autofree char *asked = in_folder("asked");
  g_autofree char *how = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorShortcutListener) listener = NULL;
  g_autoptr(WaytatorShortcutListener) direct = NULL;
  g_autoptr(GArray) pressed = NULL;

  set_up("", "allow", "");
  direct = start(super_t, &error);
  g_assert_no_error(error);
  g_assert_false(is_asked());

  set_up("locked", "allow", SUPER "+" K(T));
  listener = start(super_t, &error);
  g_assert_no_error(error);
  g_assert_true(is_asked());
  g_assert_true(g_file_get_contents(asked, &how, NULL, NULL));
  g_assert_cmpstr(how, ==, "--disable-internal-agent " WAYTATOR_SHORTCUT_HELPER "\n");
  pressed = waytator_shortcut_listener_stop(listener);
  g_assert_cmpuint(pressed->len, ==, 1);
}

static void
check_fails(const char *helper,
            const char *pkexec,
            GQuark      domain,
            int         code)
{
  g_autoptr(GError) error = NULL;

  set_up(helper, pkexec, "");
  g_assert_null(start(super_t, &error));
  g_assert_error(error, domain, code);
  g_test_message("%s, %s: %s", helper, pkexec, error->message);
}

static void
test_failures(void)
{
  g_autofree char *path = g_strdup(g_getenv("PATH"));

  check_fails("locked", "dismiss", G_IO_ERROR, G_IO_ERROR_CANCELLED);
  check_fails("locked", "deny", WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_NOT_ALLOWED);
  //as root and still not allowed in: that doesn't go around in circles
  check_fails("locked", "useless", WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_FAILED);
  check_fails("no-keyboard", "allow", WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_KEYBOARD);
  check_fails("broken", "allow", WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_FAILED);

  g_setenv("PATH", "/nonexistent", TRUE);
  check_fails("locked", "allow", WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_PKEXEC);
  g_setenv("PATH", path, TRUE);
}

//the program whose number is in the note goes away, or stays
static GPid
get_pid(void)
{
  g_autofree char *path = in_folder("pid");
  g_autofree char *text = NULL;

  return g_file_get_contents(path, &text, NULL, NULL) ? (GPid) atoi(text) : 0;
}

static void
wait_for_end(GPid pid)
{
  const gint64 end = g_get_monotonic_time() + WAIT_SECONDS * G_TIME_SPAN_SECOND;

  g_assert_cmpint(pid, >, 0);
  while (kill(pid, 0) == 0) {
    g_assert_cmpint(g_get_monotonic_time(), <, end);
    if (!g_main_context_iteration(NULL, FALSE))
      g_usleep(1000);
  }
}

//calling it off while the password is being asked for takes the prompt, which is pkexec, off the screen
static void
test_cancel(void)
{
  Started started = { FALSE, NULL, NULL };
  g_autoptr(GCancellable) cancellable = g_cancellable_new();
  g_autofree char *asked = in_folder("asked");
  GPid pid;

  set_up("locked", "wait", "");
  waytator_shortcut_listener_start_async(super_t, cancellable, started_ready, &started);
  while (!is_asked())
    g_main_context_iteration(NULL, FALSE);
  pid = get_pid();
  g_assert_false(started.done);
  g_assert_cmpint(kill(pid, 0), ==, 0);

  g_cancellable_cancel(cancellable);
  wait_until(&started.done);
  g_assert_null(started.listener);
  g_assert_error(started.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
  g_clear_error(&started.error);
  wait_for_end(pid);

  //too late to have started at all
  started.done = FALSE;
  set_up("", "", "");
  waytator_shortcut_listener_start_async(super_t, cancellable, started_ready, &started);
  wait_until(&started.done);
  g_assert_error(started.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
  g_clear_error(&started.error);
}

//stopping ends the helper, and so does letting go of it without a stop. until then it stays
static void
test_stop(void)
{
  for (int i = 0; i < 2; i++) {
    g_autoptr(GError) error = NULL;
    WaytatorShortcutListener *listener;
    GPid pid;

    set_up("locked", "allow", "");
    listener = start(super_t, &error);
    g_assert_no_error(error);
    pid = get_pid();
    for (int j = 0; j < 50; j++) {
      while (g_main_context_iteration(NULL, FALSE));
      g_usleep(1000);
    }
    g_assert_cmpint(kill(pid, 0), ==, 0);

    if (i == 0) {
      g_autoptr(GArray) pressed = waytator_shortcut_listener_stop(listener);

      g_assert_cmpuint(pressed->len, ==, 0);
      g_assert_false(waytator_shortcut_listener_broke_off(listener));
      wait_for_end(pid);
    }
    waytator_shortcut_listener_free(listener);
    wait_for_end(pid);
  }
}

//presses long after it began, heard while the main loop runs, and then ones that only stopping gets to
static void
test_later(void)
{
  for (int i = 0; i < 2; i++) {
    g_autoptr(GError) error = NULL;
    g_autoptr(WaytatorShortcutListener) listener = NULL;
    g_autoptr(GArray) pressed = NULL;
    gint64 before;

    set_up("waiting", "", SUPER "+" K(T) " " SUPER "+" K(T));
    listener = start(super_t, &error);
    g_assert_no_error(error);
    before = g_get_monotonic_time();
    kill(get_pid(), SIGUSR1);
    //time for the helper to say it, which nothing here can wait for without reading it
    g_usleep(300000);
    while (i == 0 && g_main_context_iteration(NULL, FALSE));
    pressed = waytator_shortcut_listener_stop(listener);
    g_assert_cmpuint(pressed->len, ==, 2);
    g_assert_cmpint(waytator_recorded_keys_get(pressed, 0)->time, >=, before);
  }
}

//the helper going away in the middle leaves what was pressed until then
static void
test_dying(void)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(WaytatorShortcutListener) listener = NULL;
  g_autoptr(GArray) pressed = NULL;
  GPid pid;

  set_up("dying", "", SUPER "+" K(T) " " SUPER "+" K(T));
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*helper stopped*");
  listener = start(super_t, &error);
  g_assert_no_error(error);
  pid = get_pid();
  wait_for_end(pid);
  for (int i = 0; i < 100; i++) {
    while (g_main_context_iteration(NULL, FALSE));
    g_usleep(1000);
  }
  g_test_assert_expected_messages();
  pressed = waytator_shortcut_listener_stop(listener);
  g_assert_cmpuint(pressed->len, ==, 2);
  g_assert_true(waytator_shortcut_listener_broke_off(listener));
}

//nothing but what the helper is meant to say is taken from it
static void
test_garbage(void)
{
  g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*makes no sense*");
  {
    g_autoptr(GError) error = NULL;
    g_autoptr(WaytatorShortcutListener) listener = NULL;
    g_autoptr(GArray) pressed = NULL;
    const gint64 before = g_get_monotonic_time();

    set_up("garbage", "", SUPER "+" K(T));
    listener = start(super_t, &error);
    g_assert_no_error(error);
    pressed = waytator_shortcut_listener_stop(listener);
    g_assert_cmpuint(pressed->len, ==, 1);
    g_assert_cmpint(waytator_recorded_keys_get(pressed, 0)->time, >=, before);
  }
  g_test_assert_expected_messages();
}

static const char pkexec[] =
  "#!/bin/sh\n"
  "echo \"$*\" > \"$WAYTATOR_TEST_FOLDER/asked.new\"\n"
  "echo $$ > \"$WAYTATOR_TEST_PID\"\n"
  "mv \"$WAYTATOR_TEST_FOLDER/asked.new\" \"$WAYTATOR_TEST_FOLDER/asked\"\n"
  "case \"$WAYTATOR_TEST_PKEXEC\" in\n"
  "  allow) WAYTATOR_TEST_ROOT=1 exec \"$2\";;\n"
  "  useless) exec \"$2\";;\n"
  "  dismiss) exit 126;;\n"
  "  wait) exec sleep 60;;\n"
  "  *) exit 127;;\n"
  "esac\n";

int
main(int    argc,
     char **argv)
{
  static const char *const files[] = { "pkexec", "pid", "asked" };
  g_autofree char *program = NULL;
  g_autofree char *pid = NULL;
  g_autofree char *path = NULL;
  int result;

  g_test_init(&argc, &argv, NULL);
  folder = g_dir_make_tmp("waytator-listener-XXXXXX", NULL);
  g_assert_nonnull(folder);
  program = in_folder("pkexec");
  pid = in_folder("pid");
  path = g_strconcat(folder, ":", g_getenv("PATH"), NULL);
  g_assert_true(g_file_set_contents(program, pkexec, -1, NULL));
  g_assert_cmpint(g_chmod(program, 0700), ==, 0);
  g_setenv("PATH", path, TRUE);
  g_setenv("WAYTATOR_TEST_FOLDER", folder, TRUE);
  g_setenv("WAYTATOR_TEST_PID", pid, TRUE);
  //never the real one
  {
    g_autofree char *found = g_find_program_in_path("pkexec");

    g_assert_cmpstr(found, ==, program);
  }

  g_test_add_func("/shortcut-listener/heard", test_heard);
  g_test_add_func("/shortcut-listener/places", test_places);
  g_test_add_func("/shortcut-listener/layouts", test_layouts);
  g_test_add_func("/shortcut-listener/typing-modifiers", test_typing_modifiers);
  g_test_add_func("/shortcut-listener/check", test_check);
  g_test_add_func("/shortcut-listener/same", test_same);
  g_test_add_func("/shortcut-listener/left-out", test_left_out);
  g_test_add_func("/shortcut-listener/many", test_many);
  g_test_add_func("/shortcut-listener/pkexec", test_pkexec);
  g_test_add_func("/shortcut-listener/failures", test_failures);
  g_test_add_func("/shortcut-listener/cancel", test_cancel);
  g_test_add_func("/shortcut-listener/stop", test_stop);
  g_test_add_func("/shortcut-listener/later", test_later);
  g_test_add_func("/shortcut-listener/dying", test_dying);
  g_test_add_func("/shortcut-listener/garbage", test_garbage);
  result = g_test_run();

  for (guint i = 0; i < G_N_ELEMENTS(files); i++) {
    g_autofree char *file = in_folder(files[i]);

    g_unlink(file);
  }
  g_rmdir(folder);
  g_free(folder);
  return result;
}
