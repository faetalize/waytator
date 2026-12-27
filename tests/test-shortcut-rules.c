//which shortcuts can be listened for and which one a key press is, with made up keyboards. most of it is about what must never
//be reported: this decides what a program running as root gives away about what somebody types
#include <glib.h>
#include <string.h>

#include "waytator-shortcut-rules.h"

#define N_MODIFIER_KEYS WAYTATOR_SHORTCUT_N_MODIFIER_KEYS

//the ones that are held to type come first
static const guint16 test_modifier_keys[N_MODIFIER_KEYS] = {
  KEY_LEFTSHIFT, KEY_RIGHTSHIFT, KEY_RIGHTALT,
  KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTALT, KEY_LEFTMETA, KEY_RIGHTMETA, KEY_CAPSLOCK,
};
#define TEST_TYPING_KEYS 0x7u

static const struct {
  const char *line;
  WaytatorShortcutRefusal refusal;
} test_lines[] = {
  { "shortcut 0 ctrl+shift 30", WAYTATOR_SHORTCUT_ALLOWED },
  { "shortcut 255 shift+super+ctrl 30 31", WAYTATOR_SHORTCUT_ALLOWED },
  { "shortcut 0 - 1", WAYTATOR_SHORTCUT_ALLOWED },
  { "shortcut 0 shift 99", WAYTATOR_SHORTCUT_ALLOWED },
  { "go", WAYTATOR_SHORTCUT_MALFORMED },
  { "", WAYTATOR_SHORTCUT_MALFORMED },
  { " ", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl ", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl 30 ", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl  30", WAYTATOR_SHORTCUT_MALFORMED },
  { " shortcut 0 ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl\t30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl 30\r", WAYTATOR_SHORTCUT_MALFORMED },
  { "Shortcut 0 ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcuts 0 ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctr 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl+ 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 +ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl+ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl+- 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 256 ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut -1 ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut +1 ctrl 30", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl 0x1e", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl 1e", WAYTATOR_SHORTCUT_MALFORMED },
  //numbers that come out as 30 once they no longer fit
  { "shortcut 0 ctrl 65566", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl 4294967326", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl 18446744073709551646", WAYTATOR_SHORTCUT_MALFORMED },
  { "shortcut 0 ctrl 1 1 1 1 1 1 1 1 1 1 1 1 1 1 1 1 1", WAYTATOR_SHORTCUT_TOO_MANY },
  { "shortcut 0 alt 1", WAYTATOR_SHORTCUT_NO_SUCH_MODIFIER },
  { "shortcut 0 ctrl 0", WAYTATOR_SHORTCUT_NOT_A_KEY },
  //the left button of a mouse, the first ones of two gamepads, and past the last key
  { "shortcut 0 ctrl 272", WAYTATOR_SHORTCUT_NOT_A_KEY },
  { "shortcut 0 ctrl 544", WAYTATOR_SHORTCUT_NOT_A_KEY },
  { "shortcut 0 ctrl 704", WAYTATOR_SHORTCUT_NOT_A_KEY },
  { "shortcut 0 ctrl 768", WAYTATOR_SHORTCUT_NOT_A_KEY },
  { "shortcut 0 ctrl 65535", WAYTATOR_SHORTCUT_NOT_A_KEY },
  { "shortcut 0 ctrl 42", WAYTATOR_SHORTCUT_NOT_A_KEY },
  { "shortcut 0 ctrl 30 42", WAYTATOR_SHORTCUT_NOT_A_KEY },
  { "shortcut 0 - 30", WAYTATOR_SHORTCUT_NEEDS_MODIFIER },
  { "shortcut 0 shift 30", WAYTATOR_SHORTCUT_NEEDS_MODIFIER },
  { "shortcut 0 - 1 30", WAYTATOR_SHORTCUT_NEEDS_MODIFIER },
  { "modifier ctrl 97", WAYTATOR_SHORTCUT_MALFORMED },
  { "modifier alt", WAYTATOR_SHORTCUT_MALFORMED },
  { "modifier - 56", WAYTATOR_SHORTCUT_MALFORMED },
  { "modifier alt+ctrl 56", WAYTATOR_SHORTCUT_MALFORMED },
  { "modifier hyper 56", WAYTATOR_SHORTCUT_MALFORMED },
  { "modifier alt 30", WAYTATOR_SHORTCUT_NOT_A_MODIFIER },
  { "modifier alt 56 30", WAYTATOR_SHORTCUT_NOT_A_MODIFIER },
  { "modifier alt 42", WAYTATOR_SHORTCUT_NOT_A_MODIFIER },
  { "modifier alt 29", WAYTATOR_SHORTCUT_NOT_A_MODIFIER },
  { "modifier alt 56 100 56", WAYTATOR_SHORTCUT_ALLOWED },
};

//from a copy that ends where the line does, so a sanitizer sees any look past it
static WaytatorShortcutRefusal
test_read(WaytatorShortcutOrders *orders,
          const char             *line,
          gsize                   length)
{
  g_autofree char *copy = g_memdup2(line, length);
  const WaytatorShortcutOrders before = *orders;
  WaytatorShortcutRefusal refusal;

  //nothing in it comes out as NULL
  refusal = waytator_shortcut_orders_read(orders, copy != NULL ? copy : "", length);
  //what isn't taken changes nothing
  if (refusal != WAYTATOR_SHORTCUT_ALLOWED)
    g_assert_cmpmem(orders, sizeof *orders, &before, sizeof before);
  return refusal;
}

static void
test_give(WaytatorShortcutOrders *orders,
          const char             *line)
{
  if (test_read(orders, line, strlen(line)) != WAYTATOR_SHORTCUT_ALLOWED)
    g_error("refused: %s", line);
}

static void
test_start(WaytatorShortcutOrders *orders)
{
  waytator_shortcut_orders_init(orders);
  test_give(orders, "modifier ctrl 29 97");
  test_give(orders, "modifier shift 42 54");
  test_give(orders, "modifier super 125 126");
}

static void
test_order_lines(void)
{
  WaytatorShortcutOrders orders;
  const guint16 code = KEY_A;

  for (gsize i = 0; i < G_N_ELEMENTS(test_lines); i++) {
    WaytatorShortcutRefusal refusal;

    test_start(&orders);
    refusal = test_read(&orders, test_lines[i].line, strlen(test_lines[i].line));
    if (refusal != test_lines[i].refusal)
      g_error("\"%s\" is %s", test_lines[i].line, waytator_shortcut_refusal_describe(refusal));
  }

  //Shift for something else, with no line of its own before
  waytator_shortcut_orders_init(&orders);
  g_assert_cmpint(test_read(&orders, "modifier ctrl 42", 16), ==, WAYTATOR_SHORTCUT_NOT_A_MODIFIER);
  g_assert_cmpint(test_read(&orders, "modifier super 125 54", 21), ==, WAYTATOR_SHORTCUT_NOT_A_MODIFIER);

  //a 0 in the middle ends nothing
  test_start(&orders);
  g_assert_cmpint(test_read(&orders, "shortcut 0 ctrl 30\0", 19), ==, WAYTATOR_SHORTCUT_MALFORMED);
  g_assert_cmpint(test_read(&orders, "shortcut 0 ctrl 30\0 31", 22), ==, WAYTATOR_SHORTCUT_MALFORMED);

  //modifiers come first, and nothing comes after the end
  test_give(&orders, "shortcut 7 ctrl+shift 30 31");
  g_assert_cmpint(orders.n_shortcuts, ==, 1);
  g_assert_cmpint(orders.shortcuts[0].index, ==, 7);
  g_assert_cmpint(orders.shortcuts[0].modifiers, ==, WAYTATOR_SHORTCUT_CTRL | WAYTATOR_SHORTCUT_SHIFT);
  g_assert_cmpint(orders.shortcuts[0].n_codes, ==, 2);
  g_assert_cmpint(orders.shortcuts[0].codes[1], ==, 31);
  g_assert_cmpint(test_read(&orders, "modifier alt 56", 15), ==, WAYTATOR_SHORTCUT_MALFORMED);
  g_assert_false(orders.complete);
  g_assert_cmpint(test_read(&orders, "go ", 3), ==, WAYTATOR_SHORTCUT_MALFORMED);
  test_give(&orders, "go");
  g_assert_true(orders.complete);
  g_assert_cmpint(test_read(&orders, "go", 2), ==, WAYTATOR_SHORTCUT_MALFORMED);
  g_assert_cmpint(test_read(&orders, "shortcut 8 ctrl 32", 18), ==, WAYTATOR_SHORTCUT_MALFORMED);
  g_assert_cmpint(waytator_shortcut_orders_add(&orders, 8, WAYTATOR_SHORTCUT_CTRL, &code, 1), ==,
                  WAYTATOR_SHORTCUT_MALFORMED);
}

static void
test_limits(void)
{
  WaytatorShortcutOrders orders;
  g_autoptr(GString) all = g_string_new(NULL);
  g_autofree char *line = NULL;
  char longest[WAYTATOR_SHORTCUT_MAX_LINE];

  waytator_shortcut_orders_init(&orders);
  test_give(&orders, "modifier ctrl 29 97");
  test_give(&orders, "modifier alt 56 100");
  test_give(&orders, "modifier shift 42 54");
  test_give(&orders, "modifier super 125 126 58");
  line = g_strdup("shortcut 255 ctrl+alt+shift+super 591 591 591 591 591 591 591 591 591 591 591 591 591 591 591 591");
  for (int i = 0; i < WAYTATOR_SHORTCUT_MAX_SHORTCUTS; i++) {
    test_give(&orders, line);
    g_string_append_printf(all, "%s\n", line);
  }
  g_assert_cmpint(test_read(&orders, line, strlen(line)), ==, WAYTATOR_SHORTCUT_TOO_MANY);
  //what a pipe holds, with room for the modifiers
  g_assert_cmpuint(all->len, <, 65536 - 512);

  //zeros in front make a number no larger, only the line longer
  test_start(&orders);
  memset(longest, '0', sizeof longest);
  memcpy(longest, "shortcut 1 ctrl ", 16);
  memcpy(longest + sizeof longest - 3, "30", 2);
  g_assert_cmpint(test_read(&orders, longest, sizeof longest - 1), ==, WAYTATOR_SHORTCUT_ALLOWED);
  memcpy(longest + sizeof longest - 2, "30", 2);
  g_assert_cmpint(test_read(&orders, longest, sizeof longest), ==, WAYTATOR_SHORTCUT_MALFORMED);
}

//everything the kernel's list has for writing something, which isn't how the code being tested goes about it
static gboolean
test_is_known_to_type(guint code)
{
  static const guint16 typing[][2] = {
    { KEY_1, KEY_EQUAL }, { KEY_Q, KEY_RIGHTBRACE }, { KEY_A, KEY_GRAVE }, { KEY_BACKSLASH, KEY_SLASH },
    { KEY_KPASTERISK, KEY_KPASTERISK }, { KEY_SPACE, KEY_SPACE }, { KEY_KP7, KEY_KPDOT },
    { KEY_ZENKAKUHANKAKU, KEY_102ND }, { KEY_RO, KEY_KPENTER }, { KEY_KPSLASH, KEY_KPSLASH },
    { KEY_LINEFEED, KEY_LINEFEED }, { KEY_KPEQUAL, KEY_KPPLUSMINUS }, { KEY_KPCOMMA, KEY_YEN },
    { KEY_KPLEFTPAREN, KEY_KPRIGHTPAREN }, { KEY_QUESTION, KEY_QUESTION }, { KEY_UNKNOWN, KEY_UNKNOWN },
    { KEY_DOLLAR, KEY_EURO }, { KEY_FN_1, KEY_FN_B }, { KEY_BRL_DOT1, KEY_BRL_DOT10 },
    { KEY_NUMERIC_0, KEY_NUMERIC_D }, { KEY_NUMERIC_11, KEY_NUMERIC_12 },
    //without a name so far
    { 84, 84 }, { 195, 199 }, { 249, 255 }, { 0x1bb, 0x1bb }, { 0x1c4, 0x1cf }, { 0x228, 0x22f },
    { 0x2ae, 0x2af }, { 0x2e8, G_MAXUINT16 },
  };

  for (gsize i = 0; i < G_N_ELEMENTS(typing); i++) {
    if (code >= typing[i][0] && code <= typing[i][1])
      return TRUE;
  }
  return FALSE;
}

static void
test_keys(void)
{
  static const guint16 silent[] = {
    KEY_ESC, KEY_BACKSPACE, KEY_TAB, KEY_ENTER, KEY_CAPSLOCK, KEY_F1, KEY_F10, KEY_F11, KEY_F12, KEY_F13, KEY_F24,
    KEY_SYSRQ, KEY_HOME, KEY_UP, KEY_PAGEUP, KEY_LEFT, KEY_RIGHT, KEY_END, KEY_DOWN, KEY_PAGEDOWN, KEY_INSERT,
    KEY_DELETE, KEY_MUTE, KEY_VOLUMEDOWN, KEY_VOLUMEUP, KEY_POWER, KEY_PAUSE, KEY_COMPOSE, KEY_CALC, KEY_NEXTSONG,
    KEY_PLAYPAUSE, KEY_PREVIOUSSONG, KEY_STOPCD, KEY_PRINT, KEY_BRIGHTNESSDOWN, KEY_BRIGHTNESSUP, KEY_MICMUTE,
    KEY_TOUCHPAD_TOGGLE, KEY_MACRO1, KEY_MACRO30,
  };

  for (guint code = 0; code <= G_MAXUINT16 + 1u; code++) {
    gboolean modifier = FALSE;

    for (int i = 0; i < N_MODIFIER_KEYS; i++)
      modifier = modifier || test_modifier_keys[i] == code;
    g_assert_cmpint(waytator_shortcut_code_can_modify(code), ==, modifier);
    if (test_is_known_to_type(code) && !waytator_shortcut_code_types(code))
      g_error("key %u types something", code);
  }
  for (gsize i = 0; i < G_N_ELEMENTS(silent); i++) {
    if (waytator_shortcut_code_types(silent[i]))
      g_error("key %u types nothing", silent[i]);
  }
}

static void
test_hold(WaytatorShortcutHeld *held,
          guint                 keyboard,
          guint                 keys)
{
  WaytatorShortcutKeys down = { 0 };

  for (int i = 0; i < N_MODIFIER_KEYS; i++) {
    if ((keys & 1u << i) != 0)
      down.bits[test_modifier_keys[i] / (8 * sizeof(long))] |= 1ul << test_modifier_keys[i] % (8 * sizeof(long));
  }
  waytator_shortcut_held_sync(held, keyboard, &down);
}

//every key there is with every combination of modifiers held, for somebody who asks for all of them and calls the modifiers
//what suits them. what has to come back is worked out here from scratch
static void
test_every_key(void)
{
  g_autoptr(GRand) random = g_rand_new_with_seed(20);
  WaytatorShortcutOrders *orders = g_new(WaytatorShortcutOrders, 1);
  guint n_reported = 0;

  for (int round = 0; round < 8; round++) {
    WaytatorShortcutOrders modifiers;
    guint8 meaning[N_MODIFIER_KEYS] = { 0 };
    guint known = 0;

    //the first is a plain keyboard, and the second has the right Alt for a Ctrl and nothing else
    if (round == 0)
      memcpy(meaning, (guint8[]) { 4, 4, 2, 1, 1, 2, 8, 8, 0 }, sizeof meaning);
    else if (round == 1)
      meaning[2] = WAYTATOR_SHORTCUT_CTRL;
    for (int i = 0; round > 1 && i < N_MODIFIER_KEYS; i++) {
      if (g_rand_int_range(random, 0, 5) > 0)
        meaning[i] = i < 2 ? WAYTATOR_SHORTCUT_SHIFT : 1u << g_rand_int_range(random, 0, 4);
    }

    waytator_shortcut_orders_init(&modifiers);
    for (guint modifier = 1; modifier <= WAYTATOR_SHORTCUT_SUPER; modifier <<= 1) {
      guint16 codes[N_MODIFIER_KEYS];
      gsize n_codes = 0;

      for (int i = 0; i < N_MODIFIER_KEYS; i++) {
        if (meaning[i] == modifier)
          codes[n_codes++] = test_modifier_keys[i];
      }
      if (n_codes == 0)
        continue;
      g_assert_cmpint(waytator_shortcut_orders_set_modifier(&modifiers, modifier, codes, n_codes), ==,
                      WAYTATOR_SHORTCUT_ALLOWED);
      known |= modifier;
    }

    for (guint code = 0; code <= KEY_MAX + 1; code++) {
      const guint16 one = (guint16) code;
      const gboolean types = waytator_shortcut_code_types(code);
      //buttons, reserved and past the end. the mouse's, two kinds of gamepad's
      gboolean asked = code != 0 && code <= KEY_MAX && !(code >= 0x100 && code < 0x160) &&
                       !(code >= 0x220 && code < 0x230) && code < 0x2c0;
      guint accepted = 0;
      guint own = 0;

      for (int i = 0; i < N_MODIFIER_KEYS; i++) {
        if (test_modifier_keys[i] == code) {
          own = 1u << i;
          asked = asked && code == KEY_CAPSLOCK && meaning[i] == 0;
        }
      }

      *orders = modifiers;
      for (guint wanted = 0; wanted < 16; wanted++) {
        gboolean enough = !types;

        for (int i = 3; i < N_MODIFIER_KEYS; i++)
          enough = enough || (meaning[i] != WAYTATOR_SHORTCUT_SHIFT && (meaning[i] & wanted) != 0);
        if (waytator_shortcut_orders_add(orders, wanted, wanted, &one, 1) == WAYTATOR_SHORTCUT_ALLOWED)
          accepted |= 1u << wanted;
        g_assert_cmpint((accepted & 1u << wanted) != 0, ==, asked && enough && (wanted & ~known) == 0);
      }

      for (guint keys = 0; keys < 1u << N_MODIFIER_KEYS; keys++) {
        //nothing on the other keyboard, or a Ctrl that never comes up
        for (guint other = 0; other <= 1u << 3; other += 1u << 3) {
          const guint down = (keys | other) & ~own;
          WaytatorShortcutHeld held;
          gboolean strange = FALSE;
          guint wanted = 0;
          int expected;
          int index;

          waytator_shortcut_held_init(&held);
          test_hold(&held, 3, keys);
          test_hold(&held, 60, other);
          for (int i = 0; i < N_MODIFIER_KEYS; i++) {
            if ((down & 1u << i) != 0) {
              strange = strange || meaning[i] == 0;
              wanted |= meaning[i];
            }
          }
          expected = strange || (accepted & 1u << wanted) == 0 ? -1 : (int) wanted;
          if (types && (keys & ~TEST_TYPING_KEYS) == 0)
            expected = -1;

          index = waytator_shortcut_press(orders, &held, 3, code, 1);
          if (index != expected)
            g_error("key %u with %x held and %x elsewhere is %d and not %d", code, keys, other, index, expected);
          n_reported += index >= 0;
        }
      }
    }
  }

  g_assert_cmpuint(n_reported, >, 10000);
  g_free(orders);
}

//orders that got past the checks somehow
static void
test_bad_orders(void)
{
  WaytatorShortcutOrders orders;
  WaytatorShortcutHeld held;

  waytator_shortcut_orders_init(&orders);
  waytator_shortcut_held_init(&held);
  orders.shortcuts[0] = (WaytatorShortcutOrder) { .index = 5, .n_codes = 2, .codes = { KEY_A, KEY_ESC } };
  orders.n_shortcuts = 1;
  g_assert_cmpint(waytator_shortcut_press(&orders, &held, 0, KEY_A, 1), ==, -1);
  g_assert_cmpint(waytator_shortcut_press(&orders, &held, 0, KEY_ESC, 1), ==, 5);
}

static void
test_presses(void)
{
  WaytatorShortcutOrders orders;
  WaytatorShortcutHeld held;

  test_start(&orders);
  test_give(&orders, "shortcut 3 super 20");
  test_give(&orders, "shortcut 4 super 20");
  test_give(&orders, "shortcut 5 super+shift 20 21");
  test_give(&orders, "shortcut 6 super 103");
  test_give(&orders, "shortcut 7 - 58");
  waytator_shortcut_held_init(&held);

#define PRESS(keyboard, code, value) waytator_shortcut_press(&orders, &held, (keyboard), (code), (value))
  g_assert_cmpint(PRESS(0, KEY_LEFTMETA, 1), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_LEFTMETA, 2), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, 3);
  g_assert_cmpint(PRESS(0, KEY_T, 2), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_T, 0), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_LEFTSHIFT, 1), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, 5);
  g_assert_cmpint(PRESS(0, KEY_Y, 1), ==, 5);
  //exactly these modifiers, whether the other one is one anybody asked for or not
  g_assert_cmpint(PRESS(1, KEY_LEFTCTRL, 1), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, -1);
  g_assert_cmpint(PRESS(1, KEY_LEFTCTRL, 0), ==, -1);
  g_assert_cmpint(PRESS(1, KEY_LEFTALT, 1), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, -1);
  waytator_shortcut_held_forget(&held, 1);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, 5);
  g_assert_cmpint(PRESS(0, KEY_LEFTSHIFT, 0), ==, -1);

  //a key that types nothing goes with a modifier on another keyboard, one that does only with its own
  g_assert_cmpint(PRESS(1, KEY_UP, 1), ==, 6);
  g_assert_cmpint(PRESS(1, KEY_T, 1), ==, -1);
  //the other Super takes over
  g_assert_cmpint(PRESS(0, KEY_RIGHTMETA, 1), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_LEFTMETA, 0), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, 3);
  g_assert_cmpint(PRESS(0, KEY_RIGHTMETA, 0), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, -1);
  g_assert_cmpint(PRESS(0, KEY_CAPSLOCK, 1), ==, 7);
  g_assert_cmpint(PRESS(0, KEY_CAPSLOCK, 0), ==, -1);

  //what is down as the kernel tells it takes the place of what was
  test_hold(&held, 0, 1u << 6);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, 3);
  test_hold(&held, 0, 0);
  g_assert_cmpint(PRESS(0, KEY_T, 1), ==, -1);

  //a keyboard too many
  test_hold(&held, WAYTATOR_SHORTCUT_MAX_KEYBOARDS, ~0u);
  waytator_shortcut_held_forget(&held, WAYTATOR_SHORTCUT_MAX_KEYBOARDS);
  g_assert_cmpint(PRESS(WAYTATOR_SHORTCUT_MAX_KEYBOARDS, KEY_CAPSLOCK, 1), ==, -1);
  g_assert_cmpint(PRESS(G_MAXUINT, KEY_CAPSLOCK, 1), ==, -1);
