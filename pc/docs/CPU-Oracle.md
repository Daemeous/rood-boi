# CPU-only null renderer

`ROOD_RENDERER=null` (or `run.py --renderer null`) keeps game execution, RPC input/stepping and the game's own VRAM
array (the transfers: StoreImage, copies, uploads), and draws no pixels. No renderer rasterizes on the CPU. The game's
items are produced and walked as always, and the drawing stream digest (RPC `stream`) is what a run's picture is:
`build_compare --renderer null` hashes the stream's chain (`BUILD_COMPARE_ITEMS`; the story routes restart it at the
replay's first frame, as `--vram-stream` does).

The null renderer creates no window, video context, hardware render target, Vulkan device or presentation path.
CPU VRAM is game-observable memory (StoreImage, copies, textures) and stays. Graphics libraries remain linked but
are not initialized.

`pc_window_init` keeps logical controller presence, loads the private settings profile, and returns before SDL video
initialization. The hardware path stays inactive; `pc_hw_init` rejects null explicitly. The Python launch skips EGL
probing and Xvfb and removes display variables. A null request with a desktop window is rejected.

## Running

```sh
python3 pc/tests/run.py --renderer null --cpu-jobs 2 null_backend_smoke ownership_smoke zig_hotswap_smoke
```

Only the suites in `NULL_SAFE` (`pc/tests/run.py`) run on the null lane; other game/visual suites cannot enter it.
Snapshot caches are disabled there. The thermal gate and nice policy still apply. `verify.sh` runs the null step
outside `ROOD_HEAVY_LOCK`; Vulkan suites keep that lock. Builds keep `ROOD_BUILD_LOCK`.

`null_backend_smoke` checks an invalid SDL video driver, forbidden Python EGL/Xvfb helpers, one child process,
inactive hardware, RPC stepping, a walked drawing stream, and absence of GPU-device descriptors and child display
servers on Linux. This is resource-absence evidence, not a claim that the executable has no graphics dependencies.

## Not a parity gate

Vulkan reads rendered pixels back into game-visible VRAM where the game reads them (StoreImage of a drawn area, a
sprite sampling the frame). Null has no pixels to read back, so the frame areas of its VRAM are never written by
draws. Two runs that generate their initial room separately can end at different vsyncs, so a null/Vulkan
comparison is valid only from one shared start state (a `start.snap` and `inputs.rec`), and per-tick parity is
not established. Do not use the null renderer to approve a subsystem ownership flip.
