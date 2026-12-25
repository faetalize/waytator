#include "waytator-shortcut-rules.h"

#include <string.h>

//the nine modifier keys. the first three are held down to type, so they don't make a shortcut out of a key that types
#define N_TYPING_KEYS 3
static const uint16_t modifier_keys[WAYTATOR_SHORTCUT_N_MODIFIER_KEYS] = {
  KEY_LEFTSHIFT, KEY_RIGHTSHIFT, KEY_RIGHTALT,
  KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTALT, KEY_LEFTMETA, KEY_RIGHTMETA, KEY_CAPSLOCK,
};

//the keys that type nothing, from and to. a key that isn't here counts as typing, and so does one the kernel only gets a name
//for later. the keypad is left out whole, since Num Lock decides what it does
static const uint16_t silent_keys[][2] = {
  { KEY_ESC, KEY_ESC },
  { KEY_BACKSPACE, KEY_TAB },
  { KEY_ENTER, KEY_ENTER },
  //Caps Lock, F1 to F10, Num Lock and Scroll Lock
  { KEY_CAPSLOCK, KEY_SCROLLLOCK },
  { KEY_F11, KEY_F12 },
  //Print
  { KEY_SYSRQ, KEY_SYSRQ },
  //Home, the arrows, Page Up and Down, End, Insert and Delete
  { KEY_HOME, KEY_DELETE },
  { KEY_MUTE, KEY_POWER },
  { KEY_PAUSE, KEY_SCALE },
  //the menu key, then those that start or control something: Copy, Calculator, Play, Back, ...
  { KEY_COMPOSE, KEY_SCROLLDOWN },
  //New, Redo, F13 to F24
  { KEY_NEW, KEY_F24 },
  //up to the question mark, which is a key of its own on some keyboards
  { KEY_PLAYCD, KEY_SOUND },
  //with the brightness and keyboard light, up to the code for keys the kernel doesn't know
  { KEY_EMAIL, KEY_UWB },
  { KEY_VIDEO_NEXT, KEY_MICMUTE },
  //remote controls and laptops, up to the dollar and euro keys
  { KEY_OK, KEY_LOGOFF },
  { KEY_FRAMEBACK, KEY_IMAGES },
  { KEY_NOTIFICATION_CENTER, KEY_LINK_PHONE },
  { KEY_CAMERA_FOCUS, KEY_LIGHTS_TOGGLE },
  { KEY_ROTATE_LOCK_TOGGLE, KEY_ROTATE_LOCK_TOGGLE },
  { KEY_BUTTONCONFIG, KEY_CAMERA_ACCESS_TOGGLE },
  { KEY_PRIVACY_SCREEN_TOGGLE, KEY_SELECTIVE_SCREENSHOT },
  { KEY_MACRO1, KEY_MACRO30 },
};

static const struct {
  const char *word;
  uint8_t modifier;
} modifier_words[] = {
  { "ctrl", WAYTATOR_SHORTCUT_CTRL },
  { "alt", WAYTATOR_SHORTCUT_ALT },
  { "shift", WAYTATOR_SHORTCUT_SHIFT },
  { "super", WAYTATOR_SHORTCUT_SUPER },
};
#define N_MODIFIERS (sizeof modifier_words / sizeof *modifier_words)

//which of the nine a key is, or -1
static int
find_modifier_key(unsigned code)
{
  for (int i = 0; i < WAYTATOR_SHORTCUT_N_MODIFIER_KEYS; i++) {
    if (modifier_keys[i] == code)
      return i;
  }
  return -1;
}

//the kernel numbers buttons of mice, pens and gamepads along with the keys, in three places
static bool
is_key(unsigned code)
{
  return code != KEY_RESERVED && code <= KEY_MAX &&
         !(code >= BTN_MISC && code < KEY_OK) &&
         !(code >= BTN_DPAD_UP && code < KEY_ALS_TOGGLE) &&
         code < BTN_TRIGGER_HAPPY;
}

static bool
has_key(const WaytatorShortcutKeys *keys, unsigned code)
{
  const unsigned bits = 8 * sizeof *keys->bits;

  return code <= KEY_MAX && (keys->bits[code / bits] >> (code % bits) & 1) != 0;
}

