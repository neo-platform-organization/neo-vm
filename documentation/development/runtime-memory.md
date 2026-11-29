# Shared runtime memory budget

Language ABI 9 adds a host-controlled budget shared by a live session and its
temporary graph, compiler and view candidates. Separate source-atom and live-value
limits remain useful sublimits, but no longer describe the only memory policy.

The default is 32MiB. A host may set up to 256MiB with
`neo_session_memory_limit`; image metadata and alternate views cannot raise it.
The console commands are `limit-memory BYTES` and `runtime-memory`. The latter
reports current bytes, limit and historical peak, in that order. compile-info
also reports runtime-bytes, runtime-peak and runtime-limit without execution.

## Ownership and coverage

Every language-runtime heap allocation carries an aligned ownership header that
retains its shared budget. The charge includes that header, payload and the
budget metadata itself. Charges cover session structs, source atoms, rich live
values, retained JIT templates, staging frames, value plans, compiler scratch,
serialized edit workspace and simultaneous reload/clone/projection candidates.

Duplication and reload share the budget rather than manufacturing a new allowance.
Replacement transfers ownership; deleting a candidate releases its charges.
Freeing the last allocation releases the budget. A failed operation must release
all its temporary allocations while leaving the live graph and revision intact.
The counter can therefore detect retained candidate or workspace leaks even when
the independent source and live-value counters look unchanged.

This is a bound on runtime-owned allocation, not process RSS. It excludes caller
buffers, C stacks, allocator-internal overhead, native worker mappings and service
resources. Services retain their own limits. Separate independently opened live
sessions have independent budgets; a host that needs a process-wide bound must
also constrain how many it opens.

## Failure and diagnostics

Allocation checks precede allocation and reject overflow. Exceeding the shared
budget reports `runtime memory limit exceeded`. Limits below current usage or
above the VM maximum are rejected without changing the limit or evicting code.
A successful limit change evicts retained JIT templates. Historical peak is not
reset and may exceed a subsequently lowered limit.

Optional template retention can fail while the active compiled body remains
usable. Native execution still needs its own staging and value-plan capacity;
that allocation can fail before the worker or external effects start. There is
no interpreter fallback.

The public tests cover exact-headroom denial for execution, clones, views,
transformations and quoted arguments; failed-limit stability; repeated late
candidate denial; exact usage recovery; and successful edits after raising the
limit. The ownership driver also exercises these paths without native execution
so it can run under AddressSanitizer and UBSan.
