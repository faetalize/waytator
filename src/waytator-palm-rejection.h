#pragma once

#include <glib.h>

G_BEGIN_DECLS

#define WAYTATOR_PALM_REJECTION_DELAY_DEFAULT_MS 500
#define WAYTATOR_PALM_REJECTION_DELAY_MAX_MS 2000

//touches on the image are ignored while a pen is near, and for a while after it leaves, since the hand lifts after
//the pen does. a touch keeps the answer it got when it began until it ends, so a resting palm never comes alive
//halfway through
typedef struct {
  gboolean enabled;
  //how long touches stay ignored once the pen has left, in milliseconds
  int delay_ms;
  gboolean pen_in_range;
  //on the monotonic clock, when the pen last left. only counts once it has left at all
  gboolean pen_has_left;
  gint64 pen_left_at;
  //the touch sequences being ignored, until each of them ends
  GHashTable *ignored;
  //the ones let through, until each of them ends
  GHashTable *let_through;
} WaytatorPalmRejection;

void waytator_palm_rejection_init(WaytatorPalmRejection *palm);
void waytator_palm_rejection_clear(WaytatorPalmRejection *palm);

//a key that is missing or out of range leaves the value it replaces alone
void waytator_palm_rejection_read(WaytatorPalmRejection *palm,
                                  GKeyFile              *key_file);
void waytator_palm_rejection_write(const WaytatorPalmRejection *palm,
                                   GKeyFile                    *key_file);

//TRUE when the pen has just come near, so touches already under way have to be called off
gboolean waytator_palm_rejection_pen_in(WaytatorPalmRejection *palm,
                                        gint64                 now);
void waytator_palm_rejection_pen_out(WaytatorPalmRejection *palm,
                                     gint64                 now);

//TRUE when the touch beginning now is to be ignored, along with the rest of its sequence
gboolean waytator_palm_rejection_touch_begin(WaytatorPalmRejection *palm,
                                             gconstpointer          sequence,
                                             gint64                 now);
//TRUE for a later event of an ignored touch. its end, ends being TRUE, also forgets it
gboolean waytator_palm_rejection_touch_event(WaytatorPalmRejection *palm,
                                             gconstpointer          sequence,
                                             gboolean               ends);
//how many touches that aren't ignored are down
guint waytator_palm_rejection_touches_down(const WaytatorPalmRejection *palm);

G_END_DECLS
