# What Origami does

- **Every feature is a module.** You can turn a module on, turn it off or
  remove it. Each one records every change it makes, and removing it puts
  back exactly what was there before: files, JSON settings, even their
  formatting. `origamid uninstall` leaves no trace of Origami, and CI checks
  that on every push.
- **Home, a quick landing page:** a greeting for the time of day, by your
  first name: *Up late, Sam?* until 5, *Up early, Sam?* until 7, then *Good
  morning*, *Good afternoon* and *Good evening*. Then how long the machine has been awake ("Awake for"), as flip
  tiles; the theme you're wearing, with *Every theme* and *Surprise me*; a
  tile for each part of Origami (the bar, Spotlight, frames, glass and themes)
  saying how it's set, one click from its page.
- **Themes:** every Omarchy theme, put on with a click or the keyboard.
  Omarchy applies it just as its own switcher does. Undo, or Ctrl+Z, puts the
  last one back.
- **Frames and Glass on your desktop:** each page has a switch at the top
  that puts it on your desktop. Frames sets Hyprland's gaps, borders and
  corners; Glass blurs what's behind Origami's bar and Spotlight and makes
  frames see-through at the page's clarity (frosted, liquid or clear).
  **Liquid** is real liquid glass, drawn by Origami Liquid, Origami's own
  Hyprland plugin (based on HyprGlass): edges that bend what's behind them,
  colour split at the rim, fresnel glow and highlights, on frames and on
  each shape of Origami's bar and Spotlight. Hyprland loads it only while
  Liquid is picked, and drops it when you pick another or turn glass off.
  A plugin must match the Hyprland it loads into: the Glass page says
  whether Liquid is ready, paused for another Hyprland (glass shows as a
  bright frost then), or waiting for a log-out after a Hyprland update.
  When Hyprland updates, origamid rebuilds Liquid from its source into its
  own folder at the next login, and glass picks the new copy up; where it
  can't (no headers, no make), the page names what's missing.
  Some apps stay solid whatever the glass: games (as Omarchy tags them) and
  windows showing video by default, and any app added on the Glass page,
  from the apps open now or by its class. They're fully opaque and never
  drawn as liquid.
  Origami never edits your Hyprland files: it adds one file of its own to
  Omarchy's toggles folder, and turning the switch off deletes it.
  On a Hyprland without Omarchy, Frames and Glass keep that file in
  `~/.local/state/origami-hyprland` and give it to the running Hyprland with
  `hyprctl eval`: at login, after each change, and again whenever Hyprland
  reloads its config. Your config is never touched; turning a module off
  reloads it, and what's still on goes back in.
- **Displays, on the Frames page:** a card that drops down from one line
  (how many displays, and the one you're on) to your monitors drawn where they
  sit. Drag one and it snaps edge to edge against the others; pick one to set
  its resolution and refresh, scale (only scales that come out to whole
  pixels) and rotation. Omarchy applies each change and saves it for that
  monitor, then Origami asks *Keep these display settings?*: left alone for
  12 seconds, it goes back by itself, so a mode your screen can't show undoes
  itself. `origami --page displays` or Spotlight's *Displays* opens it.
- **The Prism:** Origami's iridescent mark turns in the corner, and flaps when
  you point at it, click it or turn the page.
- **Settings you handle, not toggles:** fold switches you peel or flick, dials
  with momentum, picture cards that tilt, a bar you drag to any edge, and gaps
  and corners dragged right on the frames. Previews show just the thing
  you're shaping. Every change offers an undo, and motion can be Full,
  Reduced or Off.
- **Origami's own bar:** the Prism, this screen's workspaces, the focused frame
  and the clock. It can be a strip, an island or a floating bar, on any edge,
  and can tuck itself away until you reach for it. On Omarchy, Omarchy's bar
  steps aside while it's on and comes back when it's off.
- **Spotlight:** a tap of the left Super key on its own, Super + Period, or
  Ctrl + K inside the app. Super with any other key works as before, and
  if something already uses the Super tap, Spotlight leaves it alone. Type
  to find apps, open frames, themes and Origami's pages; a sum is answered as you
  type, on a card of its own. Results come in sections (suggestions before
  you type, from what you pick often), in a panel that keeps one size. The
  bar along the bottom says what Enter does; Ctrl + K lists everything else
  for the selected result (copy its name or path, open its folder, bring a
  frame to this workspace, take it out of suggestions), and Ctrl + Enter
  runs the second action. The kind being searched sits at the end of the
  search bar: click it, or press Tab. On an island bar it drops out of the
  island. Its key is added to Hyprland only while it runs, and it
  never takes a key Omarchy uses.
- **Wallpapers:** Wallhaven's safe-for-work pictures (SFW is asked for and
  checked again, key or not): search, Top, Latest or Random, and pick one to
  make it the background through Omarchy. Picked pictures are downloaded into
  Origami's own folder and listed under Downloaded, ready without the
  network; Delete forgets one. An optional username and API key open your
  own Wallhaven collections; the key is kept readable by you alone and is
  never shown again or put on a command line. Removing Origami puts back the
  background you had before, or with `--keep-wallpapers` moves the downloads
  to ~/Pictures/Wallpapers.
