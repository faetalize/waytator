//the shortcuts of a recording as they show on the video
#include <glib.h>

#include "waytator-annotate.h"
#include "waytator-recorded-keys.h"
#include "waytator-recorded-objects.h"
#include "waytator-stroke.h"
#include "waytator-video-object.h"

#define MS(ms) ((gint64) (ms) * 1000)

//a recording where nothing on the screen changed after the first picture
static WaytatorVideoFrames *
test_frames(int    rate,
            gint64 length)
{
  WaytatorVideoFrames *frames = waytator_video_frames_new(1);

  frames->keyframe[0] = TRUE;
  frames->duration = length;
  frames->rate_num = rate;
  frames->rate_den = 1;
  return frames;
}

typedef struct {
  gint64 time;
  const char *text;
} TestPress;

//what shows when, as text
static char *
test_shown(const TestPress *presses,
           guint            n_presses,
           int              rate,
           gint64           length)
{
  g_autoptr(WaytatorVideoFrames) frames = test_frames(rate, length);
  g_autoptr(GArray) keys = waytator_recorded_keys_new();
  g_autoptr(GArray) objects = NULL;
  GString *shown = g_string_new(NULL);

  for (guint i = 0; i < n_presses; i++)
    waytator_recorded_keys_add(keys, presses[i].time, presses[i].text);
  objects = waytator_recorded_objects_new(keys, frames, 1920, 1080, NULL);

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);
    const WaytatorStroke *stroke = waytator_video_object_get_stroke(placed->object);

    g_assert_cmpint(stroke->tool, ==, WAYTATOR_TOOL_KEYS);
    g_assert_cmpint(placed->start, <, placed->end);
    g_string_append_printf(shown, "%s%s %" G_GINT64_FORMAT "-%" G_GINT64_FORMAT,
                           i > 0 ? ", " : "", stroke->text, placed->start / 1000, placed->end / 1000);
  }

  return g_string_free_and_steal(shown);
}

#define assert_shows(rate, length, expected, ...)                                          \
  G_STMT_START {                                                                           \
    const TestPress presses[] = { __VA_ARGS__ };                                           \
    g_autofree char *shown = test_shown(presses, G_N_ELEMENTS(presses), (rate), (length)); \
    g_assert_cmpstr(shown, ==, (expected));                                                \
  } G_STMT_END

static void
test_times(void)
{
  assert_shows(10, MS(10000), "A 1000-2500, B 5000-6500", { MS(1000), "A" }, { MS(5000), "B" });
  //from the frame it was pressed on, not the one after it
  assert_shows(10, MS(10000), "A 1000-2500", { MS(1099), "A" });
  //the next one takes its place
  assert_shows(10, MS(10000), "A 1000-1700, B 1700-3200", { MS(1000), "A" }, { MS(1700), "B" });
  assert_shows(10, MS(10000), "A 1000-1700, B 1700-1900, A 1900-3400",
               { MS(1000), "A" }, { MS(1700), "B" }, { MS(1950), "A" });
  //only while the video lasts
  assert_shows(10, MS(2000), "A 1000-2000", { MS(1000), "A" });
}

static void
test_pressed_again(void)
{
  assert_shows(10, MS(10000), "A 1000-3300", { MS(1000), "A" }, { MS(1400), "A" }, { MS(1800), "A" });
  //right when it goes is still the same, and once it is gone it is another
  assert_shows(10, MS(10000), "A 1000-4000", { MS(1000), "A" }, { MS(2500), "A" });
  assert_shows(10, MS(10000), "A 1000-2500, A 2600-4100", { MS(1000), "A" }, { MS(2600), "A" });
  //what it does is part of it
  assert_shows(10, MS(10000), "A: One 1000-1500, A: Two 1500-3000", { MS(1000), "A: One" }, { MS(1500), "A: Two" });
}

//two on one frame, of which there is no frame to see the first on
static void
test_on_one_frame(void)
{
  assert_shows(10, MS(10000), "B 1000-2500", { MS(1010), "A" }, { MS(1050), "B" });
  assert_shows(10, MS(10000), "X 500-1000, B 1000-2500", { MS(500), "X" }, { MS(1010), "A" }, { MS(1050), "B" });
  assert_shows(10, MS(10000), "X 500-2500", { MS(500), "X" }, { MS(1010), "A" }, { MS(1050), "X" });
  //right at the end, where the last frame is cut short
  assert_shows(10, MS(2050), "A 1000-1900, B 1900-2050", { MS(1000), "A" }, { MS(2040), "B" });
  assert_shows(10, MS(50), "A 0-50", { MS(20), "A" });
}

