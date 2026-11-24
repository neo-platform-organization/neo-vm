# Language and platform foundation milestones

Active scope, 2026-11-24: finish the language/VM and platform foundation before
adding launcher features, the desktop or engine packages. The earlier M1-M10
launcher sequence remains historical context and is not this acceptance list.

| Gate | Work and required proof | Current status |
| --- | --- | --- |
| F1 | Audit current behavior, publish a v1 contract with limits, identify gaps and independent acceptance checks | Audit and baseline contract written; v1 targets documented; reviewable specification still has explicit F2-F4 syntax/design work |
| F2 | Practical Unicode text, bytes and collections; numeric rules, quotas, ownership and boundary tests | UTF-8 validation, 1 KiB tokens, heap-backed staging, native text concat/slice and scalar operations, pure text/byte calls and bounded byte/integer-vector construction, concat and slicing added; general allocation, collections and grapheme operations unfinished |
| F3 | Prototypes, delegation, messages, object lifecycle, pure composition/recursion and contracts | Bounded object mechanisms and composition exist; recursive calls expand until compiler limit; general contracts unfinished |
| F4 | Reflection, intentional interpretation, lossless views and transactional live replacement | Bounded revision-checked views exist; full executable/view coverage and activation lifecycle unfinished |
| F5 | Native execution of every public construct; invalidation and safe memory reclamation | Native emission exists; no interpreter fallback; general JIT cache, invalidation and GC unfinished |
| F6 | Portable service contracts with resource ownership, cancellation, failure and unsupported semantics | Typed native services implemented in bounded profiles; graph/native coverage matrix below records missing exposure |
| F7 | Image packages access supported services through explicit grants, without application C | Streams, managed keys, timers, imports and scalar/buffer grants exist; broad resource construction/delegation unfinished |
| F8 | Supported Windows/Linux/standalone implementations pass the same applicable contracts | Existing Windows/Linux suites and standalone boot proof; hardware support and guarantees differ explicitly |
| F9 | Independent language conformance plus image-only computation, editing, persistence, I/O and cleanup exercises | New black-box conformance baseline and existing exercise; cannot close before F2-F8 |

The [language contract](../../../neo-image/documentation/language-v1.md) separates
implemented semantics from targets. None of the nine gates implies a finished
OS or engine, or complete standalone hardware support.

## F1 audit findings

- Current parsing, translation and graph ownership live in surface. Native OS,
  x86_64 emission and devices live in depth. Application behavior stays in the
  canonical image. The preOS is explicitly a VM component.
- The source serializer is Warp, with Weft as a projection/authoring view and
  Knight as pure behavior in that graph. Retired evaluation wrappers are not
  compatibility requirements. Older mind documents describe superseded VMs.
- Calls are expanded by neo_compile; recursive behavior is not implemented.
  A depth-limit diagnostic is not recursion support.
- Fixed 64-byte tokens constrain text, bytes and serialized vectors independently
  of the larger native scratch records. Increasing one constant cannot solve
  practical text allocation, ownership and projection.
  The next F2 slice separates bounded name and value capacities, extends value
  tokens to 1 KiB, updates returned buffers and CLI argument encoding, and moves
  staging off the C stack. Names remain bounded. Storage is still dense and
  fixed-size; this is not a completed dynamic value heap.
- Quoted text previously accepted malformed UTF-8. The common literal scanner
  now rejects it in Warp, Weft and public text-message validation. Byte values
  retain arbitrary binary payloads. Byte-counting operations keep their meaning.
- Native text constructors and scalar access now operate on those values.
  call-text supports pure text-returning functions and faithful Weft projection.
  Capacity/range errors reject a send, and operand snapshots preserve evaluation
  order when later handler operands mutate slots. No interpreter fallback was
  introduced. Large literal byte indexing also uses a full-width native bounds
  comparison instead of the old immediate-size restriction.
- The existing foundation acceptance guide records a bounded earlier checkpoint,
  not completion of v1. Percentage estimates are not acceptance evidence.

## F6-F7 coverage audit

