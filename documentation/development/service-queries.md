# Granted service queries

Image code can read entropy, monotonic time and machine information through the
existing io-read/completion protocol. The host must explicitly bind a query to
a package alias. Naming a channel in source or image metadata does not bind it.

For hosted launch, script/image/REPL modes accept:

```text
neo.exe script program.neo --query clock clock
neo.exe script program.neo --query hardware machine
neo.exe script program.neo --query random entropy
```

The first name is the image-visible alias; the second selects the query kind.
Grants belong to the selected program's package. Existing standard-stream and
store grants keep their behavior. Aliases cannot replace an existing binding.
Saved launcher profiles do not yet carry query grants; these flags and the native
binding API are the implemented routes.

## Image protocol

```lisp
(io-read clock self completed 8)
```

The ordinary completion handler receives bytes, status, length and request ID.
Queries are read-only. An io-write to their alias is denied. No native handle,
pointer, extra execution rights or ambient platform lookup enters the graph.

| Kind | Successful payload |
| --- | --- |
| entropy | The requested number of bytes, up to the graph chunk bound of511 |
| clock |8 bytes, unsigned monotonic nanoseconds in little-endian order |
| machine |20 bytes: page size, processor count and word bits as uint32 LE, then clock-resolution nanoseconds as uint64 LE |

Clock and machine reads require capacity for the whole record. Too-small reads
complete with NEO_TRUNCATED and no payload. Unsupported facilities also complete
with an explicit status and no payload. Time is an observation, not wall-clock
calendar time or a purity guarantee. The binary format does not depend on a host
C struct layout. Current graph arithmetic remains32-bit, so packages needing the
full unsigned value must handle its byte representation explicitly.

## Lifecycle

Query aliases use the same package, binding-generation and graph-revision checks
as stream/store aliases. Revoking and rebinding the same name does not authorize
already queued work. A stale graph revision is rejected before querying. Shutdown
closes native queries. Query failures do not expose partially initialized buffers.

The native layer exposes neo_services_query; the graph bridge uses
neo_ports_bind_query. The surface owns this generic protocol and byte encoding.
Specific entropy, clock and machine adapters remain in depth. A standalone host
can bind these same aliases, with explicit unsupported results where its adapter
lacks a facility. There is no claim that a hosted CLI test proves driver support.

Deterministic backend tests check exact bytes, cross-package and write denial,
revocation/rebinding, stale revisions, truncation, unsupported methods and shutdown.
Public CLI tests cover successful grants, missing grants, invalid kinds and alias
conflicts on Windows and Linux.
