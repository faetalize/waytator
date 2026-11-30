#pragma once

#include <gdk/gdk.h>

G_BEGIN_DECLS

//Ctrl+V, which opens what was copied the way Open does. it can't be reassigned
typedef struct {
  gboolean held;
} WaytatorPasteKey;

gboolean waytator_paste_key_matches(guint           keyval,
                                    GdkModifierType state);
//a press of the key, TRUE when it pastes
gboolean waytator_paste_key_press(WaytatorPasteKey *key);
void waytator_paste_key_release(WaytatorPasteKey *key,
                                guint             keyval);
//the window lost the keyboard, a key let go elsewhere is never heard of
void waytator_paste_key_reset(WaytatorPasteKey *key);

G_END_DECLS
