//pipe2
#define _GNU_SOURCE

#include "waytator-shortcut-listener.h"

#include <errno.h>
#include <fcntl.h>
#include <gdk/gdk.h>
#include <glib-unix.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "waytator-keys.h"
#include "waytator-recorded-keys.h"
#include "waytator-shortcut-rules.h"

//the tests have a helper of their own that reads no keyboard
#ifndef WAYTATOR_SHORTCUT_HELPER
#include "waytator-config.h"
#endif

//what pkexec exits with for itself, see its manual page. anything else is the helper's
#define WAYTATOR_PKEXEC_DISMISSED 126
#define WAYTATOR_PKEXEC_NOT_ALLOWED 127

//a keyboard's keycodes are the kernel's numbers of the keys and this
#define WAYTATOR_KEYCODE_OFFSET 8

struct _WaytatorShortcutListener {
  //what was pressed so far, see waytator-recorded-keys.h
  GArray *pressed;
  //the text of each shortcut by the index the helper knows it by, NULL for one that was left out
  char **texts;
  guint n_texts;
  //what the helper is told, kept because it can take two starts
  GString *lines;

  GSubprocess *process;
  //cancelled when nobody is left to be told that the process ended
  GCancellable *waiting;
  //started through pkexec rather than directly
  gboolean as_root;
  //the helper's input, which it ends with, and what it prints. -1 once they are closed
  int input;
  int output;
  guint output_id;
  //the line that is still coming in, and whether it is too long to be one of the helper's and passed over
  GString *line;
  gboolean skipping;
  //said once, however many lines of it there are
  gboolean garbled;
  gboolean ready;
  //it ended while it was listening
  gboolean broke_off;

  //until it listens or can't
  GTask *start_task;
  GSource *cancel_source;
};

G_DEFINE_QUARK(waytator-shortcut-listener-error-quark, waytator_shortcut_listener_error)

G_GNUC_PRINTF(2, 3)
static gboolean
waytator_shortcut_unusable(GError    **error,
                           const char *format,
                           ...)
{
  g_autofree char *message = NULL;
  va_list args;

  va_start(args, format);
  message = g_strdup_vprintf(format, args);
  va_end(args);
  g_set_error_literal(error, WAYTATOR_SHORTCUT_LISTENER_ERROR, WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE, message);
  return FALSE;
}

//"Click", "RightClick", "ScrollUp" and niri's "MouseBack" and "WheelScrollLeft", but not "ScrollLock"
static gboolean
waytator_shortcut_is_mouse(const char *name)
{
  return g_str_has_suffix(name, "Click")
      || g_str_has_prefix(name, "Mouse")
      || (strstr(name, "Scroll") != NULL && !g_str_equal(name, "ScrollLock"));
}

//the modifiers, as the helper calls them, and the keys they are on
static const struct {
  WaytatorShortcutModifier modifier;
  GdkModifierType mask;
  const char *word;
  guint keyvals[2];
} waytator_shortcut_modifiers[] = {
  { WAYTATOR_SHORTCUT_CTRL, GDK_CONTROL_MASK, "ctrl", { GDK_KEY_Control_L, GDK_KEY_Control_R } },
  { WAYTATOR_SHORTCUT_ALT, GDK_ALT_MASK, "alt", { GDK_KEY_Alt_L, GDK_KEY_Alt_R } },
  { WAYTATOR_SHORTCUT_SHIFT, GDK_SHIFT_MASK, "shift", { GDK_KEY_Shift_L, GDK_KEY_Shift_R } },
  { WAYTATOR_SHORTCUT_SUPER, GDK_SUPER_MASK, "super", { GDK_KEY_Super_L, GDK_KEY_Super_R } },
};

//the modifiers, all WaytatorShortcutModifier that apply, and the one other key of a shortcut, which stays in keys
static gboolean
waytator_shortcut_split(const GArray       *keys,
                        unsigned           *modifiers,
                        const WaytatorKey **key,
                        GError            **error)
{
  *modifiers = 0;
  *key = NULL;

  if (keys->len == 0)
    return waytator_shortcut_unusable(error, "Press or type a shortcut, such as Super+T");

  for (guint i = 0; i < keys->len; i++) {
    const WaytatorKey *each = &g_array_index(keys, WaytatorKey, i);
    const GdkModifierType mask = waytator_key_get_modifier(each);

    if (waytator_shortcut_is_mouse(each->name))
      return waytator_shortcut_unusable(error, "waytator only hears the keyboard here, not the mouse");
    if (i > 0 && !each->joined)
      return waytator_shortcut_unusable(error, "Keys pressed one after the other can't be listened for, only together");

    if (mask == 0) {
      if (*key != NULL)
        return waytator_shortcut_unusable(error, "Only one key can go with Ctrl, Alt, Shift and Super");
      *key = each;
    }
    for (guint j = 0; j < G_N_ELEMENTS(waytator_shortcut_modifiers); j++) {
      if (waytator_shortcut_modifiers[j].mask == mask)
        *modifiers |= waytator_shortcut_modifiers[j].modifier;
    }
  }

  if (*key == NULL)
    return waytator_shortcut_unusable(error, "Add a key to press with it");
  return TRUE;
}