| Resource | Native mechanism | Current graph route / gap |
| --- | --- | --- |
| Console and streams | Scoped async streams, memory and standard channels | Explicit package aliases; no ambient host access |
| Arguments | Scoped argument preparation | argument-count / argument; fixed text limits |
| Files and directories | Read-granted roots, bounded direct file reads/listing | General graph file/directory API unfinished |
| Persistence | Revisioned managed bytes and tombstones | store-read/write/delete/list; small payloads and signed-32 graph revisions |
| Time and scheduling | Clock/wait, queue, cancellation | post/after and host completion hooks; bounded integer arguments |
| Network | Scoped loopback TCP/UDP endpoints | Transport tests exist; general graph endpoint construction and internet/TLS unfinished |
| Graphics | RGBA leases, software/OpenGL presentation on hosted targets | Explicit buffer sink; broader drawing/resource API unfinished |
| Input and windows | Normalized input, native surfaces, host window ownership | Exercise forwards input; general graph window construction/placement unfinished |
| Clipboard and audio | Optional scoped hosted services | General graph resource bindings unfinished |
| Entropy / machine information | Typed native query | No general graph constructor/query contract yet |
| Standalone | UEFI boot, input, framebuffer, bundled read-only sources | No durable storage/network/audio driver or hosted-style worker isolation |

Native presence must never be reported as graph accessibility. Unsupported
operations remain explicit errors; a stub does not satisfy a supported gate.
The larger-value tests also exposed Windows' legacy command-line code-page
conversion. Its native adapter now reads the UTF-16 command line and supplies
UTF-8 arguments through an optional platform ABI 6 callback. Trusted preOS file
opens also use a portable path adapter, with explicit UTF-16 conversion on Windows.
Conformance tests cover Unicode source files, imports and preview output paths.
These host operations are separate from image capabilities; general graph-facing
file/directory resource construction still needs its own contract.

## Acceptance commands

Run from the VM repository through its single Makefile:

```text
make CONFIG=YOUR_CONFIG TARGET=x86_64/Windows test
make CONFIG=YOUR_CONFIG TARGET=x86_64/Linux test
make CONFIG=YOUR_CONFIG TARGET=x86_64 test
```

Full hosted profiles run tools/conformance.mjs through the normal test driver,
followed by the existing integration tests. This baseline covers checked numeric
behavior, conditions, actual delegated receivers, duplicate/cyclic rejection,
purity denial, arity, explicit unsupported recursion, rollback, equivalent Weft
projection, Warp round trips, bytes/vectors and UTF-8 boundaries.
Standalone boot tests exercise a narrower integer profile. They are not silently
substituted for hosted conformance or binary64 tests.

## 2026-11-25: compact execution frames
Compilation now maps live rich slots, arguments and required temporaries to compact
native records. Unused bodies add no rich execution records. Canonical entry:
22,900 staging bytes versus 4,786,612 previously, with five value records.
This is staging memory only. Persistent source/live arrays remain dense; F2/F5
still need general allocation, collection work, GC and JIT cache/invalidation.
Language ABI 4 and platform ABI 6 require matching rebuilt components. Counted
worker packets validate frame sizes, restart on growth, clear retained capacity
before each request and copy only actual words. compile-info is inert.
Windows and Linux: 116 conformance cases and 35 regression session groups pass,
including worker growth/shrink, cleared tails, crash, timeout and recovery.
Standalone neo.bin/neo.iso rebuilt; QEMU manager/native image launch passes.
No OS/application migration or commits performed. Next foundation work remains
practical values/collections and allocation; do not declare v1/F1-F9 complete.

## 2026-11-25: bounded native collections
Implemented bytes(element...), bytes-concat, bytes-slice, vector(element...),
vector-concat and vector-slice, plus call-bytes/return-bytes in pure Knight code.
Operands are captured left to right; new range/capacity/byte-element failures
roll back the send. Constructed values work through live slots and Weft views.
Native operations compute elements and ranges. Surface serializes raw values at
the worker boundary, checking lengths before publication; this is not evaluation.
The CPU backend adds generic indexed int32 load/store encoding only.
Windows and Linux pass 156 conformance checks and 35 integration session groups
each. Standalone binary/ISO rebuilt; QEMU manager/native launch passes. The
whitepaper hash remains unchanged. No commit/push was requested.
F1-F9 are not complete: dynamic storage/quotas, general collections, recursion,
contracts, activation editing, reclamation/cache/invalidation and broad graph
resource construction remain. Do not relabel these bounded operations as v1.
User's code rule is recorded in c-conventions.md: readable spacing and comments
explaining intent, ownership, bounds, failure paths and native invariants.
