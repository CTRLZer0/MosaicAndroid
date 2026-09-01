# Contributing to MosaicAndroid

MosaicAndroid welcomes technically rigorous contributions that preserve the repository boundary between Android-specific semantics and reusable Mosaic host infrastructure.

## Before contributing

Please read:

- [`README.md`](README.md) for the project boundary;
- [`docs/ANDROID_RUNTIME_EXPERIMENT.md`](docs/ANDROID_RUNTIME_EXPERIMENT.md) for current architecture and milestones;
- [`docs/android/AOSP_REUSE_POLICY.md`](docs/android/AOSP_REUSE_POLICY.md) for third-party reuse rules;
- [`docs/android/AOSP_REFERENCE_MAP.md`](docs/android/AOSP_REFERENCE_MAP.md) when working from AOSP behavior or documentation; and
- [`docs/DUAL_LICENSING.md`](docs/DUAL_LICENSING.md) for the repository licensing model.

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

## Contributor License Agreement

MosaicAndroid uses the Mosaic dual-licensing model. External contributions therefore require acceptance of [`docs/legal/CONTRIBUTOR_LICENSE_AGREEMENT.md`](docs/legal/CONTRIBUTOR_LICENSE_AGREEMENT.md) before merge so the contributor keeps copyright while granting the project sufficient rights to distribute accepted contributions under Community, Commercial and Private Preview terms.

A pull request alone is not CLA acceptance unless the repository later enables an explicitly reviewed electronic acceptance workflow. Until then, maintainers must obtain a durable written acceptance before merging an external contribution.

The CLA does not relicense AOSP or other third-party material the contributor does not own.

## Pull requests

A good pull request should explain:

1. the Android semantic gap being addressed;
2. why the implementation belongs in MosaicAndroid rather than generic Mosaic infrastructure;
3. the reusable contract or abstraction introduced or extended;
4. provenance for any external material; and
5. the validation performed.

Prefer small, reviewable changes with a clear architectural purpose. Avoid drive-by formatting changes mixed with runtime work.

## Licensing

Community releases of MosaicAndroid-owned source use `AGPL-3.0-only`. Authorized licensors may separately offer MosaicAndroid-owned material under the repository's Commercial or Private Preview terms. Third-party material retains its original license and attribution requirements.

By contributing, you must have the right to submit the material and, for external contributions, satisfy the CLA process described above.
