<div align="center">

<img src="https://github.com/CTRLZer0/Mosaic/raw/main/assets/logo-nobg.png" width="440" alt="Mosaic" />

# MosaicAndroid

### Android / APK compatibility runtime for the Mosaic ecosystem.

![Role: Android runtime](https://img.shields.io/badge/Role-Android%20runtime-2f6feb?style=flat-square)
![Packages: APK / DEX](https://img.shields.io/badge/Packages-APK%20%2F%20DEX-8a63d2?style=flat-square)
![Native: ARM64 ELF](https://img.shields.io/badge/Native-ARM64%20ELF-0ea5e9?style=flat-square)
![Status: experimental](https://img.shields.io/badge/Status-experimental-f59e0b?style=flat-square)
![Licensing: AGPL / Commercial](https://img.shields.io/badge/Licensing-AGPL%20%2F%20Commercial-3da639?style=flat-square)

[Overview](#overview) · [Architecture](#architecture) · [Project status](#project-status) · [Integration](#integration) · [Documentation](#documentation)

</div>

---

## Overview

**MosaicAndroid** is the Android application-runtime module of [Mosaic](https://github.com/CTRLZer0/Mosaic). It provides Android-specific package, bytecode, native ABI, graphics and runtime semantics while reusing Mosaic's existing host infrastructure instead of building a second operating-system runtime beside it.

The project is intentionally structured around reusable Android and Linux-facing contracts:

- bounded APK / ZIP package inspection and Android package metadata;
- DEX parsing and execution infrastructure;
- JNI and Android native-runtime contracts;
- ARM64 ELF and Android userspace ABI handling;
- activity/window/surface semantics;
- EGL and Vulkan-facing graphics integration;
- Android assets and resource access;
- host integration through Mosaic process, VFS, graphics and WindowServer services.

> **Reuse the host substrate, preserve Android semantics, and keep application-specific behavior out of the runtime.**

> [!IMPORTANT]
> MosaicAndroid is experimental. The repository contains substantial runtime infrastructure, but it does **not** claim broad APK compatibility or a complete Android framework implementation.

## Architecture

MosaicAndroid is an embeddable runtime family, not a standalone Android operating system.

```text
Android APK
    │
    ├──► package / manifest / resources
    │
    ├──► DEX runtime
    │
    └──► native ARM64 ELF / JNI
             │
             ▼
      Android runtime semantics
      activity · window · EGL · Vulkan
             │
             ▼
        Mosaic host contracts
 process · VFS · graphics · WindowServer
             │
             ▼
          iOS / iPadOS
```

The ownership boundary is deliberate. MosaicAndroid owns behavior that is specific to Android; Mosaic continues to own generic lifecycle, filesystem, sandbox, input, graphics-device and window-management infrastructure that can be reused by other guest runtimes.

## Project status

| Area | Status |
|---|---|
| APK / ZIP inspection and safety policy | **Implemented experimental substrate** |
| Android package metadata / resources | **In development** |
| DEX parsing and execution | **Experimental** |
| JNI / native bridge contracts | **Experimental** |
| ARM64 Android ELF handling | **Experimental** |
| Activity / window / graphics-surface contracts | **Experimental** |
| EGL / Vulkan semantic integration | **Experimental** |
| Full Android framework and service graph | **Incomplete / active research** |
| Google Mobile Services / Play Integrity / Widevine | **Outside the initial runtime milestone** |
| Broad third-party APK compatibility | **Not yet a project claim** |

Status describes repository capability, not application compatibility. Unsupported Android semantics should fail explicitly rather than silently falling back to Darwin behavior.

## Integration

MosaicAndroid is designed to be built from Mosaic, which provides the required host targets:

- `mosaic::core`
- `mosaic::process`
- `mosaic::vfs`
- `mosaic::graphics`
- `mosaic::windowserver`

For parallel development, point Mosaic at a local checkout:

```bash
cmake -S Mosaic -B build -G Ninja \
  -DMOSAIC_ENABLE_EXPERIMENTAL_ANDROID=ON \
  -DMOSAIC_ANDROID_SOURCE_DIR=/path/to/MosaicAndroid
cmake --build build
```

The module publishes the CMake target `mosaic::android`. Its top-level CMake configuration intentionally fails when the required Mosaic host contracts are absent, preventing accidental duplication of generic runtime infrastructure.

## Repository

| Path | Purpose |
|---|---|
| `include/` | Public Android runtime contracts |
| `src/` | APK, DEX, JNI, ELF, activity, graphics and execution implementation |
| `docs/` | Architecture notes, milestones and runtime policy |
| `docs/android/` | AOSP reference map and reuse/provenance policy |
| `third_party/aosp/` | Explicitly imported AOSP-derived material with preserved licensing |
| `CMakeLists.txt` | Embeddable Mosaic module definition |

## Documentation

- **[Android runtime experiment](docs/ANDROID_RUNTIME_EXPERIMENT.md)** — architecture, milestones and non-goals.
- **[AOSP reference map](docs/android/AOSP_REFERENCE_MAP.md)** — upstream references used during implementation.
- **[AOSP reuse policy](docs/android/AOSP_REUSE_POLICY.md)** — provenance and reuse rules.
- **[Dual licensing](docs/DUAL_LICENSING.md)** — Community, Commercial and Private Preview channels.
- **[Contributor License Agreement](docs/legal/CONTRIBUTOR_LICENSE_AGREEMENT.md)** — contributor rights required to preserve dual licensing.
- **[Contributing](CONTRIBUTING.md)** — engineering and provenance expectations.
- **[Security policy](SECURITY.md)** — private vulnerability reporting guidance.

## Engineering principles

MosaicAndroid favors generic runtime semantics over per-application patches. New code should reuse Mosaic host facilities whenever the behavior is not Android-specific, keep untrusted package-controlled sizes bounded, preserve Android ABI semantics explicitly, and carry exact provenance for AOSP-derived material.

The long-term value of this repository is not only APK support: Android-compatible ELF, JNI and Linux-userspace work should remain reusable by future runtime personalities where practical.

## Mosaic ecosystem

| Project | Responsibility |
|---|---|
| [Mosaic](https://github.com/CTRLZer0/Mosaic) | Product/runtime orchestration and host platform integration |
| **MosaicAndroid** | Android package, runtime, JNI, ELF and graphics semantics |
| [MosaicX86-64](https://github.com/CTRLZer0/MosaicX86-64) | x86-64 → AArch64 AOT translation frontend/runtime |
| [MosaicXEC](https://github.com/CTRLZer0/MosaicXEC) | Generic heterogeneous execution and optimization backend |

## Licensing

MosaicAndroid follows the same three-channel licensing model as Mosaic for material whose copyright holders have granted the necessary rights:

- **Community:** MosaicAndroid-owned source is available under **GNU Affero General Public License v3.0 only (`AGPL-3.0-only`)**.
- **Commercial / Professional:** authorized licensors may grant separate commercial or enterprise rights under [`LICENSE-COMMERCIAL.md`](LICENSE-COMMERCIAL.md) and an applicable Order Form.
- **Private Preview:** non-public prerelease/testing builds may be supplied under [`LICENSE-PRIVATE-PREVIEW.md`](LICENSE-PRIVATE-PREVIEW.md).

AOSP-derived and other third-party material is **not** relicensed by the commercial license and remains under its original copyright, license and provenance requirements.

See [`docs/DUAL_LICENSING.md`](docs/DUAL_LICENSING.md) for the complete policy.
