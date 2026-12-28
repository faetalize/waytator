//the shortcuts of a recording written into its file and read from one that can have anything in it
#include <glib.h>
#include <string.h>

#include "waytator-recorded-keys.h"

#define SECOND G_GINT64_CONSTANT(1000000)

//a list as lines of its own, for comparing
static char *
test_list(const GArray *keys)
{
  GString *text = g_string_new(NULL);

  for (guint i = 0; i < keys->len; i++) {
    const WaytatorRecordedKey *key = waytator_recorded_keys_get(keys, i);

    g_string_append_printf(text, "%" G_GINT64_FORMAT "|%s;", key->time, key->text);
  }

  return g_string_free_and_steal(text);
}

#define assert_parses(text, duration, expected)                                \
  G_STMT_START {                                                               \
    g_autoptr(GArray) parsed = waytator_recorded_keys_parse((text), (duration)); \
    g_autofree char *list = test_list(parsed);                                 \
    g_assert_cmpstr(list, ==, (expected));                                     \
  } G_STMT_END

static void
test_written_and_read(void)
{
  g_autoptr(GArray) keys = waytator_recorded_keys_new();
  g_autofree char *text = NULL;

  //not in order, and two at once
  waytator_recorded_keys_add(keys, 2500000, "Super+T: Open terminal");
  waytator_recorded_keys_add(keys, 0, "Ctrl+:: Zoom");
  waytator_recorded_keys_add(keys, 2500000, "Ctrl+K Ctrl+S: Sauvegarder l'été");
  waytator_recorded_keys_add(keys, 1234567, "Escape");
  text = waytator_recorded_keys_print(keys);
  g_assert_cmpstr(text, ==,
                  "1\n"
                  "0 Ctrl+:: Zoom\n"
                  "1234567 Escape\n"
                  "2500000 Super+T: Open terminal\n"
                  "2500000 Ctrl+K Ctrl+S: Sauvegarder l'été");
  assert_parses(text, 10 * SECOND,
                "0|Ctrl+:: Zoom;1234567|Escape;2500000|Super+T: Open terminal;"
                "2500000|Ctrl+K Ctrl+S: Sauvegarder l'été;");
}

static void
test_nothing_to_write(void)
{
  g_autoptr(GArray) keys = waytator_recorded_keys_new();
  g_autofree char *long_label = g_strnfill(WAYTATOR_RECORDED_KEYS_MAX_TEXT, 'a');
  g_autofree char *too_long = g_strconcat("Super+T: ", long_label, NULL);

  g_assert_null(waytator_recorded_keys_print(NULL));
  g_assert_null(waytator_recorded_keys_print(keys));

  //what couldn't be read again isn't written
  waytator_recorded_keys_add(keys, -1, "Super+T");
  waytator_recorded_keys_add(keys, 1, "");
  waytator_recorded_keys_add(keys, 1, NULL);
  waytator_recorded_keys_add(keys, 1, "  ");
  waytator_recorded_keys_add(keys, 1, "Super+T: \xff");
  waytator_recorded_keys_add(keys, 1, "Super+T: Open\n2 Super+Q: Quit");
  waytator_recorded_keys_add(keys, 1, too_long);
  g_assert_null(waytator_recorded_keys_print(keys));
}

