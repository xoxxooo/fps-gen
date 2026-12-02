# fps-gen architecture

fps-gen is scoped to one real-time path:

```text
HDMI source → capture card → Windows capture input → frame preparation
            → AMD motion estimation / frame generation → Direct3D 12 output
```

## Retained technical layers

- **Capture:** Windows capture-device discovery, format negotiation, timestamp handling, and bounded frame queues.
- **Frame preparation:** duplicate-frame detection and cadence handling required before interpolation.
- **AMD processing:** FidelityFX/AMD frame-generation components and their runtime availability checks.
- **Fallback:** a no-flow mode when the optional AMD optical-flow SDK is unavailable.
- **Output and controls:** Direct3D 12 presentation and a small Qt/QML interface for selecting the source and frame-generation settings.

## Out of scope

Vendor-specific NVIDIA frame generation or optical flow, Reflex, VRR controls, remote-play clients, recording and editing, live streaming, unrelated overlays, and general-purpose enhancement are not part of the target application.

## Migration status

The standalone Linux/macOS preview, OBS integrations, old website, installer/release packaging, and historical release tooling have been removed. The Windows application still contains out-of-scope UI and engine paths, including NVIDIA backends. Its build graph has not yet been reduced or verified. AMD compatibility and frame-generation quality remain unverified until the reduced application builds and runs on hardware.
