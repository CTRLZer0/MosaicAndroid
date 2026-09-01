## Summary

Describe the Android runtime change and the semantic gap it addresses.

## Architecture

- Why does this belong in MosaicAndroid rather than generic Mosaic infrastructure?
- Which existing host contracts are reused?
- Does this introduce a reusable runtime abstraction rather than an application-specific path?

## Provenance

- [ ] No third-party source was copied or adapted.
- [ ] Third-party/AOSP material is identified with upstream path/revision and license where applicable.
- [ ] Required copyright, attribution and modification notices are preserved.

## Safety

- [ ] Guest-controlled sizes/offsets/counts are bounds-checked.
- [ ] Unsupported Android semantics fail explicitly.
- [ ] No new application-specific compatibility branch was introduced.

## Validation

List tests, fixtures, APKs or contract checks used to validate the change.
