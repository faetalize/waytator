#pragma once

#include <glib.h>

G_BEGIN_DECLS

//the preferences that are read without a window too, by --notify and the capture overlay
typedef struct {
  //empty when saving is switched off
  char *screenshot_save_dir;
  //off, a capture is not saved in the folder when it is taken, the first save in the editor does that
  gboolean screenshot_autosave;
  gboolean screenshot_copy;
  //the name before .png in strftime codes, never empty
  char *screenshot_file_name;
  //off, a screenshot is only saved and copied, unless that would leave it nowhere
  gboolean screenshot_open_editor;
  //every visible waytator window leaves the screen while a capture is taken
  gboolean capture_hide_waytator;
  //the capture overlay shows the pixels around the pointer up close
  gboolean capture_magnifier;
  //what the recording overlay has picked to record besides the picture, kept for the next recording
  gboolean record_system_sound;
  gboolean record_microphone;
  //never empty, a recording is always saved to a file. it can only be changed
  char *recording_save_dir;
  gboolean recording_copy;
  //the name before .mp4 in strftime codes, never empty
  char *recording_file_name;
  //off, a recording is only saved and copied
  gboolean recording_open_editor;
  //PipeWire's node.name of the microphone, empty for the system's default one
  char *recording_microphone;
  //the bar with the time and Stop while recording, someone who starts and stops with a key can do without it
  gboolean recording_show_bar;
  //the most pictures a second a recording has, 30 or 60
  int recording_rate;
  gboolean recording_show_pointer;
  //the shortcuts below go on a recording when they are pressed, which asks for the password at its start
  gboolean recording_show_shortcuts;
  //the user's own shortcuts, ended by NULL, each as waytator_keys_print_with_label writes it. never NULL. the file can be
  //written by hand, so what is in them is only known once waytator_shortcut_listener_check took it
  char **recording_shortcuts;
  //how fast the pointer goes in the capture overlay while shift is held, 1 being its usual speed
  double capture_brake_speed;
  gboolean floating_controls_blur;
  double floating_controls_opacity;
  //makes a copy of each video that opens with every frame a keyframe, so scrubbing is instant
  gboolean video_optimize_media;
  //the id of the export profile Copy uses, empty for the first one
  char *video_copy_profile;
} WaytatorSettings;

//whether a capture is written to the screenshot folder as soon as it is taken
gboolean waytator_settings_screenshot_autosaves(const WaytatorSettings *settings);
//whether a recording has the shortcuts on it that are pressed meanwhile, which takes a list of them
gboolean waytator_settings_recording_shows_shortcuts(const WaytatorSettings *settings);
char *waytator_settings_path(void);
void waytator_settings_init(WaytatorSettings *settings);
void waytator_settings_clear(WaytatorSettings *settings);
void waytator_settings_read(WaytatorSettings *settings,
                            GKeyFile         *key_file);
void waytator_settings_write(const WaytatorSettings *settings,
                             GKeyFile               *key_file);
void waytator_settings_load(WaytatorSettings *settings);
gboolean waytator_settings_save_boolean(const char *key,
                                        gboolean    value);

G_END_DECLS
