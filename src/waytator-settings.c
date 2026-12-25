#include "waytator-settings.h"

#include "waytator-file-name.h"
#include "waytator-types.h"

static char *
waytator_settings_default_save_dir(void)
{
  const char *pictures = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);

  if (pictures != NULL)
    return g_build_filename(pictures, "Screenshots", NULL);

  return g_build_filename(g_get_home_dir(), "Pictures", "Screenshots", NULL);
}

//where GNOME keeps the screencasts it records, so both end up in one place
static char *
waytator_settings_default_recording_dir(void)
{
  const char *videos = g_get_user_special_dir(G_USER_DIRECTORY_VIDEOS);

  if (videos != NULL)
    return g_build_filename(videos, "Screencasts", NULL);

  return g_build_filename(g_get_home_dir(), "Videos", "Screencasts", NULL);
}

gboolean
waytator_settings_screenshot_autosaves(const WaytatorSettings *settings)
{
  return settings->screenshot_autosave && *settings->screenshot_save_dir != '\0';
}

gboolean
waytator_settings_recording_shows_shortcuts(const WaytatorSettings *settings)
{
  return settings->recording_show_shortcuts && settings->recording_shortcuts[0] != NULL;
}

char *
waytator_settings_path(void)
{
  return g_build_filename(g_get_user_config_dir(), WAYTATOR_SETTINGS_FILE, NULL);
}

void
waytator_settings_init(WaytatorSettings *settings)
{
  settings->screenshot_save_dir = waytator_settings_default_save_dir();
  settings->screenshot_autosave = TRUE;
  settings->screenshot_copy = TRUE;
  settings->screenshot_file_name = g_strdup(WAYTATOR_SCREENSHOT_NAME_DEFAULT);
  settings->screenshot_open_editor = TRUE;
  settings->capture_hide_waytator = TRUE;
  settings->capture_magnifier = FALSE;
  settings->record_system_sound = TRUE;
  settings->record_microphone = FALSE;
  settings->recording_save_dir = waytator_settings_default_recording_dir();
  settings->recording_copy = TRUE;
  settings->recording_file_name = g_strdup(WAYTATOR_RECORDING_NAME_DEFAULT);
  settings->recording_open_editor = TRUE;
  settings->recording_microphone = g_strdup("");
  settings->recording_show_bar = TRUE;
  settings->recording_rate = 60;
  settings->recording_show_pointer = TRUE;
  //a password prompt only comes to someone who asked for it
  settings->recording_show_shortcuts = FALSE;
  settings->recording_shortcuts = g_new0(char *, 1);
  settings->capture_brake_speed = 0.5;
  settings->floating_controls_blur = TRUE;
  settings->floating_controls_opacity = 0.7;
  settings->video_optimize_media = FALSE;
  settings->video_copy_profile = g_strdup("");
}

void
waytator_settings_clear(WaytatorSettings *settings)
{
  g_clear_pointer(&settings->screenshot_save_dir, g_free);
  g_clear_pointer(&settings->screenshot_file_name, g_free);
  g_clear_pointer(&settings->recording_save_dir, g_free);
  g_clear_pointer(&settings->recording_file_name, g_free);
  g_clear_pointer(&settings->recording_microphone, g_free);
  g_clear_pointer(&settings->recording_shortcuts, g_strfreev);
  g_clear_pointer(&settings->video_copy_profile, g_free);
}

//an empty name keeps the one it would replace, the file has to be called something
static void
waytator_settings_read_file_name(char      **file_name,
                                 GKeyFile   *key_file,
                                 const char *key)
{
  g_autofree char *value = g_key_file_get_string(key_file, WAYTATOR_SETTINGS_GROUP, key, NULL);
  g_autofree char *stripped = g_strstrip(g_strdup(value != NULL ? value : ""));

  //kept as typed, the space around it is dropped only when a name is made
  if (*stripped == '\0')
    return;

  g_free(*file_name);
  *file_name = g_steal_pointer(&value);
}

