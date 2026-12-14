# Painting material maps for a model

This guide takes you from nothing to a painted model: summon a character, enemy or weapon in the game's model studio and paint how its surfaces look (shiny or dull, metal or cloth, flat or raised, glowing or not), watching the game's own lighting show every stroke as you paint it.

You do not paint colour. The game's own texture stays as it is; you paint extra maps that tell the lighting how each pixel of it behaves.

There are two ways to work, and they mix:

- **Material layers in the studio** (the main way, next section). You make a layer, say where it applies by painting a mask on the model, then say what it does (steel, glow, bumps) with a preset or a few values. Nothing leaves the studio.
- **A detail editor, PhotoCraft or Aseprite**, for fine pixel work. They are equal: use the one you like. They edit one layer of the stack at a time, or, for a model with no stack, one map at a time.

## Painting with material layers in the studio

### The idea in a minute

A **material map** is a grey picture laid over the game's texture. Each pixel of it says one thing about that pixel of the texture:

| Map | White means | Black means | Mid grey |
| --- | --- | --- | --- |
| Roughness | rough and matte | smooth, mirror-like | in between |
| Metal | bare metal | not metal (cloth, skin, leather, wood) | in between |
| Height | raised | sunk | flat (128 of 255) |
| Emissive | glows (strongest) | does not glow | half strength |

A **material layer** is two things together:

- a **mask**: where on the model the layer applies (white is in, black is out, grey is partly in, which is how a soft brush edge works);
- **values**: what the layer sets there (for example roughness 0.4 and metal 1.0, which is worn steel).

You make the mask once. Changing "this is steel" to "this is bronze" later is a change of values, not a repaint. Layers sit in a stack. The layers higher up are applied over the ones below, and the result is what the game shows. A model's layers are called its **stack**; the game's own maps (and any you painted before) are the locked bottom of it, so deleting all your layers brings back exactly what the model looked like before.

### 1. Start rood-studio and summon a model

```
pc/run-studio.sh
```

It builds if needed and opens rood-studio, the model studio with no game behind it (you need your own copy of the disc, see the main README; Linux 64-bit with Vulkan). `--character N`, `--enemy N` or `--weapon N` after it start with one model already summoned.

The screen has the models in a column on the left, the controls in a column on the right, and the picture between them. Click a model in the left list (pick All, Characters, Enemies or Weapons first). It stands on the stage. Press F over the picture if it is not centred.

### 2. Make layers for this model

In the right column, open **Material layers**. A model that has no layers yet shows **Make layers for this model**: click it once to make the model's stack (a stack is never made unasked). A model that already has one opens it by itself as soon as it is summoned (and again after a restart); the panel's top line says so, for example "Layers of cd54107895 (1 layer, saved 13:06)". The stack saves itself after every edit, so you cannot lose work by quitting.

If you summon another model, the panel switches to that model's stack (or to the Make layers button when it has none). Each model has its own stack. A stack that cannot be opened (a damaged file) is left as it is and the panel says why. To turn the automatic opening off, set `layers.autoload` to false in `studio.json`; **Make layers** / **Use the summoned model** then load it.

### 3. Add a layer

Click **Add** under the layer list. A new layer appears at the top of the list (the list shows the top layer first) and is selected. It has a name ("Layer 1") and an **ID colour**, picked for you from a palette so that no two layers look alike. Both can be changed under **Layer properties**: Name, and ID colour (the colour swatch). The ID colour is only a label for telling layers apart (see "Seeing the layers" below); it never reaches the game.

A new layer is empty: its mask is black everywhere, and it sets no values yet, so it changes nothing.

### 4. Paint the mask

Under **View** choose where you paint:

- **Model**: you brush straight on the model.
- **Texture**: you brush on the flat texture page, nearest pixel (the textures are small; a size 1 brush is one pixel).
- **Split**: the model on top and the texture below it. Drag the line between them up or down to give one more room (`layers.view.split_layout` `right` puts them side by side instead). Painting in either shows in both.

If the model has several texture pages, a **Page** list appears. The Texture view shows the page you pick there.

Under **Brush paints**, pick **Mask**. Under **Tool**, pick **Brush** (the tool starts Off, so the pointer only moves the camera until you pick one). Then:

- **Model view**: press and hold the left button and drag over the model. A ring under the pointer shows the brush. **Radius** is the brush in screen pixels. A pixel of the texture that appears in several places on the model (a mirrored sleeve, say) is one pixel, so painting one place paints all of them.
- **Texture view**: the same with the left button; **Size** is the brush in texture pixels.
- **Alt + left button** orbits the camera instead, the **middle button** drags the view, the **wheel** zooms. In the Texture view the wheel zooms about the pointer.

The other brush settings: **Hardness** (how much of the brush is at full strength; low is soft-edged), **Flow** (how strongly a pass paints), **Add** or **Erase** (erase takes the mask away). **Fill the page** sets the whole page's mask in one click (or, in Erase, clears it).

