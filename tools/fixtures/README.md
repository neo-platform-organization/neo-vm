# Public CLI fixtures

These are fixed inputs and expected responses for the public executable. Make
uses the Python runner in `tools/checks.py`; the runner cannot update expectations.
The source payloads in `sources.json` are base64 so malformed UTF-8 survives intact.
The test binds path markers to new temporary directories and removes those
directories on exit. The checked-in image remains the canonical image source.
File entries are deltas from the preceding case in that suite. This avoids
repeating unchanged source payload references while retaining every invocation.

Each hosted profile contains 384 conformance invocations and 144 integration
invocations. They preserve the verified cases from the former JavaScript suite,
including the original 377 conformance assertions and 35 integration groups.
The counts differ because some assertions involved multiple executable calls.
Python also checks framebuffer files, preview equivalence, asynchronous idle
delivery and ownership/quota recovery. Native service and worker self-tests
remain C and run through the same executable.

Profiles differ where native instruction sizes, platform capabilities and paths
differ. Expected memory and compilation metrics are deliberate snapshots. An
intentional layout change requires reviewing those expectations. A passing
executable must never regenerate its own reference responses.

Add new cases with a description, explicit source bytes and expected result.
Do not weaken a response comparison to make a regression pass. Application code
and new language constructs belong in neo fixtures or the image, not in Python.
