#include "waytator-shortcut-rules.h"

#include <string.h>

void
waytator_shortcut_orders_init(WaytatorShortcutOrders *orders)
{
  memset(orders, 0, sizeof *orders);
}

//nothing is allowed yet
WaytatorShortcutRefusal
waytator_shortcut_orders_set_modifier(WaytatorShortcutOrders  *orders,
                                      WaytatorShortcutModifier modifier,
                                      const uint16_t          *codes,
                                      size_t                   n_codes)
{
  (void) orders;
  (void) modifier;
  (void) codes;
  (void) n_codes;

  return WAYTATOR_SHORTCUT_NOT_A_MODIFIER;
}

WaytatorShortcutRefusal
waytator_shortcut_orders_add(WaytatorShortcutOrders *orders,
                             unsigned                index,
                             unsigned                modifiers,
                             const uint16_t         *codes,
                             size_t                  n_codes)
{
  (void) orders;
  (void) index;
  (void) modifiers;
  (void) codes;
  (void) n_codes;

  return WAYTATOR_SHORTCUT_NOT_A_KEY;
}

WaytatorShortcutRefusal
waytator_shortcut_orders_read(WaytatorShortcutOrders *orders,
                              const char             *line,
                              size_t                  length)
{
  (void) orders;
  (void) line;
  (void) length;

  return WAYTATOR_SHORTCUT_MALFORMED;
}

const char *
waytator_shortcut_refusal_describe(WaytatorShortcutRefusal refusal)
{
  return refusal == WAYTATOR_SHORTCUT_ALLOWED ? "allowed" : "not allowed";
}

//until there is a list of keys that don't, every key does
bool
waytator_shortcut_code_types(unsigned code)
{
  (void) code;

  return true;
}

bool
waytator_shortcut_code_can_modify(unsigned code)
{
  (void) code;

  return false;
}

void
waytator_shortcut_held_init(WaytatorShortcutHeld *held)
{
  memset(held, 0, sizeof *held);
}

void
waytator_shortcut_held_sync(WaytatorShortcutHeld *held,
                            unsigned              keyboard,
                            const uint8_t        *keys,
                            size_t                size)
{
  (void) held;
  (void) keyboard;
  (void) keys;
  (void) size;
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
  (void) orders;
  (void) held;
  (void) keyboard;
  (void) code;
  (void) value;

  return -1;
}