**Hotkeys** (Photoshop's; `layers.keys` in the studio data): **B** the brush (Add), **E** the eraser (the brush in Erase), **G** Fill, **U** Rectangle, **L** Line, **W** the polygon overlay, **V** the pointer (tool Off: plain left orbits), **Q** Show mask (see below), **X** Transparency (see below), **[** and **]** make the brush smaller and larger (Size on the Texture view, Radius on the Model view; in Split, the half the pointer is on; `layers.keys.size_step` times each press). The panel shows the key next to each tool ("Brush (B)"). The keys do nothing while a text field has focus (the layer Name) or with Ctrl or Alt held.

**Seeing the same pixel in both halves (Split).** Hover the model and the texture half outlines the texel under the pointer (the texture does not scroll or zoom); hover the texture and every place that texel lands on the model is marked. While painting, the texture half tints the texels under the model brush, and the model half tints the pixels of the texels under the texture brush. Colours: `layers.sync`, `locate.sync`.

**Rectangle (U)** and **Line (L)** draw on the Texture view (and the texture half of Split). Drag corner to corner for a rectangle (Shift makes a square) and pick **Filled** or **Outline** (the outline is as wide as **Size**); drag end to end for a line (as wide as Size, with the brush's Hardness and Flow; Shift snaps it to 45 degree steps). A preview follows the pointer and the whole shape is one undo step. They paint whatever **Brush paints** says (the mask or an attribute), in Add or Erase.

**Fill (G)** is a bucket. Pick what it fills under **Fill by**:

- **Region** (the default): the connected texels around the one you click whose value is the same as the clicked one's (**Tolerance** lets close values count too), stopping at the edge of the UV islands. Draw a box outline with Rectangle, click inside it, and the box fills. Works on the Texture view and, with the texel under the pointer as the start, on the Model view.
- **Island**: the whole connected piece of the texture (a buckle, a strap, a plate).
- **Polygon**: the single polygon under the pointer (a triangle, or a whole quad where the model's face is a quad).
- **Colour**: every texel of the page with the colour of the texel you click, wherever it is (Photoshop's Select > Color Range). **Tolerance** lets close colours count too (0 is exactly the same colour); **Contiguous** keeps only the texels joined to the one you clicked, stopping at the edge of the UV islands. While the pointer is over a texel the texels a click would take are tinted, on the texture and on the model.

**Polygons (W)** in the view controls draws the model's UV polygons as thin lines over the Texture view, so you can see which pieces a Polygon fill or a shape lands on. With Fill by Polygon the polygon under the pointer is highlighted.

**Example: a mask by colour.** The Hoplite Shield should be metal all over but glow only where its texture is a certain red-orange. Make a layer with the preset *polished steel* and fill its whole mask (**Fill the page**). Add a second layer, set **Brush paints** to *Emissive*, choose Fill by Colour, hover a glowing texel of the pattern until the preview tints all the parts of that colour, and click: only those texels get the emissive value. Raise Tolerance a little to take in the near shades, or turn on Contiguous to light one stripe and not the others.

The mask only shows up once the layer has values. To see it straight away, turn on **ID colours** (see below).

### 5. Give the layer a material

Select the layer. Under **Layer properties** there are two ways to set what it does, and you can use both:

- **A preset.** Pick one in the list beside **Apply preset** (polished_steel, worn_steel, dark_iron, rusted_iron, gold, bronze_brass, silver, leather, cloth, stone, wood, skin) and click **Apply preset**. It sets the layer's roughness and metal in one go (and height or emissive and glow colour when a preset has them), and most presets also fill **Vary by texture** (below), so a worn steel shaft is not one uniform mirror. The presets are in `pc/assets/materials/paint-presets.json`; add your own, or replace one, in `pc/user/lighting/paint-presets.json` (an entry with the same `id` replaces the shipped one, `"disabled": true` drops it).
- **One attribute at a time.** Each of Roughness, Metal, Height and Emissive has a state:
  - **unset**: the layer leaves this alone (the layer below shows through);
  - **flat**: the whole layer sets it to one value, set with the slider (0 to 1);
  - **painted**: you have brushed values into it. Click **Paint** beside the attribute, then brush on the model or the texture with the **Value** slider as the value you paint. Where you did not paint, the flat value is used. Switching the state back to flat or unset clears the strokes.

  **Vary by texture.** A flat Roughness or Metal can carry a **range** (the two ends beside the slider; **Add range** gives one around the flat value, **x** takes it away) and the layer has two sliders, **Vary by texture** and **Noise**. The PS1 textures already paint their wear in brightness (bright worn edges, dark grime and mottling); with Vary the layer reads that: a dark texel goes to one end of the range and a bright one to the other (**Bright = high** says which way: by default bright is more metallic and smoother, dark is rougher and less metallic). Vary 0 is the flat value everywhere, 1 is the whole range, in between is a mix. Noise adds a fixed scatter of up to half the range's width (the same every time you bake: the texture and the texel decide it, nothing is random). Painted texels are left as you painted them. The flat value is the value at Vary 0 and the middle of the slider; the range's ends are what Vary reaches. Applying a preset fills the ranges, Vary, Noise and direction from the preset (a preset with no ranges gives flat values and Vary 0, as presets always did); typing a flat value does not change them. Stacks saved before this have no variation and load as they were.

  For **Emissive**, the value is how strongly it glows, and **Glow colour** (shown once emissive is set) is its colour. One colour per layer: a blue gem and a red rune are two layers.

A paint stroke or a value changes what the lit view shows at once, in the game's own lighting. Turn the model with the turntable, or change the backdrop (step 9 of the channel-by-channel steps below), to judge the shine.

### 6. Blend mode, mask mode, opacity

Each layer has these under **Layer properties**:

- **Opacity**: how strongly the whole layer counts (0 to 1).
- **Blend**: how the layer's values combine with what is below. **normal** replaces it (nearly every layer). **add** and **subtract** add or take away the value (for height, away from flat). **multiply** multiplies the two (it can only lower a value). **screen** brightens. **max** and **min** keep the larger or the smaller.
- **Mask mode**: how the layer's mask relates to the layer directly below it.
  - **own**: the mask as you painted it.
  - **clip**: the layer only counts where the layer below counts (the mask is multiplied by the one below). Photoshop calls this clipping.
  - **subtract**: this layer cuts a hole out of the layer below instead of doing anything itself. Where you paint it, the layer below no longer applies.
  - **intersect**: the same as clip (kept as a separate name; they give the same result).
  - The bottom layer has nothing below it to clip to, so its mask stays as painted.

Layers can be reordered (**Up**, **Down**), copied (**Duplicate**, which copies mask, values and modes) and removed (**Delete**), and each has an eye to hide it.

**Example: scuffs only on the steel.**

1. Add a layer, call it "Steel". Paint its mask over the metal parts. Apply the preset worn_steel.
2. Add a second layer, "Scuffs". Paint its mask with a soft brush where things would be scratched, even if your strokes run over cloth as well.
3. For "Scuffs", set Roughness to flat at, say, 0.3 and Blend to **add**; leave Metal unset. Set Mask mode to **clip**.
4. The scuffs now make the steel rougher (duller) only where Steel also is. Strokes that ran over cloth do nothing, and if you later change the Steel mask the scuffs follow it. For the other kind of wear, a polished streak, use **multiply** instead: it can only lower roughness, so the steel gets smoother there.

### 7. Seeing the layers: ID colours and Channel

**Show** (in the same part of the panel as the view) has three modes:

- **Lit**: the game's lighting, as usual.
- **ID colours**: each pixel in the ID colour of the top visible layer that covers it; grey where none does. It is flat, never saved, and shows what the masks cover whatever the layers' values are. Use it to check that a mask reaches every part of a piece. (A layer counts where its effective mask is at least half; `layers.view.id_threshold` in the studio data.)
- **Channel**: one attribute of the whole stack as grey, as it will be baked. Pick Roughness, Metal, Height or Emissive in the list that appears. Emissive shows its strength times the glow colour.

These work in the Model, Texture and Split views.

**Show mask** (checkbox next to Show, key **Q**): on the Model view and the model half of Split, the pixels of the selected layer's mask are tinted in the layer's ID colour (the same mask the Texture view shows over the texture), more strongly where the mask is stronger. It works on top of Lit and follows your strokes live. `layers.view.mask_overlay_opacity` is its strength. Nothing is saved.

### 8. Undo and redo

Every stroke (a whole drag is one), fill, value change, reorder, add and delete is one undo step. **Undo** and **Redo** in the panel, or **Ctrl+Z** and **Ctrl+Y** (**Ctrl+Shift+Z** also redoes) over the picture. Up to 200 steps are kept (`layers.undo_limit`). An undo also reaches the stack on disk and the lit view at once.

### 9. Save (bake)

The stack itself is saved after every edit, in `pc/user/paint/stacks/<model key>/`: `stack.json` (layers in order, names, ID colours, modes, flat values, ranges and Vary by texture) and one small grey PNG per layer and page for each mask and each painted attribute. They are plain files; tools can read them.

**Save (bake)** turns the stack into what the game reads. For each texture the model uses, it writes the maps that differ from the game's own: `pc/user/lighting/materials/<texture key>/@m<model key>/<channel>.png` for roughness, metal, height and emissive, plus `emissive_rgb.png` (the glow colour per pixel) for a glowing layer, and one entry `PT-<texture key>-m<model key>` per texture in `pc/user/lighting/materials.json`. A stack made for one palette of the model (a weapon's game material: Wood, Iron, Hagane...) writes into `@m<model key>-c<palette key>` with entries `PT-...-m<model key>-c<palette key>` that name the palette, so each material has its own look; the panel's Scope line says which one is open, and **Copy to <material>** turns an older all-materials stack into the material's own (pc/docs/Model_Studio.md, Scope). These are the same files and entries the PhotoCraft and Aseprite imports write, so the game, paint packs and everything else see ordinary maps. Nothing of the game's own files is changed. Nothing is written when the stack changes nothing, and a map that an earlier Save made and that no longer differs is rewritten back to the game's value.

The lit view shows your layers as you paint, before any Save. The Save is what makes the game (and a restart) pick them up.

A model with a stack is **in stack mode**: the per-channel export (`paint_roundtrip.py export` or `paint`) of that model is refused, with the message "this model has a material stack: edit a layer", so a Save and a per-channel import can never overwrite each other. To edit it in an external painter, edit a layer (next section). To go back to per-channel painting, remove the model's stack folder from `pc/user/paint/stacks/` (this deletes your layers).

If the model's id changes, or the stack's pages do not match what the model shows, the stack is reported but left alone (`layers list` says `placed: false`); it is never overwritten or dropped.

### 10. The screen

- **Side columns.** The models (left) and controls (right) columns are resizable: drag the inner edge. The small button on an edge hides that column, and **Tab** hides or shows both (not while you type in a field). Where you leave them is remembered. The model is centred in the picture the columns leave. The widths, limits and the key are data: `app` in `pc/assets/studio/studio.json`.
- **Camera over the picture:** drag orbits, middle drag pans, wheel zooms, **F** frames the model again (and undoes a pan), **T** turns the turntable on and off. With a brush tool on, left paints and **Alt+left** orbits.
- **Split divider:** drag it; the share is remembered (`layers.view.split`).
- **Transparent texels (Texture view):** texels the game leaves clear (PS1 colour 0) show as a grey checker, so you can tell them from the backdrop and from dark texture colours; they paint like any other texel. The **Backdrop** choice (Dark / Light / Checker) is what shows outside the model's textures (a little darker than the backdrop itself), and **Transparency** (key **X**) turns the checker off, so clear texels look like the backdrop. Both are remembered. Colours, cell size and defaults are `layers.view` in the studio data. The game's semi-transparent texels are not marked.
- **Texture view:** the wheel zooms about the pointer, middle drag pans. The Texture view starts framed on the part of the page the model uses; the rest of the page is empty.

### Limits

- **Frame swaps are not all baked.** Some textures change while a model animates (Ashley's mouth: the game copies other pictures over part of the page). Each of those pictures is a separate texture to the game. A bake writes the maps for the frame the studio is showing; the other frames are not painted, and rood-studio does not run these animations. Paint such a part and check it in the game.
- **The in-game studio has no painting.** The Studio window inside the game shows the Material layers list and properties (add, presets, modes, undo, save) but no brush, views or fill: painting is in rood-studio only.
- **Rectangle and Line need the Texture or Split view.** On the Model view use the brush or Fill.
- No base colour. The game's texture colour is never changed.

## Detail editors: PhotoCraft and Aseprite, one layer at a time

For pixel-exact work, take one layer of the stack into **PhotoCraft** or **Aseprite**. They are equal choices (the owner supports both); every step below is the same with `--painter photocraft` or `--painter aseprite`. Do the setup of the one you use:

- **Aseprite** 1.3 or later (tested with 1.3.18), once: `python3 pc/tools/aseprite/build_extension.py`, then install the file it prints (see step 3 of the channel-by-channel steps below).
- **PhotoCraft** 0.23 or later on the PATH (`photocraft`).
- Python 3 with numpy and Pillow.

With rood-studio running, the model summoned and layers made for it:

```
python3 pc/tools/paint_roundtrip.py layer --game pc/build/boot/rpc-studio.sock --model studio --layer 0 --target mask --painter photocraft
python3 pc/tools/paint_roundtrip.py layer --game pc/build/boot/rpc-studio.sock --model studio --layer 0 --target mask --painter aseprite
```

- `--layer` is the layer's number: **0 is the bottom layer, the one added first**, which is the last row in the panel's list (the list shows the top first).
- `--target` is `mask`, or one of the layer's attributes (`roughness`, `metal`, `emissive`, `height`).

This writes one file per texture page into `pc/user/paint/layer-<model>-<layer>-<target>/` (`aseprite/<page>.aseprite` or `photocraft/<page>.psd`): the page's game colour as a locked reference layer at the bottom (so you can see what you paint on), and one layer (Aseprite) or group (PhotoCraft) named Mask, or the attribute's name, with the layer's picture in it. It opens the file in the painter and starts the live link, which keeps running in that terminal. Leave it there; it stops when you close the files or with Ctrl+C.

What to paint:

- **A mask** is grey: white is in, black is out, grey is partly in.
- **An attribute** (roughness, metal, ...): paint grey values where you want the layer to set it. A transparent pixel is a pixel the layer leaves alone (the layer below shows through), so erasing a stroke gives it back.

What happens: each stroke you finish goes into the stack's layer and shows in rood-studio at once, as one undo step in the studio. In PhotoCraft the group's picture counts as PhotoCraft shows it (layer masks, fill layers, blend modes, feather, soft brushes); a stroke reaches the studio after you finish it, not during it. Saving the file keeps nothing the stack does not have already (the stack saves itself). To put the result in the game's maps, press **Save (bake)** in the studio. The live link and its limits are the ones under "The live link" and "Limits" in the sections below.

PhotoCraft restarts for a layer with `python3 pc/tools/paint_roundtrip.py photocraft <folder>`; Aseprite's link restarts with the `live` command (step 5 below).

## Painting channel by channel (a model with no stack)

A model with no stack is painted channel by channel: each texture page opens as a file with one layer per map, and the maps go straight to the game's user maps when you save. The next sections are that workflow. It is the same with Aseprite or PhotoCraft; PhotoCraft's own tools (layer masks, fill layers) are described in "Painting channel by channel in PhotoCraft".

## What you need

This is for the channel-by-channel way. The layers way above needs only rood-studio.

- The game built and running on your machine (see the main README), with your own copy of the disc.
- Aseprite 1.3 or later (tested with 1.3.18). Colour mode must be RGB, which the exported files already are.
- Python 3 with numpy and Pillow (the tools import them).
- Two terminals open in the repository's top folder.

Everything below is typed from that top folder.

## What the layers mean

Each model page you open in Aseprite has these layers, bottom to top:

| Layer | What you paint | How to read it |
| --- | --- | --- |
| Game colour (reference) | Nothing. It is the game's texture, locked, so you can see what you are painting on. | Do not edit it; changes are not imported. |
| Height | Relief: how much a pixel is raised or sunk. | Mid grey (128) is flat. Lighter is raised, darker is sunk. Hidden at first; click its eye to show it. |
| Metal | Whether a pixel is metal. | Black is not metal (cloth, skin, leather, wood). White is bare metal. |
| Roughness | How scattered the shine is. | White is rough and matte. Black is smooth and mirror-like. Hidden at first. |
| Emissive | How much a pixel glows. | Black does not glow; white glows fully. Its colour is the texture's own (use a material layer in the studio to choose a glow colour). Hidden at first. |
| Material | A whole kind of material in one stroke (Polished steel, Worn steel, Dark iron, Rusted iron, Gold, Bronze / brass, Silver, Leather, Cloth, Stone, Wood, Skin). | One stroke sets metal and roughness together, from a swatch. Empty until you paint. |

A transparent pixel on any layer means "leave the game's own value here". Erase to go back to the game's value. The layers in your file are the channels that work today.

## Steps

### 1. Start the game

```
pc/run-game.sh --vulkan
```

Load a save and get into the game. The studio freezes the game where it is and gives it back unchanged when you leave.

### 2. Open the model studio and summon a model

1. Press Escape (or F1) to open the editor.
2. Choose Window > Studio. The window's top line says whether you are in the studio; click Enter the studio there. The game is held and a neutral grey stage appears, and the line then reads "In the studio" with a Leave button. The window has two columns: the controls on the left, the model list on the right, each scrolling on its own, so it works docked short and wide.
3. In the list on the right, pick a kind (All, Characters, Enemies or Weapons) and click a model (clicking one also enters the studio if you have not). Enemies have names; characters and weapons are listed by number.
4. In the controls on the left, click Frame the model if it is not centred.
5. The controls show the model's key in a line reading "Model key: ..." (with a Copy button). That key names what you are painting; the files you make carry it in their names.

You can also start from the game's room: click a model in the editor (Ashley, an enemy, the training dummy), then press Open in Studio in the Details panel (or run "Open in Studio" from the command palette). The studio opens on exactly that model. "Open in rood-studio" does the same in the standalone studio, with no game in the way. Either way, step 4's `--model studio` finds it, and step 5's live link paints into it.

The model now stands on the stage. Leave the studio open for the rest of the steps.

Screenshot: the studio with a character on the grey stage.

### Painting without the game: rood-studio

`pc/run-studio.sh` starts rood-studio, the same studio with no game behind it: no save to load, the models straight from the disc (`--character N`, `--enemy N`, `--weapon N` start with one). Its models are on the left, its controls on the right (the Studio window's, plus the Animation list, Play and Frame to pose the model); the pointer on the model orbits (drag) and zooms (wheel), F frames it. Steps 4 to 10 below are the same with the studio's socket, `pc/build/boot/rpc-studio.sock`, in place of the game's. The live link (step 5) paints into whichever of the studio and the game is running, or both at once: leave `rood-studio` open beside the game and a stroke shows in both, the studio's own pick and marker (step 8) working on the studio.

### 3. Install the Aseprite extension (once)

```
python3 pc/tools/aseprite/build_extension.py
```

It prints where it wrote `rood-live.aseprite-extension` and how to install it. Double-click that file, or in Aseprite use Edit > Preferences > Extensions > Add Extension, then restart Aseprite. If you installed an older Rood live before, remove it on the same page first.

### 4. Export the model to Aseprite

With the model still on the stage:

```
python3 pc/tools/paint_roundtrip.py paint model --game pc/build/boot/rpc-live.sock --model studio --painter aseprite
```

This reads the model the studio is showing and writes one Aseprite file per texture page into `pc/user/paint/model-<id>/aseprite/`, then opens them in Aseprite (when there are six or fewer) and starts the live link for them (step 5). The file names look like `m61c3d37af4_p10_c3b70.aseprite`: the model, the texture page and the palette. Some models have more than one page; paint each file.

A model that has a material stack (made in the studio's layers) is in stack mode: `export` and `paint` of it are refused ("this model has a material stack: edit a layer"). Use the `layer` command of "Detail editors" above for it.

The pages are 256 by 256 pixels, but the game's texture only fills part of each one. The rest shows as a checkerboard. Zoom in on the part with the texture.

### 5. The live link

`paint ... --painter aseprite` starts the live link itself, right after it opens Aseprite, and keeps running in that terminal, printing what it is doing (strokes, saves). Leave it there while you paint. It stops by itself when you close Aseprite, or with Ctrl+C. Its first line says what it is painting into: the studio's socket, the game's, or both (`--rpc SOCKET` names them yourself, once for each; the `--game` socket you exported from is always one; by default it also looks for `rpc-studio.sock` and `rpc-live.sock`). If it says the game is not running, your game was not started with `pc/run-game.sh`: pass its socket with `--game` or `--rpc <path>`.

If a live link is already running for the same package, `paint` uses it. If one is running for another package, `paint` says which and does not touch it: stop that one with Ctrl+C in its terminal, then start this package's by hand:

```
python3 pc/tools/paint_roundtrip.py live pc/user/paint/model-<id>
```

The same command starts the link when `paint` did not (`--no-live`, or more than six pages so Aseprite was not opened for you). `--port N` changes the port (also in Aseprite's Rood live preferences).

### 6. Connect Aseprite

1. Open the file in Aseprite if it is not open already.
2. The first time, Aseprite shows a Security window asking to let the script open a WebSocket connection to `ws://127.0.0.1:47480`. Click Allow to Open Connections. Tick Don't show this specific alert again if you do not want it each time.
3. A small window called Rood live appears. Its Game line should say the game is running. If it says the live link is not running, the link in step 5 is not up: it shows the command to start it. It lists the twelve material presets as buttons.

Screenshot: the Security window, then Aseprite with the layers panel and the Rood live window. The Rood live window opens at the right edge of the Aseprite window, out of the canvas's way. Drag it by its title bar if you want it elsewhere; Aseprite remembers where you left it.

If you cannot see the layers, open View > Timeline.

### 7. Paint

Zoom in so one pixel is several screen pixels. Use the pencil with a 1 pixel brush where you want exact pixels, or a larger brush for broad areas.

Two ways to paint:

- **A kind of material.** Click a preset in the Rood live window (for example Worn steel). That sets your colour to the preset's swatch and selects the Material layer. Paint with the pencil. One stroke sets how metal and how rough that area is.
- **One channel at a time.** Select the Metal, Roughness or Height layer, pick white, black or a grey, and paint. Show one channel at a time (click the eyes) so you can read it. A Metal or Roughness pixel you paint on top of a preset wins over the preset, so you can fine-tune.

Do not resize the canvas or rename layers. Extra layers of your own are ignored.

Each stroke reaches the game within a fraction of a second. Look at the studio to see it.

Screenshot: the Material layer painted with Polished steel over the part of the page the model uses.

### 8. Find a pixel on the model, and a model spot in Aseprite

This is the texel locator. It answers "where on the model is this pixel?" and "which pixel is this part of the model?".

- **Aseprite to the model.** Move the mouse over the canvas in Aseprite. A pink ring and crosshair appears on the model in the studio, with the exact pixel's shape outlined where it sits on the surface. Where that pixel is used in several places, it is marked in each. The marker is small at the studio's default distance; bring the camera closer to see it well. In the camera values under "Stage, camera and look values", a smaller zoom or `fov` number is closer.
- **The model to Aseprite.** Move the mouse over the model in the studio. A light blue marker shows the pixel under it and Aseprite selects that pixel. Click the model and Aseprite also scrolls to it. If you would rather it only reacts to clicks, change `locate.pick_on` to `click` in the studio's list of values (open "Stage, camera and look values"); `off` stops it.

If hovering in Aseprite gets in your way, switch it off with the command "Rood live: locate hover on/off" in File > Scripts.

Screenshots: the pink marker on the model while the mouse is over the page in Aseprite, and Aseprite with one pixel selected after clicking on the model.

### 9. Judge the material

Shine is hard to read against a busy stage. In the Studio window's controls (left column):

- **Backdrop.** The Backdrop black, Backdrop grey and Backdrop white buttons replace the stage with one flat colour. Backdrop: stage brings it back. The model is still lit the same way.
- **Turntable.** Under "Stage, camera and look values", the turntable group has `model` (the model turns) and `light` (the light goes round it), with speeds in degrees a second (negative turns the other way). Metal and rough surfaces change as the light moves across them, which is the quickest way to see whether your values are right. "Turntable: stop and reset" puts it back.
- **Look.** The Look drop-down chooses `neutral` (a key light and a sky, the usual) or `flat` (no light, the model's own colour).

Screenshots: the model on the grey and the black backdrop, and the model turned partway round.

### 10. Save

Press Ctrl+S in Aseprite. The status bar says the file is saved, and the live link's terminal prints a line such as `watch: 14:02:11 m61c3d37af4_p10_c3b70.aseprite: metal, roughness imported`. Saving keeps your paint in your own copy of the game: it is written as maps under `pc/user/lighting/materials/` with an entry in `pc/user/lighting/materials.json`, and the game picks them up straight away and after a restart. Nothing you paint changes the original game files.

Close the studio with Leave when you are done. The game goes back to exactly where it was.

### 11. Share what you made

Make a pack: one small file of only the pixels you painted.

```
python3 pc/tools/paint_roundtrip.py pack pc/user/paint/model-<id>
```

It writes `<model key>.roodpack.zip` into that folder and prints how many pages and painted pixels it holds. A pack has the model's key and your painted layers (Height, Metal, Roughness, Emissive, Material). A pack is made from a per-channel package, that is, a model with no stack. It does not contain the game's texture or the reference layer, only your strokes, so it is safe to share. Send the pack file, and say which studio entry it is for (its kind and name or number, as the studio's list showed it).

Send it by opening an issue on the project's GitHub page (Issues > New issue), titled "Pack: " and the studio entry, and attaching the `.roodpack.zip` file to it.

Do not send the .aseprite files themselves: they include a copy of the game's own texture.

### Using someone else's pack

Summon the same model in the studio, export it the same way (steps 2 and 4), then:

```
python3 pc/tools/paint_roundtrip.py unpack <the pack file> pc/user/paint/model-<id>
```

The strokes go into your Aseprite files and into your game, as if you had painted and saved them. A pack made for another model is refused, with a message saying what to export.

## Painting channel by channel in PhotoCraft (layer masks, fill layers, blend modes)

[PhotoCraft](https://github.com/storytold/photocraft) is a Photoshop-like editor with real layer masks, so you can paint a region once and let a mask decide where it applies. It is an equal painter beside Aseprite: the same maps, the same live link into the game, a different set of tools. Needs PhotoCraft 0.23 or later on the PATH (`photocraft`).

### Start

Run the same export as for Aseprite, with `--painter photocraft`, while the game is running (the model is the one summoned in the studio):

```
python3 pc/tools/paint_roundtrip.py paint model --model 7d3ede67 --game pc/build/boot/rpc-live.sock --painter photocraft
```

This writes one layered Photoshop file per texture page into `pc/user/paint/model-<id>/photocraft/` (`<texture>.psd`), starts a separate PhotoCraft with them open (your own PhotoCraft, if you have one open, is left alone), and runs the live link in that terminal. Leave the terminal running. It stops when you close the package's documents in PhotoCraft, when PhotoCraft quits, or with Ctrl+C. If a PhotoCraft started this way for the package is still open, the files open in it instead. `--photocraft-port N` picks the control port (default: the first free one from 47490). To start the link for a package that is already exported: `python3 pc/tools/paint_roundtrip.py photocraft pc/user/paint/model-<id>`.

PhotoCraft's control server listens on `127.0.0.1` only, with a token the tool keeps in `photocraft/.control-token` (mode 0600) and checks with a challenge that never sends it; PhotoCraft may read and write only that `photocraft/` folder.

### The layers

Each file has, bottom to top:

- **Game colour (reference)**: the game's texture, locked. Not imported.
- **Height**, **Metal**, **Roughness**, **Emissive**: groups. Each holds one layer, "<name> from the game": the game's current map, grey and opaque where the game has a map and transparent where it has none (transparent means "the game's own value"). Paint inside the group. Height: 128 grey is flat, lighter is raised, darker is sunk. Metal: black is not metal, white is metal. Roughness: white is matte, black is mirror-like.

What the game gets for a channel is PhotoCraft's picture of that group alone, laid over the game's value: masks, fill layers, blend modes, layer opacity, feather and brush softness all count exactly as you see them. A pixel the group leaves transparent (or at the game's value) keeps the game's value; a half-transparent pixel is halfway to it. Which group is visible, and the group's own opacity, do not matter (the link draws each group at full strength); hide or delete layers inside a group to take them out.

The material presets are swatches: in the Swatches panel the group "Rood materials" has a grey swatch for each preset and channel it sets ("Worn steel: Metal 1.00", "Worn steel: Roughness 0.42"). A grey's value is the map's value. They are added once; a PhotoCraft that already has the group is left as it is (the values are in `pc/assets/materials/paint-presets.json`, and your own in `<lighting>/paint-presets.json`).

### Using masks

- **A region of worn steel.** Select the Metal group, add a Solid Color fill layer in it (the "Worn steel: Metal 1.00" swatch), and give the fill layer a mask: fill the mask black and paint white where the steel is (or make a selection and add the mask from it). Do the same in the Roughness group with the "Worn steel: Roughness 0.42" swatch, and share the mask by copying it (Alt-drag the mask onto the other layer), or paint both fill layers' masks from one selection saved as a channel. Change the swatch colour of the fill layer and the game follows.
- **Relief with a soft edge.** In the Height group add a layer filled 150 grey (a little raised) with a mask painted with a soft brush: the edge falls off smoothly.
- **Dirt and scuffs.** Paint with a soft grey brush on a new layer in Roughness; set the layer's opacity or blend mode (Multiply to only darken) as you like.
- **Back to the game's value.** Erase to transparent, or delete the layer.

### Save

Press Ctrl+S in PhotoCraft (keep the format Photoshop). The link prints `photocraft: <time> <file>.psd saved: metal, roughness imported`. The maps go into `pc/user/lighting/materials/` with a catalog entry, exactly as the Aseprite save does, and nothing is written until something differs from the game. `python3 pc/tools/paint_roundtrip.py import pc/user/paint/model-<id>` imports what the last save kept (the link keeps the maps as they were at each save in `photocraft/saved/`). Exporting again keeps your `.psd` files (delete one to start it again from the game's maps).

### Limits

- The link talks to PhotoCraft's control server, which has no change event: it looks at each document's edit history four times a second (it counts the open documents from the Window menu and asks again only when a document it does not know comes to the front, so PhotoCraft's status bar does not fill with "no document at index" errors) and draws the groups half a second after the last edit. A map reaches the game after you finish a stroke, not during it. Selecting a layer, zooming, panning and the eye of a layer are not edits to it (the history does not move); the eye of a layer or an opacity change inside a group is an edit, and counts.
- Your window is not touched by a render: PhotoCraft writes a layered TIFF copy of the active document into `photocraft/.live/` (the document keeps its file, zoom, active layer and selection; only the status bar says "Saved ...") and a hidden `photocraft-cli serve` session draws the groups from the copy and deletes it. Only the active document can be copied, so an edit in another tab is drawn when you switch to it.
- Edits that only make or change a selection (marquee, lasso, wand, Select All, Deselect, Inverse, Quick Mask...) draw nothing; an edit of a name the link does not know that changes only the selection is skipped too, but a Move or Cut that moves the selection with it is drawn.
- The log line for each draw names the edit ("after 'Brush Tool'") and what was pushed ("metal 120 pixels differ from the game's", or "roughness back to the game's value") and where the time went ("copy 60, draw 30, convert 2, game 800 in 12 calls": PhotoCraft's copy, the hidden drawing, the conversion, and the game's own answers to the map calls, which are the slow part when a render takes seconds). "no map changed" means the edit left every pixel of the groups as the game has it. A change on any other layer (a new top-level layer, a stroke on the reference) is named: only strokes inside the channel groups reach the game.
- PhotoCraft answers the control server only while its window is drawing. A minimised or fully covered window (on Wayland) stops the link until the window is back: the link says "did not answer (its window is minimised or hidden ...)". A different message, "a dialog is open in PhotoCraft", means a dialog (the save options, for instance) must be closed first. Either way the link waits and ends only when PhotoCraft quits.
- A saved file can only be read back through PhotoCraft: keep the link running while you save. Saving with the link stopped keeps your layers but the maps are not imported until the file is opened and saved again with the link running.
- No Material preset layer and no texel locator (the pink ring and click-to-select of the Aseprite extension): the presets are swatches, and the link only moves maps.
- Do not resize the canvas or change its mode (8-bit RGB). The only channels are the ones the channel table has.

## If something goes wrong

- **The live link says the game is not running, or strokes do nothing.** The game has to be the one started by `pc/run-game.sh` (or pass its socket with `--rpc`), and the live link must still be running in its terminal (the one `paint` started; if you closed it, start it again with the `live` command of step 5). Its first line says "game reachable" when it found the game.
- **The export says the model is not drawn.** Summon it in the studio first and keep the studio open while you export.
- **Aseprite's Extensions page shows an old Rood live.** Remove it, then install the new file from step 3 and restart Aseprite.
- **Nothing is selected in Aseprite when you click the model.** The file for that texture page must be open. Models with several pages need each page's file open to react to clicks on it.