static void
test_none(void)
{
  g_autoptr(WaytatorVideoFrames) frames = test_frames(60, MS(1000));
  g_autoptr(GArray) keys = waytator_recorded_keys_new();
  g_autoptr(GArray) objects = waytator_recorded_objects_new(keys, frames, 1920, 1080, NULL);

  g_assert_nonnull(objects);
  g_assert_cmpuint(objects->len, ==, 0);
}

//low in the middle and as big as the tool makes them, whatever the size of the video, and smaller only when they wouldn't
//fit
static void
test_places(void)
{
  static const int sizes[][2] = { { 1920, 1080 }, { 1080, 1920 }, { 640, 360 }, { 3840, 2160 }, { 200, 900 }, { 2, 2 } };
  static const char *const texts[] = {
    "Super+T",
    "Super+T: Open terminal",
    "Super+Ctrl+Shift+PageDown: Move the column with everything in it to the workspace below",
  };

  for (guint i = 0; i < G_N_ELEMENTS(sizes); i++) {
    const int width = sizes[i][0];
    const int height = sizes[i][1];
    const double usual = 48.0 * MIN(width, height) / 1080.0;
    g_autoptr(WaytatorVideoFrames) frames = test_frames(60, MS(10000));

    for (guint j = 0; j < G_N_ELEMENTS(texts); j++) {
      g_autoptr(GArray) keys = waytator_recorded_keys_new();
      g_autoptr(GArray) objects = NULL;
      const WaytatorStroke *stroke;
      double left;
      double top;
      double right;
      double bottom;

      waytator_recorded_keys_add(keys, 0, texts[j]);
      objects = waytator_recorded_objects_new(keys, frames, width, height, NULL);
      g_assert_cmpuint(objects->len, ==, 1);
      stroke = waytator_video_object_get_stroke(waytator_video_objects_get(objects, 0)->object);
      g_assert_true(waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom));
      g_test_message("%d x %d: %g big, %g to %g and %g to %g", width, height, stroke->width, left, right, top, bottom);

      g_assert_cmpfloat_with_epsilon((left + right) / 2.0, width / 2.0, 0.001);
      g_assert_cmpfloat_with_epsilon((top + bottom) / 2.0, height * 0.86, 0.001);
      g_assert_cmpfloat(left, >=, width * 0.0399);
      g_assert_cmpfloat(bottom, <, height);
      if (left > width * 0.041)
        g_assert_cmpfloat_with_epsilon(stroke->width, usual, 0.001);
      else
        g_assert_cmpfloat(stroke->width, <, usual);
      g_assert_cmpfloat(stroke->r + stroke->g + stroke->b + stroke->a, ==, 4.0);
    }
  }
}

//as many as a file can have
static void
test_many(void)
{
  g_autoptr(WaytatorVideoFrames) frames = test_frames(60, MS(4100000));
  g_autoptr(GArray) keys = waytator_recorded_keys_new();
  g_autoptr(GArray) objects = NULL;
  const gint64 started = g_get_monotonic_time();

  for (int i = 0; i < WAYTATOR_RECORDED_KEYS_MAX; i++) {
    g_autofree char *text = g_strdup_printf("Super+%d: Workspace", i % 256);

    waytator_recorded_keys_add(keys, MS(1000) * i, text);
  }
  objects = waytator_recorded_objects_new(keys, frames, 1920, 1080, NULL);
  g_test_message("%u objects in %" G_GINT64_FORMAT " ms", objects->len, (g_get_monotonic_time() - started) / 1000);
  g_assert_cmpuint(objects->len, ==, WAYTATOR_RECORDED_KEYS_MAX);
  //one picture does for each time the same is pressed
  g_assert_true(waytator_video_objects_get(objects, 3)->object == waytator_video_objects_get(objects, 259)->object);
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/recorded-objects/times", test_times);
  g_test_add_func("/recorded-objects/pressed-again", test_pressed_again);
  g_test_add_func("/recorded-objects/on-one-frame", test_on_one_frame);
  g_test_add_func("/recorded-objects/none", test_none);
  g_test_add_func("/recorded-objects/places", test_places);
  g_test_add_func("/recorded-objects/many", test_many);
  return g_test_run();
}