//one key on the keyboard that makes a shortcut, with what has to be held down for it there
typedef struct {
  uint16_t code;
  unsigned modifiers;
  //0 is the likeliest: the first layout before the others, and in each of them what is printed on a key before what it
  //types with Shift
  guint rank;
} WaytatorShortcutPlace;

//what a key of the keyboard is called when it is pressed by itself, the way recording a shortcut writes it down
static gboolean
waytator_shortcut_is_called(const GdkKeymapKey *place,
                            guint               keyval,
                            const char         *name)
{
  g_autofree GdkKeymapKey *places = NULL;
  g_autofree guint *keyvals = NULL;
  g_autofree char *called = NULL;
  int n_entries = 0;

  if (!gdk_display_map_keycode(gdk_display_get_default(), place->keycode, &places, &keyvals, &n_entries))
    n_entries = 0;
  called = waytator_keys_from_press(keyval, 0, place->group, places, keyvals, n_entries);
  return g_strcmp0(called, name) == 0;
}

static void
waytator_shortcut_add_places(GArray     *found,
                             const char *name,
                             guint       keyval,
                             unsigned    modifiers)
{
  g_autofree GdkKeymapKey *places = NULL;
  int n_places = 0;

  if (!gdk_display_map_keyval(gdk_display_get_default(), keyval, &places, &n_places))
    return;

  for (int i = 0; i < n_places; i++) {
    const gboolean called = places[i].level <= 1 && waytator_shortcut_is_called(&places[i], keyval, name);
    WaytatorShortcutPlace place;

    //a character that takes AltGr can't be told apart, that isn't one of the four modifiers
    if (places[i].level > 1 || places[i].keycode <= WAYTATOR_KEYCODE_OFFSET
        || places[i].keycode > G_MAXUINT16)
      continue;

    place.code = (uint16_t) (places[i].keycode - WAYTATOR_KEYCODE_OFFSET);
    //the question mark is on the key of the slash, and takes Shift to press. the 1 of a French keyboard is what its key
    //is called, whatever it types without Shift
    place.modifiers = modifiers | (places[i].level == 1 && !called ? WAYTATOR_SHORTCUT_SHIFT : 0);
    place.rank = (guint) MAX(places[i].group, 0) * 2 + (called ? 0 : 1);
    g_array_append_val(found, place);
  }
}

static int
waytator_shortcut_place_compare(gconstpointer first,
                                gconstpointer second)
{
  const WaytatorShortcutPlace *a = first;
  const WaytatorShortcutPlace *b = second;

  return a->rank < b->rank ? -1 : a->rank > b->rank;
}

//everywhere on the keyboard, on any of its layouts, that a shortcut can be pressed, by rank and never twice the same
static GArray *
waytator_shortcut_find_places(const WaytatorKey *key,
                              unsigned           modifiers)
{
  GArray *found = g_array_new(FALSE, FALSE, sizeof(WaytatorShortcutPlace));
  g_autoptr(GArray) keyvals = waytator_key_get_keyvals(key);

  for (guint i = 0; i < keyvals->len; i++) {
    const guint keyval = g_array_index(keyvals, guint, i);
    const guint capital = gdk_keyval_to_upper(keyval);

    waytator_shortcut_add_places(found, key->name, keyval, modifiers);
    //some layouts only have the Latin letters with Shift
    if (capital != keyval)
      waytator_shortcut_add_places(found, key->name, capital, modifiers);
  }

  g_array_sort(found, waytator_shortcut_place_compare);
  for (guint i = 0; i < found->len; i++) {
    const WaytatorShortcutPlace *kept = &g_array_index(found, WaytatorShortcutPlace, i);

    for (guint j = found->len - 1; j > i; j--) {
      const WaytatorShortcutPlace *other = &g_array_index(found, WaytatorShortcutPlace, j);

      if (other->code == kept->code && other->modifiers == kept->modifiers)
        g_array_remove_index(found, j);
    }
  }
  return found;
}