static void
test_anything_in_a_file(void)
{
  g_autofree char *long_label = g_strnfill(WAYTATOR_RECORDED_KEYS_MAX_TEXT - strlen("Super+T: "), 'a');
  g_autofree char *longest = g_strconcat("1\n5 Super+T: ", long_label, NULL);
  g_autofree char *too_long = g_strconcat("1\n5 Super+T: ", long_label, "a\n6 Super+Q", NULL);
  g_autofree char *whole = g_strconcat("5|Super+T: ", long_label, ";", NULL);
  //too long as it is there, though most of it is room
  g_autofree char *room = g_strnfill(WAYTATOR_RECORDED_KEYS_MAX_TEXT, ' ');
  g_autofree char *roomy = g_strconcat("1\n5 Super+T:", room, "a\n6 Super+Q", NULL);
  //each of these is written with a word of its own, which makes it more than fits
  g_autoptr(GString) grows = g_string_new("1\n5 ");

  assert_parses(NULL, SECOND, "");
  assert_parses("", SECOND, "");
  assert_parses("1", SECOND, "");
  assert_parses("1\n", SECOND, "");
  assert_parses("1\n\n\n", SECOND, "");
  //another version, or no version
  assert_parses("2\n5 Super+T", SECOND, "");
  assert_parses("10\n5 Super+T", SECOND, "");
  assert_parses("1 \n5 Super+T", SECOND, "");
  assert_parses("5 Super+T", SECOND, "");

  //one line that is no good leaves the others
  assert_parses("1\n5 Super+T\nnonsense\n \n7\n8 \n9  \nx Super+A\n-3 Super+A\n+3 Super+A\n 3 Super+A\n0x3 Super+A\n3.5 Super+A\n"
                "99999999999999999999999 Super+A\n9223372036854775807 Super+A\n10 Super+Q\n",
                SECOND,
                "5|Super+T;10|Super+Q;");
  assert_parses("1\n5 Super+T: a\tb\n6 Super+\x01\n7 Super+T\r\n8 Super+\xff\n9 Super+Q: \xc3\n10 Escape", SECOND, "10|Escape;");
  //written the one way
  assert_parses("1\n5 super + t:  open   it ", SECOND, "5|Super+T: open it;");
  //sorted, and the ones at the same time as they were
  assert_parses("1\n9 C\n5 B\n5 A\n0 D", SECOND, "0|D;5|B;5|A;9|C;");

  //only while the video lasts
  assert_parses("1\n999999 A\n1000000 B\n1000001 C", SECOND, "999999|A;");
  assert_parses("1\n0 A", 1, "0|A;");
  assert_parses("1\n0 A", 0, "");
  assert_parses("1\n0 A", -5, "");

  assert_parses(longest, SECOND, whole);
  assert_parses(too_long, SECOND, "6|Super+Q;");
  assert_parses(roomy, SECOND, "6|Super+Q;");
  for (int i = 0; i < 40; i++)
    g_string_append(grows, "⌫ ");
  assert_parses(grows->str, SECOND, "");
}

static void
test_too_many(void)
{
  g_autoptr(GArray) keys = waytator_recorded_keys_new();
  g_autoptr(GArray) parsed = NULL;
  g_autoptr(GString) more = g_string_new("1");
  g_autofree char *text = NULL;
  g_autofree char *label = g_strnfill(WAYTATOR_RECORDED_KEYS_MAX_TEXT - strlen("Super+T: "), 'a');
  g_autofree char *longest = g_strconcat("Super+T: ", label, NULL);

  //the longest there can be, late in a very long recording. the first ones are kept
  for (int i = WAYTATOR_RECORDED_KEYS_MAX * 2; i > 0; i--)
    waytator_recorded_keys_add(keys, G_GINT64_CONSTANT(1000000000000000000) + i, longest);
  text = waytator_recorded_keys_print(keys);
  g_assert_cmpuint(strlen(text), <=, WAYTATOR_RECORDED_KEYS_MAX_SIZE);
  parsed = waytator_recorded_keys_parse(text, G_MAXINT64);
  g_assert_cmpuint(parsed->len, ==, WAYTATOR_RECORDED_KEYS_MAX);
  g_assert_cmpint(waytator_recorded_keys_get(parsed, 0)->time, ==, G_GINT64_CONSTANT(1000000000000000001));
  g_assert_cmpstr(waytator_recorded_keys_get(parsed, 0)->text, ==, longest);

  g_clear_pointer(&parsed, g_array_unref);
  for (int i = 0; i < WAYTATOR_RECORDED_KEYS_MAX + 10; i++)
    g_string_append_printf(more, "\n%d A", i);
  parsed = waytator_recorded_keys_parse(more->str, SECOND);
  g_assert_cmpuint(parsed->len, ==, WAYTATOR_RECORDED_KEYS_MAX);

  //a tag that is too long isn't read at all
  g_clear_pointer(&parsed, g_array_unref);
  g_string_assign(more, "1\n5 A");
  while (more->len < WAYTATOR_RECORDED_KEYS_MAX_SIZE)
    g_string_append_c(more, '\n');
  assert_parses(more->str, SECOND, "5|A;");
  g_string_append_c(more, '\n');
  assert_parses(more->str, SECOND, "");
}

