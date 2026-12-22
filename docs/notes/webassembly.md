# WebAssembly

What was found, changed and measured, in the order it was written down. Build
numbers are CI builds; a patch number names a file in `patches/`.

WebAssembly runs on WAMR's fast interpreter from `deps/wamr` (2.4.5), built by `scripts/build-wamr.sh` into `libvitawamr.a` with `vita/wasm/glue.c`, which reaches into WAMR's structures and so is built with its settings. The platform layer is `vita/wasm/platform`, picked up through `SHARED_PLATFORM_CONFIG`, so WAMR's tree has no Vita directory. Patch 0246 links imports per instance for the JS API (`vita/js/wasm.c`, `vita/js/wasm.js`).
