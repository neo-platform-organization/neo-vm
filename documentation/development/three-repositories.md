# Surface, depth, and image repositories

The repositories are independent siblings: neo-vm, depth, and neo-image.
The canonical live image is ../neo-image/neo-os/image.neo, never a build copy.

## Responsibility

Surface defines and implements how neo works. Generic complexity belongs here
so the runtime can be understood as one system. Depth implements support for
particular machines and platforms. Image programs own application behavior.

Surface code:

- neo-vm/language: graph, language semantics, live updates, Weft lowering,
  Knight compilation, and JIT implementation.
- neo-vm/common: generic resource handling, console editing, events, I/O ports,
  presentation, CLI/REPL, launch mechanisms, and acceptance harnesses.
- neo-vm public contracts and validated component registration.
- tools/checks.py and fixtures/: public language/runtime regression suite.

Depth code:

- plugins: Windows/Linux adapters and standalone x86_64 boot, memory, interrupts,
  input, framebuffer, and serial support.
- provider.c and bindings.h: specific platform implementation registration.
- tools: target boot tests and image embedding.

Language and preOS manifests now belong to the surface repository and have
collection surface. Generic service helpers are a surface library required by
the platform component. Selection still uses the single surface Makefile and
input/plugins/catalog.json. A no-depth bootstrap does not include a language
frontend or a substitute host platform.

## CPU backend

The surface compiler emits operations through neo-vm/machine.h. Depth's
cpu/x86_64.c owns instruction encoding, register choices, stack adjustment,
and relocations. The compiler uses opaque relocation handles and contains no
instruction bytes. neo.cpu.x86_64 is a separate explicit build dependency of
neo.language. See [CPU backend](cpu-backend.md) for the contract and limits.

## Build and security

Targets and artifact names are unchanged. Native components are statically
linked trusted code. ABI validation checks interface compatibility, not safety.
Worker isolation and package grants retain their existing scope.

components.json records published sibling revisions. During this uncommitted
cross-repository migration the working depth checkout is required; the old
published revision does not contain the matching manifest changes.

The image repository owns programs, application state, and GUI policy.
The foundation snapshot remains historical. The whitepaper was rewritten at the
user's request on 2026-11-29 as a philosophical introduction; implementation
claims and acceptance evidence remain in the runtime documentation.
