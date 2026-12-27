#include "waytator-keys.h"

#include <string.h>

typedef struct {
  //as it is written
  const char *name;
  //what goes on the cap, NULL for the name itself
  const char *label;
  //other ways people type it, in small letters with nothing between words, not even an underscore, separated by spaces
  const char *spellings;
} WaytatorKeyName;

//the keys that have more than one spelling or something else on their cap. any other word is a key too, as it is typed
static const WaytatorKeyName key_names[] = {
  { "Ctrl", NULL, "control ctl" },
  { "Shift", NULL, "⇧" },
  { "Alt", NULL, "mod1" },
  { "AltGr", NULL, "isolevel3shift mod5" },
  //whatever the settings of a compositor have it called
  { "Super", NULL, "mod mod4 $mod $mainmod" },
  { "Enter", NULL, "return ↵ ⏎" },
  { "Tab", NULL, "⇥ ↹" },
  { "Backspace", NULL, "bksp ⌫" },
  { "Escape", "Esc", "esc" },
  { "Delete", NULL, "del ⌦" },
  { "Insert", NULL, "ins" },
  { "Home", NULL, NULL },
  { "End", NULL, NULL },
  { "PageUp", "Page Up", "pgup prior" },
  { "PageDown", "Page Down", "pgdn pgdown" },
  { "Up", "↑", "↑ uparrow arrowup" },
  { "Down", "↓", "↓ downarrow arrowdown" },
  { "Left", "←", "← leftarrow arrowleft" },
  { "Right", "→", "→ rightarrow arrowright" },
  { "Space", NULL, "spacebar ␣" },
  { "Plus", "+", NULL },
  //a hyphen is too short a line for a cap
  { "-", "−", "minus −" },
  { "=", NULL, "equal equals" },
  { ",", NULL, "comma" },
  { ".", NULL, "period" },
  { "/", NULL, "slash" },
  { "\\", NULL, "backslash" },
  { "CapsLock", "Caps Lock", NULL },
  { "NumLock", "Num Lock", NULL },
  { "ScrollLock", "Scroll Lock", NULL },
  { "PrintScreen", "Print Screen", "prtsc prtscn prtscr" },
  { "VolumeUp", "Volume Up", NULL },
  { "VolumeDown", "Volume Down", NULL },
  { "MicMute", "Mic Mute", NULL },
  { "NextTrack", "Next Track", NULL },
  { "PreviousTrack", "Previous Track", NULL },
  { "BrightnessUp", "Brightness Up", NULL },
  { "BrightnessDown", "Brightness Down", NULL },
  { "KeyboardBrightnessUp", "Keyboard Brightness Up", NULL },
  { "KeyboardBrightnessDown", "Keyboard Brightness Down", NULL },
  //the mouse, for things like Ctrl+Click
  { "LeftClick", "Left Click", "mouseleft mouse:272 button1" },
  { "RightClick", "Right Click", "mouseright mouse:273 button3" },
  { "MiddleClick", "Middle Click", "mousemiddle mouse:274 button2" },
  { "DoubleClick", "Double Click", NULL },
  { "ScrollUp", "Scroll Up", "wheelscrollup touchpadscrollup mouseup button4" },
  { "ScrollDown", "Scroll Down", "wheelscrolldown touchpadscrolldown mousedown button5" },
};

static void
waytator_key_clear(gpointer data)
{
  WaytatorKey *key = data;

  g_clear_pointer(&key->name, g_free);
}

//whether word is one of the ones in a list with spaces between them
static gboolean
waytator_words_have(const char *words,
                    const char *word)
{
  const gsize length = strlen(word);

  while (words != NULL && *words != '\0') {
    const gsize next = strcspn(words, " ");

    if (next == length && strncmp(words, word, length) == 0)
      return TRUE;
    words += next + strspn(words + next, " ");
  }

  return FALSE;
}

static const WaytatorKeyName *
waytator_key_find_name(const char *word)
{
  g_auto(GStrv) parts = g_strsplit(word, "_", -1);
  g_autofree char *whole = g_strjoinv(NULL, parts);
  g_autofree char *small = g_utf8_strdown(whole, -1);

  for (guint i = 0; i < G_N_ELEMENTS(key_names); i++) {
    if (g_ascii_strcasecmp(key_names[i].name, whole) == 0 || waytator_words_have(key_names[i].spellings, small))
      return &key_names[i];
  }

  return NULL;
}

