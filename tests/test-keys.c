//shortcuts as they are typed, written down and pressed. the key tables are what libxkbcommon has for these layouts, in the
//shape gdk_display_map_keycode gives them in
#include <glib.h>
#include <string.h>

#include "waytator-keys.h"

static char *
waytator_test_rewrite(const char *text)
{
  g_autoptr(GArray) keys = waytator_keys_parse(text);

  return waytator_keys_print(keys);
}

static void
test_any_spelling(void)
{
  const struct {
    const char *typed;
    const char *written;
  } cases[] = {
    { "Ctrl+Shift+P", "Ctrl+Shift+P" },
    { "ctrl+shift+p", "Ctrl+Shift+P" },
    { "CONTROL + Shift  +p ", "Ctrl+Shift+P" },
    { "Ctrl+K Ctrl+S", "Ctrl+K Ctrl+S" },
    { "ctrl+k, ctrl+s", "Ctrl+K Ctrl+S" },
    { "esc", "Escape" },
    { "return", "Enter" },
    { "super+enter", "Super+Enter" },
    { "ctrl+pgup", "Ctrl+PageUp" },
    //two words for one key, but not when they are two keys
    { "Shift+Page Down", "Shift+PageDown" },
    { "ctrl+right click", "Ctrl+RightClick" },
    { "page+down", "Page+Down" },
    //what two words make can be the second word of another key
    { "arrow arrow up", "Up" },
    { "←", "Left" },
    { "f5", "F5" },
    { "ctrl+click", "Ctrl+Click" },
    { "é", "É" },
    //the keys that are also how a shortcut is written
    { "+", "Plus" },
    { "Ctrl++", "Ctrl+Plus" },
    { "Ctrl + +", "Ctrl+Plus" },
    { "ctrl+plus", "Ctrl+Plus" },
    { "+ +p", "Plus+P" },
    { "Ctrl+++P", "Ctrl+Plus+P" },
    { "Ctrl++ P", "Ctrl+Plus P" },
    { "ctrl+space", "Ctrl+Space" },
    { "ctrl+-", "Ctrl+-" },
    { "ctrl+minus", "Ctrl+-" },
    { "Ctrl+,", "Ctrl+," },
    //somebody is still typing
    { "Ctrl+", "Ctrl" },
    { "Ctrl+Shift + ", "Ctrl+Shift" },
    { "Ct", "Ct" },
    //a colon is a key by itself, and never the end of another one's name
    { "ctrl+:", "Ctrl+:" },
    { "Ctrl+:, x", "Ctrl+: X" },
    { "x:, b", "X B" },
    { "a:b", "A:b" },
  };

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    g_autofree char *written = waytator_test_rewrite(cases[i].typed);
    g_autofree char *again = waytator_test_rewrite(written);

    g_test_message("%s", cases[i].typed);
    g_assert_cmpstr(written, ==, cases[i].written);
    g_assert_cmpstr(again, ==, written);
  }
}

//the way compositors want them in their settings, for whoever copies a line from there
static void
test_compositor_names(void)
{
  const struct {
    const char *typed;
    const char *written;
  } cases[] = {
    //niri
    { "Mod+T", "Super+T" },
    { "Mod+Shift+Slash", "Super+Shift+/" },
    { "Mod+Page_Down", "Super+PageDown" },
    { "Mod+BracketLeft", "Super+[" },
    { "Mod+Equal", "Super+=" },
    { "Mod+Shift+WheelScrollDown", "Super+Shift+ScrollDown" },
    { "Mod+TouchpadScrollUp", "Super+ScrollUp" },
    { "Mod+MouseMiddle", "Super+MiddleClick" },
    //sway and i3
    { "$mod+Return", "Super+Enter" },
    { "Mod4+Shift+minus", "Super+Shift+-" },
    { "Mod1+Tab", "Alt+Tab" },
    { "Mod4+question", "Super+?" },
    { "Mod4+semicolon", "Super+;" },
    { "Mod4+Prior", "Super+PageUp" },
    { "Mod4+KP_Add", "Super+Plus" },
    { "Mod4+KP_1", "Super+1" },
    { "Mod4+Caps_Lock", "Super+CapsLock" },
    { "Mod4+button4", "Super+ScrollUp" },
    //the number row of a French keyboard
    { "$mod+eacute", "Super+É" },
    { "$mod+quotedbl", "Super+\"" },
    { "$mod+dead_circumflex", "Super+^" },
    { "Mod4+scaron", "Super+Š" },
    //Hyprland
    { "$mainMod+mouse_down", "Super+ScrollDown" },
    { "SUPER+mouse:272", "Super+LeftClick" },
    { "SUPER+grave", "Super+`" },
    //these are what the key is called on some keyboards and desktops, and stay
    { "Win+T", "Win+T" },
    { "Meta+T", "Meta+T" },
    //media keys, with xkb's names in front or not
    { "XF86AudioRaiseVolume", "VolumeUp" },
    { "xf86audiolowervolume", "VolumeDown" },
    { "AudioMute", "Mute" },
    { "XF86AudioMicMute", "MicMute" },
    { "XF86AudioNext", "NextTrack" },
    { "XF86MonBrightnessUp", "BrightnessUp" },
    { "XF86KbdBrightnessDown", "KeyboardBrightnessDown" },
    { "XF86Calculator", "Calculator" },
    { "XF86ScreenSaver", "ScreenSaver" },
    //one that isn't known here is still a key
    { "XF86Assistant", "Assistant" },
    //words that only look like a name
    { "Space Bar", "Space" },
    { "Volume Up", "VolumeUp" },
    { "next track", "NextTrack" },
    { "keyboard brightness up", "KeyboardBrightnessUp" },
    { "_", "_" },
    { "Ctrl+_", "Ctrl+_" },
    { "Function+F5", "Function+F5" },
    { "XF86", "XF86" },
  };

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    g_autofree char *written = waytator_test_rewrite(cases[i].typed);
    g_autofree char *again = waytator_test_rewrite(written);

    g_test_message("%s", cases[i].typed);
    g_assert_cmpstr(written, ==, cases[i].written);
    g_assert_cmpstr(again, ==, written);
  }
}

