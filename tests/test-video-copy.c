//Copy uses the file it made when that is what an export would make again, and exports when it isn't
#include <glib/gstdio.h>
#include <unistd.h>

#include "waytator-video-copy.h"

#define MS(ms) ((gint64) (ms) * 1000)

typedef struct {
  char *folder;
  char *path;
  GFile *file;
  WaytatorVideoEdit *edit;
  WaytatorVideoProfile *profile;
} Fixture;

//ten frames at ten a second, every one of them a keyframe
static WaytatorVideoEdit *
make_edit(void)
{
  g_autoptr(WaytatorVideoFrames) frames = waytator_video_frames_new(10);

  for (guint i = 0; i < 10; i++) {
    frames->pts[i] = MS(100 * i);
    frames->keyframe[i] = TRUE;
  }
  frames->duration = MS(1000);
  frames->rate_num = 10;
  frames->rate_den = 1;
  return waytator_video_edit_new(frames, 1920, 1080, TRUE);
}

static void
fixture_set_up(Fixture       *fixture,
               gconstpointer  data)
{
  g_autoptr(GPtrArray) profiles = waytator_video_profiles_new_defaults();

  (void) data;

  fixture->folder = g_dir_make_tmp("waytator-copy-test-XXXXXX", NULL);
  fixture->path = g_build_filename(fixture->folder, "clip edited.mp4", NULL);
  g_assert_true(g_file_set_contents(fixture->path, "video", -1, NULL));
  fixture->file = g_file_new_for_path(fixture->path);
  fixture->edit = make_edit();
  fixture->profile = waytator_video_profile_copy(g_ptr_array_index(profiles, 0));
}

static void
fixture_tear_down(Fixture       *fixture,
                  gconstpointer  data)
{
  (void) data;

  g_unlink(fixture->path);
  g_rmdir(fixture->folder);
  g_free(fixture->path);
  g_free(fixture->folder);
  g_object_unref(fixture->file);
  g_object_unref(fixture->edit);
  waytator_video_profile_free(fixture->profile);
}

static WaytatorVideoCopy *
copy_now(Fixture *fixture)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(fixture->edit);

  return waytator_video_copy_new(state, fixture->profile, fixture->file);
}

static gboolean
matches_now(Fixture           *fixture,
            WaytatorVideoCopy *copy)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(fixture->edit);
  g_autoptr(GFile) file = waytator_video_copy_reuse(copy, state, fixture->profile);

  return file != NULL;
}

static void
test_same_edit(Fixture       *fixture,
               gconstpointer  data)
{
  g_autoptr(WaytatorVideoCopy) copy = copy_now(fixture);

  (void) data;

  g_assert_true(matches_now(fixture, copy));
  g_assert_true(waytator_video_copy_get_file(copy) == fixture->file);
}

static void
test_edited(Fixture       *fixture,
            gconstpointer  data)
{
  g_autoptr(WaytatorVideoCopy) copy = copy_now(fixture);

  (void) data;

  g_assert_true(waytator_video_edit_set_rotation(fixture->edit, 1));
  g_assert_false(matches_now(fixture, copy));
  {
    g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(fixture->edit);

    //an edit made after the file, which closing on Copy mustn't throw away unasked
    g_assert_false(waytator_video_copy_is_of(copy, state));
  }

  //back where it was made, the same file is right again
  g_assert_true(waytator_video_edit_undo(fixture->edit));
  g_assert_true(matches_now(fixture, copy));
  g_assert_true(waytator_video_edit_redo(fixture->edit));
  g_assert_false(matches_now(fixture, copy));
}

//the second Copy is the one remembered, so undoing to the first version must not use the second's file
static void
test_undo_past_copy(Fixture       *fixture,
                    gconstpointer  data)
{
  g_autoptr(WaytatorVideoCopy) copy = NULL;

  (void) data;

  g_assert_true(waytator_video_edit_remove(fixture->edit, MS(0), MS(200)));
  copy = copy_now(fixture);
  g_assert_true(waytator_video_edit_undo(fixture->edit));
  g_assert_false(matches_now(fixture, copy));
}

//a different route to the same edit makes the same video
static void
test_same_edit_by_another_route(Fixture       *fixture,
                                gconstpointer  data)
{
  g_autoptr(WaytatorVideoCopy) copy = copy_now(fixture);

  (void) data;

  g_assert_true(waytator_video_edit_set_rotation(fixture->edit, 1));
  g_assert_true(waytator_video_edit_set_rotation(fixture->edit, 0));
  g_assert_true(matches_now(fixture, copy));
}