static void
waytator_shortcut_append_codes(GString        *lines,
                               const uint16_t *codes,
                               size_t          n_codes)
{
  for (size_t i = 0; i < n_codes; i++)
    g_string_append_printf(lines, " %u", codes[i]);
  g_string_append_c(lines, '\n');
}

//one line for the helper, see waytator-shortcut-rules.h
static void
waytator_shortcut_append_order(GString                     *lines,
                               const WaytatorShortcutOrder *order)
{
  const char *separator = "";

  g_string_append_printf(lines, "shortcut %u ", order->index);
  for (guint i = 0; i < G_N_ELEMENTS(waytator_shortcut_modifiers); i++) {
    if ((order->modifiers & waytator_shortcut_modifiers[i].modifier) == 0)
      continue;
    g_string_append_printf(lines, "%s%s", separator, waytator_shortcut_modifiers[i].word);
    separator = "+";
  }
  if (order->modifiers == 0)
    g_string_append_c(lines, '-');
  waytator_shortcut_append_codes(lines, order->codes, order->n_codes);
}

//whether a key types on any of the layouts, by itself or by being held down for the third or fifth character on the others.
//Neo does that with Caps Lock, Canadian Multix with the right Ctrl key, and a layout of Sri Lanka with the left Alt key
static gboolean
waytator_shortcut_key_types(guint keycode)
{
  g_autofree GdkKeymapKey *places = NULL;
  g_autofree guint *keyvals = NULL;
  int n_entries = 0;

  if (!gdk_display_map_keycode(gdk_display_get_default(), keycode, &places, &keyvals, &n_entries))
    return FALSE;

  for (int i = 0; i < n_entries; i++) {
    if (places[i].level == 0
        && ((keyvals[i] >= GDK_KEY_ISO_Lock && keyvals[i] <= GDK_KEY_ISO_Level5_Lock)
            || keyvals[i] == GDK_KEY_Mode_switch
            || gdk_keyval_to_unicode(keyvals[i]) != 0))
      return TRUE;
  }

  return FALSE;
}

//the keys that are Ctrl, Alt, Shift and Super on this keyboard, by what they do and not by where they are, for the many who
//have Ctrl on Caps Lock. a key is asked about by itself, so one that isn't allowed doesn't take the others along. the helper
//goes by keys and not by the layout in use, so one that types on any layout is left out, or letters typed on that one would be
//heard. the right Alt key does on many, and never counts for a letter anyway, see waytator-shortcut-rules.h
static void
waytator_shortcut_add_modifiers(WaytatorShortcutOrders *orders,
                                GString                *lines)
{
  for (guint i = 0; i < G_N_ELEMENTS(waytator_shortcut_modifiers); i++) {
    const guint *keyvals = waytator_shortcut_modifiers[i].keyvals;
    const WaytatorShortcutModifier modifier = waytator_shortcut_modifiers[i].modifier;
    uint16_t codes[WAYTATOR_SHORTCUT_N_MODIFIER_KEYS];
    size_t n_codes = 0;

    for (guint j = 0; j < G_N_ELEMENTS(waytator_shortcut_modifiers[i].keyvals); j++) {
      g_autofree GdkKeymapKey *places = NULL;
      int n_places = 0;

      if (!gdk_display_map_keyval(gdk_display_get_default(), keyvals[j], &places, &n_places))
        continue;

      for (int k = 0; k < n_places && n_codes < G_N_ELEMENTS(codes); k++) {
        WaytatorShortcutOrders probe = *orders;
        gboolean known = FALSE;
        uint16_t code;

        //with Shift, Alt is Meta and Shift can be Caps Lock, which isn't what it is held down for
        if (places[k].level != 0 || places[k].keycode <= WAYTATOR_KEYCODE_OFFSET
            || places[k].keycode > G_MAXUINT16)
          continue;
        code = (uint16_t) (places[k].keycode - WAYTATOR_KEYCODE_OFFSET);
        if (code != KEY_RIGHTALT && waytator_shortcut_key_types(places[k].keycode))
          continue;
        for (size_t l = 0; l < n_codes; l++)
          known |= codes[l] == code;
        if (!known
            && waytator_shortcut_orders_set_modifier(&probe, modifier, &code, 1) == WAYTATOR_SHORTCUT_ALLOWED)
          codes[n_codes++] = code;
      }
    }

    if (n_codes > 0
        && waytator_shortcut_orders_set_modifier(orders, modifier, codes, n_codes) == WAYTATOR_SHORTCUT_ALLOWED) {
      g_string_append_printf(lines, "modifier %s", waytator_shortcut_modifiers[i].word);
      waytator_shortcut_append_codes(lines, codes, n_codes);
    }
  }
}

