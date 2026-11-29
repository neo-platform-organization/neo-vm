# Prepared native body reuse

Each session retains up to four prepared native bodies, their value-record maps,
recursive subroutines and trace metadata. Repeating or alternating those
invocations can skip compilation. Entries contain code templates; executable
worker pages keep their existing lifetime.

## Dependencies

The key includes graph revision, body, receiver, parameter declaration, argument
count, document rights, result kind and trace mode. Host grant, argument, service
and memory-policy setters invalidate all retained preparations. Graph replacement and session
duplication do not inherit executable validity. Inert preparation during open is
never an authorized execution cache entry.

Integer argument values and current live slot payloads are loaded for each send,
not embedded in the key. Slot kinds currently remain fixed by their declarations.
Future kind-changing writes must invalidate their compilation dependencies.
Quoted message arguments are excluded because their temporary literal contents
can be specialized during compilation. Trace and ordinary execution are distinct
keys, as are different requested result kinds.

Failed compilation creates no cache entry and does not destroy unrelated retained
bodies. A runtime input failure can
retain valid code: a subsequent call with different inputs still executes its
guards. Reuse never preserves previous result or staging values.

## Lifetime and limits

Same-session execution and mutation remain serialized. Host callbacks must not
re-enter or replace that session during an active send. This is not a solution
for concurrent replacement of live activations.

The native execute callback is synchronous. Once it returns, replacing the
session's code template cannot invalidate an active worker frame. Worker code
pages retain their existing per-request lifetime. This change avoids repeated
encoding; it does not retain executable pages or establish a speedup for every
workload. A fifth distinct preparation evicts the oldest retained entry (FIFO);
hits do not change that order. Cache allocations are optional: allocation failure
keeps the newly prepared active body usable without retaining another copy.

Each entry owns its actual-sized code and bounded record/trace metadata. Eviction,
policy invalidation, replacement and session close free those allocations.
Duplication clears copied cache pointers before any fallible graph allocation.
Borrowed trace names never outlive their source graph. Retained templates are
outside the separate source-atom and live-value budgets; an aggregate process
budget is separate. The [shared runtime budget](runtime-memory.md) now charges
templates alongside staging and simultaneous candidates. The entry count and native code-size limit bound
retention. Fine-grained dependency tracking, concurrent activation replacement
and general graph/value reclamation remain open F5 work.

## Diagnostics

Language ABI 7 introduced compilation diagnostics with compile-attempts and
cache-hits. The current language ABI is 10; platform ABI stays 6. This bounded
multi-body cache does not change either public interface.
`jit-info` in the host console prints those counters, in that order.
`compile-info IMAGE` also exposes them without executing the entry. Attempts
include inert and failed preparation; counters saturate rather than wrap.
Graph replacement can reset counters with the new session implementation.
Neither snapshots nor image metadata serialize prepared code or its authority.

Public tests cover runtime arguments, mutable values, resizing, recursive code,
quoted specialization, graph replacement, trace/result modes, absent grants and
import revocation, inactive-entry revocation, FIFO eviction, different staging
maps and repeated populated-cache clone/delete cycles. Passing these tests does
not close all of F5.
