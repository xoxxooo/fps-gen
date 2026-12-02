# fps-gen: instructions for coding agents

## Product intent

This repository is being narrowed from a general capture, enhancement, streaming, and playback application to **fps-gen**: a Windows program that takes live video from a capture card, generates intermediate frames using AMD GPU technology, and presents the result.

The intended path is:

```text
HDMI source → capture card → Windows capture input → cadence/frame preparation
            → AMD motion estimation and frame generation → Direct3D 12 display
```

Keep only code and dependencies required for capture, frame timing, AMD frame generation/motion estimation, D3D12 presentation, and a small Qt/QML control interface. Keep a no-flow fallback if an optional AMD SDK component is unavailable. Remove product features and backends outside this path, including NVIDIA Optical Flow, DLSS/NGX, Reflex/low-latency, NVIDIA VRR, NVIDIA-specific overlays, crosshair/subtitle hold, Remote Play/Moonlight/Xbox clients, recording/editing, streaming/OBS, and general-purpose enhancement.

This is the desired scope, **not a statement that the cleanup or hardware validation is complete**. Check the code and build configuration before describing a feature as removed or supported.

## Repository and Git

- The active working repository is `C:\Users\SNUS\Documents\fps-gen-main`.
- `origin` is `https://github.com/xoxxooo/fps-gen.git`; the integration baseline is `origin/main`.
- Continue work in this existing working directory. Do not make a separate clone or replace this directory.
- The user has explicitly asked that this cleanup be merged and that work continue only on `main`. Work directly in this existing checkout on `main`; push completed work to `origin/main`. Do not create or switch to another work branch or clone. Never force-push or publish a release.
- At the start of each task, inspect `git status --short --branch`, current branch, remotes, and recent commits. Preserve changes already present in the working tree; never reset/clean the tree to make a task easier.
- Keep commits scoped and descriptive. Do not include generated SDK/runtime files, build output, credentials, or logs by accident. Keep `LICENSE` and `THIRD_PARTY_NOTICES.md` accurate for retained components.

### Known state at the time these instructions were written

- Working branch: `main`, tracking `origin/main`.
- Current pushed `main` baseline: `97707c73` (`Remove NVIDIA Reflex latency integration`). It includes the earlier product-surface removals, AMD-backend migration notes, and removal of the per-application G-SYNC profile tool and NVIDIA Reflex. Continue directly on `main` and push completed work to `origin/main`.
- The first pushed pass replaced the README, changed the product name/links and Windows executable output to `fps-gen`, added `docs/ARCHITECTURE.md`, and removed the old product history/documentation tree.
- The Windows engine and QML still contain legacy product features and vendor backends. The README explicitly says migration is incomplete. Continue the code and build cleanup; do not treat the work below as the finished product.
- The separate Linux/macOS preview, OBS plugins, old website, installer/release packaging, portable build workflow, historical acceptance/performance scripts, PushFPS promo/screenshots, old build wrappers, and product-specific GitHub templates have been removed. The Windows build workflow and cross-branch model/translation/test workflows are removed pending a clean fps-gen build flow.
- Root `README.md` and `docs/ARCHITECTURE.md` describe the intended target and explicitly mark the migration unverified. Most legacy UI and production code is still present. The old `docs/` history tree was removed; do not restore it wholesale.
- The frame-generation picker now offers FSR 3.1, FSR 4 ML, and AMD FRC only. Persisted DLSS, XeSS, VFG, ANR, and PushFlow selections are routed to an AMD FSR fallback when hardware availability is reconciled. The legacy enum/backend implementations and their CMake dependencies have not yet been removed.
- The per-application NVIDIA G-SYNC profile repair/check UI, controller, DRS ABI shim, tests, and translation entries have been removed. The display VRR query is being narrowed to AMD ADL FreeSync; NVAPI monitor queries are removed in the current cleanup changes.
- The native NVIDIA Reflex session, vendor low-latency preference and editor have been removed and pushed. The generic one-frame DXGI presentation queue remains.
- `src/ui/QmlPlayerBridge_p.h` has a local, uncommitted change moving Discord state members outside `VEYRA_ENABLE_REMOTEPLAY`; this fixed a prior local build where Discord bridge code compiled while Remote Play was disabled. Review it before including or reverting it.
- `aqtinstall.log` is an untracked local installation log. Do not commit it.
- No build or test has been run for the cleanup branch.

## Remaining high-priority work