static gboolean
waytator_shortcut_refused(WaytatorShortcutRefusal refusal,
                          const WaytatorKey      *key,
                          GError                **error)
{
  switch (refusal) {
  case WAYTATOR_SHORTCUT_NEEDS_MODIFIER:
    return waytator_shortcut_unusable(error, "Add Ctrl, Alt or Super. waytator never listens to plain typing");
  case WAYTATOR_SHORTCUT_TOO_MANY:
    return waytator_shortcut_unusable(error, "There are too many shortcuts to listen for them all");
  case WAYTATOR_SHORTCUT_NO_SUCH_MODIFIER:
    return waytator_shortcut_unusable(error, "This keyboard doesn't have every key of it");
  case WAYTATOR_SHORTCUT_ALLOWED:
  case WAYTATOR_SHORTCUT_MALFORMED:
  case WAYTATOR_SHORTCUT_NOT_A_MODIFIER:
  case WAYTATOR_SHORTCUT_NOT_A_KEY:
  default:
    return waytator_shortcut_unusable(error, "%s can't be listened for", waytator_key_get_label(key));
  }
}

//the places of one shortcut from first on that have its rank, as far as the rules let them. returns where the next rank
//starts. refusal is only written when a key is turned down
static guint
waytator_shortcut_add_rank(WaytatorShortcutOrders  *orders,
                           guint                    index,
                           const GArray            *places,
                           guint                    first,
                           WaytatorShortcutRefusal *refusal,
                           gboolean                *added)
{
  const guint rank = g_array_index(places, WaytatorShortcutPlace, first).rank;
  guint end = first;

  while (end < places->len && g_array_index(places, WaytatorShortcutPlace, end).rank == rank)
    end++;

  //the same rank can have some that take Shift and some that don't, which are orders of their own
  for (int shift = 0; shift < 2; shift++) {
    uint16_t codes[WAYTATOR_SHORTCUT_MAX_CODES];
    size_t n_codes = 0;
    unsigned modifiers = 0;

    for (guint i = first; i < end && n_codes < G_N_ELEMENTS(codes); i++) {
      const WaytatorShortcutPlace *place = &g_array_index(places, WaytatorShortcutPlace, i);
      WaytatorShortcutOrders probe = *orders;
      WaytatorShortcutRefusal answer;

      if (((place->modifiers & WAYTATOR_SHORTCUT_SHIFT) != 0) != shift)
        continue;

      //asked about one by one: Home is on the keypad too, whose keys type digits and can't do without a modifier
      answer = waytator_shortcut_orders_add(&probe, index, place->modifiers, &place->code, 1);
      if (answer != WAYTATOR_SHORTCUT_ALLOWED) {
        *refusal = answer;
        continue;
      }
      modifiers = place->modifiers;
      codes[n_codes++] = place->code;
    }

    if (n_codes > 0
        && waytator_shortcut_orders_add(orders, index, modifiers, codes, n_codes) == WAYTATOR_SHORTCUT_ALLOWED)
      *added = TRUE;
  }

  return end;
}

typedef struct {
  GArray *keys;
  const WaytatorKey *key;
  GArray *places;
  guint next;
  WaytatorShortcutRefusal refusal;
  gboolean added;
  GError *error;
  //the way it is written wherever it is kept
  char *text;
} WaytatorShortcutPlan;

static void
waytator_shortcut_plan_clear(gpointer data)
{
  WaytatorShortcutPlan *plan = data;

  g_clear_pointer(&plan->keys, g_array_unref);
  g_clear_pointer(&plan->places, g_array_unref);
  g_clear_error(&plan->error);
  g_clear_pointer(&plan->text, g_free);
}