//a key that is missing or out of range leaves the value it replaces alone
void
waytator_settings_read(WaytatorSettings *settings,
                       GKeyFile         *key_file)
{
  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "screenshot_save_dir", NULL)) {
    g_free(settings->screenshot_save_dir);
    settings->screenshot_save_dir = g_key_file_get_string(key_file,
                                                          WAYTATOR_SETTINGS_GROUP,
                                                          "screenshot_save_dir",
                                                          NULL);
    if (settings->screenshot_save_dir == NULL)
      settings->screenshot_save_dir = g_strdup("");
  }

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "screenshot_autosave", NULL))
    settings->screenshot_autosave = g_key_file_get_boolean(key_file,
                                                           WAYTATOR_SETTINGS_GROUP,
                                                           "screenshot_autosave",
                                                           NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "screenshot_copy", NULL))
    settings->screenshot_copy = g_key_file_get_boolean(key_file,
                                                       WAYTATOR_SETTINGS_GROUP,
                                                       "screenshot_copy",
                                                       NULL);

  waytator_settings_read_file_name(&settings->screenshot_file_name, key_file, "screenshot_file_name");
  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "screenshot_open_editor", NULL))
    settings->screenshot_open_editor = g_key_file_get_boolean(key_file,
                                                              WAYTATOR_SETTINGS_GROUP,
                                                              "screenshot_open_editor",
                                                              NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "capture_hide_waytator", NULL))
    settings->capture_hide_waytator = g_key_file_get_boolean(key_file,
                                                             WAYTATOR_SETTINGS_GROUP,
                                                             "capture_hide_waytator",
                                                             NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "capture_magnifier", NULL))
    settings->capture_magnifier = g_key_file_get_boolean(key_file,
                                                         WAYTATOR_SETTINGS_GROUP,
                                                         "capture_magnifier",
                                                         NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "record_system_sound", NULL))
    settings->record_system_sound = g_key_file_get_boolean(key_file,
                                                           WAYTATOR_SETTINGS_GROUP,
                                                           "record_system_sound",
                                                           NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "record_microphone", NULL))
    settings->record_microphone = g_key_file_get_boolean(key_file,
                                                         WAYTATOR_SETTINGS_GROUP,
                                                         "record_microphone",
                                                         NULL);

  //a folder that is empty or missing keeps the default, recordings have to go somewhere
  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_save_dir", NULL)) {
    g_autofree char *folder = g_key_file_get_string(key_file,
                                                    WAYTATOR_SETTINGS_GROUP,
                                                    "recording_save_dir",
                                                    NULL);

    if (folder != NULL && *folder != '\0') {
      g_free(settings->recording_save_dir);
      settings->recording_save_dir = g_steal_pointer(&folder);
    }
  }

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_copy", NULL))
    settings->recording_copy = g_key_file_get_boolean(key_file,
                                                      WAYTATOR_SETTINGS_GROUP,
                                                      "recording_copy",
                                                      NULL);

  waytator_settings_read_file_name(&settings->recording_file_name, key_file, "recording_file_name");
  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_open_editor", NULL))
    settings->recording_open_editor = g_key_file_get_boolean(key_file,
                                                             WAYTATOR_SETTINGS_GROUP,
                                                             "recording_open_editor",
                                                             NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_microphone", NULL)) {
    g_autofree char *microphone = g_key_file_get_string(key_file,
                                                        WAYTATOR_SETTINGS_GROUP,
                                                        "recording_microphone",
                                                        NULL);

    if (microphone != NULL) {
      g_free(settings->recording_microphone);
      settings->recording_microphone = g_steal_pointer(&microphone);
    }
  }

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_show_bar", NULL))
    settings->recording_show_bar = g_key_file_get_boolean(key_file,
                                                          WAYTATOR_SETTINGS_GROUP,
                                                          "recording_show_bar",
                                                          NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_rate", NULL)) {
    const int rate = g_key_file_get_integer(key_file,
                                            WAYTATOR_SETTINGS_GROUP,
                                            "recording_rate",
                                            NULL);

    if (rate == 30 || rate == 60)
      settings->recording_rate = rate;
  }

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_show_pointer", NULL))
    settings->recording_show_pointer = g_key_file_get_boolean(key_file,
                                                              WAYTATOR_SETTINGS_GROUP,
                                                              "recording_show_pointer",
                                                              NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_show_shortcuts", NULL))
    settings->recording_show_shortcuts = g_key_file_get_boolean(key_file,
                                                                WAYTATOR_SETTINGS_GROUP,
                                                                "recording_show_shortcuts",
                                                                NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "recording_shortcuts", NULL)) {
    g_auto(GStrv) shortcuts = g_key_file_get_string_list(key_file,
                                                         WAYTATOR_SETTINGS_GROUP,
                                                         "recording_shortcuts",
                                                         NULL,
                                                         NULL);

    if (shortcuts != NULL) {
      g_strfreev(settings->recording_shortcuts);
      settings->recording_shortcuts = g_steal_pointer(&shortcuts);
    }
  }

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "capture_brake_speed", NULL)) {
    const double speed = g_key_file_get_double(key_file,
                                               WAYTATOR_SETTINGS_GROUP,
                                               "capture_brake_speed",
                                               NULL);

    if (speed > 0.0 && speed <= 1.0)
      settings->capture_brake_speed = speed;
  }

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "floating_controls_blur", NULL))
    settings->floating_controls_blur = g_key_file_get_boolean(key_file,
                                                              WAYTATOR_SETTINGS_GROUP,
                                                              "floating_controls_blur",
                                                              NULL);

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "floating_controls_opacity", NULL)) {
    const double opacity = g_key_file_get_double(key_file,
                                                 WAYTATOR_SETTINGS_GROUP,
                                                 "floating_controls_opacity",
                                                 NULL);

    if (opacity >= 0.0 && opacity <= 1.0)
      settings->floating_controls_opacity = opacity;
  }

  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "video_optimize_media", NULL))
    settings->video_optimize_media = g_key_file_get_boolean(key_file,
                                                            WAYTATOR_SETTINGS_GROUP,
                                                            "video_optimize_media",
                                                            NULL);
  if (g_key_file_has_key(key_file, WAYTATOR_SETTINGS_GROUP, "video_copy_profile", NULL)) {
    g_free(settings->video_copy_profile);
    settings->video_copy_profile = g_key_file_get_string(key_file, WAYTATOR_SETTINGS_GROUP, "video_copy_profile", NULL);
    if (settings->video_copy_profile == NULL)
      settings->video_copy_profile = g_strdup("");
  }
}

