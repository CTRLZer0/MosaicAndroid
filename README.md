# MosaicAndroid

MosaicAndroid is the Android/APK runtime module for [Mosaic](https://github.com/CTRLZer0/Mosaic). It is developed and versioned independently, while remaining an integral build-time component of Mosaic.

The repository contains Android-specific package, DEX, JNI, ELF, native-window, EGL and Vulkan semantics. It intentionally does **not** duplicate Mosaic's VFS, process, sandbox, WindowServer, input or graphics infrastructure; those remain host-owned contracts supplied by Mosaic.

## Integration model

Mosaic consumes this repository as a private third-party source at `third_party/MosaicAndroid` and compiles it in-tree when `MOSAIC_ENABLE_EXPERIMENTAL_ANDROID=ON`.

For parallel development, Mosaic may instead point at a sibling checkout:

```sh
cmake -S Mosaic -B build \
  -DMOSAIC_ENABLE_EXPERIMENTAL_ANDROID=ON \
  -DMOSAIC_ANDROID_SOURCE_DIR=/path/to/MosaicAndroid
```

This makes changes in MosaicAndroid immediately available to a Mosaic build without copying the runtime back into the main repository.

## Host contracts

The module links against the existing Mosaic targets:

- `mosaic::core`
- `mosaic::process`
- `mosaic::vfs`
- `mosaic::graphics`
- `mosaic::windowserver`

Zlib is used for APK/ZIP package access. Host-neutral functionality should stay in Mosaic whenever it is reusable by another runtime.

## Status

Experimental. The initial repository state is a snapshot extracted from Mosaic PR #31 rather than a replay of that pull request's development history. This keeps the new repository history compact while preserving provenance.

## License

Mosaic-owned code is licensed under AGPL-3.0-only. Reused third-party/AOSP material keeps its original licensing and provenance metadata.