static void
test_no_keys(void)
{
  const char *const nothing[] = { NULL, "", "   ", "\t\n" };

  for (guint i = 0; i < G_N_ELEMENTS(nothing); i++) {
    g_autoptr(GArray) keys = waytator_keys_parse(nothing[i]);

    g_assert_nonnull(keys);
    g_assert_cmpuint(keys->len, ==, 0);
    g_assert_null(waytator_keys_print(keys));
  }

  g_assert_null(waytator_keys_print(NULL));
}

static void
test_joined_and_after(void)
{
  g_autoptr(GArray) keys = waytator_keys_parse("Ctrl+K S");

  g_assert_cmpuint(keys->len, ==, 3);
  g_assert_false(g_array_index(keys, WaytatorKey, 0).joined);
  g_assert_true(g_array_index(keys, WaytatorKey, 1).joined);
  g_assert_false(g_array_index(keys, WaytatorKey, 2).joined);
}

//whatever is typed, what is written down reads back as the same keys
static void
test_writing_reads_back(void)
{
  static const char *const parts[] = {
    "+", " ", ",", "a", "K", "ctrl", "Page", "up", "Left", "Arrow", "Click", "Scroll", "Lock", "Caps", "é", "ß", "Ж", "-", "←", "\xff",
    "Print", "Screen", "Double", "plus", "esc", "bar", "Space", "_", "less", "XF86", "Audio", "Next", "Track", "Mute", "KP_", "colon",
  };

  for (int run = 0; run < 20000; run++) {
    g_autoptr(GString) typed = g_string_new(NULL);
    g_autofree char *written = NULL;
    g_autofree char *again = NULL;
    const int n = g_test_rand_int_range(1, 9);

    for (int i = 0; i < n; i++)
      g_string_append(typed, parts[g_test_rand_int_range(0, G_N_ELEMENTS(parts))]);

    written = waytator_test_rewrite(typed->str);
    again = waytator_test_rewrite(written);
    if (g_strcmp0(written, again) != 0)
      g_test_message("typed %s", typed->str);
    g_assert_cmpstr(again, ==, written);
  }
}

static void
test_what_it_does(void)
{
  const struct {
    const char *typed;
    const char *shortcut;
    const char *label;
    const char *written;
  } cases[] = {
    { "Super+T: Open terminal", "Super+T", "Open terminal", "Super+T: Open terminal" },
    { "super + t:   open  terminal ", "Super+T", "open terminal", "Super+T: open terminal" },
    { "Ctrl+K Ctrl+S: Save all", "Ctrl+K Ctrl+S", "Save all", "Ctrl+K Ctrl+S: Save all" },
    { "ctrl+k, ctrl+s: Save all", "Ctrl+K Ctrl+S", "Save all", "Ctrl+K Ctrl+S: Save all" },
    { "Shift+Page Up: Top", "Shift+PageUp", "Top", "Shift+PageUp: Top" },
    { "Super+T", "Super+T", NULL, "Super+T" },
    //the colon as a key
    { "Ctrl+:", "Ctrl+:", NULL, "Ctrl+:" },
    { "Ctrl+: Zoom", "Ctrl+: Zoom", NULL, "Ctrl+: Zoom" },
    { "Ctrl+:: Zoom", "Ctrl+:", "Zoom", "Ctrl+:: Zoom" },
    { ":", ":", NULL, ":" },
    { ":: Command", ":", "Command", ":: Command" },
    { "Escape :", "Escape :", NULL, "Escape :" },
    { "Ctrl+W :: Command", "Ctrl+W :", "Command", "Ctrl+W :: Command" },
    //other keys a shortcut is written with
    { "Ctrl++: Zoom in", "Ctrl+Plus", "Zoom in", "Ctrl+Plus: Zoom in" },
    { "+: More", "Plus", "More", "Plus: More" },
    { "Ctrl+,: Preferences", "Ctrl+,", "Preferences", "Ctrl+,: Preferences" },
    //everything after the first one is the label's
    { "Super+T: Open: a + b, c", "Super+T", "Open: a + b, c", "Super+T: Open: a + b, c" },
    { "Super+T: : x", "Super+T", ": x", "Super+T: : x" },
    { "a:b: c", "A:b", "c", "A:b: c" },
    { "x:, b", "X B", NULL, "X B" },
    { "Super+T: 日本語 é", "Super+T", "日本語 é", "Super+T: 日本語 é" },
    //one line, whatever is in it
    { "Super+T:\nOpen\r\n\tterminal\x01", "Super+T", "Open terminal", "Super+T: Open terminal" },
    //somebody is still typing
    { "Super+T:", "Super+T", NULL, "Super+T" },
    { "Super+T:  ", "Super+T", NULL, "Super+T" },
    { "Super+: Open", "Super+: Open", NULL, "Super+: Open" },
    //no keys, no label
    { "", NULL, NULL, NULL },
    { NULL, NULL, NULL, NULL },
  };

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    g_autofree char *label = NULL;
    g_autoptr(GArray) keys = waytator_keys_parse_with_label(cases[i].typed, &label);
    g_autofree char *shortcut = waytator_keys_print(keys);
    g_autofree char *written = waytator_keys_print_with_label(keys, label);

    g_test_message("%s", cases[i].typed);
    g_assert_cmpstr(shortcut, ==, cases[i].shortcut);
    g_assert_cmpstr(label, ==, cases[i].label);
    g_assert_cmpstr(written, ==, cases[i].written);
  }

  //a label from somewhere else is tidied too, and one with nothing to see in it is none
  {
    g_autoptr(GArray) keys = waytator_keys_parse("Super+T");
    g_autoptr(GArray) none = waytator_keys_parse("");
    g_autofree char *tidied = waytator_keys_print_with_label(keys, " Open\nterminal\t");
    g_autofree char *blank = waytator_keys_print_with_label(keys, " \n");

    g_assert_cmpstr(tidied, ==, "Super+T: Open terminal");
    g_assert_cmpstr(blank, ==, "Super+T");
    g_assert_null(waytator_keys_print_with_label(none, "Open terminal"));
  }
}

