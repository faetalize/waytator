waytator_conf = configuration_data()
waytator_conf.set_quoted('WAYTATOR_VERSION', meson.project_version())
#where the helper that hears the user's shortcuts is installed. pkexec only takes a whole path, and polkit only gives
#waytator's own prompt for the one in its policy
waytator_shortcut_helper_path = get_option('prefix') / get_option('libexecdir') / 'waytator-shortcut-helper'
waytator_conf.set_quoted('WAYTATOR_SHORTCUT_HELPER', waytator_shortcut_helper_path)

#the lists below never name the same file twice between them, so a test can take any of them together
waytator_stroke_types_sources = files('waytator-stroke-types.c')
#drawing and measuring a stroke
waytator_stroke_sources = files(
  'waytator-keycaps.c',
  'waytator-keys.c',
  'waytator-stroke.c',
)
#what the image editor's and the video editor's tools have in common
waytator_annotate_sources = files(
  'waytator-annotate.c',
  'waytator-select.c',
)

#the edit model has no gtk in it, so the tests build it on its own
waytator_video_edit_sources = [
  waytator_stroke_types_sources,
  files(
    'waytator-video-edit.c',
    'waytator-video-frames.c',
    'waytator-video-object.c',
  ),
]
#the objects of an edit as pictures, on their own and put on the frames of an export
waytator_video_overlay_sources = files(
  'waytator-video-overlay.c',
  'waytator-video-place.c',
)
waytator_video_compose_sources = files('waytator-video-compose.c')
#which shortcuts are listened for, for waytator and the helper alike. nothing but the C library in it
waytator_shortcut_rules_sources = files('waytator-shortcut-rules.c')
#the shortcuts pressed during a recording as they are kept in its file, which takes waytator-keys.c too
waytator_recorded_keys_sources = files('waytator-recorded-keys.c')
waytator_include = include_directories('.')