bool
waytator_shortcut_code_types(unsigned code)
{
  for (size_t i = 0; i < sizeof silent_keys / sizeof *silent_keys; i++) {
    if (code >= silent_keys[i][0] && code <= silent_keys[i][1])
      return false;
  }
  return true;
}

bool
waytator_shortcut_code_can_modify(unsigned code)
{
  return find_modifier_key(code) >= 0;
}

void
waytator_shortcut_orders_init(WaytatorShortcutOrders *orders)
{
  memset(orders, 0, sizeof *orders);
}

WaytatorShortcutRefusal
waytator_shortcut_orders_set_modifier(WaytatorShortcutOrders  *orders,
                                      WaytatorShortcutModifier modifier,
                                      const uint16_t          *codes,
                                      size_t                   n_codes)
{
  uint8_t keys[WAYTATOR_SHORTCUT_N_MODIFIER_KEYS];
  bool known = false;

  for (size_t i = 0; i < N_MODIFIERS; i++)
    known = known || modifier == modifier_words[i].modifier;
  if (!known || (orders->modifiers & modifier) != 0 || orders->n_shortcuts > 0 || orders->complete || n_codes == 0)
    return WAYTATOR_SHORTCUT_MALFORMED;
  if (n_codes > WAYTATOR_SHORTCUT_MAX_CODES)
    return WAYTATOR_SHORTCUT_TOO_MANY;

  memcpy(keys, orders->modifier_keys, sizeof keys);
  for (size_t i = 0; i < n_codes; i++) {
    const int key = find_modifier_key(codes[i]);
    const bool shift = codes[i] == KEY_LEFTSHIFT || codes[i] == KEY_RIGHTSHIFT;

    if (key < 0 || (shift && modifier != WAYTATOR_SHORTCUT_SHIFT) || (keys[key] != 0 && keys[key] != modifier))
      return WAYTATOR_SHORTCUT_NOT_A_MODIFIER;
    keys[key] = (uint8_t) modifier;
  }

  memcpy(orders->modifier_keys, keys, sizeof keys);
  orders->modifiers |= (uint8_t) modifier;
  return WAYTATOR_SHORTCUT_ALLOWED;
}

WaytatorShortcutRefusal
waytator_shortcut_orders_add(WaytatorShortcutOrders *orders,
                             unsigned                index,
                             unsigned                modifiers,
                             const uint16_t         *codes,
                             size_t                  n_codes)
{
  WaytatorShortcutOrder *shortcut;
  bool enough = false;

  if (index >= WAYTATOR_SHORTCUT_MAX_SHORTCUTS || orders->complete || n_codes == 0)
    return WAYTATOR_SHORTCUT_MALFORMED;
  if (orders->n_shortcuts >= WAYTATOR_SHORTCUT_MAX_SHORTCUTS || n_codes > WAYTATOR_SHORTCUT_MAX_CODES)
    return WAYTATOR_SHORTCUT_TOO_MANY;
  if ((modifiers & ~(unsigned) orders->modifiers) != 0)
    return WAYTATOR_SHORTCUT_NO_SUCH_MODIFIER;

  //whether one of its modifiers other than Shift is on a key that isn't held down to type
  for (int i = N_TYPING_KEYS; i < WAYTATOR_SHORTCUT_N_MODIFIER_KEYS; i++)
    enough = enough || (orders->modifier_keys[i] & modifiers & ~(unsigned) WAYTATOR_SHORTCUT_SHIFT) != 0;

  for (size_t i = 0; i < n_codes; i++) {
    const int key = find_modifier_key(codes[i]);

    if (!is_key(codes[i]) || (key >= 0 && (codes[i] != KEY_CAPSLOCK || orders->modifier_keys[key] != 0)))
      return WAYTATOR_SHORTCUT_NOT_A_KEY;
    if (waytator_shortcut_code_types(codes[i]) && !enough)
      return WAYTATOR_SHORTCUT_NEEDS_MODIFIER;
  }

  shortcut = &orders->shortcuts[orders->n_shortcuts++];
  shortcut->index = (uint16_t) index;
  shortcut->modifiers = (uint8_t) modifiers;
  shortcut->n_codes = (uint8_t) n_codes;
  memcpy(shortcut->codes, codes, n_codes * sizeof *codes);
  return WAYTATOR_SHORTCUT_ALLOWED;
}

