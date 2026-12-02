# fps-gen

**fps-gen** is a Windows application for generating intermediate video frames from a live capture-card feed on AMD graphics hardware.

## Project goal

Keep the real-time capture and frame-generation pipeline needed to turn a console or other HDMI source into smoother video on a PC display. The intended GPU path is AMD FidelityFX, with a no-flow fallback when an optional AMD SDK component is unavailable.

The project is being reduced to this use case. The current `main` source still contains legacy application features and vendor backends that are outside this goal; they are not represented here as already removed or validated.

## Intended scope

- Windows x64, C++20, Qt 6 / QML, Direct3D 12.
- Live video input from Windows capture devices.
- AMD frame generation and the supporting motion-estimation path.
- A focused interface for selecting the capture source and frame-generation settings.
- A fallback mode when optional AMD FidelityFX components are not installed.

Recording, editing, streaming, remote-play clients, vendor-specific NVIDIA features, unrelated overlays, and general-purpose video enhancement are outside the target product unless they are required by the retained capture or frame-generation pipeline.

## Build status

The repository is undergoing a scope and dependency cleanup. Legacy portable, OBS, website, installer, and historical release tooling has been removed. The Windows engine and its dependency graph still contain out-of-scope code, so a clean build and supported-hardware matrix are not claimed yet.

## License

fps-gen is distributed under GPL-3.0-or-later. Third-party components and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
