#a window of waytator's on a Broadway display of the test's own
window_test_sources = files('broadway-test.c', 'window-test.c')

test_video_edit = executable(
  'test-video-edit',
  'test-video-edit.c',
  'video-edit-test.c',
  waytator_video_edit_sources,
  include_directories: waytator_include,
  dependencies: [gobject_dep, m_dep],
)
test('video-edit', test_video_edit)

#which chips and lanes the objects of a video get on their rail
test_video_lanes = executable(
  'test-video-lanes',
  'test-video-lanes.c',
  files('../src/waytator-video-lanes.c'),
  waytator_video_edit_sources,
  include_directories: waytator_include,
  dependencies: [gobject_dep, m_dep],
)
test('video-lanes', test_video_lanes)

#where a point of the source ends up through every crop, turn and flip, and back
test_video_place = executable(
  'test-video-place',
  'test-video-place.c',
  'video-edit-test.c',
  waytator_stroke_sources,
  waytator_video_edit_sources,
  waytator_video_overlay_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('video-place', test_video_place)

#how far something drawn on a video can be moved before nothing of it would be left in the picture
test_video_reach = executable(
  'test-video-reach',
  'test-video-reach.c',
  'video-edit-test.c',
  files('../src/waytator-video-reach.c'),
  waytator_stroke_sources,
  waytator_video_edit_sources,
  waytator_video_overlay_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('video-reach', test_video_reach)

#the objects of a video drawn as pictures, offscreen
test_video_overlay = executable(
  'test-video-overlay',
  'test-video-overlay.c',
  'video-edit-test.c',
  waytator_stroke_sources,
  waytator_video_edit_sources,
  waytator_video_overlay_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('video-overlay', test_video_overlay)

#those pictures and the blurs put on made up frames of every format an export has them in
test_video_compose = executable(
  'test-video-compose',
  'test-video-compose.c',
  waytator_stroke_sources,
  waytator_video_edit_sources,
  waytator_video_overlay_sources,
  waytator_video_compose_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep, video_deps],
)
test('video-compose', test_video_compose)

#the blurs of the preview, drawn offscreen
test_video_blur = executable(
  'test-video-blur',
  'test-video-blur.c',
  'broadway-test.c',
  files('../src/waytator-video-blur.c'),
  waytator_video_edit_sources,
  include_directories: waytator_include,
  dependencies: [gio_unix_dep, gtk_dep, m_dep, video_deps],
)
test('video-blur', test_video_blur, timeout: 120)

#makes its own videos to read, and draws frames offscreen when there is a display to draw on
test_video_source = executable(
  'test-video-source',
  'test-video-source.c',
  files(
    '../src/waytator-keys.c',
    '../src/waytator-video-encoder.c',
    '../src/waytator-video-frames.c',
    '../src/waytator-video-source.c',
    '../src/waytator-video-thumbnails.c',
  ),
  waytator_recorded_keys_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, m_dep, video_deps],
)
test('video-source', test_video_source, timeout: 120)

#the timeline on its own, for looking at it by hand. with --check it tests itself, on a Broadway display of its own
demo_video_timeline = executable(
  'demo-video-timeline',
  'demo-video-timeline.c',
  'broadway-test.c',
  files('../src/waytator-video-lanes.c'),
  waytator_resources,
  waytator_stroke_sources,
  waytator_annotate_sources,
  waytator_video_edit_sources,
  include_directories: waytator_include,
  dependencies: [gio_unix_dep, gtk_dep, adw_dep, m_dep],
)
test('video-timeline', demo_video_timeline, args: ['--check'], timeout: 60)

#the sound of the editor against a stand-in for the source, so it builds without the decoder
test_video_audio = executable(
  'test-video-audio',
  'test-video-audio.c',
  waytator_video_edit_sources,
  files('../src/waytator-video-audio.c', '../src/waytator-video-audio-output.c', '../src/waytator-video-waveform.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, m_dep, video_deps],
)
test('video-audio', test_video_audio, timeout: 120)

#which gpu drivers get B-frames, from the names they give themselves
test_video_encoder = executable(
  'test-video-encoder',
  'test-video-encoder.c',
  '../src/waytator-video-encoder.c',
  include_directories: waytator_include,
  dependencies: [gtk_dep, m_dep, video_deps],
)
test('video-encoder', test_video_encoder)

#which formats are offered, against a made-up ffmpeg and gpu. the real gpu check isn't run here
test_video_support = executable(
  'test-video-support',
  'test-video-support.c',
  files('../src/waytator-video-encoder.c', '../src/waytator-video-profile.c', '../src/waytator-video-support.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep, video_deps],
)
test('video-support', test_video_support)

#a drop-down with greyed out choices, on a Broadway display of the test's own
test_choice_list = executable(
  'test-choice-list',
  'test-choice-list.c',
  files('../src/waytator-choice-list.c'),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep, gtk_dep, adw_dep],
)
test('choice-list', test_choice_list)

#the key in a tool's corner, drawn whole inside the window's rounded corners, on a Broadway display of the test's own
test_key_hint = executable(
  'test-key-hint',
  'test-key-hint.c',
  files('../src/waytator-key-hint.c'),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep, gtk_dep, m_dep],
)
test('key-hint', test_key_hint)

#what a drop or Ctrl+V opens, read from a real clipboard on a Broadway display of the test's own
test_incoming = executable(
  'test-incoming',
  'test-incoming.c',
  files('../src/waytator-incoming.c'),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep, gtk_dep],
)
test('incoming', test_incoming)