//whatever is typed, a shortcut with a label is written so that it reads back as both. and one without is the same shortcut
//whether or not a label is looked for
static void
test_what_it_does_reads_back(void)
{
  static const char *const parts[] = {
    ":", ":", ": ", "+", " ", ",", "a", "ctrl", "Page", "up", "Click", "é", "Ж", "\xff", "plus", "esc", "\n", "\xe2\x80\xa8", "Open",
  };

  for (int run = 0; run < 50000; run++) {
    g_autoptr(GString) typed = g_string_new(NULL);
    g_autoptr(GArray) keys = NULL;
    g_autoptr(GArray) keys_again = NULL;
    g_autofree char *label = NULL;
    g_autofree char *label_again = NULL;
    g_autofree char *written = NULL;
    g_autofree char *again = NULL;
    g_autofree char *plain = NULL;
    g_autofree char *plain_label = NULL;
    g_autoptr(GArray) plain_keys = NULL;
    g_autofree char *plain_again = NULL;
    const int n = g_test_rand_int_range(1, 9);

    for (int i = 0; i < n; i++)
      g_string_append(typed, parts[g_test_rand_int_range(0, G_N_ELEMENTS(parts))]);

    keys = waytator_keys_parse_with_label(typed->str, &label);
    written = waytator_keys_print_with_label(keys, label);
    keys_again = waytator_keys_parse_with_label(written, &label_again);
    again = waytator_keys_print_with_label(keys_again, label_again);
    plain = waytator_test_rewrite(typed->str);
    plain_keys = waytator_keys_parse_with_label(plain, &plain_label);
    plain_again = waytator_keys_print(plain_keys);

    if (g_strcmp0(written, again) != 0 || g_strcmp0(plain, plain_again) != 0)
      g_test_message("typed %s", typed->str);
    g_assert_cmpstr(again, ==, written);
    g_assert_cmpuint(keys_again->len, ==, keys->len);
    if (keys->len > 0)
      g_assert_cmpstr(label_again, ==, label);
    g_assert_cmpstr(plain_again, ==, plain);
    g_assert_null(plain_label);
  }
}

static void
test_labels(void)
{
  const struct {
    const char *text;
    const char *label;
  } cases[] = {
    { "ctrl", "Ctrl" }, { "p", "P" },       { "Plus", "+" },        { "Left", "←" },      { "Up", "↑" },
    { "Escape", "Esc" }, { "-", "−" },      { "PageUp", "Page Up" }, { "Space", "Space" }, { "Click", "Click" },
    //nobody knows the names xkb has for these
    { "XF86AudioRaiseVolume", "Volume Up" },
    { "XF86AudioLowerVolume", "Volume Down" },
    { "XF86AudioMute", "Mute" },
    { "XF86AudioMicMute", "Mic Mute" },
    { "XF86AudioPlay", "Play" },
    { "XF86AudioNext", "Next Track" },
    { "XF86AudioPrev", "Previous Track" },
    { "XF86MonBrightnessDown", "Brightness Down" },
    { "XF86KbdBrightnessUp", "Keyboard Brightness Up" },
    { "XF86ScreenSaver", "Screen Saver" },
    { "xf86touchpadtoggle", "Touchpad Toggle" },
    { "XF86WWW", "WWW" },
    { "XF86Launch1", "Launch1" },
    //nor is this one of them
    { "GitHub", "GitHub" },
  };

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    g_autoptr(GArray) keys = waytator_keys_parse(cases[i].text);

    g_assert_cmpuint(keys->len, ==, 1);
    g_assert_cmpstr(waytator_key_get_label(&g_array_index(keys, WaytatorKey, 0)), ==, cases[i].label);
  }
}