- **Flyout picker:** Super + P (once it's on, on the Themes
  page) brings up a strip of themes along the bottom of the screen, drawn
  from their pictures or their own colours. Arrows look, Enter puts one on,
  Tab switches to your downloaded wallpapers, Escape closes. Its key is in
  Hyprland only while it runs, and it never takes a key already in use.
- **More themes:** the Themes page browses omarchytheme.com's catalog of
  community themes (searched by words and colour, most stars first), with
  each theme's preview or palette. Omarchy installs the chosen one from its
  repository (`omarchy theme install`), just as from its own menu. A theme
  the catalog flags for doing more than set colours shows what it does
  beside the button that installs it. Origami never installs over a theme
  of yours, removes only the themes it installed, and leaves installed
  themes behind when it's removed.
- **Palettes too (Advanced):** beside the catalog, Tinted Theming's base16
  schemes (MIT, each with its author) and Noctalia's community palettes (a
  dark and a light variant each; the collection states no licence). Each
  collection is one public archive, fetched at most once a week into the
  cache. Picking one writes an Omarchy theme of yours that credits where it
  came from, and puts it on; removing takes out only themes Origami
  converted, never the one in use. From a terminal:
  `origamid theme catalog [words] --from tinted|noctalia`, then
  `origamid theme install tinted:<scheme>`; and `origamid theme convert
  base16 <scheme.yaml>` turns a scheme file of your own into a theme.
- **Themes from wallpaper collections:** an open Wallhaven collection, or
  your downloaded wallpapers, fold into an Omarchy theme of their own
  (`wallhaven-<name>`): the pictures copied in as its backgrounds and
  Matugen's palette as its colours, put on at once. A theme of yours by
  that name is never touched. Removing Origami removes the themes it made
  (going back to the theme from before) unless `--keep-themes` keeps them.
- **Colours from the wallpaper:** Matugen makes a palette from the picture
  on screen. *Origami only* recolours Origami's app, bar and Spotlight;
  *Everything* makes an Omarchy theme from it (with the old theme's
  backgrounds) and switches to it, keeping the picture. Either follows the
  wallpaper as it changes, however it was changed. Picking another theme
  turns Everything off, and Off goes back to the theme you had. Matugen is
  installed when first needed (asked first), and offered for removal again
  when it's off and nothing else needs it.
- **Shells:** custom shells from GitHub, each pinned to one exact commit and
  built into Origami's own folder. It says what a shell needs and asks
  before installing packages (pacman, in a terminal). Start and stop it,
  start it at login, update it, and remove it with everything it left,
  offering the packages nothing else needs. Paste the source again to check for updates.
  See [shells/README.md](../shells/README.md).
- **Follows Omarchy:** the theme, the language (right-to-left included) and
  the frame rounding, all live.

