# Ride-along names

`symbols.tsv` and `fields.tsv` are the applied records. The proposed tables contain
the current inventory, VS-NativePort candidates at `c6f4e169b5e5` and local evidence. A dash means
the name is unresolved. A row marked `Reviewed:` has a local use-based review.
Rows sourced solely from local symbol review are also eligible.

Run `python3 pc/tools/apply_names.py --dry-run --files PATH ...` to preview
selection. Pass the current build directory with `--objects` when it differs from
`pc/build/boot64`. Remove `--dry-run` to apply the reviewed selection and move the
rows to the applied records. `--symbols` also accepts `Struct.unkNN`.

An address shared across overlays needs an overlay-aware review. Fields with
shared spellings need receiver-type resolution before applying. The helper leaves
those fields and Zig-folded bodies pending. Use the existing compiler-assisted
field machinery as a reference when resolving those receivers. Build before
and after the rename and run `pc/tools/object_identity.py` on both builds.