#define MAX_LEVELS 5

//one key on up to two layouts, the levels in order and 0 where they end
typedef struct {
  guint levels[2][MAX_LEVELS];
} WaytatorTestKey;

static char *
waytator_test_press(const WaytatorTestKey *key,
                    int                    layout,
                    guint                  keyval,
                    GdkModifierType        state)
{
  GdkKeymapKey keys[2 * MAX_LEVELS];
  guint keyvals[2 * MAX_LEVELS];
  int n = 0;

  for (int group = 0; group < 2; group++) {
    for (int level = 0; level < MAX_LEVELS && key->levels[group][level] != 0; level++) {
      keys[n] = (GdkKeymapKey) { 24, group, level };
      keyvals[n++] = key->levels[group][level];
    }
  }

  return waytator_keys_from_press(keyval, state, layout, keys, keyvals, n);
}

#define assert_press(key, layout, keyval, state, expected)                          \
  G_STMT_START {                                                                    \
    g_autofree char *pressed = waytator_test_press((key), (layout), (keyval), (state)); \
    g_assert_cmpstr(pressed, ==, (expected));                                       \
  } G_STMT_END

#define CTRL GDK_CONTROL_MASK
#define SHIFT GDK_SHIFT_MASK
#define ALT GDK_ALT_MASK
#define SUPER GDK_SUPER_MASK

static void
test_press_us(void)
{
  const WaytatorTestKey p = { { { GDK_KEY_p, GDK_KEY_P } } };
  const WaytatorTestKey one = { { { GDK_KEY_1, GDK_KEY_exclam } } };
  const WaytatorTestKey equal = { { { GDK_KEY_equal, GDK_KEY_plus } } };
  const WaytatorTestKey minus = { { { GDK_KEY_minus, GDK_KEY_underscore } } };
  const WaytatorTestKey space = { { { GDK_KEY_space } } };
  const WaytatorTestKey enter = { { { GDK_KEY_Return } } };

  assert_press(&p, 0, GDK_KEY_p, 0, "P");
  assert_press(&p, 0, GDK_KEY_P, CTRL | SHIFT, "Ctrl+Shift+P");
  //with Caps Lock on
  assert_press(&p, 0, GDK_KEY_P, CTRL, "Ctrl+P");
  assert_press(&one, 0, GDK_KEY_exclam, SHIFT, "Shift+1");
  //Shift and the key without it, not Ctrl+Shift+Plus
  assert_press(&equal, 0, GDK_KEY_plus, CTRL | SHIFT, "Ctrl+Shift+=");
  assert_press(&minus, 0, GDK_KEY_minus, CTRL, "Ctrl+-");
  assert_press(&space, 0, GDK_KEY_space, CTRL | ALT, "Ctrl+Alt+Space");
  assert_press(&enter, 0, GDK_KEY_Return, SUPER, "Super+Enter");
  assert_press(&p, 0, GDK_KEY_P, SUPER | CTRL | ALT | SHIFT, "Super+Ctrl+Alt+Shift+P");
}

static void
test_press_named(void)
{
  const WaytatorTestKey tab = { { { GDK_KEY_Tab, GDK_KEY_ISO_Left_Tab } } };
  const WaytatorTestKey print = { { { GDK_KEY_Print, GDK_KEY_Sys_Req } } };
  const WaytatorTestKey pause = { { { GDK_KEY_Pause, GDK_KEY_Break } } };
  const WaytatorTestKey f5 = { { { GDK_KEY_F5, GDK_KEY_F5, GDK_KEY_F5, GDK_KEY_F5, GDK_KEY_Switch_VT_5 } } };
  const WaytatorTestKey left = { { { GDK_KEY_Left } } };
  const WaytatorTestKey calculator = { { { GDK_KEY_Calculator } } };

  assert_press(&tab, 0, GDK_KEY_ISO_Left_Tab, CTRL | SHIFT, "Ctrl+Shift+Tab");
  assert_press(&print, 0, GDK_KEY_Sys_Req, ALT, "Alt+PrintScreen");
  assert_press(&pause, 0, GDK_KEY_Break, CTRL, "Ctrl+Pause");
  assert_press(&f5, 0, GDK_KEY_F5, 0, "F5");
  assert_press(&f5, 0, GDK_KEY_Switch_VT_5, CTRL | ALT, "Ctrl+Alt+F5");
  assert_press(&left, 0, GDK_KEY_Left, ALT, "Alt+Left");
  assert_press(&calculator, 0, GDK_KEY_Calculator, 0, "Calculator");
}