Coming later: other wallpaper providers and animated wallpapers,
more theme sources, a frame organiser, lock
screen and login themes. See [the plan](plan.md).

## Compositors

origamid reads monitors, workspaces and windows, and focuses and moves them,
on **Hyprland** (its two IPC sockets), **niri** (its JSON socket,
`$NIRI_SOCKET`, with niri's event stream for changes) and **Mango** (the
socket `mmsg` uses, `$MANGO_INSTANCE_SIGNATURE`, with its `watch` streams).
Mango's tags are workspaces there, one set per monitor, with ids like
`DP-1:3`.

Frames and Glass reach niri and Mango too. Origami writes its part to a
file beside the compositor's config (`~/.config/niri/origami-frames.kdl`,
`~/.config/mango/origami-glass.conf`) and adds one marked line at the end of
the config that includes it (`include`, from niri 25.11; Mango's
`source_optional=`), only when that config is already there. niri reloads
by itself and Mango is asked to. Turning a module off takes the line and the
file away. niri gets blur from 26.04 on, and opacity before that; on Mango,
blur and opacity are Mango's own. Liquid glass is Hyprland's (Origami
Liquid), and is a frost elsewhere. "Games" and "Video" staying solid need
Hyprland's tags; listed apps stay solid everywhere. The bar's shortcut keys
are Hyprland's for now.

## Coming from Omagami

When an old Omagami setup is found (`~/.config/omagami`), Home offers to
bring it over: glass on or off, its opacity as clarity, its blur as frost,
corners, borders and Spotlight's prefixes. Whatever you've already set in
Origami stays. Omagami's own files are only read, never changed; retire it
with `omarchy plugin remove omagami` when you're ready. From a terminal:
`origamid migrate omagami [--dry-run]`.

## Lock screen

The Lock screen page picks how Omarchy's lock screen looks: Omarchy's own,
Glass, Paper, Outline or Underline. Each is a short `[lock]` block Origami
adds at the end of your `~/.config/omarchy/shell.toml`, between its own
markers, so the theme's colours still apply and unlocking (password or
fingerprint) stays Omarchy's. Turning the style off takes out only that
block; anything else you keep in the file stays as you left it.

Without Omarchy the same styles go to the locker there is, in the theme's
colours: **hyprlock** on Hyprland (Origami's `~/.config/hypr/origami-hyprlock.conf`,
sourced from a marked line at the end of `hyprlock.conf`) and **swaylock**
on niri and Mango (a marked block of options at the end of
`~/.config/swaylock/config`). "The locker's own" leaves either alone.

The boot screen that unlocks the drive needs nothing from Origami: Omarchy
recolours it from the theme on every `omarchy theme set`, and every theme
Origami puts on (picked, installed, made from wallpapers or from wallpaper
colours) goes through that.

A separate login screen is offered only where there is one: SDDM is the
login manager and the drive isn't encrypted (with an encrypted drive, the
drive's password at boot is the login). Then "Origami's login screen" puts
Origami's SDDM theme on it in the colours of your theme, asking for admin
rights. The only thing done as root is the small `origami-login` helper,
which writes `/etc/sddm.conf.d/50-origami.conf` and the theme's colours, and
deletes just those two when the switch goes off or Origami is uninstalled.
From a terminal: `origamid login status|apply|remove`.

## Frame organiser

With the organiser on (Frames page), **Super + Ctrl + Alt + arrows** snap
the focused frame through its display's zones: left or right takes half the
display, then up or down a quarter, up from a top quarter fills the display,
and down from there puts it back in the middle at a comfortable size. The
zones keep the Frames page's gaps and leave room for bars. A tiled frame
floats to take its zone; Super + T tiles it again. From a terminal:
`origamid frame move left|right|up|down`.

**Super + Z** opens the snap layouts (`origami-snap`): halves,
thirds, a wide left, a wide middle, quarters, and one side stacked. Pick a
zone with the arrows and Enter, or a click, and the focused frame goes
there; then the other frames on the workspace are offered, one zone at a
time, to fill the rest. Esc finishes. From a terminal:
`origamid frame put <layout> <zone> [<address>]`.

