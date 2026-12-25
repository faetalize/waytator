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
    "Print", "Screen", "Double", "plus", "esc",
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
test_labels(void)
{
  const struct {
    const char *text;
    const char *label;
  } cases[] = {
    { "ctrl", "Ctrl" }, { "p", "P" },       { "Plus", "+" },        { "Left", "←" },      { "Up", "↑" },
    { "Escape", "Esc" }, { "-", "−" },      { "PageUp", "Page Up" }, { "Space", "Space" }, { "Click", "Click" },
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

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/keys/any-spelling", test_any_spelling);
  g_test_add_func("/keys/no-keys", test_no_keys);
  g_test_add_func("/keys/joined-and-after", test_joined_and_after);
  g_test_add_func("/keys/writing-reads-back", test_writing_reads_back);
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
  return g_test_run();
}