#everything but main.c, so the tests can open a real window
waytator_sources = files(
  'waytator-annotate.h',
  'waytator-canvas-input.c',
  'waytator-canvas-layout.c',
  'waytator-canvas-render.c',
  'waytator-canvas-select.c',
  'waytator-canvas-state.c',
  'waytator-canvas-view.c',
  'waytator-canvas-view.h',
  'waytator-choice-list.c',
  'waytator-choice-list.h',
  'waytator-chrome-layout.c',
  'waytator-capture.c',
  'waytator-capture.h',
  'waytator-capture-area.c',
  'waytator-capture-area.h',
  'waytator-capture-overlay.c',
  'waytator-capture-overlay.h',
  'waytator-clipboard.c',
  'waytator-clipboard.h',
  'waytator-color.c',
  'waytator-color.h',
  'waytator-color-widgets.c',
  'waytator-color-widgets.h',
  'waytator-command-line.c',
  'waytator-command-line.h',
  'waytator-countdown.c',
  'waytator-countdown.h',
  'waytator-document.c',
  'waytator-document.h',
  'waytator-dot-cursor.c',
  'waytator-dot-cursor.h',
  'waytator-export.c',
  'waytator-export.h',
  'waytator-file-name.c',
  'waytator-file-name.h',
  'waytator-incoming.c',
  'waytator-key-catcher.c',
  'waytator-key-catcher.h',
  'waytator-key-hint.c',
  'waytator-key-hint.h',
  'waytator-keycaps.h',
  'waytator-keys.h',
  'waytator-incoming.h',
  'waytator-instance.c',
  'waytator-instance.h',
  'waytator-last-tool.c',
  'waytator-last-tool.h',
  'waytator-save.c',
  'waytator-save.h',
  'waytator-tablet-button.c',
  'waytator-tablet-button.h',
  'waytator-notification.c',
  'waytator-notification.h',
  'waytator-ocr.c',
  'waytator-ocr.h',
  'waytator-palm-rejection.c',
  'waytator-palm-rejection.h',
  'waytator-passthrough.c',
  'waytator-passthrough.h',
  'waytator-paste-key.c',
  'waytator-shortcut-defaults.c',
  'waytator-shortcut-listener.c',
  'waytator-shortcut-listener.h',
  'waytator-shortcut-rules.h',
  'waytator-stream-read.c',
  'waytator-paste-key.h',
  'waytator-pen-eraser.c',
  'waytator-pen-eraser.h',
  'waytator-pointer-brake.c',
  'waytator-pointer-brake.h',
  'waytator-record-audio.c',
  'waytator-record-audio.h',
  'waytator-record-draw.c',
  'waytator-record-draw.h',
  'waytator-record-mixer.c',
  'waytator-record-mixer.h',
  'waytator-record-portal.c',
  'waytator-record-portal.h',
  'waytator-record-stream.c',
  'waytator-record-stream.h',
  'waytator-record-writer.c',
  'waytator-record-writer.h',
  'waytator-recorded-export.h',
  'waytator-recorded-keys.h',
  'waytator-recorded-objects.c',
  'waytator-recorded-objects.h',
  'waytator-recorder.h',
  'waytator-recording-bar.c',
  'waytator-recording-bar.h',
  'waytator-recording.c',
  'waytator-recording.h',
  'waytator-render.c',
  'waytator-render.h',
  'waytator-screenshot.c',
  'waytator-screenshot.h',
  'waytator-select.h',
  'waytator-settings.c',
  'waytator-settings.h',
  'waytator-stroke.h',
  'waytator-stroke-types.h',
  'waytator-tool-behaviour.c',
  'waytator-tool-behaviour.h',
  'waytator-transform.c',
  'waytator-transform.h',
  'waytator-types.h',
  'waytator-video-annotate.c',
  'waytator-video-annotate.h',
  'waytator-video-audio.c',
  'waytator-video-audio-output.c',
  'waytator-video-audio.h',
  'waytator-video-blur.c',
  'waytator-video-blur.h',
  'waytator-video-cache.c',
  'waytator-video-cache.h',
  'waytator-video-colors.h',
  'waytator-video-compose.h',
  'waytator-video-copy.c',
  'waytator-video-copy.h',
  'waytator-video-edit.h',
  'waytator-video-editor.c',
  'waytator-video-editor.h',
  'waytator-video-encoder.c',
  'waytator-video-encoder.h',
  'waytator-video-export.c',
  'waytator-video-export.h',
  'waytator-video-frames.h',
  'waytator-video-lanes.c',
  'waytator-video-lanes.h',
  'waytator-video-object.h',
  'waytator-video-overlay.h',
  'waytator-video-place.h',
  'waytator-video-player.c',
  'waytator-video-player.h',
  'waytator-video-profile.c',
  'waytator-video-profile.h',
  'waytator-video-proxy.c',
  'waytator-video-proxy.h',
  'waytator-video-reach.c',
  'waytator-video-reach.h',
  'waytator-video-source.c',
  'waytator-video-source.h',
  'waytator-video-support.c',
  'waytator-video-support.h',
  'waytator-video-thumbnails.c',
  'waytator-video-thumbnails.h',
  'waytator-video-timeline.c',
  'waytator-video-timeline.h',
  'waytator-video-view.c',
  'waytator-video-view.h',
  'waytator-video-waveform.c',
  'waytator-video-writer.c',
  'waytator-video-writer.h',
  'waytator-actions.c',
  'waytator-actions.h',
  'waytator-window-actions.c',
  'waytator-window.c',
  'waytator-window.h',
  'waytator-window-private.h',
  'waytator-window-color.c',
  'waytator-window-palette.c',
  'waytator-window-shortcuts.c',
  'waytator-window-trash.c',
  'waytator-window-video.c',
  'waytator-window-video-tools.c',
)

configure_file(
  input: 'waytator-config.h.in',
  output: 'waytator-config.h',
  configuration: waytator_conf,
)

#read again on every build, so a rebuild after a new commit knows it. only from a checkout of waytator itself,
#a tarball unpacked inside some other repository would read that one's
if import('fs').exists(meson.project_source_root() / '.git')
  waytator_commit = vcs_tag(
    input: 'waytator-commit.h.in',
    output: 'waytator-commit.h',
    command: ['git', 'log', '-1', '--format=%ct'],
    fallback: get_option('commit_time'),
  )
else
  waytator_commit = configure_file(
    input: 'waytator-commit.h.in',
    output: 'waytator-commit.h',
    configuration: {'VCS_TAG': get_option('commit_time')},
  )
endif

