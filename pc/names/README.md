# Ride-along names

`symbols.tsv` and `fields.tsv` are the applied records. The proposed tables contain
the current inventory, VS-NativePort candidates at `4b7495a7e` and local evidence. A dash means
the name is unresolved. A row marked `Reviewed:` has a local use-based review.
Only reviewed rows are eligible for application.

Run `python3 pc/tools/apply_names.py --dry-run --files PATH ...` to preview
selection. Remove `--dry-run` to apply the reviewed selection and move the
rows to the applied records. `--symbols` also accepts `Struct.unkNN`.
Use `--dry-run --all-reviewed` to count reviewed rows with complete rename plans
across the tree.

An address shared across overlays needs an overlay-aware review. Applied
overlay-local names are recorded in `scoped_symbols.tsv`, keyed by canonical
overlay and original spelling. Native effect dispatch uses that mapping before
sharing canonical plugin entries with their byte-identical copies. For shared field
spellings, the helper uses explicit receiver types in casts and layout queries
and source-specific bindings in `field_receivers.tsv`. Each binding records a
member expression and the scope confirmed from its receiver. The source digest
expires the binding when the file changes, so review the receiver again before
refreshing a digest. An unresolved occurrence defers the spelling. The Zig objects
hold no folded bodies (identical functions are one definition exported under each name; build_boot.py refuses
a fold), so every function is renamed the same way. Build before and after the rename and run
`pc/tools/object_identity.py` on both builds.

`scoped_symbols.tsv` records distinct native names for reused addresses.
Each row identifies the defining overlay and the evidence for its role.
Keep the original spelling in the reference address tables. Scoped names do
not participate in the global substitution made by `apply_names.py`.

Applied names are never renamed by a later ledger change. At `4b7495a7e` VS-NativePort changed
`final_name` on rows already applied here (function F00975, F00977, F00992, F00993, F00998 and F04129
for the texture and animation-pose helpers; data G00279, G00280, G00579, G00581 and G00600; members
T00239.057 to .060, T00239.133, T00239.146, T00253.006 and T00269.001 to .003; type T00202). The new
spellings are not identifiers here (`assets[].file`), repeat one name across members
(`reserved_sequence_banks`) or name a native class rather than the legacy object, so ours stand.
Their names for the event opcodes are in `pc/assets/events/opcodes.json` (see `pc/tools/event_catalog_import.py`).