//the lines that have the helper hear each of the shortcuts, which it knows by where they are in the list. gives an array of
//WaytatorShortcutPlan, one for each, with an error for each that can't be heard
static GArray *
waytator_shortcut_plan(const char *const *shortcuts,
                       guint              n_shortcuts,
                       GString           *lines)
{
  WaytatorShortcutOrders orders;
  GArray *plans = g_array_sized_new(FALSE, TRUE, sizeof(WaytatorShortcutPlan), n_shortcuts);
  guint n_ranks = 0;

  g_array_set_clear_func(plans, waytator_shortcut_plan_clear);
  g_array_set_size(plans, n_shortcuts);
  waytator_shortcut_orders_init(&orders);
  waytator_shortcut_add_modifiers(&orders, lines);

  for (guint i = 0; i < n_shortcuts; i++) {
    WaytatorShortcutPlan *plan = &g_array_index(plans, WaytatorShortcutPlan, i);
    g_autofree char *label = NULL;
    unsigned modifiers;

    plan->keys = waytator_keys_parse_with_label(shortcuts[i], &label);
    plan->text = waytator_keys_print_with_label(plan->keys, label);
    if (!waytator_shortcut_split(plan->keys, &modifiers, &plan->key, &plan->error))
      continue;
    if (strlen(plan->text) > WAYTATOR_RECORDED_KEYS_MAX_TEXT) {
      waytator_shortcut_unusable(&plan->error, "The label is too long");
      continue;
    }
    if (i >= WAYTATOR_SHORTCUT_MAX_SHORTCUTS) {
      waytator_shortcut_refused(WAYTATOR_SHORTCUT_TOO_MANY, plan->key, &plan->error);
      continue;
    }

    plan->places = waytator_shortcut_find_places(plan->key, modifiers);
    if (plan->places->len == 0)
      waytator_shortcut_unusable(&plan->error, "This keyboard has no %s key", waytator_key_get_label(plan->key));
    else
      n_ranks = MAX(n_ranks, g_array_index(plan->places, WaytatorShortcutPlace, plan->places->len - 1).rank + 1);
  }

  //a press that could be two of them is the one that was ordered first. the same key is an A on one layout and a Q on
  //another, so the likeliest places of all of them go before any less likely one
  for (guint rank = 0; rank < n_ranks; rank++) {
    for (guint i = 0; i < plans->len; i++) {
      WaytatorShortcutPlan *plan = &g_array_index(plans, WaytatorShortcutPlan, i);

      if (plan->error == NULL && plan->next < plan->places->len
          && g_array_index(plan->places, WaytatorShortcutPlace, plan->next).rank == rank)
        plan->next = waytator_shortcut_add_rank(&orders, i, plan->places, plan->next, &plan->refusal, &plan->added);
    }
  }

  for (guint i = 0; i < plans->len; i++) {
    WaytatorShortcutPlan *plan = &g_array_index(plans, WaytatorShortcutPlan, i);

    if (plan->error == NULL && !plan->added)
      waytator_shortcut_refused(plan->refusal, plan->key, &plan->error);
  }

  for (size_t i = 0; i < orders.n_shortcuts; i++)
    waytator_shortcut_append_order(lines, &orders.shortcuts[i]);
  g_string_append(lines, "go\n");
  return plans;
}

gboolean
waytator_shortcut_listener_check(const char *shortcut,
                                 GError    **error)
{
  g_autoptr(GString) lines = g_string_new(NULL);
  g_autoptr(GArray) plans = waytator_shortcut_plan(&shortcut, 1, lines);
  WaytatorShortcutPlan *plan = &g_array_index(plans, WaytatorShortcutPlan, 0);

  if (plan->error == NULL)
    return TRUE;

  g_propagate_error(error, g_steal_pointer(&plan->error));
  return FALSE;
}

gboolean
waytator_shortcut_listener_is_same(const char *first,
                                   const char *second)
{
  g_autoptr(GArray) first_keys = waytator_keys_parse_with_label(first, NULL);
  g_autoptr(GArray) second_keys = waytator_keys_parse_with_label(second, NULL);
  const WaytatorKey *first_key;
  const WaytatorKey *second_key;
  unsigned first_modifiers;
  unsigned second_modifiers;

  return waytator_shortcut_split(first_keys, &first_modifiers, &first_key, NULL)
      && waytator_shortcut_split(second_keys, &second_modifiers, &second_key, NULL)
      && first_modifiers == second_modifiers
      && g_str_equal(first_key->name, second_key->name);
}

static void waytator_shortcut_listener_run(WaytatorShortcutListener *listener,
                                           gboolean                  as_root);

static void
waytator_shortcut_close(int *fd)
{
  if (*fd >= 0)
    close(*fd);
  *fd = -1;
}

//lets go of the helper, which ends with its input. one that is still waiting for the password is pkexec, which has to be
//told, and takes the prompt off the screen as it goes. once it is the helper it belongs to root and can't be
static void
waytator_shortcut_listener_let_go(WaytatorShortcutListener *listener)
{
  g_clear_handle_id(&listener->output_id, g_source_remove);
  waytator_shortcut_close(&listener->input);
  waytator_shortcut_close(&listener->output);
  if (listener->waiting != NULL)
    g_cancellable_cancel(listener->waiting);
  g_clear_object(&listener->waiting);
  if (listener->process != NULL && !listener->ready)
    g_subprocess_send_signal(listener->process, SIGTERM);
  g_clear_object(&listener->process);
}

