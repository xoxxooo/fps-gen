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

The upstream codebase still contains features outside this architecture. The cleanup must remove their build targets, UI entry points, packaging hooks, and product-facing assets while preserving licenses for the code that remains. Until the reduced application builds and runs, AMD compatibility and frame-generation quality remain unverified.
