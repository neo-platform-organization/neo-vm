# Image launcher

The preOS launcher now has a portable graphical interface. Its C implementation
belongs to the VM, not to the future image desktop. Image application behavior
remains in the graph. All controls inside the launcher are painted into the
shared RGBA surface; only the surrounding host window frame is native.

## Launch

From the surface repository:

```text
build\x86_64\Windows\neo.exe --manager ..\neo-image\neo-os\image.neo
build\x86_64\Windows\neo.exe --manager --renderer software ..\neo-image\neo-os\image.neo
build/x86_64/Linux/neo --manager ../neo-image/neo-os/image.neo
```

Running a full preOS build without arguments also opens the manager. The initial
lookup tries the canonical sibling image, a local neo-os directory, and the
executable-relative development checkout. Passing an explicit image path works
independently of the current directory. A missing default image leaves an empty
library with Open Image available; it does not launch an arbitrary file.

Add managed library roots on the command line:

```text
neo --manager SOURCE --library EXISTING_DIRECTORY --library ANOTHER_DIRECTORY
neo --manager SOURCE --program text-tool
```

The GUI and CLI share inert graph validation, managed image reads, conditional
imports, and program preparation. Discovery does not execute image handlers.

## Views

Image Library shows open images and managed-library records, search, selected
entry, stored revision, launch mode, Refresh, and Launch. Mouse wheel scrolls the
list; arrow keys navigate the filtered results. Enter launches the selection
when a text field is not focused. In search, Enter selects the first result.

Open Image accepts a source path and offers Open Once, Register in Place, or Import a Copy. Registration persists an absolute source path without copying or running it. Import
uses the active managed root and a lowercase key derived from the file name.
It creates a new record only; a collision keeps the existing image. Add Library
accepts an existing managed-store directory. All open roots are listed together;
Next Library chooses the destination for subsequent imports. Each root lists
managed revisioned records and loose .neo files. Scans are nonrecursive, sorted,
and limited to 128 directory entries. Exceeding that bound is reported rather
than presented as a complete scan. File reads use the granted root, reject
symlinks/reparse points and nonregular files, and inspect at most 64 KiB.

```text
neo library scan EXISTING_DIRECTORY ANOTHER_DIRECTORY
```

Settings selects automatic/OpenGL/software presentation, full or minimal
deployment, and an optional program object. Switching renderers recreates the
host surface while retaining launcher and image-task state. An unavailable
renderer restores the previous one. Settings are saved when persistent storage is available. A minimal deployment needs a package with program metadata; ordinary
unmarked graph entries retain the existing runner fallback behavior.

Appearance uses the supplied Nightash Metal theme. Choose System, Light, or Dark
and toggle transparency in Settings. F6 cycles appearance and F7 toggles reduced
transparency. These choices persist with the launcher configuration. Controls activate on mouse release
and show distinct raised, hover, focused, selected, disabled, and pressed states.

System follows Windows' application-theme preference, including changes while
the launcher is open. Linux currently reads an explicit GTK_THEME environment
setting; a desktop-portal theme provider is not implemented. Standalone and
unsupported providers fall back to Light. Explicit Light/Dark works everywhere.

```text
neo --manager SOURCE --theme dark
neo --manager SOURCE --theme light --opaque
```

Text fields support UTF-8 input, character deletion, Home/End, arrows, Tab,
Ctrl+A, and Ctrl+V. Paste uses the platform clipboard service only following
the explicit paste gesture. A pending paste is discarded if its field, cursor,
selection, or contents change. Values are bounded by their field sizes. The
initial baked font covers printable ASCII; other codepoints display a fallback
glyph while the original UTF-8 field contents are retained.

## Running images

The task runner keeps the GUI event loop active while polling graph scheduling
and I/O. It uses the same program/package preparation as CLI execution. Initial
entry and message callbacks are still synchronous native calls, subject to the
existing hosted worker timeout. This is cooperative supervision, not a new CPU
scheduler or stronger standalone isolation.

Up to eight sessions are retained at a time. Each launch opens a fresh image;
Running selects which session the bottom panel shows. The panel shows state, result, error,
and output. Click its output area for the scrollable Session Output view. Output is captured into an owned memory stream rather than requiring
a terminal. The stream is bounded at 64 KiB and the visible log retains 4 KiB.
Stop closes queues, image memory, and task-owned service resources, retaining the
captured log and result. Clear releases the retained record. Closing the launcher
stops all owned sessions. This registry is local to the running launcher and is
not a durable process registry. Window placement and application
instantiation inside that image remain separate future work.

GUI tasks receive empty input, captured output/error, the selected profile's
arguments, and its explicit named store grants. They do not inherit manager
roots or other handles. A profile receives fresh task-owned handles at launch.
Interactive stdin, image/application instantiation inside a session, remote
attachment, remote sources, and the image desktop remain separate work.