//keys that type nothing, the keypad's among them, which are named after what they do
static const struct {
  guint keyval;
  const char *name;
} named_keyvals[] = {
  { GDK_KEY_Return, "Enter" },
  { GDK_KEY_KP_Enter, "Enter" },
  { GDK_KEY_ISO_Enter, "Enter" },
  { GDK_KEY_Tab, "Tab" },
  { GDK_KEY_KP_Tab, "Tab" },
  //what Shift makes of Tab
  { GDK_KEY_ISO_Left_Tab, "Tab" },
  { GDK_KEY_BackSpace, "Backspace" },
  { GDK_KEY_Escape, "Escape" },
  { GDK_KEY_Delete, "Delete" },
  { GDK_KEY_KP_Delete, "Delete" },
  { GDK_KEY_Insert, "Insert" },
  { GDK_KEY_KP_Insert, "Insert" },
  { GDK_KEY_Home, "Home" },
  { GDK_KEY_KP_Home, "Home" },
  { GDK_KEY_End, "End" },
  { GDK_KEY_KP_End, "End" },
  { GDK_KEY_Page_Up, "PageUp" },
  { GDK_KEY_KP_Page_Up, "PageUp" },
  { GDK_KEY_Page_Down, "PageDown" },
  { GDK_KEY_KP_Page_Down, "PageDown" },
  { GDK_KEY_Up, "Up" },
  { GDK_KEY_KP_Up, "Up" },
  { GDK_KEY_Down, "Down" },
  { GDK_KEY_KP_Down, "Down" },
  { GDK_KEY_Left, "Left" },
  { GDK_KEY_KP_Left, "Left" },
  { GDK_KEY_Right, "Right" },
  { GDK_KEY_KP_Right, "Right" },
  //the 5 of a keypad with Num Lock off
  { GDK_KEY_KP_Begin, "5" },
  { GDK_KEY_space, "Space" },
  { GDK_KEY_KP_Space, "Space" },
  { GDK_KEY_nobreakspace, "Space" },
  { GDK_KEY_Caps_Lock, "CapsLock" },
  { GDK_KEY_Num_Lock, "NumLock" },
  { GDK_KEY_Scroll_Lock, "ScrollLock" },
  { GDK_KEY_Print, "PrintScreen" },
  { GDK_KEY_Pause, "Pause" },
  { GDK_KEY_Multi_key, "Compose" },
  { GDK_KEY_AudioRaiseVolume, "VolumeUp" },
  { GDK_KEY_AudioLowerVolume, "VolumeDown" },
  { GDK_KEY_AudioMute, "Mute" },
  { GDK_KEY_AudioPlay, "Play" },
  { GDK_KEY_AudioStop, "Stop" },
  { GDK_KEY_AudioMicMute, "MicMute" },
  { GDK_KEY_AudioNext, "NextTrack" },
  { GDK_KEY_AudioPrev, "PreviousTrack" },
  { GDK_KEY_MonBrightnessUp, "BrightnessUp" },
  { GDK_KEY_MonBrightnessDown, "BrightnessDown" },
  { GDK_KEY_KbdBrightnessUp, "KeyboardBrightnessUp" },
  { GDK_KEY_KbdBrightnessDown, "KeyboardBrightnessDown" },
};

//dead keys, which wait for the letter their accent goes on, have the accent printed on them
static const struct {
  guint keyval;
  gunichar accent;
} dead_keyvals[] = {
  { GDK_KEY_dead_grave, '`' },
  { GDK_KEY_dead_acute, 0x00b4 },
  { GDK_KEY_dead_circumflex, '^' },
  { GDK_KEY_dead_tilde, '~' },
  { GDK_KEY_dead_macron, 0x00af },
  { GDK_KEY_dead_breve, 0x02d8 },
  { GDK_KEY_dead_abovedot, 0x02d9 },
  { GDK_KEY_dead_diaeresis, 0x00a8 },
  { GDK_KEY_dead_abovering, 0x02da },
  { GDK_KEY_dead_doubleacute, 0x02dd },
  { GDK_KEY_dead_caron, 0x02c7 },
  { GDK_KEY_dead_cedilla, 0x00b8 },
  { GDK_KEY_dead_ogonek, 0x02db },
};