#Ctrl+V held down, against a model of how its repeats arrive
test_paste_key = executable(
  'test-paste-key',
  'test-paste-key.c',
  files('../src/waytator-paste-key.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep],
)
test('paste-key', test_paste_key)

#makes its own videos and saves them through every turn and flip, checking the corners land where the editor shows them
test_video_export = executable(
  'test-video-export',
  'test-video-export.c',
  files(
    '../src/waytator-video-audio.c',
    '../src/waytator-video-encoder.c',
    '../src/waytator-video-export.c',
    '../src/waytator-video-cache.c',
    '../src/waytator-video-profile.c',
    '../src/waytator-video-source.c',
  ),
  waytator_recorded_keys_sources,
  waytator_stroke_sources,
  waytator_video_edit_sources,
  waytator_video_overlay_sources,
  waytator_video_compose_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep, video_deps],
  #lets the test break an encoder, see broken_encoder there
  link_args: ['-Wl,--wrap=avcodec_open2'],
)
test('video-export', test_video_export, timeout: 300)

test_video_cache = executable(
  'test-video-cache',
  'test-video-cache.c',
  files('../src/waytator-video-cache.c'),
  include_directories: waytator_include,
  dependencies: [gobject_dep],
)
test('video-cache', test_video_cache)

test_video_copy = executable(
  'test-video-copy',
  'test-video-copy.c',
  'video-edit-test.c',
  files('../src/waytator-video-cache.c', '../src/waytator-video-copy.c', '../src/waytator-video-profile.c'),
  waytator_video_edit_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('video-copy', test_video_copy)

#talks to a stand-in for the screen cast portal on a bus of its own, so it needs neither a display nor the real portal
test_record_portal = executable(
  'test-record-portal',
  'test-record-portal.c',
  'record-test-portal.c',
  files('../src/waytator-record-portal.c'),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep],
)
test('record-portal', test_record_portal)

#the mix of a recording's sound with made up sources and clocks, so it needs no pipewire
test_record_mixer = executable(
  'test-record-mixer',
  'test-record-mixer.c',
  files('../src/waytator-record-mixer.c'),
  include_directories: waytator_include,
  dependencies: [gobject_dep, m_dep],
)
test('record-mixer', test_record_mixer, timeout: 120)

#the capture of a recording's sound against a pipewire and wireplumber of the test's own, skipping when they
#aren't installed
test_record_audio = executable(
  'test-record-audio',
  'test-record-audio.c',
  files(
    '../src/waytator-record-audio.c',
    '../src/waytator-record-mixer.c',
  ),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep, pipewire_dep, m_dep],
)
test('record-audio', test_record_audio, timeout: 180)

#only the placing of the bar is run, which is plain arithmetic, so it needs no display. the rest of the bar is
#stood in for where it would reach into the windows
test_recording_bar_place = executable(
  'test-recording-bar-place',
  'test-recording-bar-place.c',
  files('../src/waytator-file-name.c', '../src/waytator-recording-bar.c', '../src/waytator-settings.c'),
  include_directories: waytator_include,
  dependencies: [layer_shell_dep, gtk_dep, adw_dep, m_dep],
)
test('recording-bar-place', test_recording_bar_place)