static guint
annotate(Fixture *fixture,
         double   red)
{
  WaytatorStroke *stroke = g_new0(WaytatorStroke, 1);
  g_autoptr(WaytatorVideoObject) object = NULL;

  stroke->tool = WAYTATOR_TOOL_ARROW;
  stroke->width = 6.0;
  stroke->r = red;
  stroke->a = 1.0;
  stroke->points = g_array_new(FALSE, FALSE, sizeof(WaytatorPoint));
  object = waytator_video_object_new(stroke);
  return waytator_video_edit_add_object(fixture->edit, object, MS(200), MS(500));
}

static gboolean
set_times(Fixture *fixture,
          guint    id,
          gint64   start,
          gint64   end)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(fixture->edit);

  return waytator_video_edit_drag_objects(fixture->edit,
                                          state,
                                          &(WaytatorVideoObjectTimes) { id, start, end },
                                          1,
                                          NULL,
                                          NULL);
}

//an annotation is in the file, so one that was drawn, moved or colored since needs another, and drawing the very same
//again doesn't
static void
test_annotations(Fixture       *fixture,
                 gconstpointer  data)
{
  g_autoptr(WaytatorVideoCopy) plain = copy_now(fixture);
  g_autoptr(WaytatorVideoCopy) copy = NULL;
  guint id;

  (void) data;

  id = annotate(fixture, 1.0);
  g_assert_false(matches_now(fixture, plain));
  copy = copy_now(fixture);
  g_assert_true(matches_now(fixture, copy));

  g_assert_true(set_times(fixture, id, MS(300), MS(600)));
  g_assert_false(matches_now(fixture, copy));
  g_assert_true(set_times(fixture, id, MS(200), MS(500)));
  g_assert_true(matches_now(fixture, copy));

  g_assert_true(waytator_video_edit_remove_objects(fixture->edit, &id, 1));
  g_assert_false(matches_now(fixture, copy));
  g_assert_true(matches_now(fixture, plain));
  annotate(fixture, 1.0);
  g_assert_true(matches_now(fixture, copy));
  annotate(fixture, 0.5);
  g_assert_false(matches_now(fixture, copy));
}

static void
test_profile(Fixture       *fixture,
             gconstpointer  data)
{
  g_autoptr(WaytatorVideoCopy) copy = copy_now(fixture);

  (void) data;

  //a profile edited in the preferences keeps its id, so the id can't be what tells them apart
  fixture->profile->quality += 5;
  g_assert_false(matches_now(fixture, copy));
  fixture->profile->quality -= 5;
  g_assert_true(matches_now(fixture, copy));

  fixture->profile->codec = WAYTATOR_VIDEO_CODEC_GIF;
  g_assert_false(matches_now(fixture, copy));
  fixture->profile->codec = WAYTATOR_VIDEO_CODEC_H264;

  //a new name makes the same file
  g_free(fixture->profile->name);
  fixture->profile->name = g_strdup("Renamed");
  g_assert_true(matches_now(fixture, copy));
}

static void
test_file_gone(Fixture       *fixture,
               gconstpointer  data)
{
  g_autoptr(WaytatorVideoCopy) copy = copy_now(fixture);

  (void) data;

  g_unlink(fixture->path);
  g_assert_false(matches_now(fixture, copy));
}

//a file whose week can't be started over isn't safe to hand out, a sweep could take it right after. /etc stands in
//for a copy's folder that can't be touched: the only way to be sure the file stays is for that to have worked
static void
test_keep_failed(Fixture       *fixture,
                 gconstpointer  data)
{
  g_autoptr(GFile) outside = g_file_new_for_path("/etc/passwd");
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(fixture->edit);
  g_autoptr(WaytatorVideoCopy) copy = waytator_video_copy_new(state, fixture->profile, outside);
  g_autoptr(GFile) file = NULL;
  GStatBuf info;

  (void) data;

  g_assert_cmpint(g_stat("/etc", &info), ==, 0);
  if (info.st_uid == geteuid() || geteuid() == 0 || g_access("/etc", W_OK) == 0) {
    g_test_skip("/etc can be touched here");
    return;
  }

  file = waytator_video_copy_reuse(copy, state, fixture->profile);
  g_assert_null(file);
}

