# Security Policy

MosaicAndroid processes complex, potentially hostile application formats and runtime metadata. Security-sensitive reports are welcome, especially around package parsing, resource handling, DEX/ELF validation, JNI boundaries and host-resource isolation.

## Reporting a vulnerability

Please do **not** publish exploit details in a public issue.

Use GitHub's private vulnerability reporting / Security Advisory flow for this repository when available. If private reporting is not exposed by GitHub, contact a project maintainer through an existing private channel before disclosing technical details publicly.

A useful report includes:

- the affected component and revision;
- a minimal reproducer or malformed input when safe to share;
- expected versus observed behavior;
- crash, bounds, lifetime or isolation impact;
- whether untrusted APK-controlled data is required; and
- any proposed mitigation.

## Security-sensitive areas

Particular care is expected around:

- ZIP/APK offsets, integer arithmetic, decompression and path handling;
- Android binary metadata and resource parsing;
- DEX verification and execution boundaries;
- ELF mapping, relocations and symbol resolution;
- JNI reference/object lifetime;
- guest-controlled allocation sizes;
- activity/window/surface ownership; and
- transitions into Mosaic VFS, process, graphics and WindowServer services.

## Supported versions

MosaicAndroid is currently experimental and does not publish stable release branches. Security fixes target the active development line unless a maintainer explicitly identifies another supported revision.

## Disclosure

Please allow maintainers reasonable time to reproduce, patch and coordinate a fix before public disclosure. The project will prefer fixes that strengthen a reusable parser/runtime contract rather than narrowly special-casing one malicious input.