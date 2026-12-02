# fps-gen project rules

This repository is being narrowed to a Windows desktop application that takes live video from a capture card and generates intermediate frames using AMD GPU technology.

## Product scope

- Keep the capture input, frame timing, AMD frame-generation backend, required D3D12/Qt runtime, and focused controls needed to run them.
- Remove nonessential product features, including alternate vendor-specific frame-generation paths, remote-play clients, recording/editing/streaming, unrelated overlays, and their UI and packaging.
- Preserve upstream technical components and licenses only when the reduced application still needs them.
- Do not claim a backend or hardware combination works until its build and runtime have been verified.

## Changes

- Keep user-facing name, links, installer names, and output artifacts under `fps-gen`.
- Keep internal `veyra` identifiers only where they are engine interfaces required by retained technical code.
- Retain `LICENSE` and `THIRD_PARTY_NOTICES.md` and update notices when files or dependencies are removed.
- Keep README and development notes focused on the reduced product.
- Do not commit SDKs, runtime DLLs, model weights, credentials, or build outputs.