//saving has to reach somewhere lasting, so only Copy on its own may stay in the cache, which deletes what it holds.
//that file won't last, so Copy doesn't count as saving even when the window closes after it
static void
test_save_plans(void)
{
  static const struct {
    WaytatorVideoSaveRequest request;
    WaytatorVideoSavePlan plan;
  } plans[] = {
    { WAYTATOR_VIDEO_SAVE, { .ask = TRUE, .copy = FALSE, .close = FALSE, .saves = TRUE } },
    { WAYTATOR_VIDEO_SAVE_AND_CLOSE, { .ask = TRUE, .copy = FALSE, .close = TRUE, .saves = TRUE } },
    { WAYTATOR_VIDEO_COPY, { .ask = FALSE, .copy = TRUE, .close = FALSE, .saves = FALSE } },
    { WAYTATOR_VIDEO_COPY_AND_CLOSE, { .ask = FALSE, .copy = TRUE, .close = TRUE, .saves = FALSE } },
    { WAYTATOR_VIDEO_SAVE_COPY_AND_CLOSE, { .ask = TRUE, .copy = TRUE, .close = TRUE, .saves = TRUE } },
  };

  for (guint i = 0; i < G_N_ELEMENTS(plans); i++) {
    const WaytatorVideoSavePlan plan = waytator_video_save_plan(plans[i].request);

    g_assert_cmpint(plan.ask, ==, plans[i].plan.ask);
    g_assert_cmpint(plan.copy, ==, plans[i].plan.copy);
    g_assert_cmpint(plan.close, ==, plans[i].plan.close);
    g_assert_cmpint(plan.saves, ==, plans[i].plan.saves);
  }
}

//a window that was going to close stays open when the copy fails, on a video the export has replaced by then
static void
test_reopens(void)
{
  const WaytatorVideoSavePlan save = waytator_video_save_plan(WAYTATOR_VIDEO_SAVE);
  const WaytatorVideoSavePlan save_close = waytator_video_save_plan(WAYTATOR_VIDEO_SAVE_AND_CLOSE);
  const WaytatorVideoSavePlan save_copy_close = waytator_video_save_plan(WAYTATOR_VIDEO_SAVE_COPY_AND_CLOSE);

  //once it is exported
  g_assert_true(waytator_video_save_plan_reopens(&save, FALSE));
  g_assert_false(waytator_video_save_plan_reopens(&save_close, FALSE));
  g_assert_false(waytator_video_save_plan_reopens(&save_copy_close, FALSE));

  //a window that stayed open has already done it
  g_assert_false(waytator_video_save_plan_reopens(&save, TRUE));
  g_assert_true(waytator_video_save_plan_reopens(&save_copy_close, TRUE));
}

//closing stops a running export, so that gets asked about even with nothing unsaved. the heading is about closing
//there, as that is what was asked for, with the body saying what goes with it
static void
test_close_question(void)
{
  WaytatorVideoCloseQuestion question;

  g_assert_false(waytator_video_close_question(FALSE, FALSE, &question));

  g_assert_true(waytator_video_close_question(FALSE, TRUE, &question));
  g_assert_cmpstr(question.heading, ==, "Discard the edit?");
  g_assert_null(question.body);
  g_assert_cmpstr(question.keep, ==, "_Keep Editing");
  g_assert_cmpstr(question.close, ==, "_Discard");

  g_assert_true(waytator_video_close_question(TRUE, FALSE, &question));
  g_assert_cmpstr(question.heading, ==, "Close this video?");
  g_assert_cmpstr(question.body, ==, "The export will stop.");
  g_assert_cmpstr(question.keep, ==, "_Keep Exporting");
  g_assert_cmpstr(question.close, ==, "_Close");

  g_assert_true(waytator_video_close_question(TRUE, TRUE, &question));
  g_assert_cmpstr(question.heading, ==, "Close this video?");
  g_assert_cmpstr(question.body, ==, "The export will stop and your edit will be lost.");
  g_assert_cmpstr(question.keep, ==, "_Keep Exporting");
  g_assert_cmpstr(question.close, ==, "_Close");
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);
#define ADD(name, test) g_test_add(name, Fixture, NULL, fixture_set_up, test, fixture_tear_down)
  ADD("/video-copy/same-edit", test_same_edit);
  ADD("/video-copy/edited", test_edited);
  ADD("/video-copy/undo-past-copy", test_undo_past_copy);
  ADD("/video-copy/same-edit-by-another-route", test_same_edit_by_another_route);
  ADD("/video-copy/annotations", test_annotations);
  ADD("/video-copy/profile", test_profile);
  ADD("/video-copy/file-gone", test_file_gone);
  ADD("/video-copy/keep-failed", test_keep_failed);
#undef ADD
  g_test_add_func("/video-copy/save-plans", test_save_plans);
  g_test_add_func("/video-copy/reopens", test_reopens);
  g_test_add_func("/video-copy/close-question", test_close_question);
  return g_test_run();
}