static const char *
waytator_keyval_get_name(guint keyval)
{
  for (guint i = 0; i < G_N_ELEMENTS(named_keyvals); i++) {
    if (named_keyvals[i].keyval == keyval)
      return named_keyvals[i].name;
  }

  return NULL;
}

//0 for a key that types nothing
static gunichar
waytator_keyval_get_char(guint keyval)
{
  gunichar c;

  for (guint i = 0; i < G_N_ELEMENTS(dead_keyvals); i++) {
    if (dead_keyvals[i].keyval == keyval)
      return dead_keyvals[i].accent;
  }

  c = gdk_keyval_to_unicode(keyval);
  return g_unichar_isgraph(c) ? c : 0;
}

//whether a key symbol has this name, however it is capitalized and with or without the XF86 and the underscores in it
static gboolean
waytator_keyval_is_called(guint       keyval,
                          const char *name)
{
  const char *full = gdk_keyval_name(keyval);

  if (full == NULL)
    return FALSE;
  if (g_ascii_strncasecmp(full, "XF86", strlen("XF86")) == 0)
    full += strlen("XF86");
  if (g_ascii_strncasecmp(name, "XF86", strlen("XF86")) == 0)
    name += strlen("XF86");

  while (*full != '\0' && *name != '\0') {
    if (*full == '_') {
      full++;
    } else if (*name == '_') {
      name++;
    } else if (g_ascii_tolower(*full) == g_ascii_tolower(*name)) {
      full++;
      name++;
    } else {
      return FALSE;
    }
  }

  return *full == *name;
}

//where GDK has the keys with a picture on them, for sound and the like
#define WAYTATOR_KEYVAL_FIRST_MEDIA 0x1008fe00
#define WAYTATOR_KEYVAL_LAST_MEDIA 0x1008ffff

static guint
waytator_keyval_find_called(guint       first,
                            guint       last,
                            const char *name)
{
  for (guint keyval = first; keyval <= last; keyval++) {
    if (waytator_keyval_is_called(keyval, name))
      return keyval;
  }

  return 0;
}

static char *waytator_key_spell(const char *word);

static char *
waytator_char_spell(gunichar c)
{
  char text[7] = "";

  if (c == '+')
    return g_strdup("Plus");

  g_unichar_to_utf8(c, text);
  return waytator_key_spell(text);
}

//what a key is called here when word is the name xkb has for it, which is how the settings of compositors write it:
//"bracketleft", "KP_Add", "dead_acute" or "XF86AudioMute". NULL when it is none
static char *
waytator_key_spell_symbol(const char *word)
{
  g_autofree char *small = g_ascii_strdown(word, -1);
  guint keyval = 0;
  gunichar c;

  //Print is half of Print Screen, which can be two words
  for (guint i = 0; i < G_N_ELEMENTS(named_keyvals); i++) {
    if (named_keyvals[i].keyval != GDK_KEY_Print && waytator_keyval_is_called(named_keyvals[i].keyval, word))
      return g_strdup(named_keyvals[i].name);
  }

  for (guint i = 0; i < G_N_ELEMENTS(dead_keyvals); i++) {
    if (waytator_keyval_is_called(dead_keyvals[i].keyval, word))
      keyval = dead_keyvals[i].keyval;
  }
  if (keyval == 0)
    keyval = waytator_keyval_find_called(GDK_KEY_KP_Space, GDK_KEY_KP_Equal, word);
  //the letters and signs of the Latin layouts. further on are ones that are words as well, "function" and "union"
  if (keyval == 0) {
    keyval = gdk_keyval_from_name(small);
    if (keyval > GDK_KEY_abovedot && keyval != GDK_KEY_oe)
      keyval = 0;
  }

  c = keyval != 0 ? waytator_keyval_get_char(keyval) : 0;
  if (c != 0)
    return waytator_char_spell(c);

  if (g_str_has_prefix(small, "xf86") && small[strlen("xf86")] != '\0') {
    keyval = waytator_keyval_find_called(WAYTATOR_KEYVAL_FIRST_MEDIA, WAYTATOR_KEYVAL_LAST_MEDIA, word);
    return waytator_key_spell(keyval != 0 ? gdk_keyval_name(keyval) : word + strlen("XF86"));
  }

  return NULL;
}

