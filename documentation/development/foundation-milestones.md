# Language and platform foundation milestones

Latest verified work: [2026-11-29 checkpoint](foundation-checkpoint-2026-11-29.md).
The former hosted suite reached 377 conformance assertions and 35 integration
groups. Its cases now run through Python as 384 conformance and 144 integration
CLI fixtures per hosted platform. Standalone boot/native launch passes through
the Python QEMU check. Language ABI 10, platform ABI 6.

Active scope, 2026-11-24: finish the language/VM and platform foundation before
adding launcher features, the desktop or engine packages. The earlier M1-M10
launcher sequence remains historical context and is not this acceptance list.

| Gate | Work and required proof | Current status |
| --- | --- | --- |
| F1 | Audit current behavior, publish a v1 contract with limits, identify gaps and independent acceptance checks | Audit and baseline contract written; v1 targets documented; reviewable specification still has explicit F2-F4 syntax/design work |
| F2 | Practical Unicode text, bytes and collections; numeric rules, quotas, ownership and boundary tests | Shared runtime-owned memory budgets now cover candidates, staging and templates; bounded native values and explicit failures exist; general collections, larger values and grapheme operations unfinished |
| F3 | Prototypes, delegation, messages, object lifecycle, pure composition/recursion and contracts | Native scalar/rich recursion, pure function-object dispatch, image-written map/fold, predicate guards and kind boundaries exist; broader contracts and composition still need review against the v1 gate |
| F4 | Reflection, intentional interpretation, lossless views and transactional live replacement | Synchronous sends pin graph/policy and reject reentry or replacement until return; bounded revision-checked views exist; broader interpretations/view coverage remain open |
| F5 | Native execution of every public construct; invalidation and safe memory reclamation | Native emission and bounded four-body reuse with policy invalidation and owned-template cleanup exist; no interpreter fallback; fine-grained invalidation, concurrent activation replacement and general reclamation unfinished |
| F6 | Portable service contracts with resource ownership, cancellation, failure and unsupported semantics | Typed native services implemented in bounded profiles; graph/native coverage matrix below records missing exposure |
| F7 | Image packages access supported services through explicit grants, without application C | Streams, managed keys, timers, imports and scalar/buffer grants exist; broad resource construction/delegation unfinished |
| F8 | Supported Windows/Linux/standalone implementations pass the same applicable contracts | Existing Windows/Linux suites and standalone boot proof; hardware support and guarantees differ explicitly |
| F9 | Independent language conformance plus image-only computation, editing, persistence, I/O and cleanup exercises | New black-box conformance baseline and existing exercise; cannot close before F2-F8 |

The [language contract](../../../neo-image/documentation/language-v1.md) separates
implemented semantics from targets. None of the nine gates implies a finished
OS or engine, or complete standalone hardware support.

## F1 audit findings

The following records the original audit and subsequent fixes. In particular,
the original recursion and 64-byte-token findings below have been superseded by
native scalar recursion and separately bounded 1KiB value tokens.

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
  staging off the C stack. Names remain bounded. Source storage is still dense and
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
| Entropy / machine information | Typed native query | Explicit read-only package aliases through io-read; --query CLI grants; no ambient access |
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

Full hosted profiles run the tools/checks.py public fixtures through the normal test driver,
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

## 2026-11-29: sequence equality checkpoint
Resumed implementation at the user's request. Fixed text-equal/bytes-equal:
literals lacked materialized records. Both operands now use the bounded sequence
input helper, capturing the first before later operand effects. Existing stack
index use was already present. Added empty, embedded-zero, Unicode spelling,
nested-constructor, kind-denial and operand-capture tests.
Windows and Linux each pass 174 conformance checks. Both full integration suites
pass 35 groups (Windows full run had 166 checks before the 8 extra cases; its
final standalone conformance rerun passed all 174). Standalone binary and ISO
rebuilt and QEMU manager/native image launch passed. This also exercises the
previous session's recursion/division changes on Windows. No general claim of
rich recursion, allocation or completed F1-F9. No commits or pushes performed.

## 2026-11-29: native integer-vector equality
Added vector-equal using shared bounded equality lowering and indexed int32
loads. Literal, constructed and live inputs are captured left to right; results
are 1/0 and mixed kinds fail. Added 8 public cases for empty/different lengths,
full signed values, identical low bytes, element order, nested constructors,
kind denial and mutation of the earlier operand. This is bounded collection
progress, not dynamic allocation or closure of F2. Language guide updated.

Verification: Windows and Linux each passed 182 conformance checks and 35 integration groups. Standalone binary/ISO rebuilt and QEMU boot/native image launch passed. No commits or pushes in this pass.