//the default is left out, so someone who never chose a name follows the default of whichever version runs
static void
waytator_settings_write_file_name(GKeyFile   *key_file,
                                  const char *key,
                                  const char *file_name,
                                  const char *fallback)
{
  if (g_strcmp0(file_name, fallback) == 0)
    g_key_file_remove_key(key_file, WAYTATOR_SETTINGS_GROUP, key, NULL);
  else
    g_key_file_set_string(key_file, WAYTATOR_SETTINGS_GROUP, key, file_name);
}

void
waytator_settings_write(const WaytatorSettings *settings,
                        GKeyFile               *key_file)
{
  g_key_file_set_string(key_file,
                        WAYTATOR_SETTINGS_GROUP,
                        "screenshot_save_dir",
                        settings->screenshot_save_dir);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "screenshot_autosave",
                         settings->screenshot_autosave);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "screenshot_copy",
                         settings->screenshot_copy);
  waytator_settings_write_file_name(key_file,
                                    "screenshot_file_name",
                                    settings->screenshot_file_name,
                                    WAYTATOR_SCREENSHOT_NAME_DEFAULT);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "screenshot_open_editor",
                         settings->screenshot_open_editor);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "capture_hide_waytator",
                         settings->capture_hide_waytator);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "capture_magnifier",
                         settings->capture_magnifier);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "record_system_sound",
                         settings->record_system_sound);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "record_microphone",
                         settings->record_microphone);
  g_key_file_set_string(key_file,
                        WAYTATOR_SETTINGS_GROUP,
                        "recording_save_dir",
                        settings->recording_save_dir);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "recording_copy",
                         settings->recording_copy);
  waytator_settings_write_file_name(key_file,
                                    "recording_file_name",
                                    settings->recording_file_name,
                                    WAYTATOR_RECORDING_NAME_DEFAULT);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "recording_open_editor",
                         settings->recording_open_editor);
  g_key_file_set_string(key_file,
                        WAYTATOR_SETTINGS_GROUP,
                        "recording_microphone",
                        settings->recording_microphone);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "recording_show_bar",
                         settings->recording_show_bar);
  g_key_file_set_integer(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "recording_rate",
                         settings->recording_rate);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "recording_show_pointer",
                         settings->recording_show_pointer);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "recording_show_shortcuts",
                         settings->recording_show_shortcuts);
  g_key_file_set_string_list(key_file,
                             WAYTATOR_SETTINGS_GROUP,
                             "recording_shortcuts",
                             (const char *const *) settings->recording_shortcuts,
                             g_strv_length(settings->recording_shortcuts));
  g_key_file_set_double(key_file,
                        WAYTATOR_SETTINGS_GROUP,
                        "capture_brake_speed",
                        settings->capture_brake_speed);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "floating_controls_blur",
                         settings->floating_controls_blur);
  g_key_file_set_double(key_file,
                        WAYTATOR_SETTINGS_GROUP,
                        "floating_controls_opacity",
                        settings->floating_controls_opacity);
  g_key_file_set_boolean(key_file,
                         WAYTATOR_SETTINGS_GROUP,
                         "video_optimize_media",
                         settings->video_optimize_media);
  g_key_file_set_string(key_file,
                        WAYTATOR_SETTINGS_GROUP,
                        "video_copy_profile",
                        settings->video_copy_profile);
}

//for the code that runs without a window, which has no copy of the preferences to ask
void
waytator_settings_load(WaytatorSettings *settings)
{
  g_autofree char *path = waytator_settings_path();
  g_autoptr(GKeyFile) key_file = g_key_file_new();

  waytator_settings_init(settings);
  if (g_key_file_load_from_file(key_file, path, G_KEY_FILE_NONE, NULL))
    waytator_settings_read(settings, key_file);
}

//changes one preference in the file and leaves the rest as they are, for the code that has no window to save them
gboolean
waytator_settings_save_boolean(const char *key,
                               gboolean    value)
{
  g_autofree char *path = waytator_settings_path();
  g_autofree char *directory = g_path_get_dirname(path);
  g_autoptr(GKeyFile) key_file = g_key_file_new();
  g_autoptr(GError) error = NULL;

  g_key_file_load_from_file(key_file, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
  g_key_file_set_boolean(key_file, WAYTATOR_SETTINGS_GROUP, key, value);

  if (g_mkdir_with_parents(directory, 0700) != 0) {
    g_warning("Failed to create preferences directory %s", directory);
    return FALSE;
  }

  if (!g_key_file_save_to_file(key_file, path, &error)) {
    g_warning("Failed to save preferences to %s: %s", path, error->message);
    return FALSE;
  }

  return TRUE;
}