//the one way a word is written: its name, or else as it was typed with a capital first
static char *
waytator_key_spell(const char *word)
{
  const WaytatorKeyName *name = waytator_key_find_name(word);
  char first[7] = "";
  char *symbol = NULL;

  if (name != NULL)
    return g_strdup(name->name);

  if (*g_utf8_next_char(word) != '\0')
    symbol = waytator_key_spell_symbol(word);
  if (symbol != NULL)
    return symbol;

  g_unichar_to_utf8(g_unichar_toupper(g_utf8_get_char(word)), first);
  return g_strconcat(first, g_utf8_next_char(word), NULL);
}

static void
waytator_keys_add(GArray     *keys,
                  const char *word,
                  gboolean    joined)
{
  WaytatorKey key = { waytator_key_spell(word), joined && keys->len > 0 };

  //a key of two words, "Page Up", is written as one. on its own the second would be a key pressed after the first. what
  //comes out can be the second word of another
  while (!key.joined && keys->len > 0) {
    const WaytatorKey *last = &g_array_index(keys, WaytatorKey, keys->len - 1);
    g_autofree char *both = g_strconcat(last->name, key.name, NULL);
    //the bar of a "Space Bar" has a name of its own by now
    g_autofree char *as_typed = g_strconcat(last->name, word, NULL);
    const WaytatorKeyName *name = waytator_key_find_name(both);

    if (name == NULL)
      name = waytator_key_find_name(as_typed);
    if (name == NULL)
      break;
    g_free(key.name);
    key = (WaytatorKey) { g_strdup(name->name), last->joined };
    g_array_set_size(keys, keys->len - 1);
  }

  g_array_append_val(keys, key);
}

//whether a colon is one that can end a shortcut, with a space or nothing after it
static gboolean
waytator_colon_can_end_keys(const char *p)
{
  return p[0] == ':' && (p[1] == '\0' || g_unichar_isspace(g_utf8_get_char(p + 1)));
}

//rest gets what comes after the colon that ends the shortcut, or NULL when there is none. without a rest to give there is
//no such colon
static GArray *
waytator_keys_read(const char  *text,
                   const char **rest)
{
  GArray *keys = g_array_new(FALSE, FALSE, sizeof(WaytatorKey));
  const char *p = text;
  //where the last whole key ends
  const char *whole = NULL;
  //a + was read that joins the next key to the one before
  gboolean joined = FALSE;

  g_array_set_clear_func(keys, waytator_key_clear);
  if (rest != NULL)
    *rest = NULL;

  while (*p != '\0') {
    g_autofree char *word = NULL;
    const char *end = p;
    gsize length;

    if (g_unichar_isspace(g_utf8_get_char(p))) {
      p = g_utf8_next_char(p);
      continue;
    }

    if (*p == '+') {
      //one with nothing before it to join is the key itself, as in Ctrl++. one left over at the end is a shortcut
      //somebody is still typing
      if (keys->len == 0 || joined) {
        waytator_keys_add(keys, "Plus", joined);
        joined = FALSE;
        whole = p + 1;
      } else {
        joined = TRUE;
      }
      p++;
      continue;
    }

    if (rest != NULL && p == whole && waytator_colon_can_end_keys(p)) {
      *rest = p + 1;
      break;
    }

    while (*end != '\0' && *end != '+' && !g_unichar_isspace(g_utf8_get_char(end))) {
      //the first character of a word is a key whatever comes after it
      if (rest != NULL && end > p && waytator_colon_can_end_keys(end))
        break;
      end = g_utf8_next_char(end);
    }
    length = end - p;

    //"Ctrl+K, Ctrl+S" is the same as without the comma. a name that ended in a colon would read back as one with a label
    while (length > 1 && (p[length - 1] == ',' || p[length - 1] == ':'))
      length--;

    word = g_strndup(p, length);
    waytator_keys_add(keys, word, joined);
    joined = FALSE;
    p = end;
    whole = end;
  }

  return keys;
}

GArray *
waytator_keys_parse(const char *text)
{
  g_autofree char *valid = g_utf8_make_valid(text != NULL ? text : "", -1);

  return waytator_keys_read(valid, NULL);
}