## 2026-11-29: immutable sequence updates
Added bytes-with and vector-with: source, index, replacement. Native lowering
captures source, checks the saved index, then evaluates/checks the replacement
and stores into a fresh temporary. Raw serialization is invalidated and rebuilt
at the worker boundary. No source mutation or writable aliases. Index failure
prevents replacement evaluation; invalid bytes and ranges roll back staged state.
Added 21 public checks including capacity endpoints, signed limits, nesting,
source/index capture, source preservation, failures, rollback and Weft projection.
Language contract updated. F2 general allocation/quotas and broader collections
remain open; this is bounded value progress, not a new heap implementation.
Full Windows/Linux integration suites each pass 35 groups. Final Linux
conformance passes 203 checks. Standalone binary/ISO rebuilt and QEMU boot and
native launch pass. Final Windows conformance also passes 203 checks; no active tests at
note creation. Whitepaper hash unchanged; no commit or push requested.

## 2026-11-29: stable indexed reads
Reproduced a live vector read returning 9 instead of captured original 1 when
its index expression replaced the source slot. Fixed text-byte, bytes-at,
vector-at and f64-vector-at to snapshot the payload and length before compiling
index effects. Nested index temporaries are deeper than the reserved snapshot.
Literal table reads retain existing behavior; out-of-range contracts unchanged.
Added five tests: mutating/shrinking live sources for all four kinds, and a
constructed source surviving an index message. The initial binary64 test used
an invalid handler f64-to-int context; corrected it to receive-f64, without
weakening the operand-capture expectation. Language contract updated.
Linux passes 208 conformance checks and 35 groups. Standalone rebuilt and QEMU
boot/native launch passed. Windows also passes 208 conformance checks and 35 integration groups. No active tests.
F2/F1-F9 remain open; this fixes evaluation semantics, not allocation/quotas.
No commit or push requested.

## 2026-11-29: sparse owned live-value storage
Centralized session create/duplicate/release/adopt, then replaced the dense
per-cell live-value array with an owned pointer index. Only rich slots allocate
1KiB payload buffers. Duplicate deep-copies buffers with partial-failure cleanup;
adopt releases old buffers and moves replacement ownership; close frees owned
buffers. Borrowed service contexts and authority are unchanged. Native workers
still receive copied payloads, never these pointers. Value-size limits unchanged.
At 2048 x86_64 cells: index 16,384 bytes plus 1,024 per rich slot, excluding
allocator overhead, replacing a 2,097,152-byte inline live array. This is a
layout calculation, not a measured total RAM or speed improvement. Source cells
remain dense. General variable-size values, quotas and GC are still open.
Windows/Linux: 209 conformance checks and 35 integration groups each. Standalone
binary/ISO rebuilt; QEMU manager/native launch passes. Linux ASan+UBSan with
leak detection passed 128 clone/delete cycles; restored normal optimized Linux
build and reran lifecycle check. Same lifecycle driver passes on normal Windows.
Reusable tools/test_memory.py and documentation/development/value-storage.md
record the check and ownership rules. Allocation failure paths were reviewed,
not exhaustively fault-injected. Whitepaper hash unchanged. No active tests.
An initial Windows rebuild hit the previous test process's executable lock;
waited for completion and rebuilt successfully. No alternate executable names.
No commits or pushes requested. Next F2 work is variable-size allocation/quotas,
not more claims that bounded buffers establish a general heap.

## 2026-11-29: host-controlled live-value budgets
Added per-session live payload usage/limit accounting. Host API
neo_session_value_limit rejects limits below usage or above VM capacity without
changing policy. Console value-memory reports bytes/limit; limit-values BYTES
sets policy. compile-info adds inert live-value-bytes/live-value-limit counters.
Initial public open still uses the bounded 2MiB default. Reload/clone loading
inherits the host limit and checks before each allocation; failed candidates
leave original graph, revision, values and limit intact. Deletion recovers usage.
Only owned rich buffers are charged (1KiB each), not source/index/staging/code,
allocator overhead or aggregate simultaneous copies. General quotas remain open.
Language ABI is now 5, platform remains 6. Matching manifests, plugin tests,
provider/dispatch/bindings and docs updated. No graph primitive can raise budget.
Windows/Linux each pass 221 conformance checks and 35 integration groups.
Standalone binary/ISO rebuilt and QEMU boot/native image launch passes.
Linux ASan+UBSan leak-detection driver passed 128 clone/delete cycles plus quota
denial after partial candidate allocation; normal Windows driver also passes.
Normal optimized Linux build restored and lifecycle driver rerun successfully. No active tests. No commits
or pushes requested. F2/F1-F9 still open for variable-sized values and broader
allocation/GC/contracts/services; do not claim process-wide memory bounds.

## 2026-11-29: actual-sized live values and transactional growth
Live values now allocate serialized length plus terminator instead of 1KiB.
Initialization, session duplication and reload preservation use exact sizes.
Each send builds an owned replacement plan, computes the final total across all
writes before allocating, and prepares every buffer before external effects.
Commit moves prepared buffers and frees old ones without allocating. Wrapper
cleanup frees all unconsumed plans on every failure path. Lifecycle replacement
consumes the plan into its candidate, leaving the original unchanged on failure.
Quotas now charge actual serialized bytes (including escapes and terminator),
not decoded length. A heap-backed transaction plan adds temporary metadata outside
that quota; this remains a live-payload budget, not total process memory.
Value-token capacity stays 1024. Larger values/general GC/aggregate quotas remain.
Updated old fixed-charge tests; added growth/shrink, whole-send budget failure,
balanced growth+shrink and safe reload preservation. Windows/Linux pass 225
conformance checks and 35 integration groups each. Standalone rebuilt and QEMU
boot/native launch passed. Normal Windows lifecycle driver passes with exact
charges. Linux ASan/UBSan leak-detection lifecycle check passed 128 cycles plus partial quota failure. Restored normal
Linux build and reran the lifecycle check successfully. No active tests. No commits or pushes requested.