static void
test_press_keypad(void)
{
  const WaytatorTestKey seven = { { { GDK_KEY_KP_Home, GDK_KEY_KP_7 } } };
  const WaytatorTestKey five = { { { GDK_KEY_KP_Begin, GDK_KEY_KP_5 } } };
  const WaytatorTestKey add = { { { GDK_KEY_KP_Add, GDK_KEY_KP_Add } } };
  const WaytatorTestKey subtract = { { { GDK_KEY_KP_Subtract } } };
  const WaytatorTestKey enter = { { { GDK_KEY_KP_Enter } } };
  const WaytatorTestKey decimal = { { { GDK_KEY_KP_Delete, GDK_KEY_KP_Decimal } } };

  //with Num Lock and without it
  assert_press(&seven, 0, GDK_KEY_KP_7, CTRL, "Ctrl+7");
  assert_press(&seven, 0, GDK_KEY_KP_Home, CTRL, "Ctrl+Home");
  assert_press(&five, 0, GDK_KEY_KP_Begin, 0, "5");
  assert_press(&add, 0, GDK_KEY_KP_Add, CTRL, "Ctrl+Plus");
  assert_press(&subtract, 0, GDK_KEY_KP_Subtract, CTRL, "Ctrl+-");
  assert_press(&enter, 0, GDK_KEY_KP_Enter, CTRL, "Ctrl+Enter");
  assert_press(&decimal, 0, GDK_KEY_KP_Decimal, 0, ".");
}

static void
test_press_german(void)
{
  const WaytatorTestKey seven = { { { GDK_KEY_7, GDK_KEY_slash, GDK_KEY_braceleft, GDK_KEY_seveneighths },
                                    { GDK_KEY_7, GDK_KEY_ampersand } } };
  const WaytatorTestKey sharp_s = { { { GDK_KEY_ssharp, GDK_KEY_question, GDK_KEY_backslash, GDK_KEY_questiondown },
                                      { GDK_KEY_minus, GDK_KEY_underscore } } };
  const WaytatorTestKey plus = { { { GDK_KEY_plus, GDK_KEY_asterisk, GDK_KEY_asciitilde, GDK_KEY_macron },
                                   { GDK_KEY_bracketright, GDK_KEY_braceright } } };
  const WaytatorTestKey o = { { { GDK_KEY_odiaeresis, GDK_KEY_Odiaeresis, GDK_KEY_dead_doubleacute },
                                { GDK_KEY_semicolon, GDK_KEY_colon } } };
  const WaytatorTestKey circumflex = { { { GDK_KEY_dead_circumflex, GDK_KEY_degree },
                                         { GDK_KEY_grave, GDK_KEY_asciitilde } } };
  const WaytatorTestKey acute = { { { GDK_KEY_dead_acute, GDK_KEY_dead_grave, GDK_KEY_dead_cedilla },
                                    { GDK_KEY_equal, GDK_KEY_plus } } };
  const WaytatorTestKey q = { { { GDK_KEY_q, GDK_KEY_Q, GDK_KEY_at, GDK_KEY_Greek_OMEGA }, { GDK_KEY_q, GDK_KEY_Q } } };

  assert_press(&seven, 0, GDK_KEY_slash, CTRL | SHIFT, "Ctrl+Shift+7");
  assert_press(&sharp_s, 0, GDK_KEY_question, CTRL | SHIFT, "Ctrl+Shift+ß");
  assert_press(&plus, 0, GDK_KEY_plus, CTRL, "Ctrl+Plus");
  assert_press(&plus, 0, GDK_KEY_asterisk, CTRL | SHIFT, "Ctrl+Shift+Plus");
  //has Latin letters of its own, so the layout after it doesn't count
  assert_press(&o, 0, GDK_KEY_odiaeresis, CTRL, "Ctrl+Ö");
  assert_press(&o, 1, GDK_KEY_semicolon, CTRL, "Ctrl+;");
  //dead keys
  assert_press(&circumflex, 0, GDK_KEY_dead_circumflex, CTRL, "Ctrl+^");
  assert_press(&acute, 0, GDK_KEY_dead_grave, CTRL | SHIFT, "Ctrl+Shift+´");
  //AltGr isn't in the state, and what it types isn't on the key without it
  assert_press(&q, 0, GDK_KEY_at, CTRL, "Ctrl+@");
  assert_press(&seven, 0, GDK_KEY_braceleft, 0, "{");
  assert_press(&q, 0, GDK_KEY_Greek_OMEGA, SHIFT, "Ω");
}

static void
test_press_french(void)
{
  const WaytatorTestKey one = { { { GDK_KEY_ampersand, GDK_KEY_1, GDK_KEY_onesuperior, GDK_KEY_exclamdown },
                                  { GDK_KEY_1, GDK_KEY_exclam } } };
  const WaytatorTestKey two = { { { GDK_KEY_eacute, GDK_KEY_2, GDK_KEY_asciitilde, GDK_KEY_oneeighth },
                                  { GDK_KEY_2, GDK_KEY_at } } };
  const WaytatorTestKey comma = { { { GDK_KEY_comma, GDK_KEY_question, GDK_KEY_dead_acute },
                                    { GDK_KEY_m, GDK_KEY_M } } };
  const WaytatorTestKey a = { { { GDK_KEY_a, GDK_KEY_A, GDK_KEY_ae, GDK_KEY_AE }, { GDK_KEY_q, GDK_KEY_Q } } };

  assert_press(&one, 0, GDK_KEY_ampersand, CTRL, "Ctrl+1");
  assert_press(&one, 0, GDK_KEY_1, CTRL | SHIFT, "Ctrl+Shift+1");
  assert_press(&two, 0, GDK_KEY_eacute, ALT, "Alt+2");
  //where a US keyboard has the M
  assert_press(&comma, 0, GDK_KEY_comma, CTRL, "Ctrl+,");
  assert_press(&a, 0, GDK_KEY_a, CTRL, "Ctrl+A");
}

