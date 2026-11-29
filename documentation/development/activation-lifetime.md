# Serialized live activations

A send pins its session's graph and host policy from preparation through native
execution, value validation, effect callbacks and publication. Reentrant sends,
graph replacement, cloning/deletion, source publication, policy/grant changes and
close report `session is executing` before changing that session.

The guard also precedes temporary quoted-argument insertion and rich receive
setup. A rejected nested receive cannot overwrite the outer call's result kind
or result buffer. All exits release the pin, including compile failures, native
failures, denied effects and successfully staged lifecycle changes.

Internal detached candidates start inactive. Their ownership and shared runtime
budget remain independent of whether the parent send is pinned. A successful
lifecycle adoption preserves the live pin until the outer send finishes.

## API and tooling

Language ABI10 makes close, stream/scheduler binding, document grants and document
sinks return a status string (NULL on success). Hosts should check these results;
they must not free a session's borrowed service contexts after a rejected close.
Other mutating operations retain their existing status-returning interfaces.
Matching surface and language components must be rebuilt.

Read-only snapshot and diagnostic queries can inspect committed state while a
send is active. They do not expose the send's unpublished values. After the send
returns, the normal revision-checked replacement APIs work again. No view
manufactures execution rights or turns a rejected edit into an implicit queue.

This is enforced synchronous lifetime management, not a multi-thread lock or
continuation API. Hosts must still serialize access from different native
threads. Concurrent frame rewriting and suspended activation editing remain
unsupported. Live editing between sends remains supported.

The integration test invokes every mutating API from a native-execute callback,
checks rejection and retained identity/revision, completes the outer rich result,
then publishes and executes a replacement successfully after return.
