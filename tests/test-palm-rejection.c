//touches on the image are ignored while a pen is near and for a while after it leaves
#include <glib.h>

#include "waytator-palm-rejection.h"
#include "waytator-types.h"

#define MS G_TIME_SPAN_MILLISECOND
//any moment well after the clock started, so the pen leaving "at 0" can't be confused with it never leaving
#define START (1000 * G_TIME_SPAN_SECOND)

typedef struct {
  WaytatorPalmRejection palm;
} Fixture;

static void
fixture_set_up(Fixture      *fixture,
               gconstpointer data)
{
  (void) data;
  waytator_palm_rejection_init(&fixture->palm);
}

static void
fixture_tear_down(Fixture      *fixture,
                  gconstpointer data)
{
  (void) data;
  waytator_palm_rejection_clear(&fixture->palm);
}

static gboolean
begins_ignored(Fixture *fixture,
               int      sequence,
               gint64   now)
{
  return waytator_palm_rejection_touch_begin(&fixture->palm, GINT_TO_POINTER(sequence), now);
}

static void
test_touch_works_with_no_pen(Fixture      *fixture,
                             gconstpointer data)
{
  (void) data;

  g_assert_false(begins_ignored(fixture, 1, START));
  g_assert_false(waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(1), FALSE));
  g_assert_false(waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(1), TRUE));
}

static void
test_touch_is_ignored_while_the_pen_is_near(Fixture      *fixture,
                                            gconstpointer data)
{
  (void) data;

  waytator_palm_rejection_pen_in(&fixture->palm, START);
  g_assert_true(begins_ignored(fixture, 1, START + 10 * MS));
  //an hour of hovering is still near
  g_assert_true(begins_ignored(fixture, 2, START + 3600 * G_TIME_SPAN_SECOND));
}

static void
test_touch_comes_back_after_the_delay(Fixture      *fixture,
                                      gconstpointer data)
{
  (void) data;

  waytator_palm_rejection_pen_in(&fixture->palm, START);
  waytator_palm_rejection_pen_out(&fixture->palm, START + 100 * MS);

  g_assert_true(begins_ignored(fixture, 1, START + 100 * MS));
  g_assert_true(begins_ignored(fixture, 2, START + 599 * MS));
  g_assert_false(begins_ignored(fixture, 3, START + 600 * MS));
  g_assert_false(begins_ignored(fixture, 4, START + 2000 * MS));
}

static void
test_delay_follows_the_setting(Fixture      *fixture,
                               gconstpointer data)
{
  (void) data;

  fixture->palm.delay_ms = 1500;
  waytator_palm_rejection_pen_in(&fixture->palm, START);
  waytator_palm_rejection_pen_out(&fixture->palm, START);
  g_assert_true(begins_ignored(fixture, 1, START + 1499 * MS));
  g_assert_false(begins_ignored(fixture, 2, START + 1500 * MS));

  //no delay: touch works the moment the pen leaves
  fixture->palm.delay_ms = 0;
  waytator_palm_rejection_pen_in(&fixture->palm, START + 2000 * MS);
  waytator_palm_rejection_pen_out(&fixture->palm, START + 2000 * MS);
  g_assert_false(begins_ignored(fixture, 3, START + 2000 * MS));
}

static void
test_ignored_touch_stays_ignored_until_it_ends(Fixture      *fixture,
                                               gconstpointer data)
{
  gconstpointer palm_sequence = GINT_TO_POINTER(1);

  (void) data;

  waytator_palm_rejection_pen_in(&fixture->palm, START);
  g_assert_true(begins_ignored(fixture, 1, START));
  waytator_palm_rejection_pen_out(&fixture->palm, START + 100 * MS);

  //long after the delay, the palm that landed while the pen was near is still nothing
  g_assert_true(waytator_palm_rejection_touch_event(&fixture->palm, palm_sequence, FALSE));
  g_assert_true(waytator_palm_rejection_touch_event(&fixture->palm, palm_sequence, FALSE));
  g_assert_true(waytator_palm_rejection_touch_event(&fixture->palm, palm_sequence, TRUE));

  //and once it has lifted, a new touch with the same id is a touch like any other
  g_assert_false(begins_ignored(fixture, 1, START + 5000 * MS));
  g_assert_false(waytator_palm_rejection_touch_event(&fixture->palm, palm_sequence, FALSE));
}

static void
test_touch_under_way_is_not_ignored_by_its_later_events(Fixture      *fixture,
                                                        gconstpointer data)
{
  (void) data;

  //a touch that began before the pen came near keeps going here, it's called off by the window instead
  g_assert_false(begins_ignored(fixture, 1, START));
  waytator_palm_rejection_pen_in(&fixture->palm, START + 10 * MS);
  g_assert_false(waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(1), FALSE));
}

static void
test_pen_coming_near_calls_off_touches(Fixture      *fixture,
                                       gconstpointer data)
{
  (void) data;

  g_assert_true(waytator_palm_rejection_pen_in(&fixture->palm, START));
  //hovering on, or the motion that keeps saying it's near, is no new arrival
  g_assert_false(waytator_palm_rejection_pen_in(&fixture->palm, START + 10 * MS));
  g_assert_false(waytator_palm_rejection_pen_in(&fixture->palm, START + 20 * MS));

  waytator_palm_rejection_pen_out(&fixture->palm, START + 30 * MS);
  g_assert_true(waytator_palm_rejection_pen_in(&fixture->palm, START + 2000 * MS));
}