char *
waytator_keys_print(const GArray *keys)
{
  GString *text;

  if (keys == NULL || keys->len == 0)
    return NULL;

  text = g_string_new(NULL);
  for (guint i = 0; i < keys->len; i++) {
    const WaytatorKey *key = &g_array_index(keys, WaytatorKey, i);

    if (i > 0)
      g_string_append_c(text, key->joined ? '+' : ' ');
    g_string_append(text, key->name);
  }

  return g_string_free_and_steal(text);
}

//a label on one line, with a single space wherever there was any room or a character that can't be seen. NULL when nothing
//is left of it
static char *
waytator_keys_tidy_label(const char *label)
{
  g_autofree char *valid = g_utf8_make_valid(label != NULL ? label : "", -1);
  g_autoptr(GString) tidy = g_string_new(NULL);
  gboolean gap = FALSE;

  for (const char *p = valid; *p != '\0'; p = g_utf8_next_char(p)) {
    const gunichar c = g_utf8_get_char(p);

    if (g_unichar_isspace(c) || g_unichar_iscntrl(c)) {
      gap = tidy->len > 0;
      continue;
    }
    if (gap)
      g_string_append_c(tidy, ' ');
    gap = FALSE;
    g_string_append_unichar(tidy, c);
  }

  return tidy->len > 0 ? g_strdup(tidy->str) : NULL;
}

GArray *
waytator_keys_parse_with_label(const char *text,
                               char      **label)
{
  g_autofree char *valid = g_utf8_make_valid(text != NULL ? text : "", -1);
  const char *rest;
  GArray *keys = waytator_keys_read(valid, &rest);

  if (label != NULL)
    *label = waytator_keys_tidy_label(rest);
  return keys;
}

char *
waytator_keys_print_with_label(const GArray *keys,
                               const char   *label)
{
  g_autofree char *shortcut = waytator_keys_print(keys);
  g_autofree char *tidy = waytator_keys_tidy_label(label);

  if (shortcut == NULL || tidy == NULL)
    return g_steal_pointer(&shortcut);

  return g_strconcat(shortcut, ": ", tidy, NULL);
}

char *
waytator_keys_split(const char *text,
                    char      **label)
{
  g_autoptr(GArray) keys = waytator_keys_parse_with_label(text, label);

  return waytator_keys_print(keys);
}

//the words that are run together in the name of a key with a picture on it, "ScreenSaver", or name itself for any other key
static const char *
waytator_key_label_media(const char *name)
{
  g_autoptr(GString) words = g_string_new(NULL);

  for (const char *p = name; *p != '\0'; p++) {
    if (p > name && g_ascii_isupper(p[0]) && g_ascii_islower(p[-1]))
      g_string_append_c(words, ' ');
    g_string_append_c(words, *p);
  }

  if (words->len == strlen(name)
      || waytator_keyval_find_called(WAYTATOR_KEYVAL_FIRST_MEDIA, WAYTATOR_KEYVAL_LAST_MEDIA, name) == 0)
    return name;
  //there are as many of these as there are such keys
  return g_intern_string(words->str);
}

const char *
waytator_key_get_label(const WaytatorKey *key)
{
  for (guint i = 0; i < G_N_ELEMENTS(key_names); i++) {
    if (key_names[i].label != NULL && strcmp(key_names[i].name, key->name) == 0)
      return key_names[i].label;
  }

  return waytator_key_label_media(key->name);
}

//held down with another key, and no shortcut by themselves
static gboolean
waytator_keyval_is_modifier(guint keyval)
{
  return (keyval >= GDK_KEY_Shift_L && keyval <= GDK_KEY_Hyper_R && keyval != GDK_KEY_Caps_Lock)
      || (keyval >= GDK_KEY_ISO_Lock && keyval <= GDK_KEY_ISO_Level5_Lock)
      || keyval == GDK_KEY_Mode_switch;
}

static gboolean
waytator_keyval_is_keypad(guint keyval)
{
  return keyval >= GDK_KEY_KP_Space && keyval <= GDK_KEY_KP_Equal;
}

static gboolean
waytator_char_is_latin_alnum(gunichar c)
{
  return c < 0x80 && g_ascii_isalnum((char) c);
}

//a letter that a shortcut isn't written with, Cyrillic or Greek for instance
static gboolean
waytator_char_is_foreign(gunichar c)
{
  const GUnicodeScript script = c != 0 ? g_unichar_get_script(c) : G_UNICODE_SCRIPT_COMMON;

  return script != G_UNICODE_SCRIPT_LATIN
      && script != G_UNICODE_SCRIPT_COMMON
      && script != G_UNICODE_SCRIPT_INHERITED;
}