void
waytator_shortcut_listener_free(WaytatorShortcutListener *listener)
{
  if (listener == NULL)
    return;

  waytator_shortcut_listener_let_go(listener);
  if (listener->cancel_source != NULL)
    g_source_destroy(listener->cancel_source);
  g_clear_pointer(&listener->cancel_source, g_source_unref);
  g_clear_object(&listener->start_task);
  for (guint i = 0; i < listener->n_texts; i++)
    g_free(listener->texts[i]);
  g_free(listener->texts);
  g_string_free(listener->lines, TRUE);
  g_string_free(listener->line, TRUE);
  g_array_unref(listener->pressed);
  g_free(listener);
}

//it can't listen. the listener is gone after this, and whoever started it is told
static void
waytator_shortcut_listener_fail(WaytatorShortcutListener *listener,
                                GError                   *error)
{
  GTask *task = g_steal_pointer(&listener->start_task);

  waytator_shortcut_listener_free(listener);
  g_task_return_error(task, error);
  g_object_unref(task);
}

//it listens, and belongs to whoever started it from here on, who can free it before this returns
static void
waytator_shortcut_listener_started(WaytatorShortcutListener *listener)
{
  GTask *task = g_steal_pointer(&listener->start_task);

  if (listener->cancel_source != NULL)
    g_source_destroy(listener->cancel_source);
  g_clear_pointer(&listener->cancel_source, g_source_unref);
  g_task_return_pointer(task, listener, (GDestroyNotify) waytator_shortcut_listener_free);
  g_object_unref(task);
}

static gboolean
waytator_shortcut_listener_cancelled(GCancellable *cancellable,
                                     gpointer      user_data)
{
  GError *error = NULL;

  g_cancellable_set_error_if_cancelled(cancellable, &error);
  waytator_shortcut_listener_fail(user_data, error);
  return G_SOURCE_REMOVE;
}

//"<time> <index>", or "ready" before any of those. nothing else is taken from it
static gboolean
waytator_shortcut_listener_take_line(WaytatorShortcutListener *listener,
                                     const char               *line)
{
  g_auto(GStrv) words = NULL;
  guint64 time;
  guint64 index;

  if (!listener->ready) {
    listener->ready = g_str_equal(line, "ready");
    return listener->ready;
  }

  words = g_strsplit(line, " ", 3);
  if (g_strv_length(words) != 2
      || !g_ascii_string_to_unsigned(words[0], 10, 0, G_MAXINT64, &time, NULL)
      || !g_ascii_string_to_unsigned(words[1], 10, 0, G_MAXUINT, &index, NULL)
      || index >= listener->n_texts || listener->texts[index] == NULL)
    return FALSE;

  waytator_recorded_keys_add(listener->pressed, (gint64) time, listener->texts[index]);
  return TRUE;
}

static void
waytator_shortcut_listener_take(WaytatorShortcutListener *listener,
                                const char               *data,
                                gsize                     length)
{
  for (gsize i = 0; i < length; i++) {
    gboolean good;

    if (data[i] != '\n') {
      if (listener->line->len < WAYTATOR_SHORTCUT_MAX_LINE)
        g_string_append_c(listener->line, data[i]);
      else
        listener->skipping = TRUE;
      continue;
    }

    //a line with a 0 in it is shorter than it was
    good = !listener->skipping && strlen(listener->line->str) == listener->line->len
        && waytator_shortcut_listener_take_line(listener, listener->line->str);
    if (!good && !listener->garbled) {
      listener->garbled = TRUE;
      g_warning("The shortcut helper said something that makes no sense");
    }
    g_string_truncate(listener->line, 0);
    listener->skipping = FALSE;
  }
}

//whatever has arrived so far, without waiting for more. FALSE once there won't be any
static gboolean
waytator_shortcut_listener_read(WaytatorShortcutListener *listener)
{
  char data[4096];

  while (listener->output >= 0) {
    const ssize_t length = read(listener->output, data, sizeof data);

    if (length < 0 && errno == EINTR)
      continue;
    if (length < 0 && errno == EAGAIN)
      return TRUE;
    if (length <= 0)
      break;
    waytator_shortcut_listener_take(listener, data, (gsize) length);
  }

  listener->broke_off |= listener->ready && listener->output >= 0;
  return FALSE;
}