//a recording has no more different shortcuts than waytator can listen for. each has letters to measure and draw, so a file made
//to have thousands of them would keep whoever opens it waiting
static void
test_too_many_different(void)
{
  g_autoptr(GString) text = g_string_new("1");
  g_autoptr(GArray) keys = NULL;
  g_autoptr(GArray) parsed = NULL;
  g_autoptr(GArray) again = NULL;
  g_autoptr(GHashTable) different = g_hash_table_new(g_str_hash, g_str_equal);
  g_autofree char *written = NULL;

  for (int i = 0; i < 1000; i++)
    g_string_append_printf(text, "\n%d Super+T: %d\n%d Super+T: 0", 2 * i, i, 2 * i + 1);
  parsed = waytator_recorded_keys_parse(text->str, SECOND);
  for (guint i = 0; i < parsed->len; i++)
    g_hash_table_add(different, waytator_recorded_keys_get(parsed, i)->text);
  g_assert_cmpuint(g_hash_table_size(different), ==, WAYTATOR_RECORDED_KEYS_MAX_TEXTS);
  //one that was there before still counts after the last new one
  g_assert_cmpuint(parsed->len, ==, 1000 + WAYTATOR_RECORDED_KEYS_MAX_TEXTS);
  g_assert_cmpstr(waytator_recorded_keys_get(parsed, 2 * WAYTATOR_RECORDED_KEYS_MAX_TEXTS - 2)->text, ==, "Super+T: 255");

  //and no more than that is written
  keys = waytator_recorded_keys_new();
  for (int i = 0; i < 1000; i++) {
    g_autofree char *each = g_strdup_printf("Super+T: %d", i);

    waytator_recorded_keys_add(keys, i, each);
  }
  written = waytator_recorded_keys_print(keys);
  again = waytator_recorded_keys_parse(written, SECOND);
  g_assert_cmpuint(again->len, ==, WAYTATOR_RECORDED_KEYS_MAX_TEXTS);
  g_assert_cmpuint(strlen(strrchr(written, '\n')), ==, strlen("\n255 Super+T: 255"));
}

//whatever a tag says, what is taken from it is in order, inside the video, and written back as it is
static void
test_any_bytes(void)
{
  static const char *const parts[] = {
    "1", "\n", " ", "5", "900", "-", "Super+T", ": ", "Open", "+", ":", "\xff", "\xc3", "\r", "é", "⌫", "1\n", "\n7 ", "99999999999999999999",
  };

  for (int run = 0; run < 50000; run++) {
    g_autoptr(GString) text = g_string_new(run % 8 != 0 ? "1\n" : NULL);
    g_autoptr(GArray) keys = NULL;
    g_autoptr(GArray) again = NULL;
    g_autofree char *written = NULL;
    g_autofree char *list = NULL;
    g_autofree char *list_again = NULL;
    const int n = g_test_rand_int_range(0, 16);
    gint64 last = 0;

    for (int i = 0; i < n; i++)
      g_string_append(text, parts[g_test_rand_int_range(0, G_N_ELEMENTS(parts))]);

    keys = waytator_recorded_keys_parse(text->str, 1000);
    for (guint i = 0; i < keys->len; i++) {
      const WaytatorRecordedKey *key = waytator_recorded_keys_get(keys, i);

      g_assert_cmpint(key->time, >=, last);
      g_assert_cmpint(key->time, <, 1000);
      g_assert_true(g_utf8_validate(key->text, -1, NULL));
      g_assert_cmpuint(strlen(key->text), >, 0);
      last = key->time;
    }

    written = waytator_recorded_keys_print(keys);
    again = waytator_recorded_keys_parse(written, 1000);
    list = test_list(keys);
    list_again = test_list(again);
    g_assert_cmpstr(list_again, ==, list);
  }
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/recorded-keys/written-and-read", test_written_and_read);
  g_test_add_func("/recorded-keys/nothing-to-write", test_nothing_to_write);
  g_test_add_func("/recorded-keys/anything-in-a-file", test_anything_in_a_file);
  g_test_add_func("/recorded-keys/too-many", test_too_many);
  g_test_add_func("/recorded-keys/too-many-different", test_too_many_different);
  g_test_add_func("/recorded-keys/any-bytes", test_any_bytes);
  return g_test_run();
}