#makes pictures and sound of its own, records them through the writer and decodes the files, with a gpu off screen when there is one
test_record_writer = executable(
  'test-record-writer',
  'test-record-writer.c',
  files(
    '../src/waytator-keys.c',
    '../src/waytator-record-draw.c',
    '../src/waytator-record-writer.c',
    '../src/waytator-video-cache.c',
    '../src/waytator-video-encoder.c',
  ),
  waytator_recorded_keys_sources,
  include_directories: waytator_include,
  dependencies: [gio_unix_dep, gtk_dep, m_dep, video_deps],
)
test('record-writer', test_record_writer, timeout: 300)
#pictures in dma-bufs for the encoder on the cpu where va-api can't read them, with no more OpenGL than the
#oldest gpus that can draw them have
test(
  'record-writer-no-vaapi',
  test_record_writer,
  args: ['--no-vaapi'],
  env: {'MESA_GL_VERSION_OVERRIDE': '3.0', 'MESA_GLSL_VERSION_OVERRIDE': '130'},
  timeout: 300,
)

#the same on a stand-in for nvidia's driver, which takes nvidia's headers to make
ffnvcodec_dep = dependency('ffnvcodec', required: false)
if ffnvcodec_dep.found()
  subdir('fake-nvidia')
  #the tests load the stand-in rather than link it, so meson has to be told to build it first
  test(
    'record-writer-nvidia',
    test_record_writer,
    args: ['--nvidia'],
    env: fake_nvidia_env,
    depends: fake_nvidia,
    timeout: 300,
  )
  #cuda that won't share pictures with OpenGL, as when they are on different gpus
  test(
    'record-writer-nvidia-unshared',
    test_record_writer,
    args: ['--nvidia'],
    env: fake_nvidia_unshared_env,
    depends: fake_nvidia,
    timeout: 300,
  )
  test('video-encoder-nvidia', test_video_encoder, args: ['--nvidia'], env: fake_nvidia_env, depends: fake_nvidia)
  test(
    'video-export-nvidia',
    test_video_export,
    args: ['--nvidia'],
    env: fake_nvidia_env,
    depends: fake_nvidia,
    timeout: 300,
  )
endif

#a PipeWire daemon of its own stands in for the compositor, sending pictures in memory and on the gpu
test_record_stream = executable(
  'test-record-stream',
  'test-record-stream.c',
  'record-test-pipewire.c',
  files('../src/waytator-record-stream.c'),
  include_directories: waytator_include,
  dependencies: [gobject_dep, m_dep, video_deps],
)
test('record-stream', test_record_stream, timeout: 120)