static gboolean
waytator_shortcut_listener_readable(int          fd,
                                    GIOCondition condition,
                                    gpointer     user_data)
{
  WaytatorShortcutListener *listener = user_data;
  const gboolean more = waytator_shortcut_listener_read(listener);

  (void) fd;
  (void) condition;

  //what it exited with says more than its silence does, and comes on its own
  if (!more)
    listener->output_id = 0;
  if (listener->ready && listener->start_task != NULL)
    waytator_shortcut_listener_started(listener);
  return more ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

//why the helper ended before it listened
static GError *
waytator_shortcut_listener_describe_exit(const WaytatorShortcutListener *listener)
{
  const int status = g_subprocess_get_if_exited(listener->process) ? g_subprocess_get_exit_status(listener->process) : -1;

  if (listener->as_root && status == WAYTATOR_PKEXEC_DISMISSED)
    return g_error_new_literal(G_IO_ERROR, G_IO_ERROR_CANCELLED, "The password prompt was dismissed");
  if (listener->as_root && status == WAYTATOR_PKEXEC_NOT_ALLOWED)
    return g_error_new_literal(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                               WAYTATOR_SHORTCUT_LISTENER_ERROR_NOT_ALLOWED,
                               "Listening for shortcuts wasn't allowed: the password was wrong, or no polkit agent is running to ask for it");
  if (status == WAYTATOR_SHORTCUT_EXIT_NO_KEYBOARD)
    return g_error_new_literal(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                               WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_KEYBOARD,
                               "No keyboard was found to listen for shortcuts on");
  return g_error_new(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                     WAYTATOR_SHORTCUT_LISTENER_ERROR_FAILED,
                     status == WAYTATOR_SHORTCUT_EXIT_REFUSED ? "The shortcut helper refused the shortcuts it was given"
                                                              : "The shortcut helper stopped before it could listen");
}

static void
waytator_shortcut_listener_ended(GObject      *source_object,
                                 GAsyncResult *result,
                                 gpointer      user_data)
{
  WaytatorShortcutListener *listener = user_data;
  g_autoptr(GError) error = NULL;

  //the listener let go of it, and may be gone itself
  if (!g_subprocess_wait_finish(G_SUBPROCESS(source_object), result, &error))
    return;

  waytator_shortcut_listener_read(listener);
  if (listener->ready) {
    g_warning("The shortcut helper stopped, no more shortcuts will be on the recording");
    if (listener->start_task != NULL)
      waytator_shortcut_listener_started(listener);
    return;
  }

  if (!listener->as_root && g_subprocess_get_if_exited(listener->process)
      && g_subprocess_get_exit_status(listener->process) == WAYTATOR_SHORTCUT_EXIT_NO_ACCESS) {
    waytator_shortcut_listener_run(listener, TRUE);
    return;
  }

  waytator_shortcut_listener_fail(listener, waytator_shortcut_listener_describe_exit(listener));
}

//its input already has every order in it when it starts, so nothing is ever written to a helper that has gone
static gboolean
waytator_shortcut_listener_make_pipes(WaytatorShortcutListener *listener,
                                      int                      *child_input,
                                      int                      *child_output)
{
  int input[2];
  int output[2];
  ssize_t written;

  //a socket has room for the longest orders there can be. a pipe has it too, but not for somebody with many of them open
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, input) != 0)
    return FALSE;
  *child_input = input[0];
  listener->input = input[1];
  if (pipe2(output, O_CLOEXEC) != 0)
    return FALSE;
  *child_output = output[1];
  listener->output = output[0];

  //only this side of each doesn't wait
  if (!g_unix_set_fd_nonblocking(input[0], FALSE, NULL) || !g_unix_set_fd_nonblocking(output[0], TRUE, NULL))
    return FALSE;

  written = write(listener->input, listener->lines->str, listener->lines->len);
  //some of it doesn't count as a failure there
  if (written >= 0 && (gsize) written < listener->lines->len)
    errno = ENOBUFS;
  return written == (ssize_t) listener->lines->len;
}