//what a key types with and without Shift, on each of the layouts
typedef struct {
  const GdkKeymapKey *keys;
  const guint *keyvals;
  int n_entries;
} WaytatorKeyTable;

static guint
waytator_key_table_get(const WaytatorKeyTable *table,
                       int                     layout,
                       int                     level)
{
  for (int i = 0; i < table->n_entries; i++) {
    if (table->keys[i].group == layout && table->keys[i].level == level)
      return table->keyvals[i];
  }

  return 0;
}

static gunichar
waytator_key_table_get_char(const WaytatorKeyTable *table,
                            int                     layout,
                            int                     level)
{
  return waytator_keyval_get_char(waytator_key_table_get(table, layout, level));
}

//the letter or digit of a key, 0 when it has none that shortcuts are written with
static gunichar
waytator_key_table_get_alnum(const WaytatorKeyTable *table,
                             int                     layout)
{
  const gunichar plain = waytator_key_table_get_char(table, layout, 0);
  const gunichar shifted = waytator_key_table_get_char(table, layout, 1);

  //the capital is the layout's own: on a Turkish one the i has a dot on it, and the I next to it doesn't
  if (waytator_char_is_latin_alnum(plain))
    return g_unichar_isalpha(plain) && g_unichar_isalpha(shifted) ? shifted : g_unichar_toupper(plain);

  //the digits of a French keyboard are typed with Shift, and so are the Latin letters of a Hebrew one
  return waytator_char_is_latin_alnum(shifted) ? shifted : 0;
}

//a Greek keyboard has its question mark, which is a semicolon, where others have the Q, and nothing else tells it is Greek
//but the raised dot on the same key
static gboolean
waytator_key_table_is_greek_q(const WaytatorKeyTable *table,
                              int                     layout)
{
  return waytator_key_table_get(table, layout, 0) == GDK_KEY_semicolon
      && waytator_key_table_get(table, layout, 1) == GDK_KEY_colon
      && waytator_key_table_get(table, layout, 2) == GDK_KEY_periodcentered;
}

//what is printed on a key that types something, 0 when the table doesn't have it
static gunichar
waytator_key_table_get_cap(const WaytatorKeyTable *table,
                           int                     layout,
                           int                     n_layouts)
{
  const gunichar plain = waytator_key_table_get_char(table, layout, 0);
  const gunichar alnum = waytator_key_table_get_alnum(table, layout);

  if (alnum != 0)
    return alnum;

  if (waytator_char_is_foreign(plain) || waytator_key_table_is_greek_q(table, layout)) {
    for (int other = 0; other < n_layouts; other++) {
      const gunichar c = waytator_key_table_get_alnum(table, other);

      if (c != 0)
        return c;
    }

    //a Russian Ж is where a Latin layout has no letter either
    for (int other = 0; other < n_layouts; other++) {
      const gunichar c = waytator_key_table_get_char(table, other, 0);

      if (c != 0 && !waytator_char_is_foreign(c))
        return c;
    }
  }

  return g_unichar_toupper(plain);
}

//a key without a name of ours, "XF86Calculator" or "F5"
static char *
waytator_keyval_spell(guint keyval)
{
  const char *name = gdk_keyval_name(keyval);
  g_auto(GStrv) words = NULL;
  g_autofree char *word = NULL;

  if (keyval == 0 || keyval == GDK_KEY_VoidSymbol || name == NULL)
    return NULL;

  if (g_str_has_prefix(name, "XF86"))
    name += strlen("XF86");
  words = g_strsplit(name, "_", -1);
  word = g_strjoinv(NULL, words);
  return waytator_key_spell(word);
}

