{
  lib,
  stdenv,
  src,
  version,
  meson,
  ninja,
  pkg-config,
  glib,
  wayland-scanner,
  wrapGAppsHook4,
  gtk4,
  libadwaita,
  gtk4-layer-shell,
  wayland,
  wayland-protocols,
  adwaita-icon-theme,
  ffmpeg,
  libva,
  libdrm,
  libgbm,
  libGL,
  pipewire,
  rubberband,
  wl-clipboard,
  gifski,
  tesseract,
  dbus,
  shared-mime-info,
  # enableOcr matches the flag of the nixpkgs package. withOcr is the older name and still works
  withOcr ? true,
  enableOcr ? withOcr,
  # when the commit was made, the source has no .git to read it from
  commitTime ? 0,
}:

stdenv.mkDerivation {
  pname = "waytator";
  inherit version src;

  strictDeps = true;

  # meson looks up wayland-scanner as a build machine dependency
  depsBuildBuild = [ pkg-config ];

  nativeBuildInputs = [
    meson
    ninja
    pkg-config
    glib
    wayland-scanner
    wrapGAppsHook4
  ];

  buildInputs = [
    gtk4
    libadwaita
    gtk4-layer-shell
    wayland
    wayland-protocols
    adwaita-icon-theme
    ffmpeg
    libva
    libdrm
    libgbm
    libGL
    pipewire
    rubberband
  ];

  mesonBuildType = "release";
  mesonFlags = [ "-Dcommit_time=${toString commitTime}" ];

  # the tests run with every build, so a failing test fails the build and CI with it. the portal
  # test starts a bus of its own with dbus-daemon, and the build sandbox has no home to write to.
  # tests that need a gpu, a display or pipewire skip themselves. the sandbox has no MIME
  # database, which the test of what a piped stream opens as reads to guess its type
  doCheck = true;
  nativeCheckInputs = [ dbus ];
  preCheck = ''
    export HOME=$(mktemp -d)
    export XDG_DATA_DIRS=${shared-mime-info}/share''${XDG_DATA_DIRS:+:$XDG_DATA_DIRS}
  '';

  # only the app gets the wrapper that sets up GTK. the hook would also put one around
  # waytator-shortcut-helper in libexec, which pkexec starts as root and is meant to be nothing
  # but itself. pkexec comes from the system, since one from the store can't be setuid
  dontWrapGApps = true;
  postFixup = ''
    wrapGApp $out/bin/waytator
  '';

  # the app runs wl-copy for the clipboard, gifski for GIFs and tesseract for OCR. waytator only
  # runs tesseract in English, so the other languages' data would be dead weight
  preFixup = ''
    gappsWrapperArgs+=(
      --prefix PATH : ${
        lib.makeBinPath (
          [
            wl-clipboard
            gifski
          ]
          ++ lib.optional enableOcr (tesseract.override { enableLanguages = [ "eng" ]; })
        )
      }
    )
  '';

  meta = {
    homepage = "https://github.com/faetalize/waytator";
    description = "Fast screen capture and editing";
    license = lib.licenses.gpl3Plus;
    mainProgram = "waytator";
    platforms = lib.platforms.linux;
  };
}