1. Make the actual executable path AMD capture → frame preparation → AMD frame generation → D3D12 presentation, with only source and frame-generation controls in the UI.
2. Remove NGX/DLSS, NVIDIA Optical Flow, vendor VFG, NVAPI display queries/VRR coupling, overlay/HUD-hold, Remote Play/Moonlight/Xbox, studio/streaming, recording/export, and unrelated enhancement code from the app build and source tree. Trace CMake links and C++ call sites before removing shared engine code. The current `veyra_engine` link line still includes `veyra_ngx`; `src/pipeline/EnhanceGraph.cpp` contains direct NGX, NVOF, and non-AMD feature paths.
3. Reduce `qml/Veyra/Main.qml`, `qml/Veyra/qmldir`, and the Qt bridge to capture-card connection, AMD frame-generation settings, and output. `QmlPlayerBridge.h` exposes capture properties (`captureDevices`, format/rate/pixel options) and frame-generation settings; use the existing typed API rather than inventing parallel preference state.
4. Replace the removed Windows build workflow with a minimal fps-gen configure/build flow only after the CMake graph no longer requires NVIDIA SDKs or old runtime packaging.
5. Remove remaining obsolete QML, C++ bridge APIs, tests, and product assets only after tracing their retained references. Keep upstream attribution and required license notices.
6. Update this handoff, README, architecture doc, workflows, and notices together; keep claims of compatibility/build success factual.

## Architecture map

- `CMakeLists.txt`: dependency selection, shader compilation, engine libraries, QML application, packaging metadata, and many legacy test targets. Audit every transitive link and generated-artifact reference when removing a backend.
- `src/source/` and `include/veyra/source/`: Windows capture devices, source negotiation, and frame ingestion. Preserve the capture-card path and the timestamp/format handling it relies on.
- `src/pipeline/` and `include/veyra/pipeline/`: frame preparation, optical-flow guidance, D3D12 passes, and frame-generation graph. Trace all references before deleting a pass or shader.
- AMD-related implementation currently includes `src/pipeline/AmfFrcBackend.cpp`, `src/guidance/AmdOpticalFlow.cpp`, and FidelityFX SDK integration in `CMakeLists.txt`. Verify whether each is the intended AMD path before keeping it.
- `src/engine/` and `include/veyra/engine/`: session and presentation orchestration. Keep only the real-time capture-to-display path needed by fps-gen.
- `src/gfx/`: D3D12 device, queue, resource, and presentation support. Retain the pieces used by the AMD graph and display output.
- `apps/veyra-qml/`, `src/ui/`, and `qml/Veyra/`: existing application entry point, bridge, and full legacy interface. The UI currently exposes many unrelated features; reduce it rather than merely hiding settings in documentation.
- `src/ngx/`, NVIDIA-related code, `src/remoteplay/`, `src/moonlight/`, `src/xbox/`, `src/virtualcam/`, recording/streaming/export code, and their UI/package/test assets are candidates for removal only after their references and required transitive dependencies are understood.
- `third_party/`, `licenses/`, `THIRD_PARTY_NOTICES.md`, and `vcpkg.json`: upstream code and dependency/licensing records. Remove dependencies and notices together; do not delete licenses for retained code.

## Current cleanup pass

- The working tree includes a large removal of standalone legacy product surfaces and release/test automation. The old `scripts/build.ps1` and build workflows were tied to NVIDIA SDK discovery, Remote Play, installers, and PushFPS packages; they were removed. Do not invent a replacement build command until the CMake graph is independent of NGX/NVOF and old media/runtime packaging.
- This pass removes the per-application NVIDIA G-SYNC profile tool as a whole: graphics ABI/implementation, Qt controller, QML rows and bridge property, remembered preference, tests, and generated catalog entries. Generic VRR monitoring remains for now.
- Commit `97707c73` removes NVIDIA Reflex and the vendor-specific low-latency option end to end, including presenter hooks, serialized choice, Qt properties, QML editor, and dedicated tests. The generic low-queue setting remains.
- The current uncommitted display cleanup removes the NVAPI VRR ABI/query and its SDK notice while retaining AMD ADL FreeSync monitoring. Presentation still requests variable refresh only when the AMD display query says FreeSync is enabled for the current mode; the AMD driver cannot confirm active scanout.
- The local `src/ui/QmlPlayerBridge_p.h` change predates this pass and is intentionally uncommitted; preserve it. `aqtinstall.log` is local and must not be added.
- No build or test has been run during this cleanup pass; the catalog extraction/check was run after text updates.

Internal `veyra` namespaces, CMake targets, or `qml/Veyra` module names may remain temporarily when they identify the retained upstream engine implementation. Do not perform blind global renames that break ABI, QML imports, tests, or licensing attribution. User-visible names, executable/package names, repository links, and maintained documentation should say `fps-gen`.

## Cleanup method

1. Trace a candidate feature from UI/API to CMake target, engine/pipeline code, shaders, packaging, CI, tests, and notices.
2. Remove the whole feature path coherently, including dead options and download steps; do not leave a workflow that still fetches proprietary SDKs or expects old artifacts.
3. Keep the capture input, real frame cadence/timestamps, bounded queues, GPU resource lifetime, AMD runtime detection, and display presentation contracts intact.
4. Preserve useful technical tests for the retained path. Remove or disable tests only when their production feature is removed.
5. Update README, `docs/ARCHITECTURE.md`, this file, CI, and third-party notices to match the actual code.
6. Do not claim AMD performance, image quality, driver compatibility, or a successful clean build without corresponding verification. The user has requested cleanup/push; no hardware claim is implied.

The user wants the work pushed to their GitHub repository and specifically authorized continuing on `main`. Push completed, scoped commits directly to `origin/main`; preserve existing local changes and never force-push.