//with_shift is left alone unless Shift was only there to type the character
static char *
waytator_press_get_name(guint                   keyval,
                        const WaytatorKeyTable *table,
                        int                     layout,
                        gboolean               *with_shift)
{
  const char *name;
  int n_layouts = 0;
  guint plain;
  gunichar c = waytator_keyval_get_char(keyval);
  gunichar cap;

  for (int i = 0; i < table->n_entries; i++)
    n_layouts = MAX(n_layouts, table->keys[i].group + 1);
  //a key can be the same on every layout and is in the table once then
  layout = n_layouts > 0 ? MAX(layout, 0) % n_layouts : 0;
  plain = waytator_key_table_get(table, layout, 0);

  //the keypad is what Num Lock makes of it, whichever of the two that is
  if (waytator_keyval_is_keypad(keyval)) {
    name = waytator_keyval_get_name(keyval);
    if (name != NULL)
      return g_strdup(name);
    return c != 0 ? waytator_char_spell(c) : waytator_keyval_spell(keyval);
  }

  //without the modifiers, Alt and Print Screen is one of its own otherwise, and so is Ctrl and Pause
  name = waytator_keyval_get_name(plain);
  if (name != NULL)
    return g_strdup(name);
  if (plain != 0 && waytator_keyval_get_char(plain) == 0 && !waytator_keyval_is_modifier(plain))
    return waytator_keyval_spell(plain);

  name = waytator_keyval_get_name(keyval);
  if (name != NULL)
    return g_strdup(name);
  if (c == 0)
    return waytator_keyval_spell(keyval);

  //typed with AltGr, which isn't among the modifiers, so the character is all there is to go by
  if (keyval != plain && keyval != waytator_key_table_get(table, layout, 1)) {
    for (int level = 2; level < 8; level++) {
      if (waytator_key_table_get(table, layout, level) == keyval) {
        *with_shift = FALSE;
        return waytator_char_spell(c);
      }
    }
  }

  cap = waytator_key_table_get_cap(table, layout, n_layouts);
  return waytator_char_spell(cap != 0 ? cap : g_unichar_toupper(c));
}

//in the order they are written in
static const struct {
  const char *name;
  GdkModifierType modifier;
  guint left;
  guint right;
} modifier_keys[] = {
  { "Super", GDK_SUPER_MASK, GDK_KEY_Super_L, GDK_KEY_Super_R },
  { "Ctrl", GDK_CONTROL_MASK, GDK_KEY_Control_L, GDK_KEY_Control_R },
  { "Alt", GDK_ALT_MASK, GDK_KEY_Alt_L, GDK_KEY_Alt_R },
  { "Shift", GDK_SHIFT_MASK, GDK_KEY_Shift_L, GDK_KEY_Shift_R },
};

GdkModifierType
waytator_keyval_get_modifier(guint keyval)
{
  //with Shift down Alt is Meta on many layouts
  if (keyval == GDK_KEY_Meta_L || keyval == GDK_KEY_Meta_R)
    return GDK_ALT_MASK;

  for (guint i = 0; i < G_N_ELEMENTS(modifier_keys); i++) {
    if (keyval == modifier_keys[i].left || keyval == modifier_keys[i].right)
      return modifier_keys[i].modifier;
  }

  return 0;
}

char *
waytator_keys_from_modifiers(GdkModifierType state)
{
  GString *text = g_string_new(NULL);

  for (guint i = 0; i < G_N_ELEMENTS(modifier_keys); i++) {
    if ((state & modifier_keys[i].modifier) != 0)
      g_string_append_printf(text, "%s+", modifier_keys[i].name);
  }

  return g_string_free_and_steal(text);
}

char *
waytator_keys_from_press(guint               keyval,
                         GdkModifierType     state,
                         int                 layout,
                         const GdkKeymapKey *keys,
                         const guint        *keyvals,
                         int                 n_entries)
{
  g_autofree char *before = NULL;
  const WaytatorKeyTable table = { keys, keyvals, keys != NULL && keyvals != NULL ? n_entries : 0 };
  gboolean with_shift = (state & GDK_SHIFT_MASK) != 0;
  g_autofree char *name = NULL;
  GString *text;

  if (waytator_keyval_is_modifier(keyval))
    return NULL;

  name = waytator_press_get_name(keyval, &table, layout, &with_shift);
  if (name == NULL)
    return NULL;

  before = waytator_keys_from_modifiers(state & (GDK_SUPER_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK));
  text = g_string_new(before);
  //most layouts have these two on the keys of Alt and Super as well, and set both
  if ((state & GDK_META_MASK) && !(state & (GDK_ALT_MASK | GDK_SUPER_MASK)))
    g_string_append(text, "Meta+");
  if ((state & GDK_HYPER_MASK) && !(state & GDK_SUPER_MASK))
    g_string_append(text, "Hyper+");
  if (with_shift)
    g_string_append(text, "Shift+");
  g_string_append(text, name);

  return g_string_free_and_steal(text);
}