waytator_resources = gnome.compile_resources(
  'waytator-resources',
  'waytator.gresource.xml',
  source_dir: 'ui',
  c_name: 'waytator',
)

#what the end to end tests read, only in builds made for them, see tests/e2e
waytator_c_args = []
if get_option('test_report')
  waytator_sources += files(
    'waytator-test-report.c',
    'waytator-window-test-report.c',
  )
  waytator_c_args += '-DWAYTATOR_ENABLE_TEST_REPORT'
endif

#the layer shell has to be linked ahead of libwayland-client to hook into it
waytator_deps = [layer_shell_dep, gtk_dep, adw_dep, wayland_client_dep, m_dep, video_deps]

#what the tests of a recording put stand-ins in the place of. the linker can't do that to a call it has already put together
#with what it calls, as it does with link-time optimization, which Fedora and Ubuntu build packages with
waytator_stood_in_for = static_library(
  'waytator-stood-in-for',
  'waytator-recorded-export.c',
  'waytator-recorder.c',
  c_args: [waytator_c_args, '-fno-lto'],
  dependencies: waytator_deps,
)

#linked whole, so every object goes in, the one that registers the resources included
waytator_app = static_library(
  'waytator-app',
  waytator_sources,
  waytator_commit,
  waytator_resources,
  waytator_stroke_sources,
  waytator_annotate_sources,
  waytator_video_edit_sources,
  waytator_video_overlay_sources,
  waytator_video_compose_sources,
  waytator_shortcut_rules_sources,
  waytator_recorded_keys_sources,
  wayland_protocol_sources,
  c_args: waytator_c_args,
  link_whole: waytator_stood_in_for,
  dependencies: waytator_deps,
)

executable(
  'waytator',
  'main.c',
  waytator_commit,
  c_args: waytator_c_args,
  link_whole: waytator_app,
  dependencies: waytator_deps,
  install: true,
)

#what runs as root to hear the user's shortcuts while a recording shows them. it links nothing, on purpose, and is built to
#stop at the first sign of its memory being tampered with, whatever the rest of waytator is built with. _FORTIFY_SOURCE needs
#optimization, and a distribution's own flags can have it already, which has to go first
waytator_hardening_args = cc.get_supported_arguments(
  '-U_FORTIFY_SOURCE',
  '-D_FORTIFY_SOURCE=3',
  '-fstack-protector-strong',
  '-fstack-clash-protection',
  '-ftrivial-auto-var-init=zero',
  '-fcf-protection',
  '-mbranch-protection=standard',
)
waytator_shortcut_helper = executable(
  'waytator-shortcut-helper',
  'waytator-shortcut-helper.c',
  waytator_shortcut_rules_sources,
  c_args: waytator_hardening_args,
  link_args: cc.get_supported_link_arguments('-Wl,-z,relro', '-Wl,-z,now', '-Wl,-z,noexecstack'),
  pie: true,
  override_options: ['optimization=2'],
  install: true,
  install_dir: get_option('libexecdir'),
)

#what polkit asks before it starts that. it only looks in /usr/share or wherever it was built for, so an install anywhere else
#gets polkit's own words for running a program, which works the same
configure_file(
  input: 'dev.faetalize.waytator.shortcuts.policy.in',
  output: 'dev.faetalize.waytator.shortcuts.policy',
  configuration: {'WAYTATOR_SHORTCUT_HELPER': waytator_shortcut_helper_path},
  install: true,
  install_dir: get_option('datadir') / 'polkit-1' / 'actions',
)

install_data(
  'dev.faetalize.waytator.desktop',
  install_dir: join_paths(get_option('datadir'), 'applications'),
)

install_data(
  'ui/icons/icon.png',
  install_dir: join_paths(get_option('datadir'), 'icons/hicolor/128x128/apps'),
  rename: 'dev.faetalize.waytator.png',
)

install_data(
  'ui/icons/icon-256.png',
  install_dir: join_paths(get_option('datadir'), 'icons/hicolor/256x256/apps'),
  rename: 'dev.faetalize.waytator.png',
)

install_data(
  'ui/icons/icon-512.png',
  install_dir: join_paths(get_option('datadir'), 'icons/hicolor/512x512/apps'),
  rename: 'dev.faetalize.waytator.png',
)