## 2026-11-29: proportional source atom storage
Replaced each source cell's inline 1KiB atom with an owned actual-sized spelling.
Structural/unused cells share an immutable empty spelling; references stay IDs.
Session create/duplicate/release/adopt initialize, independently copy, free or
move atoms. Parse allocations are bounded; failed loads clean partial atoms.
Dynamic receiver compilation borrows a stack reference spelling then restores
the owning cell. Quoted message arguments allocate/free temporary atoms.
Transforms allocate longer replacements and discard partial work on failure.
Metadata for 2048 x86_64 cells is 49,152 bytes plus actual strings and allocator
overhead, versus old 2,129,920-byte cell array. Layout calculation only, not a
process-memory/speed measurement. Individual atom/name and graph limits remain;
source allocations are still outside the live-value payload budget.
Added longer-atom transform isolation and varying quoted-argument reuse tests.
Windows/Linux each pass 227 conformance checks; both full 35-group integration
suites pass (Windows final 227-case rerun followed its 225-case full run).
Standalone binary/ISO rebuilt and QEMU boot/native launch passed.
ASan/UBSan with leak detection passed 128 clone/delete cycles, partial parse
cleanup and inert longer-atom transformation isolation. Normal Windows driver
also passes. Optimized Linux restored; all memory-driver checks pass. No active tests.
No commits/pushes requested. Remaining work includes broader allocation quotas,
larger values, collections, GC/invalidation and the other open F1-F9 gates.

## 2026-11-29: separate source atom budgets
Added host API neo_session_source_limit and console source-memory/limit-source.
compile-info reports actual source atom bytes and limit. Owned spellings include
terminators; empty structural cells have no atom allocation. Parsing, cloning,
reload, quoted arguments and transform scratch inherit/enforce source policy.
Denied allocations precede mutation; candidate cleanup preserves original graph,
revision and policy. Temporary argument charges are removed on send completion.
Scratch parsed/replacement atoms count, so a view/edit can need extra workspace.
Initial open uses the bounded 2MiB default. Separate source/live session budgets
still do not cap aggregate process or simultaneous candidate/staging memory.
Language ABI 6 and platform ABI 6 now; provider/dispatch/manifests/tests/docs
match. No image syntax can manufacture a larger budget or new authority.
Windows/Linux: 234 conformance checks and 35 integration groups each. Standalone
binary/ISO rebuilt; QEMU manager/native launch passes. ASan/UBSan leak-detection
checks passed 128 rich lifecycle cycles, partial parsing, longer transforms and
source-quota denial cleanup. Normal Windows driver also passes. Tool runtime
restart interrupted the first test launch; inspected state before restarting.
Normal optimized Linux restored and all memory checks rerun successfully. No active tests. No commits/pushes.
F1-F9 remain open: larger values, broader collections, aggregate ownership and
quotas, GC/invalidation, rich recursion/contracts, reflection activation and
remaining graph service bindings. Whitepaper unchanged.

## 2026-11-29: larger bounded numeric vectors
Replaced the obsolete 31-element bound with 128, derived from the existing
1024-byte decoded payload divided by the larger 8-byte numeric element size.
Both int32 and binary64 vectors share the bound; serialized tokens must still
fit independently. No raw record expansion or ABI change (language/platform6).
Fixed constructed-vector formatting to reserve both closing bracket and NUL:
long decimal spellings can exhaust token capacity before the element bound.
New checks cover 128-element literal/constructed indexing, 64-element matrix-
sized data, oversized literals/constructors, binary64 full-payload reads, exact
1023-byte serialization and rollback at one-byte overflow. Updated former
31-element boundary tests. This is bounded capacity, not arbitrary-size arrays.
Windows/Linux: 242 conformance checks and 35 integration groups each. Standalone
binary/ISO rebuilt and QEMU boot/native launch passes. ASan/UBSan ownership driver
passed with full 128-element integer and binary64 live values through 128 clone/
delete cycles, partial input and source quota cleanup. Normal Windows driver
also passes. Native execution cases are covered by hosted conformance, not the
inert sanitizer driver. Optimized Linux restored; all ownership checks rerun successfully. No active tests.
Docs and memory updated; whitepaper unchanged. No commits/pushes requested.
F1-F9 remain open, including larger tokens/values, general collections,
aggregate memory accounting, reclamation/invalidation, richer contracts and
remaining reflection/platform graph access.