GdkModifierType
waytator_key_get_modifier(const WaytatorKey *key)
{
  //what Super is called where it isn't Super: printed on it, in Hyprland and in Plasma. these stay on their cap as they are
  static const char *const other_supers[] = { "Win", "Windows", "Logo", "Meta" };

  for (guint i = 0; i < G_N_ELEMENTS(modifier_keys); i++) {
    if (strcmp(modifier_keys[i].name, key->name) == 0)
      return modifier_keys[i].modifier;
  }
  for (guint i = 0; i < G_N_ELEMENTS(other_supers); i++) {
    if (g_ascii_strcasecmp(other_supers[i], key->name) == 0)
      return GDK_SUPER_MASK;
  }

  return 0;
}

//where GDK has the keys that type nothing: F5 and the like, and those with a picture on them
static const struct {
  guint first;
  guint last;
} unprinted_keyvals[] = {
  { GDK_KEY_3270_Duplicate, GDK_KEY_Delete },
  { WAYTATOR_KEYVAL_FIRST_MEDIA, WAYTATOR_KEYVAL_LAST_MEDIA },
  { 0x10081000, 0x100812ff },
};

static void
waytator_keyvals_add(GArray *keyvals,
                     guint   keyval)
{
  for (guint i = 0; i < keyvals->len; i++) {
    if (g_array_index(keyvals, guint, i) == keyval)
      return;
  }

  g_array_append_val(keyvals, keyval);
}

GArray *
waytator_key_get_keyvals(const WaytatorKey *key)
{
  GArray *keyvals = g_array_new(FALSE, FALSE, sizeof(guint));
  const gboolean typed = *key->name != '\0' && *g_utf8_next_char(key->name) == '\0';

  for (guint i = 0; i < G_N_ELEMENTS(modifier_keys); i++) {
    if (strcmp(modifier_keys[i].name, key->name) == 0) {
      waytator_keyvals_add(keyvals, modifier_keys[i].left);
      waytator_keyvals_add(keyvals, modifier_keys[i].right);
      return keyvals;
    }
  }

  if (typed || strcmp(key->name, "Plus") == 0) {
    const gunichar c = typed ? g_utf8_get_char(key->name) : '+';

    waytator_keyvals_add(keyvals, gdk_unicode_to_keyval(g_unichar_tolower(c)));
    //the capital of the dotless i a Turkish keyboard has
    if (c == 'I')
      waytator_keyvals_add(keyvals, GDK_KEY_idotless);
    for (guint i = 0; i < G_N_ELEMENTS(dead_keyvals); i++) {
      if (dead_keyvals[i].accent == c)
        waytator_keyvals_add(keyvals, dead_keyvals[i].keyval);
    }
    for (guint keyval = GDK_KEY_KP_Space; keyval <= GDK_KEY_KP_Equal; keyval++) {
      if (waytator_keyval_get_name(keyval) == NULL && waytator_keyval_get_char(keyval) == c)
        waytator_keyvals_add(keyvals, keyval);
    }
  }

  for (guint i = 0; i < G_N_ELEMENTS(named_keyvals); i++) {
    if (strcmp(named_keyvals[i].name, key->name) == 0)
      waytator_keyvals_add(keyvals, named_keyvals[i].keyval);
  }

  for (guint i = 0; i < G_N_ELEMENTS(unprinted_keyvals) && !typed; i++) {
    for (guint keyval = unprinted_keyvals[i].first; keyval <= unprinted_keyvals[i].last; keyval++) {
      if (!waytator_keyval_is_modifier(keyval)
          && waytator_keyval_get_char(keyval) == 0
          && waytator_keyval_is_called(keyval, key->name))
        waytator_keyvals_add(keyvals, keyval);
    }
  }

  //a second name X has for a key, "Next" for Page Down
  if (keyvals->len == 0) {
    const guint keyval = gdk_keyval_from_name(key->name);

    if (keyval != 0 && keyval != GDK_KEY_VoidSymbol && !waytator_keyval_is_modifier(keyval))
      waytator_keyvals_add(keyvals, keyval);
  }

  return keyvals;
}