//a word, or what is left of a line. text is NULL when nothing is, which isn't the same as an empty word: "go " has one after
//its space, and is refused for it
typedef struct {
  const char *text;
  size_t length;
} Text;

//cuts off what comes before the first separator, or all there is without one
static bool
take_word(Text *rest, char separator, Text *word)
{
  const char *end;

  if (rest->text == NULL)
    return false;

  end = memchr(rest->text, separator, rest->length);
  word->text = rest->text;
  word->length = end != NULL ? (size_t) (end - rest->text) : rest->length;
  rest->text = end != NULL ? end + 1 : NULL;
  rest->length -= word->length + (end != NULL);
  return true;
}

static bool
is_word(Text word, const char *other)
{
  return word.length == strlen(other) && memcmp(word.text, other, word.length) == 0;
}

static bool
read_number(Text word, uint16_t *number)
{
  unsigned value = 0;

  for (size_t i = 0; i < word.length; i++) {
    if (word.text[i] < '0' || word.text[i] > '9')
      return false;
    value = value * 10 + (unsigned) (word.text[i] - '0');
    if (value > UINT16_MAX)
      return false;
  }

  *number = (uint16_t) value;
  return word.length > 0;
}

//the names of modifiers joined by +, each once
static bool
read_modifiers(Text words, unsigned *modifiers)
{
  Text word;

  *modifiers = 0;
  while (take_word(&words, '+', &word)) {
    unsigned modifier = 0;

    for (size_t i = 0; i < N_MODIFIERS; i++) {
      if (is_word(word, modifier_words[i].word))
        modifier = modifier_words[i].modifier;
    }
    if (modifier == 0 || (*modifiers & modifier) != 0)
      return false;
    *modifiers |= modifier;
  }
  return true;
}

WaytatorShortcutRefusal
waytator_shortcut_orders_read(WaytatorShortcutOrders *orders,
                              const char             *line,
                              size_t                  length)
{
  Text rest = { line, length };
  Text order;
  Text word;
  bool is_modifier;
  uint16_t index = 0;
  unsigned modifiers = 0;
  uint16_t codes[WAYTATOR_SHORTCUT_MAX_CODES];
  size_t n_codes = 0;

  if (length >= WAYTATOR_SHORTCUT_MAX_LINE || orders->complete || !take_word(&rest, ' ', &order))
    return WAYTATOR_SHORTCUT_MALFORMED;

  if (is_word(order, "go") && rest.text == NULL && orders->n_shortcuts > 0) {
    orders->complete = true;
    return WAYTATOR_SHORTCUT_ALLOWED;
  }

  is_modifier = is_word(order, "modifier");
  if (!is_modifier &&
      !(is_word(order, "shortcut") && take_word(&rest, ' ', &word) && read_number(word, &index)))
    return WAYTATOR_SHORTCUT_MALFORMED;
  if (!take_word(&rest, ' ', &word) || (!is_word(word, "-") && !read_modifiers(word, &modifiers)))
    return WAYTATOR_SHORTCUT_MALFORMED;

  while (take_word(&rest, ' ', &word)) {
    if (n_codes == WAYTATOR_SHORTCUT_MAX_CODES)
      return WAYTATOR_SHORTCUT_TOO_MANY;
    if (!read_number(word, &codes[n_codes++]))
      return WAYTATOR_SHORTCUT_MALFORMED;
  }

  return is_modifier ? waytator_shortcut_orders_set_modifier(orders, modifiers, codes, n_codes)
                     : waytator_shortcut_orders_add(orders, index, modifiers, codes, n_codes);
}

