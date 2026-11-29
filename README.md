# neo: three repositories

neo is split into three independent repositories. They are checked out beside
each other, not nested or embedded as submodules:

| Repository | Local directory | Responsibility |
| --- | --- | --- |
| [neo-vm](https://github.com/neo-platform-organization/neo-vm) | neo-vm/ | General VM: graph, languages, JIT, services, and preOS |
| [neo-depth](https://github.com/neo-platform-organization/neo-depth) | depth/ | Specific OS, CPU, device, and graphics support |
| [neo-image](https://github.com/neo-platform-organization/neo-image) | neo-image/ | Live image, programs, application state, and image-side behavior |

```text
git clone https://github.com/neo-platform-organization/neo-vm.git neo-vm
git clone https://github.com/neo-platform-organization/neo-depth.git depth
git clone https://github.com/neo-platform-organization/neo-image.git neo-image
cd neo-vm
make test TARGET=x86_64/Windows
```

Use mingw32-make with the MSYS2 UCRT64 toolchain on Windows. One Make entry
coordinates all three repositories. DEPTH_DIR and IMAGE_DIR can override the
sibling paths. Compatible component commits are recorded in components.json.
The VM uses C and assembly; host tools use Python 3.10 or later. A checked-in
full profile avoids interactive configuration when reproducing a release:

```text
make CONFIG=profiles/full.json test
```

```text
make test TARGET=x86_64/Linux
make test TARGET=x86_64 BOOT_MODE=surface
make test TARGET=x86_64 BOOT_MODE=cli
```

Outputs remain in build/x86_64/Windows, build/x86_64/Linux, or
build/x86_64/x86_64. Executable names remain neo.exe, neo, and neo.bin.
The sole canonical image is ../neo-image/neo-os/image.neo.

## Choose what goes into the VM

On its first build, make asks whether to include depth components. If Yes,
choose parts from the input/plugin list; dependencies are displayed and saved.
No builds a bootstrap-only VM without the language or preOS. Reconfigure with
make configure. See [plugin selection](documentation/development/plugin-selection.md).

Depth is passive source/data, not a manager. The VM builder owns inclusion.
The standard neo.plugin/1 format describes each selectable component.

## Surface and depth

The surface owns the general VM as a coherent system: the object graph,
language semantics, JIT compilation, live mutation, generic resource handling,
events, presentation, CLI/REPL, and preOS orchestration. These implementations
live in neo-vm/language and neo-vm/common.

Depth supplies specific OS and hardware implementations. Complexity alone is
not a reason to move a mechanism into depth. The VM builder includes selected
components through standard manifests, with surface components labeled surface.
Native plugins are trusted code, not an additional security sandbox.

The compiler emits the operations in neo-vm/machine.h. The selected depth CPU
component translates them into native instructions. The x86-64 backend is the
only implementation today. See [CPU backend](documentation/development/cpu-backend.md).

## Current execution

Programs run within an image. The same package can be exported to a minimal
image or kept in a full live environment. Host windows will present the same
application instance; window placement is not image or application instantiation.
Internal presentation remains the developer-default unless overridden.

```text
.\build\x86_64\Windows\neo.exe script ..\neo-image\neo-os\image.neo --program text-tool --print-result -- "hello world"
.\build\x86_64\Windows\neo.exe script ..\neo-image\neo-os\image.neo --program text-tool --repl -- hello
```

The sample counts UTF-8 bytes. The second command enters the REPL on that same
running image and instance. Script streams/arguments are explicitly granted;
REPL command input is reserved while attached. Async byte I/O and cleanup have
acceptance checks. General filesystem/network constructors, remote REPL attach,
complete language specifications, remote catalogs, and persistent launcher profiles remain unfinished.

The standalone x86_64 profile boots through UEFI with framebuffer, timer, PS/2,
serial CLI, and trusted integer JIT execution. It lacks hosted worker isolation,
binary64, persistent storage, networking, USB, and audio drivers. The ISO is boot
media, not an installer. Physical hardware remains unverified.

See [architecture](documentation/development/three-repositories.md),
[build](documentation/development/build.md), and
[milestones](documentation/development/launch-milestones.md).
The [foundation snapshot](https://github.com/neo-platform-organization/neo-foundation-snapshot)
is archived and unchanged.

The portable preOS GUI is available with neo --manager (or with no arguments). See [launcher guide](documentation/development/manager.md).
