# Launch milestone checkpoint

This records implemented behavior and open gates. It does not mark M1 through
M10 complete. The architecture correction and native backend extraction precede
this checkpoint; generic VM mechanisms are in the surface, with OS/CPU support
in depth and application behavior in image packages.

| Milestone | Implemented | Still required for the full gate |
| --- | --- | --- |
| M1 | Program metadata, package boundaries, full/minimal deployment, and inert export | Broader package/version compatibility belongs to M4 |
| M2 | Scoped arguments and streams; graph-managed store read/write/delete/list; explicit launch store grants; existing lower-level platform services | General host filesystem/directory streams, graph resource constructors/delegation, host-window ownership, broad graphics/input/network/audio access from packages |
| M3 | Script/image/REPL execution; event drain; durable idle checkpoints; explicit resume with fresh grants | Application instantiation/ownership, readiness and recovery protocol, supervised logs, remote attachment, complete exit/window routing |
| M4 | Explicit import dependency closure, cycle-safe export, no copied authority, durable graph publication to revisioned managed storage | Version resolution, provenance/integrity manifests, exact runtime pins, immutable templates and staged recreation |
| M5 | Image-library CLI; bounded loose-source directory discovery; platform default config/data directories; versioned settings and named profiles; explicit registrations; inert JSON launch plans; shared profile arguments and grants | Paginated/recursive discovery, durable running registry, graceful shutdown protocol, runtime pins and immutable templates |
| M6 | Portable GUI, persistent settings/roots/registrations, saved-profile selector, eight independent sessions, Running selection and retained output/log view; see manager.md | GUI profile creation/argument/grant editing, Copy command, template creation, remote discovery and cross-launcher supervision |
| M7 | Up to eight bundled images, read-only directory discovery/file reads, standalone boot/JIT/framebuffer, and the same launcher GUI with PS/2 image launch | Persistent storage driver and separate temporary/writable world installation |
| M8 | Existing loopback transport and scoped stream foundation | Remote catalog protocol, internet transport/TLS, authenticated download/install, cache, proxy/credentials, standalone network/storage drivers |
| M9 | Small text sample tested in script, REPL, minimal/full images and library launch; checkpoint reopening | Window/instance identity proof, complete deployment manifests and clean-machine relocation |
| M10 | Existing Warp/Weft/Knight subset regression checks, plus new storage/dependency tests | Version-1 specification and independent conformance, general text/collections, recursion/composition, contracts, complete reflection and supported resource semantics |

## Graph-managed storage

These are handler operations; pure Knight code cannot perform them:

```lisp
(store-read documents note self loaded)
(store-write documents note 0 self saved "hello")
(store-write documents note (get self revision) self saved "updated")
(store-delete documents note (get self revision) self saved)
(store-list documents self listed)
```

The package must receive the documents alias explicitly. Keys are single names,
not paths. Names containing path separators, dot/dot-dot, and undeclared aliases
are rejected. The data service owns its binary storage representation; this is
not permission to browse arbitrary host files or a finished image filesystem.

Completion handlers receive bytes, status, transferred length, and store
revision. Stream callbacks retain their existing fourth request-ID argument.
An expected revision of zero creates a new key. Reads return the current
revision; replacement/delete require that revision. Conflicts do not overwrite.
Delete retains a tombstone revision, so recreating the key also needs its
current revision. Listing returns newline-separated keys and revision zero.

Current graph I/O byte chunks and directory lists are at most 511 bytes. An oversized read/list
reports truncation rather than pretending to deliver the full value. Graph
revision operands are nonnegative signed-32-bit values; native store revisions
are 64-bit. Values beyond the graph range report exhausted and are not silently
truncated. General text and revision-value support remain M10 work.

Grant validation and payload copies happen for the whole queued graph batch
before publication. External operations happen during polling. Store requests
on the same handle run in order. A completed external write cannot be undone
by a later completion-handler failure. Revocation, deadlines and stale graph
checks retain their stream contracts.

```text
neo script PROGRAM --store documents EXISTING_DIRECTORY read-write
neo script PROGRAM --store documents EXISTING_DIRECTORY read
```

The canonical text-tool package has save-input, load-input, list-documents,
document-revision, transfer-status, and transfer-length handlers in image.neo.
For example:

```text
neo repl ../neo-image/neo-os/image.neo --program text-tool --store documents EXISTING_DIRECTORY read-write
```

Then send text-tool save-input, await, and send text-tool document-revision.
The REPL pumps asynchronous work while idle; await explicitly drains queued I/O
before inspecting its resulting state.
The sample's application state and storage policy are graph handlers, not C.

Each grant belongs only to the selected program's package. Up to eight explicit
store roots can be supplied. No root or host resource is reconstructed from
graph text. Language native ABI is now 10 for shared runtime accounting, expanded I/O and value buffers;
old language providers must be rejected and rebuilt.

## Durable checkpoints

```text
neo script PROGRAM --checkpoint EXISTING_DIRECTORY world --print-result -- abc
neo repl PROGRAM --resume EXISTING_DIRECTORY world
```

Checkpoint creates a new revisioned world record. An existing key is rejected
before program execution. Resume requires that key, validates/opens its graph,
and saves a replacement with the revision read at startup. A competing update
causes a conflict. Failed initialization/execution does not publish a checkpoint.
Quitting a REPL with pending work rejects checkpointing instead of recording an
unfinished queue as a durable world.

Only graph state is saved. Native handles, service grants, command arguments,
queues, and host processes are not serialized. Resume receives fresh explicit
grants. The record carries the current code too; it is not an automatic merge
with a newer source image. External effects and graph checkpoints are not one
distributed transaction. Periodic/automatic recovery and a supervised lifecycle
remain unfinished.

## Image-library CLI

```text
neo library import EXISTING_DIRECTORY sample SOURCE
neo library list EXISTING_DIRECTORY ANOTHER_EXISTING_DIRECTORY
neo library show EXISTING_DIRECTORY sample
neo library replace EXISTING_DIRECTORY sample 1 SOURCE
neo library run EXISTING_DIRECTORY sample
neo library run EXISTING_DIRECTORY sample PROGRAM_OBJECT
```

Import opens and validates graph data without executing it, then atomically
creates a managed record. Replace requires the exact revision. List validates
each candidate without running it and reports image/invalid plus its revision.
Show also remains inert. Run uses the normal image/program lifecycle and fresh
standard-stream grants; the library root is not granted to the launched package.

The managed-store catalog is separate from the bounded loose-source directory
scan. The launcher now has a default directory policy, persistent local profiles,
and a GUI. Remote catalogs and complete provenance/integrity remain unfinished.

## Declared dependency export

Minimal-image export includes the closure of explicitly declared imports into
named packages. Cyclic package imports terminate and preserve graph order.
Unrelated packages are excluded. References to unpackaged root objects do not
silently pull the rest of the world into the export; such exports fail final
validation. Host import authorizations and service grants never travel with the
code. A freshly opened export must receive authority again.

This resolves dependencies within the current image. It does not fetch packages,
select among versions, or infer authority from an import declaration.