**Your own layouts** are made on the Frames page: a name, the columns as
percentages (such as `60 40`), the last column whole or split in two or
three, and every display or one by name. They show beside the built-in ones
in the snap layouts, on the displays they're for.

**Snap groups:** two frames or more placed together from the snap layouts
are remembered as a group. **Super + Z, then G** puts the last group back
together, each frame in its zone, after you've moved them about. From a
terminal: `origamid frame group restore`.

**On niri**, which lays windows out in scrolling columns, the same keys set
the focused column's width instead: left and right make it narrower or
wider, up fills the display, down halves it, and C centres it. They live in
a file of Origami's included from the end of `config.kdl`.

## Moving wallpapers

Omarchy plays video backgrounds itself, with owe. With "Play moving
wallpapers lightly" on (Wallpapers page), Origami writes owe's pausing rules
in `~/.config/owe/config.toml`: a fullscreen app always pauses the wallpaper,
it can rest under windows, and on battery it keeps playing, holds its frame
or shows a still picture. Turning it off puts back what was there before.

Under the same section, **Find moving wallpapers (Advanced)**, off until
turned on, searches MotionBGs (read from its pages, so it can break when the
site changes) or Pexels Videos (with your own free key from pexels.com/api,
kept readable by you alone). A picked video downloads once into Origami's
wallpaper folder, with the Wallhaven pictures, and Omarchy plays it. From a
terminal: `origamid wallpaper moving motionbgs|pexels [words]` and
`origamid wallpaper moving-set <provider> <id>`.

## More places for pictures

Wallhaven stays the default. **More places for pictures (Advanced)**, on the
Wallpapers page and off until turned on, also searches Openverse (openly
licensed pictures gathered from Wikimedia Commons, Flickr and other
collections; no key, mature results left out, and each credited with who
made it and its licence) or Pexels Photos (with the same free key as Pexels
Videos). A picked picture downloads once into Origami's wallpaper folder and
keeps a link to its page under Downloaded. From a terminal:
`origamid wallpaper moving openverse|pexelsphoto [words]` and
`origamid wallpaper moving-set <provider> <id>`.

## Around the theme

- **Font and icons** (Themes page): Omarchy's monospace font and app icon
  set, set through `omarchy font set` and `omarchy icons set`.
- **Day and night** (Themes page): a day theme and a night theme, each from
  a time you choose. `origamid serve` turns them over; a theme you pick by
  hand stays until the next turn.
- **App colours** (Themes page, module `origami.apps`): GTK 3, GTK 4
  (libadwaita) and Qt apps in one of four schemes. *System* leaves them to
  the Omarchy theme, as Omarchy sets them up, and changes nothing. *Light*
  and *Dark* give every app a calm light or dark ground with the theme's
  accent, whatever the theme. *Custom* takes the background, text and accent
  you pick from the theme's colours or type as `#rrggbb`, and says so when
  the text would be hard to read. GTK gets a marked block of named colours in
  `~/.config/gtk-3.0/gtk.css` and `~/.config/gtk-4.0/gtk.css`; Qt apps get a
  colour scheme in `~/.config/qtengine/origami.colors`, which qtengine's
  config is pointed at; GNOME's light or dark preference is set to match. A
  theme-set hook puts them back after Omarchy changes theme, with the new
  accent. Turning it off takes all of it out and gives apps back to the
  theme. Apps already open pick up the change when they next start.
- **Slideshow** (Wallpapers page): the theme's next background every 15
  minutes, hour or day.
- **Profiles** (Interface page): save the whole setup under a name
  (Origami's settings and parts, the theme, the font and the icons) and put
  it on again later. From a terminal: `origamid profile list|save|load|forget`.

Cursor themes aren't offered: Omarchy has no command for them yet, and
Origami follows Omarchy rather than editing its config around it.