#undef PRESS
}

static void
test_need(void)
{
  WaytatorShortcutOrders orders;
  WaytatorShortcutKeys keys = { 0 };
  const guint bits = 8 * sizeof *keys.bits;

  test_start(&orders);
  test_give(&orders, "shortcut 0 - 113 583");
  g_assert_false(waytator_shortcut_orders_need(&orders, &keys));
  for (guint code = 0; code <= KEY_MAX; code++) {
    memset(&keys, 0, sizeof keys);
    keys.bits[code / bits] = 1ul << code % bits;
    g_assert_cmpint(waytator_shortcut_orders_need(&orders, &keys), ==,
                    code == 113 || code == 583 || waytator_shortcut_code_can_modify(code));
  }
}

//lines put together from pieces of real ones and noise. whatever is taken is written out again from what was understood, and
//has to be the line that came in
static void
test_noise(void)
{
  static const char *const pieces[] = {
    "modifier", "shortcut", "go", "ctrl", "alt", "shift", "super", "ctrl+alt", "alt+shift", "super+ctrl+shift", "-", "+",
    " ", " ", " ", " ", " ", "0", "1", "7", "16", "28", "29", "30", "42", "54", "56", "58", "97", "99", "100", "125", "126",
    "255", "256", "272", "591", "768", "65535", "65536", "99999999999999999999", "\n", "\t", "\xff",
  };
  g_autoptr(GRand) random = g_rand_new_with_seed(21);
  WaytatorShortcutOrders orders;
  guint n_taken = 0;

  waytator_shortcut_orders_init(&orders);
  for (int round = 0; round < 300000; round++) {
    g_autoptr(GString) line = g_string_new(NULL);
    g_autoptr(GString) understood = g_string_new(NULL);
    const WaytatorShortcutOrders before = orders;

    //mostly in the shape of an order, so that enough of them are
    if (g_rand_int_range(random, 0, 4) > 0) {
      const gboolean modifier = g_rand_boolean(random);

      g_string_append(line, modifier ? "modifier " : "shortcut ");
      if (!modifier)
        g_string_append_printf(line, "%d ", g_rand_int_range(random, 0, 270));
      g_string_append_printf(line, "%s", pieces[g_rand_int_range(random, 3, 11)]);
      for (int i = g_rand_int_range(random, 0, 18); i > 0; i -= 3)
        g_string_append_printf(line, " %s", pieces[g_rand_int_range(random, 17, 40)]);
    } else {
      for (int i = g_rand_int_range(random, 0, 12); i > 0; i--)
        g_string_append(line, pieces[g_rand_int_range(random, 0, G_N_ELEMENTS(pieces))]);
    }
    if (line->len > 0 && g_rand_int_range(random, 0, 4) == 0)
      line->str[g_rand_int_range(random, 0, (int) line->len)] = (char) g_rand_int_range(random, 0, 256);

    if (test_read(&orders, line->str, line->len) != WAYTATOR_SHORTCUT_ALLOWED)
      continue;

    n_taken++;
    if (orders.complete) {
      g_string_append(understood, "go");
    } else if (orders.n_shortcuts > before.n_shortcuts) {
      const WaytatorShortcutOrder *shortcut = &orders.shortcuts[before.n_shortcuts];

      g_string_append_printf(understood, "shortcut %d %x", shortcut->index, shortcut->modifiers);
      for (int i = 0; i < shortcut->n_codes; i++)
        g_string_append_printf(understood, " %d", shortcut->codes[i]);
    }

    if (understood->len > 0) {
      g_auto(GStrv) words = g_strsplit(line->str, " ", -1);
      g_autoptr(GString) read = g_string_new(words[0]);

      g_assert_cmpuint(line->len, ==, strlen(line->str));
      for (int i = 1; words[i] != NULL; i++) {
        if (i == 2) {
          g_auto(GStrv) names = g_strsplit(words[i], "+", -1);
          guint modifiers = 0;

          for (int j = 0; names[j] != NULL; j++) {
            modifiers |= g_str_equal(names[j], "ctrl") ? 1 : g_str_equal(names[j], "alt") ? 2 :
                         g_str_equal(names[j], "shift") ? 4 : g_str_equal(names[j], "super") ? 8 : 0;
          }
          g_string_append_printf(read, " %x", modifiers);
        } else {
          g_string_append_printf(read, " %" G_GUINT64_FORMAT, g_ascii_strtoull(words[i], NULL, 10));
        }
      }
      g_assert_cmpstr(read->str, ==, understood->str);
    }

    //begins again now and then, since the modifiers can only be given once
    if (orders.complete || g_rand_int_range(random, 0, 20) == 0) {
      if (g_rand_boolean(random))
        test_start(&orders);
      else
        waytator_shortcut_orders_init(&orders);
    }
  }
  g_assert_cmpuint(n_taken, >, 1000);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/shortcut-rules/order-lines", test_order_lines);
  g_test_add_func("/shortcut-rules/limits", test_limits);
  g_test_add_func("/shortcut-rules/keys", test_keys);
  g_test_add_func("/shortcut-rules/every-key", test_every_key);
  g_test_add_func("/shortcut-rules/bad-orders", test_bad_orders);
  g_test_add_func("/shortcut-rules/presses", test_presses);
  g_test_add_func("/shortcut-rules/need", test_need);
  g_test_add_func("/shortcut-rules/noise", test_noise);

  return g_test_run();
}
