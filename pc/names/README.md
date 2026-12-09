# Ride-along names

`symbols.tsv` and `fields.tsv` are the applied records. The proposed tables contain
the current inventory, VS-NativePort candidates at `c6f4e169b5e5` and local evidence. A dash means
the name is unresolved. A row marked `Reviewed:` has a local use-based review.
Only reviewed rows are eligible for application.

Run `python3 pc/tools/apply_names.py --dry-run --files PATH ...` to preview
selection. Pass the current build directory with `--objects` when it differs from
`pc/build/boot64`. Remove `--dry-run` to apply the reviewed selection and move the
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
refreshing a digest. An unresolved occurrence defers the spelling. Zig-folded
bodies also remain pending. Build before and after the rename and run
`pc/tools/object_identity.py` on both builds.

`scoped_symbols.tsv` records distinct native names for reused addresses.
Each row identifies the defining overlay and the evidence for its role.
Keep the original spelling in the reference address tables. Scoped names do
not participate in the global substitution made by `apply_names.py`.