#what a window saves of the recording preferences is what a recording without one reads back
test_recording_settings = executable(
  'test-recording-settings',
  'test-recording-settings.c',
  files('../src/waytator-file-name.c', '../src/waytator-settings.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep],
)
test('recording-settings', test_recording_settings)

#the names a template in the preferences gives screenshots and recordings
test_file_name = executable(
  'test-file-name',
  'test-file-name.c',
  files('../src/waytator-file-name.c'),
  include_directories: waytator_include,
  dependencies: [gobject_dep],
)
test('file-name', test_file_name)

test_last_tool = executable(
  'test-last-tool',
  'test-last-tool.c',
  files('../src/waytator-file-name.c', '../src/waytator-last-tool.c', '../src/waytator-settings.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('last-tool', test_last_tool)

test_pen_eraser = executable(
  'test-pen-eraser',
  'test-pen-eraser.c',
  files('../src/waytator-pen-eraser.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep],
)
test('pen-eraser', test_pen_eraser)

#touches held back while a pen is near, and the two settings for it
test_palm_rejection = executable(
  'test-palm-rejection',
  'test-palm-rejection.c',
  files('../src/waytator-palm-rejection.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep],
)
test('palm-rejection', test_palm_rejection)

#how every tool works with a mouse and with a pen
test_tool_behaviour = executable(
  'test-tool-behaviour',
  'test-tool-behaviour.c',
  files('../src/waytator-tool-behaviour.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep],
)
test('tool-behaviour', test_tool_behaviour)

#a shortcut added in a newer version gives way to a key the user already chose
test_shortcut_defaults = executable(
  'test-shortcut-defaults',
  'test-shortcut-defaults.c',
  files('../src/waytator-shortcut-defaults.c'),
  include_directories: waytator_include,
  dependencies: [gobject_dep],
)
test('shortcut-defaults', test_shortcut_defaults)

#a piped image is read without holding up the main loop
test_stream_read = executable(
  'test-stream-read',
  'test-stream-read.c',
  files('../src/waytator-stream-read.c'),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep],
)
test('stream-read', test_stream_read)

#what a piped stream's first bytes say about whether it opens as a video
test_video_stdin = executable(
  'test-video-stdin',
  'test-video-stdin.c',
  include_directories: waytator_include,
  c_args: waytator_c_args,
  link_whole: waytator_app,
  dependencies: waytator_deps,
)
test('video-stdin', test_video_stdin)

#a real window on a Broadway display of the test's own, the whole app linked in
test_window_tool = executable(
  'test-window-tool',
  'test-window-tool.c',
  window_test_sources,
  include_directories: waytator_include,
  c_args: waytator_c_args,
  link_whole: waytator_app,
  dependencies: waytator_deps,
)
test('window-tool', test_window_tool, timeout: 60)

#deleting the shown file from its window, set up the same way
test_window_trash = executable(
  'test-window-trash',
  'test-window-trash.c',
  window_test_sources,
  include_directories: waytator_include,
  c_args: waytator_c_args,
  link_whole: waytator_app,
  dependencies: waytator_deps,
  #lets the test turn a delete down, see refuse there
  link_args: ['-Wl,--wrap=g_file_trash', '-Wl,--wrap=g_file_delete'],
)
test('window-trash', test_window_trash, timeout: 60)

#drawing on a video and changing what was drawn, set up the same way
test_video_annotate = executable(
  'test-video-annotate',
  'test-video-annotate.c',
  'video-edit-test.c',
  'window-input.c',
  window_test_sources,
  include_directories: waytator_include,
  c_args: waytator_c_args,
  link_whole: waytator_app,
  dependencies: waytator_deps,
)
test('video-annotate', test_video_annotate, timeout: 120)

#a video open in the whole window: annotating it with the tools the images have, set up the same way
test_video_editor = executable(
  'test-video-editor',
  'test-video-editor.c',
  'video-file-test.c',
  'key-catcher-test.c',
  'window-input.c',
  window_test_sources,
  include_directories: waytator_include,
  c_args: waytator_c_args,
  link_whole: waytator_app,
  dependencies: waytator_deps,
  link_args: [
    '-Wl,--wrap=gdk_toplevel_inhibit_system_shortcuts',
    '-Wl,--wrap=gdk_toplevel_restore_system_shortcuts',
    '-Wl,--wrap=waytator_keycaps_get_bounds',
  ],
)
test('video-editor', test_video_editor, timeout: 120)

#a frame, and what is drawn over it, put where the edit has them in the view, set up the same way
test_video_view = executable(
  'test-video-view',
  'test-video-view.c',
  'video-file-test.c',
  'video-edit-test.c',
  window_test_sources,
  include_directories: waytator_include,
  c_args: waytator_c_args,
  link_whole: waytator_app,
  dependencies: waytator_deps,
)
test('video-view', test_video_view, timeout: 60)

#the pen's dot cursor, drawn for the screen's scale
test_dot_cursor = executable(
  'test-dot-cursor',
  'test-dot-cursor.c',
  files('../src/waytator-dot-cursor.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, m_dep],
)
test('dot-cursor', test_dot_cursor)

test_tablet_button = executable(
  'test-tablet-button',
  'test-tablet-button.c',
  files('../src/waytator-tablet-button.c'),
  include_directories: waytator_include,
  dependencies: [gobject_dep],
)
test('tablet-button', test_tablet_button)

test_command_line = executable(
  'test-command-line',
  'test-command-line.c',
  files('../src/waytator-command-line.c'),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep],
)
test('command-line', test_command_line)

test_document = executable(
  'test-document',
  'test-document.c',
  files('../src/waytator-document.c'),
  waytator_stroke_types_sources,
  waytator_stroke_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('document', test_document)

#copying and comparing strokes, which needs neither GTK nor a display
test_stroke_types = executable(
  'test-stroke-types',
  'test-stroke-types.c',
  waytator_stroke_types_sources,
  include_directories: waytator_include,
  dependencies: [gobject_dep],
)
test('stroke-types', test_stroke_types)

#pen strokes with and without stylus pressure, rendered offscreen and measured
test_stroke = executable(
  'test-stroke',
  'test-stroke.c',
  waytator_stroke_types_sources,
  waytator_stroke_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('stroke', test_stroke)

#the select tool's arithmetic: what a press picks and where a drag leaves a stroke, with no window
test_select = executable(
  'test-select',
  'test-select.c',
  files('../src/waytator-select.c'),
  waytator_stroke_types_sources,
  waytator_stroke_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('select', test_select)

#what annotating an image and a video share: the tools' sizes, snapping while drawing, and how a selection looks
test_annotate = executable(
  'test-annotate',
  'test-annotate.c',
  waytator_stroke_types_sources,
  waytator_stroke_sources,
  waytator_annotate_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('annotate', test_annotate)

#a shortcut as it is typed, pressed on different layouts and written down
test_keys = executable(
  'test-keys',
  'test-keys.c',
  files('../src/waytator-keys.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep],
)
test('keys', test_keys)

#the same drawn as key caps, offscreen
test_keycaps = executable(
  'test-keycaps',
  'test-keycaps.c',
  waytator_stroke_types_sources,
  waytator_stroke_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('keycaps', test_keycaps)

#which shortcuts can be listened for and which one a key press is, with made up keyboards
test_shortcut_rules = executable(
  'test-shortcut-rules',
  'test-shortcut-rules.c',
  waytator_shortcut_rules_sources,
  include_directories: waytator_include,
  dependencies: [gobject_dep],
)
test('shortcut-rules', test_shortcut_rules)

#the helper itself, with pipes for keyboards. the one that gets installed only ever sees orders it refuses: with any others
#it would open the keyboards of whoever runs the tests
test_shortcut_helper = executable(
  'test-shortcut-helper',
  'test-shortcut-helper.c',
  waytator_shortcut_rules_sources,
  include_directories: waytator_include,
  c_args: ['-DWAYTATOR_SHORTCUT_HELPER="@0@"'.format(waytator_shortcut_helper.full_path())],
  dependencies: [gio_unix_dep],
)
test('shortcut-helper', test_shortcut_helper, depends: waytator_shortcut_helper, timeout: 130)

#a helper that reads no keyboard and presses what the test tells it to
shortcut_test_helper = executable(
  'shortcut-test-helper',
  'shortcut-test-helper.c',
  waytator_shortcut_rules_sources,
  include_directories: waytator_include,
)
#starting that one directly and through a stand-in for pkexec, first on the PATH, and what comes back
test_shortcut_listener = executable(
  'test-shortcut-listener',
  'test-shortcut-listener.c',
  files('../src/waytator-keys.c', '../src/waytator-shortcut-listener.c'),
  waytator_shortcut_rules_sources,
  waytator_recorded_keys_sources,
  include_directories: waytator_include,
  c_args: ['-DWAYTATOR_SHORTCUT_HELPER="@0@"'.format(shortcut_test_helper.full_path())],
  dependencies: [gio_unix_dep, gtk_dep],
  #lets the test have keyboards of its own, with no display to ask for them
  #and pipes as small as the kernel makes them
  link_args: ['-Wl,--wrap=gdk_display_map_keycode', '-Wl,--wrap=gdk_display_map_keyval', '-Wl,--wrap=pipe2'],
)
test('shortcut-listener', test_shortcut_listener, depends: shortcut_test_helper)

#a recording with those shortcuts on it, from the prompt to the clipboard, and the preferences and the overlay's button for it.
#the whole app on a Broadway display of the test's own, with stand-ins for the recorder, the helper, pkexec and wl-copy
test_recording_shortcuts = executable(
  'test-recording-shortcuts',
  'test-recording-shortcuts.c',
  'key-catcher-test.c',
  'window-input.c',
  window_test_sources,
  include_directories: waytator_include,
  c_args: [waytator_c_args, '-DTEST_SHORTCUT_HELPER="@0@"'.format(shortcut_test_helper.full_path())],
  link_whole: waytator_app,
  dependencies: waytator_deps,
  link_args: [
    '-Wl,--wrap=g_subprocess_launcher_spawnv',
    '-Wl,--wrap=gdk_display_map_keycode',
    '-Wl,--wrap=gdk_display_map_keyval',
    '-Wl,--wrap=gdk_toplevel_inhibit_system_shortcuts',
    '-Wl,--wrap=gdk_toplevel_restore_system_shortcuts',
    '-Wl,--wrap=waytator_recorded_export_async',
    '-Wl,--wrap=waytator_recorder_begin',
    '-Wl,--wrap=waytator_recorder_free',
    '-Wl,--wrap=waytator_recorder_get_start_time',
    '-Wl,--wrap=waytator_recorder_open_async',
    '-Wl,--wrap=waytator_recorder_open_finish',
    '-Wl,--wrap=waytator_recorder_set_ended_func',
    '-Wl,--wrap=waytator_recorder_set_keys',
    '-Wl,--wrap=waytator_recorder_stop_async',
    '-Wl,--wrap=waytator_recorder_stop_finish',
  ],
)
test('recording-shortcuts', test_recording_shortcuts, depends: shortcut_test_helper, timeout: 300)

#the shortcuts of a recording as text and back, and whatever else a file can say in their place
test_recorded_keys = executable(
  'test-recorded-keys',
  'test-recorded-keys.c',
  files('../src/waytator-keys.c'),
  waytator_recorded_keys_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep],
)
test('recorded-keys', test_recorded_keys)

#where and how long they show on the video
test_recorded_objects = executable(
  'test-recorded-objects',
  'test-recorded-objects.c',
  files('../src/waytator-recorded-objects.c'),
  waytator_recorded_keys_sources,
  waytator_stroke_sources,
  waytator_annotate_sources,
  waytator_video_edit_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('recorded-objects', test_recorded_objects)

#what a selection over the frozen screens takes in, on one screen and across several
test_capture_area = executable(
  'test-capture-area',
  'test-capture-area.c',
  files('../src/waytator-capture-area.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('capture-area', test_capture_area)

#crops, turns and flips of an image with strokes on it, drawn offscreen and compared
test_transform = executable(
  'test-transform',
  'test-transform.c',
  files('../src/waytator-transform.c'),
  waytator_stroke_types_sources,
  waytator_stroke_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
)
test('transform', test_transform)

#the Color tool's dials, looks and effects on pixels, and its preview drawn by GSK's cairo renderer, which needs no display
test_color = executable(
  'test-color',
  'test-color.c',
  files('../src/waytator-color.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep, m_dep],
)
test('color', test_color)

#the same, with the preview working out posterize and black and white on the CPU as it does before GTK 4.20
test_color_cpu_preview = executable(
  'test-color-cpu-preview',
  'test-color.c',
  files('../src/waytator-color.c'),
  c_args: '-DWAYTATOR_COLOR_CPU_PREVIEW',
  include_directories: waytator_include,
  dependencies: [gtk_dep, m_dep],
)
test('color-cpu-preview', test_color_cpu_preview)

test_save = executable(
  'test-save',
  'test-save.c',
  files('../src/waytator-save.c'),
  include_directories: waytator_include,
  dependencies: [gtk_dep],
)
test('save', test_save)

#saving over a file that is already there, with no window
test_export = executable(
  'test-export',
  'test-export.c',
  files('../src/waytator-export.c', '../src/waytator-render.c'),
  waytator_stroke_types_sources,
  waytator_stroke_sources,
  include_directories: waytator_include,
  dependencies: [gtk_dep, adw_dep, m_dep],
  #lets the test see whether a texture is freed, see copy_textures there
  link_args: ['-Wl,--wrap=gdk_memory_texture_new'],
)
test('export', test_export)

#notification text as it goes out, no server needed
test_notification = executable(
  'test-notification',
  'test-notification.c',
  files('../src/waytator-notification.c'),
  include_directories: waytator_include,
  dependencies: [gio_unix_dep],
)
test('notification', test_notification)

#records a screen of a stand-in portal and a PipeWire daemon of the test's own and decodes the files, skipping without
#pipewire or VA-API. the wait for the first picture is shortened so the case where none comes is quick
test_record_recorder = executable(
  'test-record-recorder',
  'test-record-recorder.c',
  'record-test-pipewire.c',
  'record-test-portal.c',
  waytator_recorded_keys_sources,
  files(
    '../src/waytator-keys.c',
    '../src/waytator-record-audio.c',
    '../src/waytator-record-mixer.c',
    '../src/waytator-record-portal.c',
    '../src/waytator-record-stream.c',
    '../src/waytator-file-name.c',
    '../src/waytator-record-draw.c',
    '../src/waytator-record-writer.c',
    '../src/waytator-recorder.c',
    '../src/waytator-video-cache.c',
    '../src/waytator-video-encoder.c',
  ),
  include_directories: waytator_include,
  c_args: ['-DWAYTATOR_RECORDER_FIRST_PICTURE_MS=3000'],
  dependencies: [adw_dep, gio_unix_dep, m_dep, video_deps],
)
test('record-recorder', test_record_recorder, timeout: 180)

#the lines the end to end tests read, built here whether or not the app has them
test_test_report = executable(
  'test-test-report',
  'test-test-report.c',
  files('../src/waytator-test-report.c'),
  include_directories: waytator_include,
  dependencies: [gobject_dep],
)
test('test-report', test_test_report)