//starts the helper, directly or through pkexec, which asks for the password
static void
waytator_shortcut_listener_run(WaytatorShortcutListener *listener,
                               gboolean                  as_root)
{
  //without its internal agent pkexec never asks in the terminal waytator was started from, where nobody would look
  const char *const with_pkexec[] = { "pkexec", "--disable-internal-agent", WAYTATOR_SHORTCUT_HELPER, NULL };
  //the first start is only to see whether the user may read the keyboards, and it complains when not
  g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(as_root ? G_SUBPROCESS_FLAGS_NONE
                                                                              : G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  g_autoptr(GError) error = NULL;
  int child_input = -1;
  int child_output = -1;

  waytator_shortcut_listener_let_go(listener);
  g_string_truncate(listener->line, 0);
  listener->skipping = FALSE;
  listener->as_root = as_root;
  if (!waytator_shortcut_listener_make_pipes(listener, &child_input, &child_output)) {
    const int code = errno;

    waytator_shortcut_close(&child_input);
    waytator_shortcut_close(&child_output);
    waytator_shortcut_listener_fail(listener,
                                    g_error_new(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                                                WAYTATOR_SHORTCUT_LISTENER_ERROR_FAILED,
                                                "Could not talk to the shortcut helper: %s",
                                                g_strerror(code)));
    return;
  }

  g_subprocess_launcher_take_stdin_fd(launcher, child_input);
  g_subprocess_launcher_take_stdout_fd(launcher, child_output);
  listener->process = g_subprocess_launcher_spawnv(launcher, as_root ? with_pkexec : with_pkexec + 2, &error);
  if (listener->process == NULL) {
    const gboolean missing = g_error_matches(error, G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT)
                          || g_error_matches(error, G_SPAWN_ERROR, G_SPAWN_ERROR_ACCES);
    GError *reason;

    if (missing && as_root)
      reason = g_error_new_literal(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                                   WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_PKEXEC,
                                   "Listening for shortcuts takes pkexec, which isn't installed. It comes with polkit");
    else if (missing)
      reason = g_error_new_literal(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                                   WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_HELPER,
                                   "The program that listens for shortcuts is missing: " WAYTATOR_SHORTCUT_HELPER);
    else
      reason = g_error_new(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                           WAYTATOR_SHORTCUT_LISTENER_ERROR_FAILED,
                           "Could not start the shortcut helper: %s",
                           error->message);
    waytator_shortcut_listener_fail(listener, reason);
    return;
  }

  listener->output_id = g_unix_fd_add(listener->output,
                                      G_IO_IN | G_IO_HUP | G_IO_ERR,
                                      waytator_shortcut_listener_readable,
                                      listener);
  listener->waiting = g_cancellable_new();
  g_subprocess_wait_async(listener->process, listener->waiting, waytator_shortcut_listener_ended, listener);
}

void
waytator_shortcut_listener_start_async(const char *const  *shortcuts,
                                       GCancellable       *cancellable,
                                       GAsyncReadyCallback callback,
                                       gpointer            user_data)
{
  const guint n_shortcuts = g_strv_length((char **) shortcuts);
  GString *lines = g_string_new(NULL);
  g_autoptr(GArray) plans = waytator_shortcut_plan(shortcuts, n_shortcuts, lines);
  WaytatorShortcutListener *listener = g_new0(WaytatorShortcutListener, 1);
  guint n_usable = 0;

  listener->pressed = waytator_recorded_keys_new();
  listener->texts = g_new0(char *, n_shortcuts);
  listener->n_texts = n_shortcuts;
  listener->lines = lines;
  listener->line = g_string_new(NULL);
  listener->input = -1;
  listener->output = -1;
  listener->start_task = g_task_new(NULL, cancellable, callback, user_data);
  g_task_set_source_tag(listener->start_task, waytator_shortcut_listener_start_async);

  for (guint i = 0; i < n_shortcuts; i++) {
    WaytatorShortcutPlan *plan = &g_array_index(plans, WaytatorShortcutPlan, i);

    if (plan->error == NULL) {
      listener->texts[i] = g_steal_pointer(&plan->text);
      n_usable++;
    } else {
      g_warning("Leaving out the shortcut \"%s\": %s", shortcuts[i], plan->error->message);
    }
  }

  if (n_usable == 0) {
    waytator_shortcut_listener_fail(listener,
                                    g_error_new_literal(WAYTATOR_SHORTCUT_LISTENER_ERROR,
                                                        WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE,
                                                        "None of the shortcuts in the preferences can be listened for on this keyboard"));
    return;
  }

  if (cancellable != NULL) {
    listener->cancel_source = g_cancellable_source_new(cancellable);
    g_source_set_callback(listener->cancel_source, G_SOURCE_FUNC(waytator_shortcut_listener_cancelled), listener, NULL);
    g_source_attach(listener->cancel_source, NULL);
  }
  waytator_shortcut_listener_run(listener, FALSE);
}

WaytatorShortcutListener *
waytator_shortcut_listener_start_finish(GAsyncResult *result,
                                        GError      **error)
{
  g_return_val_if_fail(g_task_is_valid(result, NULL), NULL);

  return g_task_propagate_pointer(G_TASK(result), error);
}

gboolean
waytator_shortcut_listener_broke_off(const WaytatorShortcutListener *listener)
{
  return listener->broke_off;
}

gboolean
waytator_shortcut_listener_was_prompted(const WaytatorShortcutListener *listener)
{
  return listener->as_root;
}

GArray *
waytator_shortcut_listener_stop(WaytatorShortcutListener *listener)
{
  GArray *pressed;

  waytator_shortcut_listener_read(listener);
  waytator_shortcut_listener_let_go(listener);
  pressed = listener->pressed;
  listener->pressed = waytator_recorded_keys_new();
  return pressed;
}