## Saved configuration and profiles

Windows configuration lives under LOCALAPPDATA/neo; its default managed image
library is LOCALAPPDATA/neo/images. Linux uses XDG_CONFIG_HOME/neo and
XDG_DATA_HOME/neo/images, falling back to HOME/.config and HOME/.local/share.
Platform code resolves and creates these directories. Standalone has no persistent
storage driver yet and keeps session settings only.

Use --config EXISTING_DIRECTORY to select a configuration store, or --clean to
ignore personal configuration. Headless --preview always avoids reading or writing
personal settings. Saved roots, registrations and store-grant paths must be absolute
so they survive a change of working directory. Relative paths still work for Open Once.

The versioned settings record is saved with an expected revision. A concurrent
save conflict or malformed existing record disables further writes for that
session and reports the problem instead of replacing another launcher's settings.
GUI changes are saved after a short debounce and at orderly close. The Settings
view shows the store location or explains that settings are session-only.

```text
neo launcher show
neo launcher --config EXISTING_DIRECTORY set theme dark
neo launcher profile add Development
neo launcher profile select Development
neo launcher profile set Development program text-tool
neo launcher profile set Development mode minimal
neo launcher profile args Development "hello world"
neo launcher profile grant Development documents ABSOLUTE_DIRECTORY read-write
neo launcher register ABSOLUTE_IMAGE_PATH
neo launcher root ABSOLUTE_LIBRARY_DIRECTORY
neo launcher plan Development IMAGE
neo launcher run Development IMAGE
```

The GUI's profile button cycles saved profiles. Create profiles and configure
arguments/grants through the CLI for now. Each profile supports up to sixteen
arguments and four named stores, subject to current language text limits.
The plan command validates preparation without running handlers and emits
neo.launch-plan/1 JSON containing a renderer choice and an argument vector.
Pass the vector to a process API; it is not a shell command or an artifact pin.

## Appearance and fonts

ui.c paints Nightash's satin aluminum/graphite controls, recessed fields,
warm paper, broad abstract wallpaper gradients, and tinted panels without blur.
It scales a 1024 by 720 layout while keeping its
aspect ratio. The same renderer and baked Lato glyphs run on Windows, Linux,
and standalone x86_64. Native DPI handling and presentation stay in depth.

The open font, license, rasterizer source, and baking tool are included. Normal
builds use the checked-in glyph data and require no font server or font library.
Regenerate it with make font-assets. See assets/fonts/README.md for provenance.
The supplied palette and visual references are under assets/themes/nightash.
The palette is converted into the shared C theme table by make theme-assets.
It remains independent of the selected graphics API and operating system.

Optional appearance and user-directory callbacks use platform service ABI
5, together with optional directory listing, bounded file reads and native argument conversion; matching
platform components must be rebuilt. Language ABI is now 10 for shared runtime memory accounting and policy. The
neo image and its application UI have not been themed in this change.

## Standalone boot

```text
make CONFIG=YOUR_CONFIG TARGET=x86_64 BOOT_MODE=manager test
```

Manager is now the default standalone boot mode. It requests a 1024 by 768 GOP
mode, discovers the bundled images through the shared directory service, and accepts PS/2 keyboard/mouse input.
The same C launcher and rasterizer run after firmware exit. Persistent managed
roots and remote catalogs remain unavailable without the missing storage/network
drivers. BOOT_MODE=surface and BOOT_MODE=cli retain the earlier exercise paths.

An optional BUNDLE_MANIFEST adds up to seven images alongside the canonical
image. Names are unique single .neo filenames. Sources resolve relative to the
manifest; every source must be valid UTF-8, NUL-free, and at most 64 KiB.
The packer does not execute or establish the compatibility of those sources.
The launcher validates each graph before offering execution.

```json
{"format":"neo.bundle/1","images":[{"name":"tools.neo","source":"path/to/source.neo"}]}
```

```text
make CONFIG=YOUR_CONFIG TARGET=x86_64 BUNDLE_MANIFEST=PATH_TO_MANIFEST test
```

Bundle records are read-only. They do not pretend to provide persistent storage
or writable checkpoint/settings records. Each opened stream retains its own
source and cursor. The resulting neo.bin and neo.iso embed the selected sources;
no loose image.neo is emitted into the build directory.

## Verification

The headless manager selftest opens and validates the canonical image without
executing it, renders the UI, launches the selection, checks completion, stops
the task, edits a field, and recovers from an invalid path. Existing Windows and
Linux suites check the shared CLI paths. The standalone QEMU test checks the
manager framebuffer and launches the bundled image by PS/2 mouse input.

For visual inspection without a display:

```text
neo --manager SOURCE --preview OUTPUT.ppm
neo --manager SOURCE --view settings --preview OUTPUT.ppm
```

Preview uses the production renderer with a headless surface and writes a PPM
image. It never launches the selected image.
