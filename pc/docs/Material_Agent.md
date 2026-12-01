# AI-assisted material layers for weapons (a trial)

`pc/tools/material_agent.py` asks Codex (`codex exec`) to propose material layers for a weapon in one game material, and builds them in rood-studio's material layer stack (`pc/docs/Model_Studio.md`, "Material layers"). It is a trial of the idea: nothing in it is part of the game or the studio, no suite calls Codex, and it never touches the real `pc/user` (every studio it starts runs on temporary trees: the stacks, the maps, the user catalog, the lights and the studio overlay).

```
material_agent.py inputs WEAPON MATERIAL OUT/        pictures and facts of one weapon in one game material
material_agent.py ask OUT/ [--model M] [--effort E]  codex exec reads them, writes OUT/plan.json
material_agent.py apply OUT/ STAGING/                builds the plan's layers in a staging tree and bakes them
material_agent.py sheet STAGING/... OUT.png          before / after contact sheet, each layer's reasons under it
```

`WEAPON` is a catalog id or name (`Arbalest`, `90`); `MATERIAL` a game material by name or number (Wood 1, Leather 2, Bronze 3, Iron 4, Hagane 5, Silver 6, Damascus 7: the number the game's item menu counts, `studio.json` `model.weapon_material`). A weapon file holds seven palettes and a material takes one of them, so each material is a different texture page of the same model; rood-studio shows a weapon alone in the palette `model.weapon_material` names (the RPC `studio look set=model.weapon_material value=N`, then `summon`). The tool needs a built `pc/build/boot64/rood-studio` (`ROOD_ARCH=64`, or `$ROOD_STUDIO_BINARY`) and the disc image.

## inputs

Written to `OUT/`:

- `texture.png`: the weapon's page, cropped to its used part and enlarged with nearest filtering, every distinct opaque colour of the model's texels numbered in a legend (swatch, number, RGB, texel count; most used first); clear texels are a checker, texels no triangle uses are dimmed.
- `islands.png`: the same page with each UV island (the model's triangles joined by a shared UV edge, `uv_tris`) outlined in its own colour and numbered at the middle of its texels.
- `lit_{front,back,left,right,three_quarter}.png`: five lit renders on the `strips` look (the studio's own orientation, so a shield comes up face-on), framed to the model, 512 px. The camera names are the camera's, not the weapon's.
- `colours_*.png` and `islands_*.png`: the same five views with flat ID colours, built with the studio's own ID colour view: one temporary layer for each texture colour (or each island) with its mask painted by `paint texels`, `view show=id`. A legend under each picture gives the ID swatch, the true colour's swatch (colours) and the number.
- `facts.json`: the weapon, its group and game material, the colour list (number, RGB, texel count, the islands it is in), the island list (number, triangles, texels, the colours in it), the presets with their values, and the pictures in the order Codex gets them; `data.npz` and `frames.json` are what `apply` and `sheet` use.

A texel is "on the model" when a triangle touches it (five sample points of the texel) and it is opaque (`get_plane target=texture`: a 255).

## ask

`codex exec - -m MODEL -c model_reasoning_effort=EFFORT -s read-only --skip-git-repo-check --ephemeral -C OUT --output-schema pc/tools/material_agent_schema.json -o OUT/plan_raw.json -i IMAGE...` with the prompt (`pc/tools/material_agent_prompt.md` filled with the facts) on stdin. Codex runs read-only, so it can run nothing and edit nothing; the call is logged in `OUT/codex_log.txt` and its seconds in `codex_seconds.txt`. The plan (`plan.json`):

```
{layers: [{name, colours: [int], only_islands: [int]|null, minus_islands: [int]|null, preset: string|null,
           values: {metal, roughness, emissive, emissive_rgb: [r, g, b]}|null (each field null to keep the preset's),
           confidence: "high"|"medium"|"low", reason}],
 unclear: [string], notes: string}
```

A layer's mask is the union of its colours, inside `only_islands` when given, minus `minus_islands`. Structured output wants every field present, so the optional ones are nullable.

The model asked for in the trial (`gpt-6.2-sol`, the one in `~/.codex/config.toml`) is refused by the account: `The 'gpt-6.2-sol' model is not supported when using Codex with a ChatGPT account` (`model_not_in_accessible_catalog`). The tool's default is the closest model the account's catalog lists, `gpt-6.1-sol`, at medium reasoning effort.

## apply and sheet

`apply` computes each layer's mask in Python (`layer_mask`), then in a studio on `STAGING/{stacks,materials,catalog.json}` makes a layer for each plan entry (name, an ID colour), paints the mask with `paint texels`, applies the preset and the value overrides (`set attr flat`, `set emissive_rgb`) and bakes; it refuses a page that is not the one the plan was made for. `STAGING/applied.json` has the layers, the texels in them and the colours in no layer. One staging tree for each weapon/material: a weapon's two materials share the model's stack key.

`sheet` renders each staging tree twice on the strips look from two angles, the pictures' own framing: before (no stack, no catalog entry) and after (the baked maps and catalog entry alone, an empty stacks tree), and lists each layer's name, colours, preset, overrides, confidence and reason, then Codex's `unclear` notes.

## Proof

`pc/tests/material_agent_test.py` (suite `material_agent`, offline): the mask maths on a synthetic page (coverage, islands, colour numbering, layer masks), the plan schema.

## What the first trial showed (2026-12-01)

Three weapons, two materials each (Arbalest in Bronze and Iron, Broad Sword in Bronze and Hagane, Hoplite Shield in Bronze and Iron), `gpt-6.1-sol` at medium effort: one call of 17 to 23 seconds each (35 s at high effort), two or three layers a plan, every colour in a layer or listed as unclear.

- It reads the material from the picture and the texture: wood grain, a metal ramp, a leather-brown band; it chooses a sensible preset and separates the bowstring (a thin island) from the bow by island. It states what it cannot tell (cord or wire, leather or metal grip) and marks those layers medium or low.
- It does not find glow. The Hoplite Shield in Iron has lava-like red, orange and yellow veins; Codex called them iron oxide (rusted iron, a plain matte layer) at both efforts and said there is no evidence of glow. A glow is a design decision the 16-colour art does not state.
- Materials are shared: a weapon's page and texture keys are the same in every game material, so the maps a stack bakes for the Bronze palette would show on the Iron one. A plan is per palette, the catalog is not (an engine question, not the tool's).
- The mask maths is exact (the same colour number is one layer, an island split divides the bowstring from the bow); what is approximate is the reading of 16-colour pixel art.