static void
test_flicker_keeps_touch_ignored(Fixture      *fixture,
                                 gconstpointer data)
{
  (void) data;

  //some compositors say the pen left and came back in one go
  waytator_palm_rejection_pen_in(&fixture->palm, START);
  waytator_palm_rejection_pen_out(&fixture->palm, START + 100 * MS);
  waytator_palm_rejection_pen_in(&fixture->palm, START + 100 * MS);
  g_assert_true(begins_ignored(fixture, 1, START + 100 * MS));
  //the delay counts from the last time it left
  waytator_palm_rejection_pen_out(&fixture->palm, START + 1000 * MS);
  g_assert_true(begins_ignored(fixture, 2, START + 1499 * MS));
  g_assert_false(begins_ignored(fixture, 3, START + 1500 * MS));
}

static void
test_off_changes_nothing(Fixture      *fixture,
                         gconstpointer data)
{
  (void) data;

  fixture->palm.enabled = FALSE;
  g_assert_false(waytator_palm_rejection_pen_in(&fixture->palm, START));
  g_assert_false(begins_ignored(fixture, 1, START + 10 * MS));
  waytator_palm_rejection_pen_out(&fixture->palm, START + 20 * MS);
  g_assert_false(begins_ignored(fixture, 2, START + 30 * MS));
}

static void
test_only_touches_let_through_are_down(Fixture      *fixture,
                                       gconstpointer data)
{
  (void) data;

  g_assert_false(begins_ignored(fixture, 1, START));
  g_assert_false(begins_ignored(fixture, 2, START));
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&fixture->palm), ==, 2);
  waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(1), FALSE);
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&fixture->palm), ==, 2);

  //a palm landing with the pen isn't one, and the finger from before the pen is until it lifts
  waytator_palm_rejection_pen_in(&fixture->palm, START + 10 * MS);
  g_assert_true(begins_ignored(fixture, 3, START + 20 * MS));
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&fixture->palm), ==, 2);
  waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(1), TRUE);
  waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(3), TRUE);
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&fixture->palm), ==, 1);
  waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(2), TRUE);
  g_assert_cmpuint(waytator_palm_rejection_touches_down(&fixture->palm), ==, 0);
}

static void
test_switched_off_with_a_palm_down(Fixture      *fixture,
                                   gconstpointer data)
{
  (void) data;

  waytator_palm_rejection_pen_in(&fixture->palm, START);
  g_assert_true(begins_ignored(fixture, 1, START));
  //the palm already down stays nothing, a fresh touch works
  fixture->palm.enabled = FALSE;
  g_assert_true(waytator_palm_rejection_touch_event(&fixture->palm, GINT_TO_POINTER(1), FALSE));
  g_assert_false(begins_ignored(fixture, 2, START + 10 * MS));
}

static void
test_settings_round_trip(Fixture      *fixture,
                         gconstpointer data)
{
  g_autoptr(GKeyFile) key_file = g_key_file_new();
  WaytatorPalmRejection read;

  (void) data;

  fixture->palm.enabled = FALSE;
  fixture->palm.delay_ms = 750;
  waytator_palm_rejection_write(&fixture->palm, key_file);
  g_assert_true(g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection", NULL));
  g_assert_true(g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection_delay", NULL));

  waytator_palm_rejection_init(&read);
  waytator_palm_rejection_read(&read, key_file);
  g_assert_false(read.enabled);
  g_assert_cmpint(read.delay_ms, ==, 750);
  waytator_palm_rejection_clear(&read);
}

static void
test_settings_default_and_out_of_range(Fixture      *fixture,
                                       gconstpointer data)
{
  g_autoptr(GKeyFile) key_file = g_key_file_new();

  (void) data;

  //nothing in the file: on, with the usual delay
  waytator_palm_rejection_read(&fixture->palm, key_file);
  g_assert_true(fixture->palm.enabled);
  g_assert_cmpint(fixture->palm.delay_ms, ==, WAYTATOR_PALM_REJECTION_DELAY_DEFAULT_MS);

  g_key_file_set_integer(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection_delay", -1);
  waytator_palm_rejection_read(&fixture->palm, key_file);
  g_assert_cmpint(fixture->palm.delay_ms, ==, WAYTATOR_PALM_REJECTION_DELAY_DEFAULT_MS);

  g_key_file_set_integer(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection_delay",
                         WAYTATOR_PALM_REJECTION_DELAY_MAX_MS + 1);
  waytator_palm_rejection_read(&fixture->palm, key_file);
  g_assert_cmpint(fixture->palm.delay_ms, ==, WAYTATOR_PALM_REJECTION_DELAY_DEFAULT_MS);

  g_key_file_set_integer(key_file, WAYTATOR_SETTINGS_GROUP, "palm_rejection_delay", 0);
  waytator_palm_rejection_read(&fixture->palm, key_file);
  g_assert_cmpint(fixture->palm.delay_ms, ==, 0);
}

#define ADD(path, test) \
  g_test_add("/palm-rejection/" path, Fixture, NULL, fixture_set_up, test, fixture_tear_down)

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);

  ADD("no-pen", test_touch_works_with_no_pen);
  ADD("pen-near", test_touch_is_ignored_while_the_pen_is_near);
  ADD("delay", test_touch_comes_back_after_the_delay);
  ADD("delay-setting", test_delay_follows_the_setting);
  ADD("ignored-until-it-ends", test_ignored_touch_stays_ignored_until_it_ends);
  ADD("under-way", test_touch_under_way_is_not_ignored_by_its_later_events);
  ADD("arrival", test_pen_coming_near_calls_off_touches);
  ADD("flicker", test_flicker_keeps_touch_ignored);
  ADD("off", test_off_changes_nothing);
  ADD("switched-off", test_switched_off_with_a_palm_down);
  ADD("touches-down", test_only_touches_let_through_are_down);
  ADD("settings-round-trip", test_settings_round_trip);
  ADD("settings-range", test_settings_default_and_out_of_range);

  return g_test_run();
}
