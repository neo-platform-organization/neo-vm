# Live value storage

Current accounting also has a [shared runtime budget](runtime-memory.md) for
session structs, source/live allocations, templates, staging and simultaneous
candidates. The separate counters described below remain useful sublimits;
their exclusions are not exclusions from the shared runtime-owned heap budget.

The source graph and live slot values have separate lifetimes. Source cells
own actual-sized atom spellings, and a rich live slot owns a separately allocated
buffer sized to its serialized spelling plus its terminating byte; integer
slots and non-slot cells own no rich buffer. A value still cannot exceed the
1,024-byte serialized-token capacity.
Native execution uses the existing compact temporary-record map.

Integer and binary64 vectors support up to 128 elements, derived from the
1,024-byte decoded payload and the larger eight-byte element representation.
Their serialized spelling must independently fit the token capacity. Long
decimal spellings can exhaust that capacity before reaching 128 elements.
Formatting reserves both a closing bracket and terminator; overflow rejects the
unpublished result. Byte and graph-I/O limits are unchanged by this extension.

## Ownership rules

Structural cells and unused cell IDs share a static empty atom. Nonempty source
atoms own their spelling plus a terminator. Parsing validates length before
allocation; duplication copies each atom independently; close and adoption
release or move that ownership. Quoted message arguments own temporary atoms
which are released after the send. Structural transforms allocate replacement
spellings instead of assuming the original spelling has spare capacity.

Dynamic receiver lowering temporarily borrows a stack spelling for a branch,
then restores the original owning cell before returning, including failure.
No native atom pointers are serialized or exposed as graph identities.

- Session creation starts with no owned live buffers.
- Loading allocates buffers only for rich slot initializers. A failed load
  releases all buffers allocated before the failure.
- Session duplication copies each owned buffer independently. If allocation
  fails partway through, cleanup frees only the candidate's allocations.
- Service callbacks and contexts remain borrowed. Duplicating graph state does
  not duplicate external resources or grant new capabilities.
- Validated lifecycle replacement releases the old session's buffers and moves
  replacement ownership without changing the public session address.
- Close releases all owned buffers and the session container.

The private create, duplicate, release and adopt helpers centralize these rules.
Do not copy session structs outside those helpers. Source views, probes, edits,
reload, clone/delete and execution failure paths must preserve the same rules.

Slot commits prepare separately allocated replacement buffers before publishing
any external effect. A heap-backed plan computes the final charge across all
changed slots before allocating. Growth and shrinkage in one transaction can
balance regardless of write order. Every failure path releases unpublished
buffers; successful commit moves them into live slots and frees the old buffers.
Commit itself does not allocate. The native worker never receives
these host pointers: value payloads still cross the counted frame boundary.

## Limits

The source cell index is still bounded, but atoms no longer reserve 1 KiB per
cell. On x86_64 its 2,048 metadata records occupy 49,152 bytes plus actual owned
spellings, excluding allocator overhead, instead of the old 2,129,920-byte cell
array. This is a layout calculation, not a total-memory measurement.

The live-value index at 2,048 cells on x86_64
uses 16,384 bytes plus each rich slot's actual serialized length and terminator,
excluding allocator overhead, versus
the old 2,097,152-byte live array. These are layout calculations, not measurements
of process memory or speed.

Values now use variable-sized live allocations within the existing token limit.
Larger values, aggregate memory quotas, shared immutable storage and
general garbage collection remain unfinished. Future sharing must not replace
independent ownership with untracked aliases.

## Live payload budgets

Language ABI 6 includes a host-controlled live-value limit and usage diagnostics.
Rebuild matching language components; platform ABI remains 6.

The host session console accepts `value-memory` to report usage and limit in
bytes, and `limit-values BYTES` to set a budget. The public host API is
neo_session_value_limit. A limit below current usage or above the VM capacity
is rejected without changing policy. Zero is valid for a scalar-only session.
The default is 2,097,152 bytes. Initial public session loading uses that bounded
default; the setter applies after open, not before initial parsing/allocation.

Each allocated rich slot consumes its serialized byte length plus one terminator.
For example, an empty text token needs three bytes and #00 needs four. Quotas
measure this representation, including text escape bytes, rather than just the
decoded payload. The previous fixed 1,024-byte-per-slot charge is superseded.
Loading a reload/clone candidate checks the inherited limit before allocating
each buffer. Failure releases the candidate and preserves the original graph,
revision, values and limit. Successful deletion recovers budget. Limits belong
to the host session, not serialized image metadata; a fresh session receives the
default until its host configures it. Interpretation cannot raise the limit.

This is not an aggregate process-memory bound. Candidate sessions and scratch
copies can coexist, each within its own inherited budget. The counter excludes
the pointer index, source cells, native staging, code, allocator overhead and
external resources. Separate total-memory accounting remains necessary.
Actual-sized source atom allocations are also outside the live-payload quota;
their count and individual length remain bounded by the source-format limits.

## Source atom budgets

Language ABI 6 adds source accounting and the host API neo_session_source_limit.
The console accepts `source-memory` and `limit-source BYTES`. Like live budgets,
limits cannot be below current usage or above 2,097,152 bytes; rejected changes
leave policy intact. Initial public loading uses that bounded default. Reload
and clone candidates inherit both source and live budgets instead of resetting
them from image data.

Source usage counts each owned atom spelling plus a terminator. Structural
cells share an empty spelling and add no atom charge; their cell metadata remains
outside this counter. Temporary quoted-message arguments are charged while
present and release their charge after the send, including execution failure.
Denied argument allocation occurs before the handler executes.

Scratch views and transforms inherit source limits. Their parsed detached atoms
and replacement spellings count too, so an edit can require workspace beyond
the original graph's atom usage. Denial discards the candidate, preserving the
live graph and revision. Each simultaneous session/candidate has its own limit;
this still does not establish an aggregate process bound. Temporary stack
spellings used during receiver lowering are not owned atom allocations.

`compile-info` reports source-atom-bytes and source-atom-limit without executing
the entry. Source and live counters have deliberately different coverage; do
not describe either as total process memory or infer authority from a spelling.

`compile-info IMAGE` also reports live-value-bytes and live-value-limit without
executing the entry. These counters describe owned buffer capacities, not RSS.

The public conformance suite includes repeated rich clone/delete cycles and
source-isolation checks. Allocation-failure cleanup is implemented, but the
current public tests do not inject allocator failures at every allocation site.

## Sanitizer check

From the repository root on Linux, using a full component profile:

```text
make CONFIG=.release/full-vm.json TARGET=x86_64/Linux -W neo-vm/language/jit.c CFLAGS="-std=c17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer" LDFLAGS="-fsanitize=address,undefined"
python3 tools/test_memory.py ./build/x86_64/Linux/neo
make CONFIG=.release/full-vm.json TARGET=x86_64/Linux -W neo-vm/language/jit.c
```

The fixture performs 128 clone/delete cycles without native worker execution,
with AddressSanitizer leak detection and UBSan failure enabled. It complements
the full integration suites; it does not establish safety for every failure
path. The last command restores the normal optimized executable. The test also
accepts an executable path as its first argument for non-sanitized target checks.
