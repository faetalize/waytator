# waytator

`waytator` is a fast screen-capture tool, image annotator and video editor, all in one.

* Screenshot and record your screen
* Edit and annotate images and videos
* GPU-accelerated, super light on resources
* CLI-friendly

Using niri or GNOME? See [Desktop-specific notes](#desktop-specific-notes).

<p  align="center">
  <img width="600" src="https://github.com/user-attachments/assets/489d2d45-5422-47c0-b8d4-d96d0b42dba1" />
</p>
<p  align="center">
  
<img width="600" src="https://github.com/user-attachments/assets/7bd789a5-f45c-4a10-a6d2-a778225ff345" />
</p>

## Build & Install

### Arch

Get it from the AUR:

```bash
yay -S waytator
```

### Fedora 45

```bash
curl -LO https://github.com/faetalize/waytator/releases/latest/download/waytator-fedora-x86_64.rpm
```

```bash
dnf install ./waytator-fedora-x86_64.rpm
```

On ARM:

```bash
curl -LO https://github.com/faetalize/waytator/releases/latest/download/waytator-fedora-aarch64.rpm
```

```bash
dnf install ./waytator-fedora-aarch64.rpm
```

For GPU-accelerated H.264 recording, add RPM Fusion's ffmpeg and drivers: see [RPM Fusion's multimedia guide](https://rpmfusion.org/Howto/Multimedia).

### Debian 13

```bash
curl -LO https://github.com/faetalize/waytator/releases/latest/download/waytator-debian-amd64.deb
```

```bash
apt install ./waytator-debian-amd64.deb
```

On ARM:

```bash
curl -LO https://github.com/faetalize/waytator/releases/latest/download/waytator-debian-arm64.deb
```

```bash
apt install ./waytator-debian-arm64.deb
```

### Ubuntu 26.04 and 26.10

```bash
curl -LO https://github.com/faetalize/waytator/releases/latest/download/waytator-ubuntu-amd64.deb
```

```bash
apt install ./waytator-ubuntu-amd64.deb
```

On ARM:

```bash
curl -LO https://github.com/faetalize/waytator/releases/latest/download/waytator-ubuntu-arm64.deb
```

```bash
apt install ./waytator-ubuntu-arm64.deb
```

### Nix

Waytator is in nixpkgs:

```bash
nix run nixpkgs#waytator
```

To get new releases the day they're out, use this repo's flake:

```bash
nix run github:faetalize/waytator/stable
```

To follow `master` instead:

```bash
nix run github:faetalize/waytator
```

For a smaller download without OCR, add `#waytator-minimal` to either:

```bash
nix run github:faetalize/waytator/stable#waytator-minimal
# OR
nix run github:faetalize/waytator#waytator-minimal
```

**Installing on NixOS:** add it as a flake input:

```nix
# flake.nix
inputs.waytator = {
  url = "github:faetalize/waytator/stable";
  # to follow master instead: url = "github:faetalize/waytator";
  inputs.nixpkgs.follows = "nixpkgs";
};
```

Then add the package to your system:

```nix
# configuration.nix
environment.systemPackages = [
  inputs.waytator.packages.${pkgs.stdenv.hostPlatform.system}.default
  # use .waytator-minimal instead of .default to install without OCR
];
```

To turn OCR off on a package you build yourself, override it with `enableOcr = false`.

### From source

1) Required build dependencies:

`meson` - `ninja` - `pkg-config` - `gtk4` - `libadwaita-1` - `gtk4-layer-shell` - `wayland` - `wayland-protocols` - `ffmpeg` - `libva` - `pipewire` - `rubberband` - `libdrm` - `gcc`/`clang`/any C compiler

2) Required runtime dependencies:

`wl-clipboard` for clipboard support

3) Recommended runtime dependencies:

`tesseract` for OCR support

`gifski` for better looking GIFs

`polkit` for showing shortcuts on recordings

4) Install into `~/.local`:

```bash
meson setup build --buildtype=release --prefix="$HOME/.local" # Override the prefix if needed
meson compile -C build
meson install -C build
```
DONE! Waytator is now installed and is usually detected by launchers instantly.

Result:

- the `waytator` binary: `${HOME}/.local/bin/waytator`
- the desktop entry: `${HOME}/.local/share/applications/dev.faetalize.waytator.desktop`
- the app icon: `dev.faetalize.waytator.png` under `${HOME}/.local/share/icons/hicolor/{128x128,256x256,512x512}/apps/`
- the helper that [shows shortcuts on recordings](#showing-the-shortcuts-you-press): `${HOME}/.local/libexec/waytator-shortcut-helper`
- the words of its password prompt: `${HOME}/.local/share/polkit-1/actions/dev.faetalize.waytator.shortcuts.policy`. polkit only looks for them system-wide, so the prompt from this install has polkit's own words

The app's identifier is `dev.faetalize.waytator`. If you have an older version of the app installed with a different identifier (e.g. `dev.waytator.Waytator`), make sure to remove it first to avoid conflicts.

### Troubleshooting

If `~/.local/bin` is not already on your `PATH`, add it in your shell profile. For example, add the following line to `~/.bashrc`:

```bash
export PATH="$HOME/.local/bin:$PATH"
```

If launchers fail to start `waytator` after installing from source, make sure your graphical session includes `~/.local/bin` in `PATH`, *not just your shell configuration*.

## Usage

### Annotating images

Open a screenshot or any other image to mark it up, then copy or save it:

```bash
waytator path/to/image.png          # open an image
grim -g "$(slurp)" - | waytator     # open an image piped in
waytator                            # open the app empty
```

Add `--name "Screenshot.png"` to name a piped image, or `--save-path ~/shot.png` to have Save write it there without asking. The extension picks the format.

You can also drop images and videos onto the window, or paste a copied one with `Ctrl+V`. Each one gets its own window unless the current one is empty.

The bin button moves the image's file to the trash and closes the window, for a screenshot you don't want to keep.

Tools have single-key shortcuts, shown on their buttons, and `[` and `]` change the size. Your pinned colors sit on the toolbar on keys `1` to `9`: right-click one to change it, or pin another color from the rainbow circle. They can all be changed in Preferences → Shortcuts, where any shortcut can also go on a right click or a drawing tablet's buttons.

Annotations stay editable. With the Select tool, click one to get a box around it:

* drag it to move it
* drag a corner to resize a rectangle, an ellipse or a text, or an end to reshape a line or an arrow
* drag the knob above the box to turn it
* use the buttons beside the box to edit a text or delete the annotation, or press `Delete`

Hold the snap key (`Shift`, changeable in Preferences) to turn in steps of 15°, keep a shape square and snap a line's end to 45°. Annotations stay editable after cropping, rotating or flipping the image.

The Color tool corrects the whole image, in three tabs:

* **Adjust**: Auto, brightness, contrast, saturation, warmth, tint and hue
* **Looks**: Vivid, Warm, Cool, Fade, Noir and Sepia, each as strong as you like
* **Effects**: Grayscale, Black & white, Posterize and Invert, which add up

Changes show live. Hold the image or `\` to see the original. They are kept when you press Apply or `Enter`, switch tools, copy or save, and `Escape` or Undo puts everything back. Annotations keep their colours.

To start each time with the tool you last used, and its colour and size, turn on Remember last tool in Preferences.

### Editing videos

Open a screen recording or any other video to edit it, then copy or save it:

```bash
waytator path/to/recording.mp4      # open a video
cat recording.mkv | waytator        # open a video piped in
```

Available functions: cropping, trimming, rotation, horizontal and vertical flipping, splitting, deletion of segments, muting, audio gain changes, pitch, speed changing, joins, annotations.

Copy puts the video on the clipboard as a file and only exports again once the edit or its profile changes. **Copied videos are temporary:** they are kept in `~/.cache/waytator/copies` and deleted about a week after they were last copied. Use Export to keep a video.

### Annotating videos

Draw arrows, shapes, lines and highlights on a video, write captions, blur or pixelate what nobody should see, and show the keys you press as key caps. Each annotation shows for as long as you want, and is there in the copy and in every export, GIFs too.

Press the Annotate button at the start of the toolbar, or a tool's key. Then draw where the video is:

* an annotation shows for 3 seconds from there, a keyboard shortcut for 1.5, a blur until the end of the video
* it gets a chip on the timeline's third track: drag it to another time, or drag an end to show it for longer or shorter
* drag a chip up or down to put it on another row, or between two rows for a new one. What is on a higher row is in front, only blurs are beneath everything. Something new goes on top
* with more than three rows, scroll the track with the wheel, a finger or the bar at its end. `Shift` and the wheel scroll through time
* click it, on the video or on the timeline, to move, resize, turn or recolor it, also before you press Annotate. The buttons beside it edit its words, put a copy right after it, or delete it
* cut, move or speed up the footage and its annotations go along

The **Text** tool (`T`) writes captions: white on a dark plate, so they read on any picture. Both colors are yours to pick, and with the plate's opacity at zero there is only the text. Click a caption with the tool, or double-click it any time, to change its words.

The **Keys** tool (`Y`) shows a keyboard shortcut. Click where it should go and press the shortcut, then `Enter`. To type one instead, such as `Ctrl+K Ctrl+S` or `Ctrl+Click`, click its field. The field under it is for a label that says what it does, such as `Open terminal`.

| Key | |
|---|---|
| `V` `B` `H` `R` `A` `T` `U` `Y` | Select, brush, highlighter, rectangle, arrow, text, blur, keys |
| `Alt` + arrows | Move what is selected by a pixel, with `Shift` by 10 |
| `Enter` | Edit the selected text or shortcut. With Text or Keys and nothing selected, place one where the last one was |
| `Ctrl` + `A` | Select all annotations |
| `Delete` | Delete what is selected |
| `Escape` | Let go of it, then leave annotating |

Playback and editing keys keep working meanwhile, so `Space`, `J`, `K`, `L`, the arrows, `I`, `O`, `S`, `M` and `C` are theirs. The circle and the line are in the shapes menu.

### Taking screenshots

waytator can take the screenshot itself and open it for annotating straight away:

```bash
waytator --screenshot               # select an area of the screen
waytator --screenshot screen        # screenshot a whole screen
waytator --screenshot all           # screenshot every screen in one picture
waytator --screenshot --notify      # show a notification that lets you edit the screenshot, optionally copying/saving it
```

While you pick what to screenshot, the bar on screen switches between area, screen and, with more than one screen, all of them. It also waits a few seconds first and turns on a magnifier for pixel-exact selections. An area can run across screens. Hold `Shift` to slow the cursor down. `Esc` or a right click cancels. The app itself has the same Screenshot and Record buttons.

Screenshots are saved to your Screenshots folder and copied to the clipboard. Both can be changed in Preferences.

Files are named like `Screenshot from 2026-11-27 14-05-09.png`. Preferences → Screenshots and Preferences → Recordings take your own name with strftime codes, such as `%y%m%d-%H%M%S`, and show an example as you type.

To prevent the editor from spawning after every screenshot, turn off Open in the editor in Preferences → Screenshots. `--notify` still lets you choose each time.

To only save the screenshots you choose to keep, turn off Save automatically in Preferences → Screenshots. Save in the editor then puts them in your screenshot folder.

A few more options:

```bash
waytator --screenshot --delay 3       # wait 3 seconds first
waytator --screenshot --screen DP-1   # screenshot that screen straight away
```

Bind these to keys in your compositor to screenshot and annotate in one step. On some desktops, the first screenshot asks for permission.

Run `waytator --help` for every option, including overriding shortcuts for one launch.

### Recording the screen

```bash
waytator --record               # record an area of the screen
waytator --record screen        # record a whole screen
waytator --record window        # record a window
waytator --record --notify      # save without opening the editor, but show a notification that lets you edit it. optionally also copies to clipboard
waytator --stop-recording       # stop the recording, never start one
```

Run the same command again to stop, or bind `--stop-recording` to a key of its own. Recordings are saved to your Screencasts folder, copied to the clipboard and opened in the editor. Copying and opening the editor can be turned off in Preferences → Recordings, and the folder changed there.

#### Showing the shortcuts you press

Showing off your setup? waytator puts the shortcuts you press on the recording as key caps, each with a label that says what it does. It works on any compositor.

List them in Preferences → Recordings, such as `Super+T` with the label `Open terminal`, and turn on Show shortcuts. The names from your compositor's settings work too: `Mod+Page_Down` or `XF86AudioRaiseVolume`. The bar that starts a recording has a button for it too.

Or press **Record** and then the shortcut, as with the Keys tool in the editor. That also catches the shortcuts your compositor has for itself, on niri, sway and GNOME at least. GNOME may ask you to allow it. Type the ones that don't get through, such as binds with `allow-inhibiting=false` on niri.

In the editor each one is an annotation like any other: move it, change its words or delete it. The recording keeps the ones you pressed, so they are back whenever you open it. What you change about them is in what you save or copy from the editor, like any other edit. Without the editor, or with `--notify`, they are put on the video before it is saved and copied.

**Recording asks for your password.** Wayland lets no app see keys meant for another one, so a small helper reads the keyboard with root's rights:

* it only tells waytator when a shortcut from your list is pressed, never what you type. A letter or a digit has to have `Ctrl`, `Alt` or `Super` with it, and the right `Alt` key alone doesn't count, since it types characters on many layouts
* it gives root's rights up before it reads the first key, and ends with the recording
* it is two files, written to be read: [`waytator-shortcut-helper.c`](src/waytator-shortcut-helper.c) and [`waytator-shortcut-rules.c`](src/waytator-shortcut-rules.c)
* installed in your home folder, as with the steps under [From source](#from-source), it lies where your own programs can change it. An install for the whole system avoids that

What it needs and can't do:

* polkit's `pkexec`, and a polkit agent to ask for the password. Most desktops have one, but on niri and other bare compositors you may have to start one yourself
* a letter and its modifier have to be on the same keyboard
* it doesn't see mouse buttons, or a keyboard you plug in while recording

### Running in background

To keep Waytator running in the background as a GLib application service ("daemon"), run:

```bash
waytator --gapplication-service
```

This will keep Waytator loaded in memory, allowing it to load faster in subsequent command invocations.

### Custom actions

Create an `actions.ini` in `~/.config/waytator/` to add buttons to the **Actions** menu in top right side of the annotator. The image the annotator has in memory is piped to the command as png on stdin.

```ini
[ocr]
label=Copy text (OCR)
command=tesseract stdin stdout
icon=ocr-symbolic.svg
stdout=clipboard
stderr=null
timeout=20
keybind=<Primary><Alt>o
close=false
```

- `[name]` – unique name of the button
- `label` – used for tooltip and notification body (defaults to name)
- `command` – the program and its arguments, required. No pipes or redirections work here, checkout stdout and stderr field for that purpose.
- `stdout`, `stderr` – where the output goes: `null` (default), `clipboard`, `file:PATH` (will be overwritten everytime) or `command:PROGRAM ARGS` stdout is only used when the command succeeds
- `close` – `true` closes the annotator after the action succeeded (default `false`)
- `icon` – 16x16 svg relative to `~/.config/waytator/icons/` (a `-symbolic.svg` name follows the theme colour). If svg is invalid, then a default icon would be used. Actions that share an icon, or all use the default one, get a number beside it (1, 2, 3…, in the order they are listed) so they can be told apart. An icon used by one action has no number.
- `timeout` – seconds before the command is killed (default 10, max 600)
- `detach` – `true` starts the command on its own detached from waytator and does not wait for it, so it keeps running after Waytator closes (default `false`). It still gets the image on stdin, which is handed over within 5 seconds. `stdout`, `stderr` and `timeout` are ignored and its output is discarded. The notification then means the command was started, only a failure to start is reported
- `keybind` – Keybinding to run the action. Keys already used by Waytator or other actions are refused

The command gets `WAYTATOR_IMAGE_WIDTH` and `WAYTATOR_IMAGE_HEIGHT` in its environment. A success shows a notification with the label as its body, a failure shows the reason (the first line of stderr when it is captured).

Arguments starting with `./` or `../` for commands are relative to `~/.config/waytator/`

The clipboard is set through `wl-copy`.

## Desktop-specific notes

Screenshots are tested on niri and GNOME.

### niri

Keybinds that screenshot and annotate in one step:

```kdl
// in your config.kdl, in the binds section
Print { spawn "waytator" "--screenshot"; }
Shift+Print { spawn "waytator" "--screenshot" "screen"; }
Ctrl+Print { spawn "waytator" "--screenshot" "--notify"; }
```

To keep niri's own screenshot UI instead, bind your screenshot key to `scripts/screenshot-to-waytator.sh`. Screenshots you save or copy there then open in waytator:

```kdl
// in your config.kdl, in the binds section
Print { spawn <path-to-screenshot-to-waytator.sh>; }
```

Floating waytator windows work best:

```kdl
// in your config.kdl
window-rule {
    match app-id=r#"^dev\.faetalize\.waytator$"#
    open-floating true
}
```

niri blurs only the wallpaper behind layer surfaces unless told otherwise. So that the recording bar and the countdown blur what's really behind them:

```kdl
// in your config.kdl
layer-rule {
    match namespace="^waytator-(recording|countdown)$"
    background-effect {
        xray false
    }
}
```

### GNOME

Taking a screenshot opens GNOME's own screenshot tool, and waytator edits the result. `--screen` doesn't work there.

## License

GPL-3.0-or-later.