const char *
waytator_shortcut_refusal_describe(WaytatorShortcutRefusal refusal)
{
  switch (refusal) {
    case WAYTATOR_SHORTCUT_ALLOWED:
      return "allowed";
    case WAYTATOR_SHORTCUT_MALFORMED:
      return "not an order, or not at this point";
    case WAYTATOR_SHORTCUT_TOO_MANY:
      return "too many shortcuts or keys";
    case WAYTATOR_SHORTCUT_NOT_A_MODIFIER:
      return "a key that can't be this modifier";
    case WAYTATOR_SHORTCUT_NOT_A_KEY:
      return "not a key that can be pressed in a shortcut";
    case WAYTATOR_SHORTCUT_NO_SUCH_MODIFIER:
      return "a modifier that is on no key";
    case WAYTATOR_SHORTCUT_NEEDS_MODIFIER:
      return "a key that types, without Ctrl, Alt or Super";
  }
  return "not allowed";
}

bool
waytator_shortcut_orders_need(const WaytatorShortcutOrders *orders,
                              const WaytatorShortcutKeys   *keys)
{
  for (int i = 0; i < WAYTATOR_SHORTCUT_N_MODIFIER_KEYS; i++) {
    if (has_key(keys, modifier_keys[i]))
      return true;
  }
  for (size_t i = 0; i < orders->n_shortcuts; i++) {
    for (size_t j = 0; j < orders->shortcuts[i].n_codes; j++) {
      if (has_key(keys, orders->shortcuts[i].codes[j]))
        return true;
    }
  }
  return false;
}

void
waytator_shortcut_held_init(WaytatorShortcutHeld *held)
{
  memset(held, 0, sizeof *held);
}

void
waytator_shortcut_held_sync(WaytatorShortcutHeld       *held,
                            unsigned                    keyboard,
                            const WaytatorShortcutKeys *keys)
{
  waytator_shortcut_held_forget(held, keyboard);
  for (int i = 0; i < WAYTATOR_SHORTCUT_N_MODIFIER_KEYS && keyboard < WAYTATOR_SHORTCUT_MAX_KEYBOARDS; i++) {
    if (has_key(keys, modifier_keys[i]))
      held->down[keyboard] |= (uint16_t) (1u << i);
  }
}

void
waytator_shortcut_held_forget(WaytatorShortcutHeld *held,
                              unsigned              keyboard)
{
  if (keyboard < WAYTATOR_SHORTCUT_MAX_KEYBOARDS)
    held->down[keyboard] = 0;
}

int
waytator_shortcut_press(const WaytatorShortcutOrders *orders,
                        WaytatorShortcutHeld         *held,
                        unsigned                      keyboard,
                        unsigned                      code,
                        int                           value)
{
  const int key = find_modifier_key(code);
  const unsigned own = key >= 0 ? 1u << key : 0;
  unsigned down = 0;
  unsigned modifiers = 0;

  if (keyboard >= WAYTATOR_SHORTCUT_MAX_KEYBOARDS)
    return -1;

  held->down[keyboard] = (uint16_t) (value != 0 ? held->down[keyboard] | own : held->down[keyboard] & ~own);
  if (value != 1)
    return -1;

  //the promise at the top of the header
  if (waytator_shortcut_code_types(code) && held->down[keyboard] >> N_TYPING_KEYS == 0)
    return -1;

  for (size_t i = 0; i < WAYTATOR_SHORTCUT_MAX_KEYBOARDS; i++)
    down |= held->down[i];
  //Caps Lock can be the key of a shortcut, and isn't held with itself then
  down &= ~own;
  for (int i = 0; i < WAYTATOR_SHORTCUT_N_MODIFIER_KEYS; i++) {
    if ((down & 1u << i) != 0 && orders->modifier_keys[i] == 0)
      return -1;
    if ((down & 1u << i) != 0)
      modifiers |= orders->modifier_keys[i];
  }

  for (size_t i = 0; i < orders->n_shortcuts; i++) {
    const WaytatorShortcutOrder *shortcut = &orders->shortcuts[i];

    for (size_t j = 0; j < shortcut->n_codes; j++) {
      if (shortcut->modifiers == modifiers && shortcut->codes[j] == code)
        return shortcut->index;
    }
  }
  return -1;
}