static void
test_press_russian(void)
{
  const WaytatorTestKey q = { { { GDK_KEY_q, GDK_KEY_Q }, { GDK_KEY_Cyrillic_shorti, GDK_KEY_Cyrillic_SHORTI } } };
  const WaytatorTestKey zhe = { { { GDK_KEY_semicolon, GDK_KEY_colon },
                                  { GDK_KEY_Cyrillic_zhe, GDK_KEY_Cyrillic_ZHE } } };
  const WaytatorTestKey two = { { { GDK_KEY_2, GDK_KEY_at }, { GDK_KEY_2, GDK_KEY_quotedbl } } };
  const WaytatorTestKey alone = { { { GDK_KEY_Cyrillic_shorti, GDK_KEY_Cyrillic_SHORTI } } };

  assert_press(&q, 1, GDK_KEY_Cyrillic_shorti, CTRL, "Ctrl+Q");
  assert_press(&q, 1, GDK_KEY_Cyrillic_SHORTI, CTRL | SHIFT, "Ctrl+Shift+Q");
  assert_press(&zhe, 1, GDK_KEY_Cyrillic_zhe, CTRL, "Ctrl+;");
  assert_press(&two, 1, GDK_KEY_quotedbl, CTRL | SHIFT, "Ctrl+Shift+2");
  //no Latin letter anywhere, so the key's own
  assert_press(&alone, 0, GDK_KEY_Cyrillic_shorti, CTRL, "Ctrl+Й");
}

static void
test_press_greek(void)
{
  const WaytatorTestKey q = { { { GDK_KEY_semicolon, GDK_KEY_colon, GDK_KEY_periodcentered },
                                { GDK_KEY_q, GDK_KEY_Q } } };
  const WaytatorTestKey w = { { { GDK_KEY_Greek_finalsmallsigma, GDK_KEY_Greek_SIGMA }, { GDK_KEY_w, GDK_KEY_W } } };
  const WaytatorTestKey one = { { { GDK_KEY_1, GDK_KEY_exclam, GDK_KEY_enfilledcircbullet },
                                  { GDK_KEY_1, GDK_KEY_exclam } } };

  assert_press(&q, 0, GDK_KEY_semicolon, CTRL, "Ctrl+Q");
  assert_press(&w, 0, GDK_KEY_Greek_finalsmallsigma, CTRL, "Ctrl+W");
  assert_press(&one, 0, GDK_KEY_exclam, SHIFT, "Shift+1");
}

static void
test_press_other_layouts(void)
{
  //a Turkish keyboard has both, and they are different letters
  const WaytatorTestKey dotless = { { { GDK_KEY_idotless, GDK_KEY_I, GDK_KEY_icircumflex } } };
  const WaytatorTestKey dotted = { { { GDK_KEY_i, GDK_KEY_Iabovedot, GDK_KEY_apostrophe } } };
  //a Hebrew one types capitals with Shift
  const WaytatorTestKey shin = { { { GDK_KEY_hebrew_shin, GDK_KEY_A }, { GDK_KEY_a, GDK_KEY_A } } };
  const WaytatorTestKey slash = { { { GDK_KEY_slash, GDK_KEY_Q }, { GDK_KEY_q, GDK_KEY_Q } } };

  assert_press(&dotless, 0, GDK_KEY_idotless, CTRL, "Ctrl+I");
  assert_press(&dotted, 0, GDK_KEY_i, CTRL, "Ctrl+İ");
  assert_press(&shin, 0, GDK_KEY_hebrew_shin, CTRL, "Ctrl+A");
  assert_press(&slash, 0, GDK_KEY_slash, CTRL, "Ctrl+Q");
}

//a layout past the ones a key has counts on from the first again
static void
test_press_past_the_layouts(void)
{
  const WaytatorTestKey same = { { { GDK_KEY_p, GDK_KEY_P } } };
  const WaytatorTestKey german = { { { GDK_KEY_y, GDK_KEY_Y }, { GDK_KEY_slash, GDK_KEY_1 } } };

  assert_press(&same, 1, GDK_KEY_P, CTRL | SHIFT, "Ctrl+Shift+P");
  assert_press(&german, 1, GDK_KEY_slash, CTRL, "Ctrl+1");
  assert_press(&german, 3, GDK_KEY_slash, CTRL, "Ctrl+1");
  assert_press(&german, 2, GDK_KEY_y, CTRL, "Ctrl+Y");
}

static void
test_press_modifiers_alone(void)
{
  const guint modifiers[] = {
    GDK_KEY_Super_L, GDK_KEY_Super_R, GDK_KEY_Shift_L, GDK_KEY_Control_R, GDK_KEY_Alt_L, GDK_KEY_Meta_L,
    GDK_KEY_ISO_Level3_Shift, GDK_KEY_ISO_Next_Group,
  };

  for (guint i = 0; i < G_N_ELEMENTS(modifiers); i++) {
    const WaytatorTestKey key = { { { modifiers[i] } } };

    assert_press(&key, 0, modifiers[i], 0, NULL);
    assert_press(&key, 0, modifiers[i], CTRL | SHIFT, NULL);
  }
}

