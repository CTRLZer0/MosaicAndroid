# Contributing to MosaicAndroid

MosaicAndroid welcomes technically rigorous contributions that preserve the repository boundary between Android-specific semantics and reusable Mosaic host infrastructure.

## Before contributing

Please read:

- [`README.md`](README.md) for the project boundary;
- [`docs/ANDROID_RUNTIME_EXPERIMENT.md`](docs/ANDROID_RUNTIME_EXPERIMENT.md) for current architecture and milestones;
- [`docs/android/AOSP_REUSE_POLICY.md`](docs/android/AOSP_REUSE_POLICY.md) for third-party reuse rules; and
- [`docs/android/AOSP_REFERENCE_MAP.md`](docs/android/AOSP_REFERENCE_MAP.md) when working from AOSP behavior or documentation.

## Engineering expectations

Contributions should:

- implement Android semantics generically rather than adding application-specific branches;
- reuse Mosaic VFS, process, graphics, WindowServer and other host contracts when the behavior is not Android-specific;
- fail explicitly when Android behavior is unsupported instead of silently substituting Darwin behavior;
- bound allocations, offsets, counts and archive/resource sizes derived from untrusted packages;
- keep parsers deterministic and defensive against malformed APK, DEX, resource and ELF input;
- include focused tests or contract coverage when practical; and
- keep hot-path abstractions allocation-conscious and reusable.

## AOSP and third-party provenance

Do not paste or adapt third-party code without recording where it came from and under what license it is being used.

For AOSP-derived material, preserve the original copyright/license headers and update the repository provenance material when required. Pull requests that adapt upstream code should identify the upstream project, path, revision when practical, license and the nature of the modification.

Do not submit proprietary Android implementation source, leaked platform code, or material that you do not have permission to redistribute.

## Pull requests

A good pull request should explain:

1. the Android semantic gap being addressed;
2. why the implementation belongs in MosaicAndroid rather than generic Mosaic infrastructure;
3. the reusable contract or abstraction introduced or extended;
4. provenance for any external material; and
5. the validation performed.

Prefer small, reviewable changes with a clear architectural purpose. Avoid drive-by formatting changes mixed with runtime work.

## Licensing

Mosaic-owned source in MosaicAndroid is licensed under `AGPL-3.0-only`. Third-party material retains its original license and attribution requirements. By contributing, you must have the right to submit the material under the applicable repository terms.