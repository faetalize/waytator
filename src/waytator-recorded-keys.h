#pragma once

//the shortcuts pressed during a recording, and how they are kept inside its file so that opening it again brings them back.
//needs no display, and any thread can use a list that no other one is using

#include <glib.h>

G_BEGIN_DECLS

//the tag of an mp4 they are in. its text is a line with the version, 1, and then one for each press, in the order of their
//times: <microseconds from the first picture> <text>
#define WAYTATOR_RECORDED_KEYS_TAG "waytator_shortcuts"
//the tag beside it with the rate the recording was made at, a whole number of pictures a second. a recording only has
//pictures for the moments the screen changed, so nothing else in it says how finely its times are to be read, and a shortcut
//on a screen where nothing moved would land seconds from where it was pressed
#define WAYTATOR_RECORDED_RATE_TAG "waytator_rate"

//how many presses a file can have, how many different texts they can have, which is as many shortcuts as can be listened for
//(WAYTATOR_SHORTCUT_MAX_SHORTCUTS), how long the text of one can be in bytes, and the longest tag that is read at all, which
//has room for all of that
#define WAYTATOR_RECORDED_KEYS_MAX 4096
#define WAYTATOR_RECORDED_KEYS_MAX_TEXTS 256
#define WAYTATOR_RECORDED_KEYS_MAX_TEXT 200
#define WAYTATOR_RECORDED_KEYS_MAX_SIZE (1024 * 1024)

typedef struct {
  //in microseconds. since when is up to whoever has the list: g_get_monotonic_time()'s while recording, and from the first
  //picture on in a file and a WaytatorVideoSource
  gint64 time;
  //a shortcut with its label, as waytator_keys_print_with_label writes it
  char *text;
} WaytatorRecordedKey;

//a list of WaytatorRecordedKey, freed with g_array_unref
GArray *waytator_recorded_keys_new(void);
//text is copied
void waytator_recorded_keys_add(GArray     *keys,
                                gint64      time,
                                const char *text);
const WaytatorRecordedKey *waytator_recorded_keys_get(const GArray *keys,
                                                      guint         index);

//the text of the tag, which parses back to the same presses in the order of their times. NULL when there is nothing to
//write. a press waytator_recorded_keys_parse wouldn't take is left out, and so are the last ones when there are more than fit
char *waytator_recorded_keys_print(const GArray *keys);
//what a tag says. the file can come from anyone, so nothing about it is taken for granted: a line that isn't a time from 0
//up to but not including duration, in microseconds, and a text that is valid, short enough, all on one line and has keys in
//it is passed over, and so are what comes after the first WAYTATOR_RECORDED_KEYS_MAX of them and every text that comes after
//WAYTATOR_RECORDED_KEYS_MAX_TEXTS different ones, whether those were any good or not. text can be NULL. never NULL, empty for
//another version or a tag that is too long. sorted by time, the ones at the same time as they were
GArray *waytator_recorded_keys_parse(const char *text,
                                     gint64      duration);

G_END_DECLS
