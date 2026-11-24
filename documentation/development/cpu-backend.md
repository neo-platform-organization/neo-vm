# Compiler and CPU backend

The surface owns parsing, the graph, language rules, authority checks, live
mutation, and compilation decisions. It lowers executable forms into the
operations in neo-vm/machine.h. These operations are a compiler interface, not
another user language or an interpreted execution path.

The selected depth CPU component emits native code directly. The current
implementation is ../depth/cpu/x86_64.c, selected by neo.cpu.x86_64 through
cpu.plugin.json. The language component requires it explicitly. Platform-only
and bootstrap configurations do not include the compiler or CPU component.

## Values and operands

Native text lowering uses generic indexed byte loads/stores, constant masks,
left shifts and conditional branches. UTF-8 rules, scalar indexes, serialization
and capacity policy remain compiler lowering in surface; depth emits those CPU
operations. No C text interpreter or native pointer is embedded in the image.
Literal table comparisons now support full-width counts for the larger bounded
text/byte values.

Value, binary temporary, floating value, and index are abstract roles. The
compiler never chooses hardware registers. VM staging memory and local-frame
offsets are byte offsets. Integer operands carry 32-bit bit patterns; the
floating constant operation takes all 64 bits of a binary64 value. The backend
owns register selection, instruction encodings, displacement widths, native
calling conventions, stack adjustment, and branch encoding.

| Operation group | Operands and result |
| --- | --- |
| ENTER, RETURN | Local-frame byte count; enter a native call or return its signed integer result |
| FAIL | Failure code, frame bytes; return the existing native failure representation |
| CONSTANT, ZERO | Immediate integer, or no operands; produce the current value |
| LOAD_LOCAL, STORE_LOCAL, BINARY_LEFT | Frame offset; load/save a value, or retain the right operand and restore the left |
| LOAD_WORD, STORE_VALUE | Staging offset; read/write the current integer value |
| STORE_WORD, STORE_BYTE | Staging offset, immediate bits |
| INCREMENT_WORD | Staging offset |
| COMPARE | EQUAL, LESS, or GREATER; compare binary operands and produce an integer Boolean |
| ADD, SUBTRACT, MULTIPLY | No operands; compute with the binary operands and retain overflow status |
| EQUAL_LOCAL | Frame offset; compare the current value with a saved value |
| JUMP, BRANCH_ZERO, BRANCH_OVERFLOW | No operands; return a relocation handle in branch |
| COMPARE_WORD, COMPARE_WORD_CONSTANT | Staging offset and optional immediate; set comparison status |
| BRANCH_BELOW, BRANCH_NOT_EQUAL | No operands; branch on the preceding comparison |
| GUARD_BELOW, GUARD_EQUAL | Staging offset, expected/limit, failure code, frame bytes |
| COPY | Source offset, destination offset, record bytes; current record sizes are multiples of 16 |
| COPY_INDEXED | Index-word offset, destination stride, source offset, destination offset, record bytes |
| INDEX_LOAD, INDEX_LIMIT | Staging offset or immediate limit; prepare/check the trace index |
| BRANCH_AT_LEAST | Branch on an unsigned index comparison |
| INDEX_STORE_WORD, INDEX_STORE_VALUE | Trace-record offset and optional immediate; records have an eight-byte stride |
| INDEX_INCREMENT_STORE | Staging offset; increment and save the trace index |
| REQUEST_STORE | Request-count offset, field offset; store into a 32-byte request record |
| LOAD_F64, STORE_F64 | Staging offset |
| CONSTANT_F64 | Binary64 bits |
| INT_TO_F64, F64_TO_INT | Convert; the latter exposes a relocation for invalid signed-32-bit results |
| STORE_F64_LOCAL, F64_LEFT | Frame offset; save/restore floating operands |
| F64_BINARY | ADD, SUBTRACT, MULTIPLY, or DIVIDE |
| INDEXED_F64 | Staging data offset; load the indexed floating value after a bounds check |
| SEQUENCE_AT | Record offset, integer-vector flag; load an element or produce -1 outside bounds |
| TABLE_BYTE, TABLE_I32 | Element count; look up inline constant data, producing -1 outside bounds |
| TABLE_F64 | Element count, frame bytes; outside bounds returns the existing vector failure code |

This first contract retains the current staging layout and native result ABI.
Those constraints are explicit. It is not yet a general optimizing IR or a
promise that an ARM backend exists.

## Code and relocations

The caller owns the bounded output buffer. Emission returns false for an invalid
operation, operands, or insufficient space. A rejected operation leaves the
committed length and relocation handles unchanged; unused bytes beyond that
length may have been written. Previously committed code remains intact.

Code positions are lengths observed at operation boundaries. Branch and address
fields return opaque relocation handles. The compiler patches those handles to
observed code positions; it does not subtract instruction lengths or write
displacements. The backend checks bounds and signed relative reach.

Table operations return both an address relocation and a branch relocation.
The compiler points the address at the next position, appends literal data with
neo_machine_word or neo_machine_data, then points the branch after the data.
The backend owns the bounds check and all machine-specific control flow around
that data. No executable instruction bytes remain in the surface compiler.

This is static build-time selection. Loading arbitrary native backend libraries
at runtime, switching CPU architectures within a session, and cross-target
execution remain unsupported. Native depth code is trusted.

## Checks

The normal selftest checks bounded emission, invalid operands, preservation of
committed code, and forward/backward relocation. Existing language tests cover
arithmetic, overflow, branches, loops, messages, references, floating-point and
vector results, literal tables, grants, rollback, and deferred I/O. Hosted and
standalone tests execute code emitted by the same selected CPU source.

Collection concatenation and slicing also use generic indexed int32 loads and
stores. The compiler supplies a bounded element index held in a local; the CPU
backend alone chooses addressing modes and the four-byte scale. Native language
semantics, range checks and operand capture stay in surface. Constructed values
are serialized only after native execution, before publication at the worker
boundary. No expression interpreter was added.
