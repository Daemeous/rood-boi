# State oracle (checkpoint, replay and digests)

Mark, rewind, input record/replay and per-vsync page digests over the game's saved state, in one running
process (Linux/x86). They are RPC methods (`pc/src/dev_rpc.c`) over `pc/src/snapshot.c` and `pc/src/state_diff.c`.

## Protocol

Pause the game and wait for its step budget to reach zero before `snapshot`
`mark` or `rewind`. One in-memory mark is retained; rewinding does not consume
it. A new mark replaces it. Restore copies the game's native state regions, stack/registers, SPU
and interactive fog, then resynchronizes the render caches. RPC clients and
input/digest recordings are host state, not rewound. Rewind clears injected
RPC holds and seeks replay input again. It stops an active input recording
rather than writing non-monotonic timestamps.

- `snapshot {action: "mark"}` → `{marked: true, vsync}`.
- `snapshot {action: "rewind"}` → `{rewound: true, vsync}` (paused).
- `record {path: "..."}` records pad buttons and right stick by absolute vsync.
- `record {path: ""}` closes the recording; `null` also stops.
- `replay {path: "..."}` loads a recording transactionally and replays it by
  absolute vsync. Rewind to its start before playing. Stop with an empty path.
  Recording and replay are mutually exclusive, including completed replay.
- `digest {action: "record", ticks: 600, masks: [[address, size], ...]}`
  records per-vsync FNV-1a hashes for every 4 KiB page of the state regions plus the SPU image.
- `digest {action: "stop"}` stops early without dropping the baseline.
- `digest {action: "compare"}` compares subsequent ticks with the baseline.
- `digest {action: "result"}` reports `recorded`, `ticks`, `pages`, `first_tick`,
  `first_pages` and `error`. Success requires `error == 0`, `first_tick == -1`
  **and** `ticks == recorded` (an incomplete comparison is not proof).

Record and compare stop automatically at their capacity/baseline length.
Stop an active run before starting another. Masks (up to 64, each `[address, size]` or
`{path, size?, deref?}` with a name that resolves) are installed only with a
new recording; omit them to retain the previous set, or supply `[]` to clear.
Changing masks invalidates the old baseline. Range names and offsets identify
pages, not individual differing bytes or fields. A mismatch at tick 10 is
the eleventh sampled frame. The digest runs before RPC polling each vsync.


## Coverage and intentional exclusions

`snapshot.c` exports the native state regions (the games' statics by name, `rood_state_data` and `rood_state_bss`,
and the overlays' statics), the texture memory and the software SPU. The software GTE is in the saved native state.
The game stack and fog are rewound but not page-digested; caller-stack out-parameters are not compared. Host
renderer, RPC, editor, input capture and digest allocations stay outside the ranges, as they do for save states.
Save-file writes are not undone.

The integration proof uses the title checkpoint with deterministic scanlines and interpolation disabled. It masks
only `last_vsync`, the host monotonic-clock timestamp used for non-deterministic scanline estimation (the
`snapshot_diff.py` volatile-symbol exclusion, not a game-state noise mask). Addresses and sizes are resolved from
the tested binary, never hard-coded. The proof records/replays 600 vsyncs and then flips one unused state byte: the
digest must report tick 10 and its range.

The Python convenience methods are `Game.mark()`, `rewind()`, `record(path)`, `replay(path)` and
`digest(action, **params)` (`pc/tools/rood_rpc.py`). The registered integration suite is `ownership_smoke`; the
CTest probes are `state_diff`, `state_rewind` and `input_record`. `engine_rewind_smoke` replays one mark twice on
the split engine build. The title checkpoint is not a full battle corpus.