static void
test_press_modifiers_on_one_key(void)
{
  const WaytatorTestKey p = { { { GDK_KEY_p, GDK_KEY_P } } };

  assert_press(&p, 0, GDK_KEY_p, SUPER | GDK_HYPER_MASK, "Super+P");
  assert_press(&p, 0, GDK_KEY_p, ALT | GDK_META_MASK, "Alt+P");
  assert_press(&p, 0, GDK_KEY_p, GDK_META_MASK, "Meta+P");
  //buttons and locks are in the state too
  assert_press(&p, 0, GDK_KEY_p, CTRL | GDK_LOCK_MASK | GDK_BUTTON1_MASK, "Ctrl+P");
}

//a keycode the display knows nothing about still has the event's own key
static void
test_press_without_table(void)
{
  g_autofree char *letter = waytator_keys_from_press(GDK_KEY_p, CTRL, 0, NULL, NULL, 0);
  g_autofree char *enter = waytator_keys_from_press(GDK_KEY_Return, 0, 3, NULL, NULL, 0);

  g_assert_cmpstr(letter, ==, "Ctrl+P");
  g_assert_cmpstr(enter, ==, "Enter");
  g_assert_null(waytator_keys_from_press(GDK_KEY_VoidSymbol, CTRL, 0, NULL, NULL, 0));
}

//what a press gives is written the way everything else reads it
static void
test_press_reads_back(void)
{
  for (guint keyval = 0x20; keyval < 0x10000; keyval++) {
    const WaytatorTestKey key = { { { keyval } } };
    g_autofree char *pressed = waytator_test_press(&key, 0, keyval, CTRL | SHIFT);
    g_autofree char *again = NULL;

    if (pressed == NULL)
      continue;

    again = waytator_test_rewrite(pressed);
    if (strcmp(pressed, again) != 0)
      g_test_message("0x%x", keyval);
    g_assert_cmpstr(again, ==, pressed);
  }
}

static gboolean
waytator_test_has_keyval(const char *text,
                         guint       keyval)
{
  g_autoptr(GArray) keys = waytator_keys_parse(text);
  g_autoptr(GArray) keyvals = NULL;

  g_assert_cmpuint(keys->len, ==, 1);
  keyvals = waytator_key_get_keyvals(&g_array_index(keys, WaytatorKey, 0));
  for (guint i = 0; i < keyvals->len; i++) {
    if (g_array_index(keyvals, guint, i) == keyval)
      return TRUE;
  }

  return FALSE;
}

static void
test_modifiers(void)
{
  g_autoptr(GArray) keys = waytator_keys_parse("control+SHIFT+alt+Super+AltGr+Caps Lock+C+Mod+Win+Logo+Meta");
  //the last ones are Super on the keys of some keyboards, and in the settings of some desktops
  const GdkModifierType modifiers[] = { CTRL, SHIFT, ALT, SUPER, 0, 0, 0, SUPER, SUPER, SUPER, SUPER };

  g_assert_cmpuint(keys->len, ==, G_N_ELEMENTS(modifiers));
  for (guint i = 0; i < keys->len; i++)
    g_assert_cmpuint(waytator_key_get_modifier(&g_array_index(keys, WaytatorKey, i)), ==, modifiers[i]);
}

static void
test_keyvals(void)
{
  const struct {
    const char *text;
    guint keyvals[3];
  } cases[] = {
    { "Ctrl", { GDK_KEY_Control_L, GDK_KEY_Control_R } },
    { "Super", { GDK_KEY_Super_L, GDK_KEY_Super_R } },
    { "p", { GDK_KEY_p } },
    { "É", { GDK_KEY_eacute } },
    { "Ж", { GDK_KEY_Cyrillic_zhe } },
    { "7", { GDK_KEY_7, GDK_KEY_KP_7 } },
    { "5", { GDK_KEY_5, GDK_KEY_KP_5, GDK_KEY_KP_Begin } },
    { "Plus", { GDK_KEY_plus, GDK_KEY_KP_Add } },
    { "-", { GDK_KEY_minus, GDK_KEY_KP_Subtract } },
    { "^", { GDK_KEY_asciicircum, GDK_KEY_dead_circumflex } },
    { ":", { GDK_KEY_colon } },
    { "Enter", { GDK_KEY_Return, GDK_KEY_KP_Enter } },
    { "Space", { GDK_KEY_space } },
    { "PageUp", { GDK_KEY_Page_Up, GDK_KEY_KP_Page_Up } },
    { "F5", { GDK_KEY_F5 } },
    { "Menu", { GDK_KEY_Menu } },
    { "VolumeUp", { GDK_KEY_AudioRaiseVolume } },
    { "Calculator", { GDK_KEY_Calculator } },
    //the names xkb and the settings of compositors have for them
    { "Print", { GDK_KEY_Print } },
    { "XF86AudioRaiseVolume", { GDK_KEY_AudioRaiseVolume } },
    { "xf86audiomicmute", { GDK_KEY_AudioMicMute } },
    { "Page_Down", { GDK_KEY_Page_Down } },
    { "Switch_VT_1", { GDK_KEY_Switch_VT_1 } },
    { "bracketleft", { GDK_KEY_bracketleft } },
    //X has this for the key below Page Up
    { "Next", { GDK_KEY_Page_Down } },
    //the letters a Turkish keyboard has next to each other
    { "I", { GDK_KEY_i, GDK_KEY_idotless } },
    { "İ", { GDK_KEY_i } },
  };
  const char *const nowhere[] = { "Click", "LeftClick", "AltGr", "Win", "Ctr" };

  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    for (guint j = 0; j < 3 && cases[i].keyvals[j] != 0; j++) {
      g_test_message("%s, 0x%x", cases[i].text, cases[i].keyvals[j]);
      g_assert_true(waytator_test_has_keyval(cases[i].text, cases[i].keyvals[j]));
    }
  }
  g_assert_false(waytator_test_has_keyval("p", GDK_KEY_P));
  g_assert_false(waytator_test_has_keyval("i", GDK_KEY_j));

  for (guint i = 0; i < G_N_ELEMENTS(nowhere); i++) {
    g_autoptr(GArray) keys = waytator_keys_parse(nowhere[i]);
    g_autoptr(GArray) keyvals = waytator_key_get_keyvals(&g_array_index(keys, WaytatorKey, 0));

    g_test_message("%s", nowhere[i]);
    g_assert_cmpuint(keyvals->len, ==, 0);
  }
}

