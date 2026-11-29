# neo documentation

Start with [the three-repository boundary](development/three-repositories.md).
The current inclusion mechanism is [VM plugin selection](development/plugin-selection.md).

These guides describe the current foundation snapshot. Guides for retired
runtimes have been removed; Git history preserves earlier implementations.

- [Build](development/build.md): dependencies, Make targets, and output paths.
- [Coined terms](coined/README.md): interpretive neutrality and generative coherence.
- [Active foundation milestones](development/foundation-milestones.md): F1-F9 audit, gates, service exposure and conformance.
- [CPU backend](development/cpu-backend.md): compiler operations, native encoding, and relocations.
- [JIT reuse](development/jit-reuse.md): prepared-body dependencies, invalidation and diagnostics.
- [Live value storage](development/value-storage.md): sparse slot buffers and session ownership.
- [Runtime memory](development/runtime-memory.md): shared accounting for live sessions, temporary candidates, templates and execution staging.
- [Activation lifetime](development/activation-lifetime.md): pinned sends, callback reentry rejection and safe replacement between sends.
- [Service queries](development/service-queries.md): explicitly granted clock, entropy and machine information through graph I/O.
- [Launch and language milestones](development/launch-milestones.md): active implementation sequence and language completion gates.
- [Milestone checkpoint](development/milestone-checkpoint.md): implemented launch/storage/library commands and open gates.
- [Image launcher GUI](development/manager.md): portable controls, image selection, task output, and standalone boot.
- [Pharo Launcher review](development/pharo-launcher-review.md): features adopted into the plan and differences needed for neo.
- [Image exercise](development/image-exercise.md): run and test the lifecycle gate.
- [Foundation acceptance](development/foundation-acceptance.md): language contracts and limits.
- [Platform services](reference/platform-services.md): resources, I/O, surfaces, and support limits.
- [Platform plan](development/platform-plan.md): staged design and remaining platform work.
- [C conventions](development/c-conventions.md): implementation rules.
- [Source tour](learning/code-tour.md): current source files and responsibilities.
- [Language and image](../../neo-image/documentation/README.md): Warp, Weft, and Knight.
- [Release notes](releases/v0.1.0-foundation.md): verified snapshot and unfinished work.
