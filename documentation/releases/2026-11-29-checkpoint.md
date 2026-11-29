# Foundation checkpoint, 2026-11-29

This checkpoint adds native recursion over supported rich values, pure function
objects, declarative kind contracts and graph-facing platform queries. Shared
memory budgets account for runtime-owned allocations, and synchronous execution
pins the session against reentrant mutation. Prepared native bodies are reused
within the documented bounded cache.

The VM and platform adapters use C and assembly. Build configuration, asset
generation, acceptance tests and standalone packing now use Python standard
library tools. Make remains the build entry point. Node.js and a C++ compiler
are not required. C headers are identified explicitly for GitHub language
classification; vendored and generated files are marked separately.

## Verification

Windows and Linux each pass 384 public conformance invocations and 144
integration invocations, plus plugin validation, bundle validation, idle timer
delivery and ownership/quota recovery checks. The standalone binary and ISO pass
the QEMU manager check, including framebuffer output, mouse selection and native
image launch. Windows build/test passed without Node on PATH.

The foundation gates remain open. General collections and larger values, broader
graph interpretations, fine-grained code invalidation and general resource
construction are unfinished. Standalone is a trusted integer profile; it does
not provide hosted worker isolation or complete physical hardware support.

## Reproduce

Place the repositories side by side as neo-vm, depth and neo-image. Check out the
component commits recorded in components.json, then run from neo-vm:

```text
make CONFIG=profiles/full.json TARGET=x86_64/Windows test
make CONFIG=profiles/full.json TARGET=x86_64/Linux test
make CONFIG=profiles/full.json TARGET=x86_64 test
```

On Windows use mingw32-make and MSYS2 UCRT64 GCC. PYTHON can name a full Python
3.10+ interpreter path. Linux and standalone builds started on Windows delegate
to WSL Debian. Platform dependencies are listed in the build guide.

Release archives contain the public source repositories, hosted executables or
standalone binary/ISO, license notices and checksums. The canonical source image
stays under neo-image/neo-os/image.neo. Private project memory, caches, local
credentials and editor-development work are excluded.