//what a press writes down is looked up as the key that was pressed, or one couldn't record a shortcut and have it found
//again
static void
test_keyvals_find_the_press(void)
{
  const struct {
    guint first;
    guint last;
  } ranges[] = {
    { 0x20, 0x6ff }, { GDK_KEY_3270_Duplicate, GDK_KEY_Delete }, { 0x1008fe00, 0x1008ffff }, { 0x10081000, 0x100812ff },
  };
  guint n_found = 0;

  for (guint i = 0; i < G_N_ELEMENTS(ranges); i++) {
    for (guint keyval = ranges[i].first; keyval <= ranges[i].last; keyval++) {
      const WaytatorTestKey key = { { { keyval } } };
      g_autofree char *pressed = NULL;

      //no keyboard has one gdk only has a number for, and without Shift one types the small letter. two that type the same are
      //looked up as the more common one, and these two only come with AltGr
      if (g_str_has_prefix(gdk_keyval_name(keyval), "0x")
          || g_unichar_isupper(gdk_keyval_to_unicode(keyval))
          || keyval == GDK_KEY_hyphen
          || keyval == GDK_KEY_mu)
        continue;
      if (gdk_keyval_to_unicode(keyval) != 0
          && gdk_unicode_to_keyval(gdk_keyval_to_unicode(keyval)) != keyval
          && !(keyval >= GDK_KEY_KP_Space && keyval <= GDK_KEY_KP_Equal))
        continue;
      pressed = waytator_test_press(&key, 0, keyval, 0);
      if (pressed == NULL)
        continue;

      if (!waytator_test_has_keyval(pressed, keyval)) {
        g_test_message("0x%x %s, written %s", keyval, gdk_keyval_name(keyval), pressed);
        g_test_fail();
      }
      n_found++;
    }
  }
  g_test_message("%u keys", n_found);
  g_assert_cmpuint(n_found, >, 500);
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/keys/any-spelling", test_any_spelling);
  g_test_add_func("/keys/compositor-names", test_compositor_names);
  g_test_add_func("/keys/no-keys", test_no_keys);
  g_test_add_func("/keys/joined-and-after", test_joined_and_after);
  g_test_add_func("/keys/writing-reads-back", test_writing_reads_back);
  g_test_add_func("/keys/what-it-does", test_what_it_does);
  g_test_add_func("/keys/what-it-does-reads-back", test_what_it_does_reads_back);
  g_test_add_func("/keys/labels", test_labels);
  g_test_add_func("/keys/press-us", test_press_us);
  g_test_add_func("/keys/press-named", test_press_named);
  g_test_add_func("/keys/press-keypad", test_press_keypad);
  g_test_add_func("/keys/press-german", test_press_german);
  g_test_add_func("/keys/press-french", test_press_french);
  g_test_add_func("/keys/press-russian", test_press_russian);
  g_test_add_func("/keys/press-greek", test_press_greek);
  g_test_add_func("/keys/press-other-layouts", test_press_other_layouts);
  g_test_add_func("/keys/press-past-the-layouts", test_press_past_the_layouts);
  g_test_add_func("/keys/press-modifiers-alone", test_press_modifiers_alone);
  g_test_add_func("/keys/press-modifiers-on-one-key", test_press_modifiers_on_one_key);
  g_test_add_func("/keys/press-without-table", test_press_without_table);
  g_test_add_func("/keys/press-reads-back", test_press_reads_back);
  g_test_add_func("/keys/modifiers", test_modifiers);
  g_test_add_func("/keys/keyvals", test_keyvals);
  g_test_add_func("/keys/keyvals-find-the-press", test_keyvals_find_the_press);
  return g_test_run();
}
