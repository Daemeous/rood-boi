# TextureCan materials survey — 2026-12-04

Design and research only. No assets downloaded into the repository, no renderer or preset changes, and no builds or tests run. The accompanying manifest contains **56 distinct assets: 21 weapon candidates, 36 character/enemy candidates and 26 level candidates**, with reuse between groups. Recommendations concern surface response, never replacement colour.

Survey navigation included [Metal](https://www.texturecan.com/category/Metal/) and its older pages, [Fabrics](https://www.texturecan.com/category/Fabrics/) (including leather, rope, wool and fur), [Wood](https://www.texturecan.com/category/Wood/), [Rock](https://www.texturecan.com/category/Rock/), [Ground](https://www.texturecan.com/category/Ground/), [Bricks](https://www.texturecan.com/category/Bricks/), [Tiles](https://www.texturecan.com/category/Tiles/), [Concrete](https://www.texturecan.com/category/Concrete/), [Paint](https://www.texturecan.com/category/Paint/) for plaster, and [Others](https://www.texturecan.com/category/Others/) for skin and scales. The site's categories overlap; the manifest preserves each asset page's breadcrumb category. Targeted searches did not confirm Damascus, bone or chitin sets; a search hit for brick “running bone” layout is not animal bone.

## Licence and download evidence

TextureCan's [Terms of Use](https://www.texturecan.com/terms/) states that its PBR textures, graphics and photos use CC0. Exact evidence, preserving the site's spelling: **“are under the Creative Commons CC0 1.0 Universe License.”** The page links to [CC0 1.0 Universal](https://creativecommons.org/publicdomain/zero/1.0/). It permits commercial use and redistribution with projects and says attribution is unnecessary.

Every included detail page was opened successfully and exposes a **License** link to those terms. None of the inspected pages repeats an individual CC0 declaration. The licence conclusion therefore rests on the explicit site-wide coverage of PBR textures, with the asset's own page linking there; “free” in a title is not the evidence. Each manifest entry records both its page and the terms URL. The [example asset 502](https://www.texturecan.com/details/502/) follows the same structure.

The terms reserve responsibility for third-party logos, brands and copyrighted graphics. Exclude branded/label/sign graphics, external sponsor downloads and anything whose actual archive presents conflicting or unclear rights. No separately non-CC0 PBR category or exception was found in the inspected categories; this is not a claim that every downloadable item on the entire site has been audited. The 3D-model catalogue, site previews, website artwork and SBSAR payloads are outside this manifest's reviewed raster-map scope. Do not assume that a third-party application's licence is covered by the texture terms. No attribution-required or non-commercial material is recommended.

All 56 pages advertise **1K, 2K and 4K Maps**, plus SBSAR. Here 4K/4096 means the largest advertised ZIP option, not measured dimensions of every image. The manifest requests 1K/1024 for every asset. Each page uses the same conditional package description; the exact short qualifier is **“Each package usually includes”** ([example](https://www.texturecan.com/details/502/)). It lists base colour/diffuse, normal, roughness, displacement, AO, and metallic for metals only. That is a declaration of typical contents, not proof that every archive contains every map.

In the tables, **P** means that conditional list: albedo, normal, roughness, height (the site's displacement), AO. **P+M** adds metallic for Metal-category assets. All map inventories remain **archive-unverified**, including normal GL/DX variants. The manifest makes this explicit with `maps_status`; its `maps` array records the site's conditional claim, not extracted filenames.

TextureCan's [normal-format article](https://www.texturecan.com/post/3/DirectX-vs-OpenGL-Normal-Map/) says most sets supply both formats, using `_normal_directx` and `_normal_opengl` filename suffixes; a single unlabelled normal uses DirectX convention. Prefer GL/Y+ for conversion to the existing painter convention, invert green for DX, and verify with a known bump. Do not decide orientation from whether the game runs Vulkan or OpenGL.

### Links and automation

Every manifest `download_url` was resolved from that asset's **1K Maps** link. ZIP payloads could not be opened by the web tool, so these are observed published links, not verified HTTP downloads. Example links from [502](https://www.texturecan.com/details/502/):

- [1K ZIP](https://www.texturecan.com/downloads/metal_0067/metal_0067_1k_AdqCdW.zip)
- [2K ZIP](https://www.texturecan.com/downloads/metal_0067/metal_0067_2k_vR7XaY.zip)
- [4K ZIP](https://www.texturecan.com/downloads/metal_0067/metal_0067_4k_nsuBQp.zip)

Observed pattern: `/downloads/<texture_slug>/<texture_slug>_<1k|2k|4k>_<opaque_suffix>.zip`. The numerical detail-page id is not the slug: 502 is `metal_0067`. Older `fabric_` and newer `fabrics_` slugs both occur. Do not manufacture suffixes or normalize one spelling into the other. Resolve the actual link again if an observed URL stops working.

The [terms](https://www.texturecan.com/terms/), [about page](https://www.texturecan.com/about/) and targeted searches did not reveal an explicit automated-download policy, API, hotlink permission or published rate limit. [robots.txt](https://www.texturecan.com/robots.txt) was inaccessible through this tool. Public direct links are present; permission for bulk scraping or runtime hotlinking is **not verified**. No affirmative automation permission should be inferred from the CC0 content licence. Checked again on 2026-12-04: a plain scripted request (curl) for the terms page, `robots.txt` or a ZIP gets HTTP 406 from the site's request filter, while a normal browser reads the pages. So the site does not want scripted fetching, and none is planned: the ZIPs are downloaded by hand in a browser and dropped into the cache, where a tool imports and checks them (below). Do not work around the filter.

There is no fetch script (the site refuses scripted requests, above). An import tool takes ZIPs downloaded by hand into the external cache, checks each against its manifest entry, and records a receipt: payload SHA-256, image inventory, dimensions, normal convention and licence evidence. Never fill a checksum field with a guessed value. Do not crawl the site.

## What the repository supports now

- Material maps are 8-bit values at the **source texture's exact UV-box size**, with user maps overriding shipped and baked maps: `pc/docs/Materials.md:11`, `pc/docs/Materials.md:26`, `pc/docs/Materials.md:37`. These are channel planes, not replacement albedo. Despite the shorthand “8-bit palettized,” colour fetch supports **4-bit/16-colour and 8-bit/256-colour** palettized textures, plus direct colour: `pc/shaders/vulkan/tex_pages.glsl:6` and `pc/tools/fixture_lib.py:177`.
- Runtime rejects wrong-sized roughness/metal maps instead of stretching them: `pc/src/emissive.cpp:1930`. It converts a height plane to per-texel slopes/cavity; explicit user `normal_x`/`normal_y` maps can override slopes, but only user-layer normals are accepted: `pc/src/emissive.cpp:1690`, `pc/src/emissive.cpp:1941`. Thus “no normal support” would be wrong, but there is no arbitrary high-resolution detail-normal slot.
- Vulkan samples planes with integer `texelFetch`, at the same texture-window-adjusted texel as the game colour: `pc/shaders/vulkan/material.glsl:15`, `pc/shaders/vulkan/material.glsl:26`, `pc/shaders/vulkan/native_frag.glsl:259`. Slopes are constant within a PS1 texel, transformed using surface/UV derivatives: `pc/shaders/vulkan/material.glsl:48`. Existing relief fades with footprint and anisotropy: `pc/shaders/vulkan/material.glsl:68`, `pc/shaders/vulkan/native_frag.glsl:315`. Packet draws lack a position-derived relief frame and keep cavity only: `pc/shaders/vulkan/hw_frag.glsl:175`.
- Object material variants already distinguish room groups/polygons and content-keyed models: `pc/docs/Materials.md:897`, `pc/shaders/vulkan/native_frag.glsl:75`. Their fallback is the texture's planes. This is the correct place to carry future per-object detail bindings.
- A layer currently contains masks plus roughness, metal, height and emissive. There is **no base-colour attribute**: `pc/src/material_stack.h:17`, `pc/src/material_stack.h:42`, `pc/docs/Model_Studio.md:142`. Applying a preset copies values/ranges into the layer; variation reads game luminance and deterministic per-texel noise: `pc/src/material_stack.cpp:84`, `pc/docs/Model_Studio.md:123`. It does not retain a live TextureCan reference.
- No imported tiled detail-image sampler, detail-set binding or triplanar path was found in `pc/src` or `pc/shaders`. The graph hook is not such a system: `GraphIn` has texel, colour, UV, normal and planes, with no object/world position or external image slot in that interface (`pc/shaders/vulkan/material_graph.glsl:13`). Graphs can replace albedo (`pc/shaders/vulkan/native_frag.glsl:276`), so that output must remain unused by this proposal. Keep the chosen mask-and-layer workflow from `pc/docs/plans/2026-11-29-material-layers-design.md:13`.

## Recommendation: a shared library, statistics first, optional detail later

Use one CC0 surface library across weapons, costumes and rooms. Start with **statistics-derived presets** because they use the existing path, cost no extra runtime samples, and preserve the pixel-art structure. Then evaluate an **opt-in tiled roughness/normal extension** on a few masks at close range. Keep the statistical preset as its permanent cache-missing, distance and unsupported-renderer fallback. This staged hybrid is the recommended design; the manifest alone enables neither feature.

| Approach | Result and trade-off |
| --- | --- |
| Statistics only — first/default | Mean, standard deviation and p10/p50/p90 of roughness/metal; normalized height/slope statistics guide data presets. Existing maps and nearest sampling suffice. It cannot reproduce fine scratches, weave or fibres. |
| Tiled detail — later/optional | Fine surface structure within a PS1 texel, with mask boundaries still at PS1 resolution. Requires new bindings, stable coordinates, mask metadata and renderer integration; needs motion review to avoid sparkle. |
| Masked local height/normal bake — selective | Project aligned grain, stitches or dents into a material mask, then downsample to source texels. Uses the existing height path or user normal import. Good for macro relief matching the art, incapable of subtexel detail and liable to destroy small features when averaged. |

### Statistics and local baking

Fetch only 1K selected sets initially. Process maps as **linear data**, not sRGB colour. Measure metal/roughness joint distributions, separate bare metal from oxide and dirt, and store the sampling mask/crop and conversion version. A map of rusty metal should not turn rust metallic. Store height median and p10–p90 span and normal/slope variance; displacement images do not establish physical millimetres. A mean height does not produce bump detail: centre at 128/255 and choose slope amplitude independently.

The numerical ranges below are **proposed artistic starting values**, not measured TextureCan results. Once payloads are available, calculate statistics and revise with captures. For a first conversion, use roughness mean for `roughness`, clamp p10/p90 into an authored allowable range for `roughness_range`, and retain a low `vary`. Physical metal maps may be binary/full metal; keep the existing artistic cap rather than copying their mean directly. Use no TextureCan colour, AO or displacement as albedo, and never multiply external AO into the painted colour. Imported AO is currently retained for other tools, not sampled by the game (`pc/docs/Materials.md:1088`).

For local height, first remove large tile, plank, cushion or scale boundaries that do not match the game. Project a repeatable grain crop in a chosen orientation, average its footprint into each covered game texel, re-centre, scale, and clip to the layer mask. Preserve original authored seams separately. Existing height slopes/cavity handle this (`pc/src/emissive.cpp:1995`). A full wrinkle or mail-ring normal should be aligned locally, never blindly tiled across anatomical regions. Keep all game-derived masks, references and output maps local; this task proposes a manifest and data presets only.

### Optional tiled detail design

Keep the game albedo lookup, palette and nearest mode unchanged. The additional sample is a **linear normal XY plus centred roughness modulation**, never a second albedo. Start with a 256×256 derived repeat tile per active set; allow 512 only after a close-up demonstrates a need. A 256 tile can represent, for example, a 64-source-texel patch, giving 4 detail samples across one PS1 texel. Repeats every 64 source texels and the 4× ratio are editable data, not claims about TextureCan's physical scale.

For weapons use stable object-local projection aligned to the blade/shaft. For skinned actors a single root-local triplanar projection will slide during limb deformation: use bind-pose coordinates carried through skinning, region/bone-local coordinates, or an explicitly oriented UV projection. This coordinate transport is new work. For stone and plaster in rooms use stable room/world triplanar coordinates; for timber, rope, cloth and scales use oriented coordinates to respect direction. Blend each triplanar normal in its own projection frame before combining in the shading frame. Do not feed object coordinates directly into a tangent-space normal.

Keep scalar macro roughness/metal and the existing relief. Compose detail normal with the macro normal using a proper normal-combination method; bound roughness as `clamp(base + amplitude * (sample - source_mean), min, max)`. Initially leave metalness completely under authored masks. Strength is multiplied by the nearest-sampled layer coverage and by a fade based on the projected detail footprint. Suggested data: fade from 0.5 to 1 detail texel per screen pixel, plus a configurable distance envelope. Fade normal and roughness modulation to zero, leaving the base response. Use derivative footprints as the primary anti-alias rule; distance alone misses grazing surfaces.

All image samples remain **nearest**, including any offline-built mip level; do not enable bilinear filtering to hide shimmer. Offline mips can average linear roughness and renormalize normals, with normal variance handled conservatively. A nearest-sampled level change can still pop; fade unresolved modulation out and judge camera motion. Zero amplitude and disabled mode must reproduce the current material path. Exact equality is a future acceptance check, not a result from this survey.

A baked scalar stack loses “which preset owns this texel.” A future detail renderer therefore needs a separate binding sidecar: nearest-sampled set id and coverage per source texel, scoped to texture + object variant + palette, plus JSON projection/scale parameters. An entire single-material variant can carry a uniform binding. For the first experiment choose the highest visible detail-bearing layer and its effective mask/opacity, with overlapping-detail behaviour explicit; do not silently blend unrelated normal frames. A 16-bit set-id plane and 8-bit coverage plane can be generated in the external cache from local stacks. Extending `mstack::Layer`, stack serialization, preset application, bake output, runtime binding and RPC is required; adding a `detail` field to today's JSON alone will not render it.

Target native Vulkan first. Preserve standard scalar/height fallback on packet/other renderer paths and cache misses; don't promise equivalent object-detail support there. Any later ray-hit detail work must use the same stable coordinates and set identity; G-buffer primary shading alone does not guarantee matching secondary reflections or probes.

### Cache sizes and ownership

Use a configurable cache root **outside the checkout**, for example `$XDG_CACHE_HOME/rood-boi/texturecan` with an override. Cache structure: source id/resolution/payload hash, raw ZIP, extracted inventory, evidence receipt, statistics JSON and derived detail tiles keyed by conversion version. Do not place the default under `pc/build`; that is ignored but still inside the repository tree.

Fetch 1K ZIPs only for active experiments, initially 494, 455, 535, 396 and 240. A full ZIP may include albedo; it stays in source cache and is excluded from all runtime packs. Keep only linear normal XY/roughness in derived runtime sets, and height only when a specific bake needs it. Never fetch 4K by default. A 256² RG8 normal plus R8 roughness is **192 KiB**, or about **256 KiB with a full mip chain**, uncompressed; 512² is 768 KiB before mips. An initial 8-set resident budget is about 2 MiB with mips. Original ZIP sizes are unknown and must not be budgeted from these derived sizes.

The repository ships this manifest, reviewable attribution-free licence evidence, and later numeric preset changes. Source images, runtime tiles, receipts and game-derived masks stay out of git. Missing cache must keep the game playable using scalar presets. A later release fetcher/package step must be explicit about which optional sets are available.

## Weapons: all seven game materials

`pc/tools/weapon_materials.py:31` names Wood, Leather, Bronze, Iron, Hagane, Silver and Damascus. Its availability rule is inferred by weapon kind: all seven for shields, Wood plus five metals for hafted weapons, five metals otherwise (`pc/tools/weapon_materials.py:35`). Leather is still useful for grip sublayers even when the main weapon material is metal.

Current preset numbers are in `pc/assets/materials/paint-presets.json:5` through `pc/assets/materials/paint-presets.json:16`. For example worn steel is metal 1 / roughness .42, leather 0 / .60, wood 0 / .72. Generated weapon layers are capped at **.4 metal** by `pc/assets/materials/agent-hints.json:4`; retain this until visually reviewed. The Hoplite Shield's coloured veins are decided non-glowing inlay, not rust or lava (`pc/assets/materials/agent-hints.json:9`).

| Game material / part | Chosen source ids | Proposed metal / roughness; optional detail |
| --- | --- | --- |
| Wood | 535 first; 499, 488; 467/571 for worn variants | M 0; R .72, range .55–.88. Grain normal strength .08, roughness amplitude .04. Orient along haft; no plank seams. |
| Leather | 455 first; 300, 152, 276, 386 | M 0; R .60, range .45–.80; suede .82 (.72–.95). Grain strength .06, roughness amplitude .04. Wrap seams follow the grip mask. |
| Bronze | 497 first; 498, 48 | M .35, allowed .10–.40; R .40 (.28–.68). Copper/brass are finish proxies; no recolour. Oxide M 0, R .80–.95 in a separate mask. |
| Iron | 454 first; 196, 494, 57 | M .35 (.15–.40); R .62 (.45–.82). Very shallow pits strength .08; oxide M 0. Cast/hammered plate sources are finish analogies, not metallurgy evidence. |
| Hagane | 269 first; 494 | M .40 (.25–.40); R .32 (.20–.52). Fine directional polish, strength .04 / roughness amplitude .03. Preserve the painted edge highlight. |
| Silver | 269 first; 57 as battered variant | M .40 (.30–.40); R .22 (.14–.38). Neutral fine scratches, strength .025. No confirmed elemental-silver set found; these are finish proxies. |
| Damascus | 494 + 269 | M .40 (.25–.40); R .38 (.25–.55). Fine steel scratches only. No confirmed Damascus set found: author a subtle band mask in existing-art space if wanted, rather than calling generic scratches Damascus. |
| Rope grips / bowstrings | 424 | M 0; R .88 (.78–.98), oriented shallow fibre detail. Resolve cord versus wire by the actual weapon. |
| Gems / inlays | 112, 228 | M 0; R .18–.30, no micro bump initially. These are statistics references, not new coloured gem patterns. Gold inlay keeps its hint values and no glow. |

Ranges are for future JSON presets, with height left neutral at 128/255 unless intentionally painted. “Normal strength” is a proposed dimensionless detail-blend knob, not today's global bump strength. Keep cap/ranges, crop, scale, amplitudes and projection as data. Statistics should refine these values after archive inspection.

### Weapon candidates (21)

| ID / site code | Asset page | Category | Map claim; max / fetch | Intended use and limits |
| --- | --- | --- | --- | --- |
| 48 / Metal 0007 | [Hammered Copper Texture](https://www.texturecan.com/details/48/) | Metal | P+M; 4K / 1K | weapon:bronze. Hammered copper is a surface-detail proxy for bronze guards and armour; retain the game's bronze colour. Masked shallow hammering; no copper albedo. |
| 57 / Metal 0009 | [Hammered and Oxidized Metal Plate Texture](https://www.texturecan.com/details/57/) | Metal | P+M; 4K / 1K | weapon:iron, weapon:silver. Hammered cobalt/nickel-like plate offers battered guard and armour dents; it is not literal silver or forged iron. Statistics first; reduce dent scale and amplitude. |
| 112 / Marble 0014 | [Green Jade Texture with Marble Patterns](https://www.texturecan.com/details/112/) | Marble | P; 4K / 1K | weapon:jade_inlay. Jade supplies a polished stone response for existing gem or inlay masks. Statistics only; no green recolouring or extra veins. |
| 152 / Fabric 0025 | [Worn Brown Leather Texture with Scratches and Dents](https://www.texturecan.com/details/152/) | Fabric | P; 4K / 1K | weapon:leather. Worn leather scratches and grain fit grips, straps, boots and old armour. Fine grain detail; author seams separately. |
| 196 / Metal 0022 | [Corroded Iron Sheet with Rusty Scratches](https://www.texturecan.com/details/196/) | Metal | P+M; 4K / 1K | weapon:iron. Corroded iron provides pits and contrasting exposed-metal and oxide roughness. Mask corrosion to painted wear; do not introduce dripping rust. |
| 228 / Ground 0025 | [Red Crystal Ground Texture](https://www.texturecan.com/details/228/) | Ground | P; 4K / 1K | weapon:crystal_inlay. Crystal ground is a response reference for existing gem facets and crystal creatures. Statistics only; transparency and facets require separate work. |
| 269 / Metal 0026 | [Polished Metal with Scratched and Dents](https://www.texturecan.com/details/269/) | Metal | P+M; 4K / 1K | weapon:hagane, weapon:silver, weapon:damascus. Polished scratched metal is a clean fine-scratch source for blades and plate; silver and Damascus are finish proxies. Fine scratches only; Damascus pattern remains authored in game space. |
| 276 / Fabrics 0041 | [Yellow Suede Leather Texture](https://www.texturecan.com/details/276/) | Fabrics | P; 4K / 1K | weapon:leather. Suede gives a rougher leather response for wraps, gloves and boots. Tiny matte grain; no yellow albedo. |
| 300 / Fabrics 0045 | [Brown Leather Texture](https://www.texturecan.com/details/300/) | Fabrics | P; 4K / 1K | weapon:leather. Small leather bumps provide a general grip, belt and leather armour detail source. Fine grain; suppress any large wrinkles. |
| 386 / Fabrics 0054 | [Waxy Reddish-Brown Fabric Leather](https://www.texturecan.com/details/386/) | Fabrics | P; 4K / 1K | weapon:leather. Waxy worn leather gives smoother highlights for polished wraps and belts. Separate waxed faces from rough damage with a mask. |
| 424 / Fabrics 0066 | [Jute / Hemp / Sisal Rope](https://www.texturecan.com/details/424/) | Fabrics | P; 4K / 1K | weapon:grip_rope. Twisted jute/hemp rope suits bowstrings, bindings and level props. Use oriented detail along the rope, not triplanar braid direction. |
| 454 / Metal 0056 | [Chipped Cast Iron](https://www.texturecan.com/details/454/) | Metal | P+M; 4K / 1K | weapon:iron. Chipped cast iron offers dark metal pitting for fittings, guards and grates; cast iron is a finish proxy for wrought items. Use micro-pits, not large chipped flakes. |
| 455 / Fabrics 0067 | [Calf Leather](https://www.texturecan.com/details/455/) | Fabrics | P; 4K / 1K | weapon:leather. Calf leather gives finer natural grain for handles, straps and soft clothing. Small amplitude; large wrinkles require local authoring. |
| 467 / Wood 0048 | [Old Wood Planks](https://www.texturecan.com/details/467/) | Wood | P; 4K / 1K | weapon:wood. Old knotted planks offer aged wood statistics for staves and cellar timber. Weapon use is statistics or grain crop only; exclude plank seams and moss. |
| 488 / Wood 0049 | [Raw Wood with Rough Grains](https://www.texturecan.com/details/488/) | Wood | P; 4K / 1K | weapon:wood. Raw wood offers coarse grain for clubs, shafts and rough structural timber. Orient grain along the shaft or beam. |
| 494 / Metal 0062 | [Burnished Metal Texture with Polished Lines](https://www.texturecan.com/details/494/) | Metal | P+M; 4K / 1K | weapon:iron, weapon:hagane, weapon:damascus. Burnished iron gives directional polish marks for blades and metal armour. Fine oriented scratches; no claimed Damascus-specific pattern. |
| 497 / Metal 0065 | [Worn Yellow Brass Metal Texture](https://www.texturecan.com/details/497/) | Metal | P+M; 4K / 1K | weapon:bronze. Worn brass is a close finish proxy for aged bronze and brass fittings. Use roughness and pits; keep game's metal colour. |
| 498 / Metal 0066 | [Oxidized Copper Metal Texture](https://www.texturecan.com/details/498/) | Metal | P+M; 4K / 1K | weapon:bronze. Oxidized copper supplies corrosion response for aged copper-alloy surfaces. Corrosion only where existing art calls for it. |
| 499 / Wood 0050 | [Dull Color Ash Wood Board Texture](https://www.texturecan.com/details/499/) | Wood | P; 4K / 1K | weapon:wood. Ash board grain is a relatively quiet source for wooden hafts and furniture. Crop grain away from board boundaries. |
| 535 / Wood 0054 | [Pine Wood](https://www.texturecan.com/details/535/) | Wood | P; 4K / 1K | weapon:wood. Simple pine explicitly intended for tool handles also fits barrel and cellar wood grain. Orient grain; do not add board edges to handles. |
| 571 / Wood 0060 | [Rough Wood Planks](https://www.texturecan.com/details/571/) | Wood | P; 4K / 1K | weapon:wood. Rough wood planks offer coarse grain for worn wood and cellar props. Weapons use grain-only crop or statistics, never plank gaps. |

## Characters and enemies

Assign by visible **material region**, not by an entire model name or a whole palette. Separate metal plates, leather straps, cloth, skin, bone and special effects. The same skin-tone colour can also be a leather buckle highlight; use islands/polygons and a reviewed mask. The studio's masks and preset operations are the intended starting point (`pc/docs/Model_Studio.md:101`, `pc/docs/Model_Studio.md:122`). The agent currently specializes in weapons (`pc/docs/Material_Agent.md:1`); these are proposed region mappings, not automatically generated enemy assignments.

| Region / creature family | Source ids | Proposed starting response |
| --- | --- | --- |
| Humanoid plate armour; armoured undead | 269, 494, 454, 196; bronze accents 497/498/48, dents 57 | M .25–.40, R .35–.72; rust M 0, R .85. Mask plates separately from straps. |
| Chainmail on soldiers/undead | 420, 421, 436, 437 | M .25–.40 on rings, R .45–.75; dielectric backing R .90. Ring openings must stay the game's existing holes/colour. |
| Leather armour, belts, boots, straps | 455, 300, 152, 276, 386 | M 0; ordinary R .55–.78, waxed .40–.60, suede .78–.95. Local stitching may borrow the seam reference of 585, which is velvet, not leather. |
| Linen-like shirts, bandages and undead wraps | 396, 408 | M 0, R .88–.98; fine weave strength .03–.06. Existing stains remain palette art. |
| Wool, heavy cloth and robes | 181, 401, 209, 406 | M 0, R .88–1; tiny yarn detail; folds aligned to costume anatomy. |
| Velvet and ornate costume cloth | 585 | M 0, R .78–.94; statistics first. Isotropic GGX does not reproduce velvet's grazing sheen. |
| Cord and bindings | 424 | M 0, R .88–.98; oriented fibre detail, do not project braid across knots. |
| Humanoid skin, living or undead | 574 | M 0, R .50–.68; pore strength .015–.03. Preserve face shading and corpse colours. |
| Beast fur / hair / costume trim | 266, 219, 399 | M 0, R .85–.98; directional weak normals. Fur is not a metal surface and not a new shell mesh. |
| Reptiles and dragons | 610, 503 | M 0, R .45–.78; align scales; wet membranes require a different mask. |
| Bone, teeth, claws on skeletons/beasts | No verified bone asset | Author numeric preset: M 0, R .55–.80, height neutral initially. Do not label limestone as bone. |
| Chitin / shell regions | 503 only as explicit limited proxy | M 0, R .35–.65; author anatomical plates/seams. No verified chitin asset found. |
| Stone, clay, moss or crystal golems | 240, 253, 247, 182, 228 | Stone/clay M 0, R .75–.95; moss .97; crystal .18–.35. Material-specific problems below remain. |

### Character and enemy candidates (36)

| ID / site code | Asset page | Category | Map claim; max / fetch | Intended use and limits |
| --- | --- | --- | --- | --- |
| 48 / Metal 0007 | [Hammered Copper Texture](https://www.texturecan.com/details/48/) | Metal | P+M; 4K / 1K | character:armour_bronze. Hammered copper is a surface-detail proxy for bronze guards and armour; retain the game's bronze colour. Masked shallow hammering; no copper albedo. |
| 57 / Metal 0009 | [Hammered and Oxidized Metal Plate Texture](https://www.texturecan.com/details/57/) | Metal | P+M; 4K / 1K | character:armour_metal. Hammered cobalt/nickel-like plate offers battered guard and armour dents; it is not literal silver or forged iron. Statistics first; reduce dent scale and amplitude. |
| 152 / Fabric 0025 | [Worn Brown Leather Texture with Scratches and Dents](https://www.texturecan.com/details/152/) | Fabric | P; 4K / 1K | character:leather_worn. Worn leather scratches and grain fit grips, straps, boots and old armour. Fine grain detail; author seams separately. |
| 181 / Fabric 0031 | [Tweed Clothes Texture](https://www.texturecan.com/details/181/) | Fabric | P; 4K / 1K | character:wool. Dense wool tweed supplies rough yarn detail for heavy garments. Use thread normals, not the coloured tweed pattern. |
| 182 / Ground 0014 | [Moss Texture](https://www.texturecan.com/details/182/) | Ground | P; 4K / 1K | character:golem_moss. Moss can supply very rough microstructure on already painted growth. Mask over existing moss; never add green albedo. |
| 196 / Metal 0022 | [Corroded Iron Sheet with Rusty Scratches](https://www.texturecan.com/details/196/) | Metal | P+M; 4K / 1K | character:armour_rusted. Corroded iron provides pits and contrasting exposed-metal and oxide roughness. Mask corrosion to painted wear; do not introduce dripping rust. |
| 209 / Fabric 0032 | [Fabric with Wrinkles and Creases](https://www.texturecan.com/details/209/) | Fabric | P; 4K / 1K | character:cloth_wrinkled. Plain wrinkled fabric supplies cloth microstructure for tunics and robes. Do not duplicate large folds already drawn or modelled. |
| 219 / Fabric 0034 | [Stylized Fur and Hair Texture](https://www.texturecan.com/details/219/) | Fabric | P; 4K / 1K | character:fur_stylized. Stylized hair clumps are a closer visual reference for PS1 beast fur. Orient along painted fur; no silhouette change. |
| 228 / Ground 0025 | [Red Crystal Ground Texture](https://www.texturecan.com/details/228/) | Ground | P; 4K / 1K | character:golem_crystal. Crystal ground is a response reference for existing gem facets and crystal creatures. Statistics only; transparency and facets require separate work. |
| 240 / Rock 0005 | [Rock Texture](https://www.texturecan.com/details/240/) | Rock | P; 4K / 1K | character:golem_stone. Plain rock supplies broad stone response without a required brick layout. Fine pores only; wetness is a separate local mask. |
| 247 / Rock 0006 | [Mossy Rock Texture](https://www.texturecan.com/details/247/) | Rock | P; 4K / 1K | character:golem_moss. Mossy rock supplies mixed roughness for existing moss-covered stone. Do not tile a second set of cracks or moss patches over the painting. |
| 253 / Rock 0007 | [Red Sandstones / Mudstones](https://www.texturecan.com/details/253/) | Rock | P; 4K / 1K | character:golem_clay. Sandstone or mudstone grain suits earthen creatures and sandy masonry. Use fine grain; retain painted fissures and colours. |
| 266 / Fabrics 0037 | [Fur Texture of Animals](https://www.texturecan.com/details/266/) | Fabrics | P; 4K / 1K | character:fur. Fine animal fur offers directional strand detail for beast coats. Low strength; needs directional mapping and silhouette work for close-ups. |
| 269 / Metal 0026 | [Polished Metal with Scratched and Dents](https://www.texturecan.com/details/269/) | Metal | P+M; 4K / 1K | character:armour_plate. Polished scratched metal is a clean fine-scratch source for blades and plate; silver and Damascus are finish proxies. Fine scratches only; Damascus pattern remains authored in game space. |
| 276 / Fabrics 0041 | [Yellow Suede Leather Texture](https://www.texturecan.com/details/276/) | Fabrics | P; 4K / 1K | character:leather_suede. Suede gives a rougher leather response for wraps, gloves and boots. Tiny matte grain; no yellow albedo. |
| 300 / Fabrics 0045 | [Brown Leather Texture](https://www.texturecan.com/details/300/) | Fabrics | P; 4K / 1K | character:leather. Small leather bumps provide a general grip, belt and leather armour detail source. Fine grain; suppress any large wrinkles. |
| 386 / Fabrics 0054 | [Waxy Reddish-Brown Fabric Leather](https://www.texturecan.com/details/386/) | Fabrics | P; 4K / 1K | character:leather_waxed. Waxy worn leather gives smoother highlights for polished wraps and belts. Separate waxed faces from rough damage with a mask. |
| 396 / Fabrics 0056 | [Plain Weave Cloth](https://www.texturecan.com/details/396/) | Fabrics | P; 4K / 1K | character:linen. Plain weave is a restrained linen-like reference for shirts, bandages and robes; fibre identity is a proposed use. Fine weave only; no ivory albedo. |
| 399 / Fabrics 0059 | [Mink Fur Coat](https://www.texturecan.com/details/399/) | Fabrics | P; 4K / 1K | character:fur_trim. Mink fur supplies directional detail for collars and costume trim. No new fur silhouette; a later hair shader could improve grazing light. |
| 401 / Fabrics 0061 | [Plain Woven Wool Jumper Texture](https://www.texturecan.com/details/401/) | Fabrics | P; 4K / 1K | character:wool. Wool yarn gives a rough knit option for heavy clothing. Use fine yarn crop, not large modern sweater loops. |
| 406 / Fabrics 0064 | [Fabric Wrinkle for Flags, Curtains and Dresses](https://www.texturecan.com/details/406/) | Fabrics | P; 4K / 1K | character:cloth_folds. Fabric wrinkle normals can guide authored folds on robes and skirts. Aligned local bake only; macro folds must follow the costume. |
| 408 / Fabrics 0065 | [Rough Burlap and Hessian for Bags](https://www.texturecan.com/details/408/) | Fabrics | P; 4K / 1K | character:linen_coarse. Burlap/hessian supplies coarse fibre detail for sacks, rough linen and undead wrappings. Keep weave weaker than the painted textile pattern. |
| 420 / Metal 0036 | [Thick Round Iron Chainmail](https://www.texturecan.com/details/420/) | Metal | P+M; 4K / 1K | character:armour_chain. Round iron rings are a direct chainmail reference for existing mail regions. Aligned local bake or statistics; no new holes or silhouette. |
| 421 / Metal 0037 | [Rusty Round Iron Chainmail](https://www.texturecan.com/details/421/) | Metal | P+M; 4K / 1K | character:armour_chain_rusted. Rusty round mail adds a worn chain reference for undead and damaged armour. Mask ring response; retain underlying cloth and gaps. |
| 424 / Fabrics 0066 | [Jute / Hemp / Sisal Rope](https://www.texturecan.com/details/424/) | Fabrics | P; 4K / 1K | character:rope. Twisted jute/hemp rope suits bowstrings, bindings and level props. Use oriented detail along the rope, not triplanar braid direction. |
| 436 / Metal 0045 | [Oxidized Circular Flat Iron Chainmail](https://www.texturecan.com/details/436/) | Metal | P+M; 4K / 1K | character:armour_chain_flat. Oxidized flat iron rings offer an alternative mail finish. Align to existing rings; no automatic whole-body assignment. |
| 437 / Metal 0046 | [Circular Flat Gold Chainmail](https://www.texturecan.com/details/437/) | Metal | P+M; 4K / 1K | character:armour_chain_ornate. Gold flat rings provide an ornate mail reference while palette colours stay intact. Surface proxy; no gold recolour and no automatic glow. |
| 454 / Metal 0056 | [Chipped Cast Iron](https://www.texturecan.com/details/454/) | Metal | P+M; 4K / 1K | character:armour_iron. Chipped cast iron offers dark metal pitting for fittings, guards and grates; cast iron is a finish proxy for wrought items. Use micro-pits, not large chipped flakes. |
| 455 / Fabrics 0067 | [Calf Leather](https://www.texturecan.com/details/455/) | Fabrics | P; 4K / 1K | character:leather_soft. Calf leather gives finer natural grain for handles, straps and soft clothing. Small amplitude; large wrinkles require local authoring. |
| 494 / Metal 0062 | [Burnished Metal Texture with Polished Lines](https://www.texturecan.com/details/494/) | Metal | P+M; 4K / 1K | character:armour_metal. Burnished iron gives directional polish marks for blades and metal armour. Fine oriented scratches; no claimed Damascus-specific pattern. |
| 497 / Metal 0065 | [Worn Yellow Brass Metal Texture](https://www.texturecan.com/details/497/) | Metal | P+M; 4K / 1K | character:armour_bronze. Worn brass is a close finish proxy for aged bronze and brass fittings. Use roughness and pits; keep game's metal colour. |
| 498 / Metal 0066 | [Oxidized Copper Metal Texture](https://www.texturecan.com/details/498/) | Metal | P+M; 4K / 1K | character:armour_bronze. Oxidized copper supplies corrosion response for aged copper-alloy surfaces. Corrosion only where existing art calls for it. |
| 503 / Fabrics 0073 | [Brown Alligator Leather Fabric](https://www.texturecan.com/details/503/) | Fabrics | P; 4K / 1K | character:scales, character:chitin_proxy. Alligator scale relief can guide reptile plates and a limited chitin finish proxy; it is leather, not insect shell. Align major plates manually; microdetail cannot make anatomical seams. |
| 574 / Skin 0001 | [Human Face Skin Texture](https://www.texturecan.com/details/574/) | Skin | P; 4K / 1K | character:skin. Smooth facial skin offers a low-amplitude pore and roughness reference for humanoid faces. Keep tiny pores very weak; no face albedo, scars or new skin tone. |
| 585 / Fabrics 0080 | [Quilted Velvet Bedspread Coverlet](https://www.texturecan.com/details/585/) | Fabrics | P; 4K / 1K | character:velvet, character:leather_stitch_reference. Quilted velvet supplies textile response and a seam reference for existing stitched costume regions; it is not leather. Statistics for velvet; align stitch relief manually, no tiled cushion squares. |
| 610 / Others 0033 | [Orange Snake Scale Skin with Black Circles](https://www.texturecan.com/details/610/) | Others | P; 4K / 1K | character:scales. Snake skin offers fine overlapping scale response for reptilian enemies and dragons. Keep scale direction and larger anatomy aligned to existing art. |

### Creatures that need more than PBR detail

These are material-family investigations, not a verified roster of every enemy in the disc.

- **Ghosts and translucent undead:** separate transparency/coverage and depth ordering from opaque armour; preserve PS1 semi-transparency semantics. Add controlled opacity, soft intersection and view-dependent response only after a dedicated design. A roughness map cannot supply translucency.
- **Slimes and gels:** need an authored interior/surface split, thickness/transmission or a deliberately simple opaque substitute, controlled refraction and animated surface normals. Keep palette hue; wet roughness alone is an initial approximation.
- **Fire, lightning and elemental creatures:** need emissive masks and animation coordinated with the existing effects and light system. Do not raise scene-light intensities or infer glow from orange art. Emissive colour/strength already exist, but timing, transparency and secondary-light behaviour need separate review.
- **Ice or crystal golems and gem surfaces:** statistics from 228 do not supply thickness, refraction or sharp actual facets. Decide an opaque faceted look versus transmission; material maps cannot change silhouette. Do not tile a crystal-ground facet layout onto every body part.
- **Stone/clay golems:** major cracks and joint separations must follow the mesh and painted fissures. Fine 240/253 grain can be shared with rooms; large height patterns should be authored locally. Moss grows only where the art/mask says so.
- **Furred beasts, hair and feathers:** require directional mapping, possible anisotropic/fibre sheen, and a silhouette decision for close views. Ordinary normal maps do not create loose fibres. TextureCan offers feather references but they were not selected here.
- **Dragon scales, chitin, shell and membranes:** large overlapping plates need anatomical masks, thickness and correct facing; membranes may need two-sided transmission. Reusing 503 or 610 as isotropic noise would erase direction and scale hierarchy.
- **Bone and decayed skin:** need separate bone/skin masks, pores and cavity control, with optional subsurface response considered later. No verified bone set or automatic tissue classification was found.
- **Animated texture regions:** mouth/face frame swaps change content keys. Current studio bake covers the displayed frame, not every frame (`pc/docs/Model_Studio.md:139`). Capture/author per-frame identities or introduce an explicit shared animation binding; do not claim a static face bake covers all gameplay frames.

## Levels: candidates shared with the model library

See [the level workflow investigation](2026-12-04-level-materials-workflow.md) for ownership, live tools and the proposed experiment. The 26 candidates below cover limestone, sandstone, medieval masonry, cobbles, brick, plaster, timber, damp rock, moss, dirt, grates and cellar props. Macro masonry, board and puddle layouts almost never line up with the PS1 art, so most begin as statistics or grain-only crops.

| ID / site code | Asset page | Category | Map claim; max / fetch | Intended use and limits |
| --- | --- | --- | --- | --- |
| 68 / Ground 0005 | [Wet Muddy Ground Texture with Fallen Leaves](https://www.texturecan.com/details/68/) | Ground | P; 4K / 1K | level:wet_ground. Wet forest mud supplies dampness variation for existing muddy level art. Statistics or masked wet roughness only; omit foreign leaves and stones. |
| 125 / Rock 0003 | [Bumpy and Sandy Cliff Rock Texture](https://www.texturecan.com/details/125/) | Rock | P; 4K / 1K | level:catacomb_rock, level:sandstone. Banded sandy cliff rock offers erosion statistics for excavated passages. Use fine grain; keep large strata aligned to existing art. |
| 182 / Ground 0014 | [Moss Texture](https://www.texturecan.com/details/182/) | Ground | P; 4K / 1K | level:moss. Moss can supply very rough microstructure on already painted growth. Mask over existing moss; never add green albedo. |
| 187 / Bricks 0018 | [Red Brick Wall Partially Plastered](https://www.texturecan.com/details/187/) | Bricks | P; 4K / 1K | level:brick_plaster. Partly plastered brick matches ruined walls with exposed masonry. Statistics only unless brick and plaster boundaries are explicitly aligned. |
| 196 / Metal 0022 | [Corroded Iron Sheet with Rusty Scratches](https://www.texturecan.com/details/196/) | Metal | P+M; 4K / 1K | level:iron_grate. Corroded iron provides pits and contrasting exposed-metal and oxide roughness. Mask corrosion to painted wear; do not introduce dripping rust. |
| 199 / Concrete 0012 | [Stucco Plaster with Trowel Marks](https://www.texturecan.com/details/199/) | Concrete | P; 4K / 1K | level:plaster. Trowelled stucco supplies fine relief for plaster interiors. Remove large fan strokes before tiling. |
| 216 / Concrete 0016 | [Concrete Plaster Wall with Paint Strokes](https://www.texturecan.com/details/216/) | Concrete | P; 4K / 1K | level:plaster. Paint strokes and pores offer subtle uneven plaster detail. Use pores or low-amplitude strokes only. |
| 240 / Rock 0005 | [Rock Texture](https://www.texturecan.com/details/240/) | Rock | P; 4K / 1K | level:catacomb_rock, level:wet_stone. Plain rock supplies broad stone response without a required brick layout. Fine pores only; wetness is a separate local mask. |
| 247 / Rock 0006 | [Mossy Rock Texture](https://www.texturecan.com/details/247/) | Rock | P; 4K / 1K | level:mossy_stone. Mossy rock supplies mixed roughness for existing moss-covered stone. Do not tile a second set of cracks or moss patches over the painting. |
| 250 / Bricks 0019 | [Brick Wall of Medieval Forts](https://www.texturecan.com/details/250/) | Bricks | P; 4K / 1K | level:fort_masonry. Fort masonry with smaller stones suits medieval defensive walls. Statistics or isolated stone-grain crop; exclude new mortar layout. |
| 253 / Rock 0007 | [Red Sandstones / Mudstones](https://www.texturecan.com/details/253/) | Rock | P; 4K / 1K | level:sandstone. Sandstone or mudstone grain suits earthen creatures and sandy masonry. Use fine grain; retain painted fissures and colours. |
| 261 / Ground 0034 | [Muddy Ground Texture with Puddles](https://www.texturecan.com/details/261/) | Ground | P; 4K / 1K | level:wet_ground. Mud and puddles provide useful wet/dry roughness contrast. Keep wetness under authored masks; do not import a puddle layout. |
| 265 / Ground 0035 | [Sandy Trail Texture with Rocks, Pebbles and Plants](https://www.texturecan.com/details/265/) | Ground | P; 4K / 1K | level:dirt. Sandy trail provides grit response for dirt paths. Statistics or fine soil crop; omit unrelated plants and pebbles. |
| 270 / Bricks 0020 | [Worn Brick Wall Texture](https://www.texturecan.com/details/270/) | Bricks | P; 4K / 1K | level:brick. Worn bricks and rough mortar match ruined city walls. Use statistics first; never superimpose an unaligned brick bond. |
| 273 / Ground 0036 | [Cobblestone Texture with Fallen Leaves](https://www.texturecan.com/details/273/) | Ground | P; 4K / 1K | level:cobbles. Rounded cobbles offer worn stone and grit response for streets. Statistics or stone-only crop; reject extra leaves and cobble outlines. |
| 350 / Tiles 0044 | [Limestone Floor Texture with Chipped Edges](https://www.texturecan.com/details/350/) | Tiles | P; 4K / 1K | level:limestone. Chipped limestone tiles offer stone-face roughness and shallow pitting. Use face-grain detail only; retain existing tile seams. |
| 355 / Paint 0002 | [Dirty Plaster Wall Texture](https://www.texturecan.com/details/355/) | Paint | P; 4K / 1K | level:plaster. Dirty plaster gives aged wall response for abandoned interiors. Statistics first; grime and moss need existing-art masks. |
| 424 / Fabrics 0066 | [Jute / Hemp / Sisal Rope](https://www.texturecan.com/details/424/) | Fabrics | P; 4K / 1K | level:rope. Twisted jute/hemp rope suits bowstrings, bindings and level props. Use oriented detail along the rope, not triplanar braid direction. |
| 454 / Metal 0056 | [Chipped Cast Iron](https://www.texturecan.com/details/454/) | Metal | P+M; 4K / 1K | level:iron_grate. Chipped cast iron offers dark metal pitting for fittings, guards and grates; cast iron is a finish proxy for wrought items. Use micro-pits, not large chipped flakes. |
| 467 / Wood 0048 | [Old Wood Planks](https://www.texturecan.com/details/467/) | Wood | P; 4K / 1K | level:cellar_wood. Old knotted planks offer aged wood statistics for staves and cellar timber. Weapon use is statistics or grain crop only; exclude plank seams and moss. |
| 488 / Wood 0049 | [Raw Wood with Rough Grains](https://www.texturecan.com/details/488/) | Wood | P; 4K / 1K | level:timber. Raw wood offers coarse grain for clubs, shafts and rough structural timber. Orient grain along the shaft or beam. |
| 499 / Wood 0050 | [Dull Color Ash Wood Board Texture](https://www.texturecan.com/details/499/) | Wood | P; 4K / 1K | level:timber. Ash board grain is a relatively quiet source for wooden hafts and furniture. Crop grain away from board boundaries. |
| 535 / Wood 0054 | [Pine Wood](https://www.texturecan.com/details/535/) | Wood | P; 4K / 1K | level:cellar_wood. Simple pine explicitly intended for tool handles also fits barrel and cellar wood grain. Orient grain; do not add board edges to handles. |
| 549 / Tiles 0101 | [Antique Cement Tiles](https://www.texturecan.com/details/549/) | Tiles | P; 4K / 1K | level:hall_floor. Antique limestone-like cement tiles offer worn floor response for halls. Statistics only unless the existing painted tile layout matches. |
| 569 / Ground 0042 | [Medieval Stone Wall Texture](https://www.texturecan.com/details/569/) | Ground | P; 4K / 1K | level:medieval_stone. Irregular large masonry is well suited to medieval walls. Statistics or fine rock crop only; preserve the original stone layout. |
| 571 / Wood 0060 | [Rough Wood Planks](https://www.texturecan.com/details/571/) | Wood | P; 4K / 1K | level:cellar_wood. Rough wood planks offer coarse grain for worn wood and cellar props. Weapons use grain-only crop or statistics, never plank gaps. |

## Data format sketch

The accompanying `pc/assets/materials/texturecan-manifest.json` is format 1 research data, not a file the current renderer consumes. Required fields match the requested contract. Extra evidence fields prevent advertised contents and published URLs from being mistaken for inspected payloads. Numeric `id` is the page id; `texture_code` is the site's independent material code.

A compact schema sketch (type notation, not runnable JSON Schema):

```text
manifest {
  format: 1,
  source: URL,
  licence: {name: "CC0 1.0", evidence_url: URL, evidence_quote: string},
  assets: [{
    id: integer unique, name: string, page: URL, category: string,
    texture_code: string, maps: map_name[],
    max_resolution: integer, fetch_resolution: integer,
    uses: string[], why: string,
    licence_evidence_url: URL,
    download_url: URL,
    download_status: "published_link_resolved_payload_unverified",
    maps_status: "conditional_page_template_archive_unverified",
    normal_formats: {opengl: status, directx: status}
  }]
}
cache_receipt {
  asset_id: integer, fetched_url: URL, fetched_at: timestamp,
  payload_sha256: string, licence_evidence_sha256: string,
  inventory: [{path, width, height, channels, bit_depth, map, convention}],
  statistics: {roughness: {mean, stddev, p10, p50, p90},
               metallic: {mean, stddev, p10, p50, p90},
               height: {median, p10, p90}, normal_slope_variance},
  conversion: {version, crop, scale, normal_convention, output_hashes}
}
```

A **future** preset and detail-set record could look like this. Neither added fields nor the reference relationship are implemented today; the current preset loader must be extended deliberately. Values are illustrative, not measured.

```json
{
  "id": "tc_hagane_subtle",
  "name": "Hagane, subtle polish",
  "colour": "#82b1ff",
  "metal": 0.4,
  "roughness": 0.32,
  "metal_range": [0.25, 0.4],
  "roughness_range": [0.2, 0.52],
  "vary": 0.25,
  "noise": 0.0,
  "provenance": {
    "source": "texturecan",
    "asset_ids": [269, 494],
    "statistics_status": "not_measured",
    "conversion_version": 1
  },
  "detail": {
    "enabled": false,
    "set": "tc494_fine_polish_v1",
    "projection": "object_oriented",
    "tile_source_texels": 64,
    "rotation_degrees": 0,
    "normal_strength": 0.04,
    "roughness_amplitude": 0.03,
    "roughness_limits": [0.2, 0.52],
    "fade_footprint": [0.5, 1.0],
    "fade_distance_game_units": [512, 2048],
    "nearest": true
  }
}
```

```json
{
  "id": "tc494_fine_polish_v1",
  "source_asset": 494,
  "source_resolution": 1024,
  "derived_resolution": 256,
  "normal_convention": "opengl",
  "normal_xy": "derived/tc494_fine_polish_v1/normal_xy.png",
  "roughness": "derived/tc494_fine_polish_v1/roughness.png",
  "roughness_mean": null,
  "crop": null,
  "ready": false,
  "fallback_preset": "tc_hagane_subtle"
}
```

Paths above are relative to the external cache. The future converter fills measured fields and marks a set ready only after verifying them. The prototype rejects unresolved/corrupt sets and uses scalar fallback. A layer retains a copy of its applied settings plus the provenance/detail reference; changing a preset must not silently alter already painted work unless that inheritance is explicitly chosen. Layer masks, projection orientation, normalization, fade limits, cap, crop selection and cache budgets all belong in JSON.

## Order of work and review gates

1. **Evidence and fetch metadata.** Adopt the manifest as the allowlist. Recheck current site automation policy, inspect selected archives and record exact map inventory/licence receipts and hashes outside git. Resolve uncertainties before consuming a map; omit albedo from runtime conversion.
2. **Weapons, scalar pass.** Calculate source statistics and propose numeric presets with the current .4 generated-metal cap. Use a blade, hafted weapon and shield; compare all seven palettes where applicable. Keep reviewed hint masks and palette keys. The ship script rekeys standalone palettes to the running game's identities and resolves shared-palette collisions (`pc/tools/weapon_materials.py:248`, `pc/tools/weapon_materials.py:265`; `pc/docs/Material_Agent.md:101`). Do not let a TextureCan update undo that work.
3. **Weapons, detail prototype.** Use only 494 on a Hagane blade, 455 on a wrap and 535 on a haft. Add the minimum binding/coordinate path behind disabled-by-default JSON. Review normal, roughness and mask views, then lit views under studio and real room lighting. Compare stills and camera motion at native game presentation and close-up, including a zero-strength baseline.
4. **Characters/enemies.** Review representative plate/leather/cloth/skin regions, then fur and scale orientation. Resolve bind-pose projection and animated texture coverage before broad rollout. Keep bone, chitin and special effects explicitly authored where the survey has no suitable source.
5. **One level experiment.** Use the existing live room tools first, as described in the companion investigation. Share 240 grain and the same wood/leather/metal set definitions; assignments and scale remain per surface.
6. **Selective expansion.** Fetch only sets that survive visual review. Preserve ordinary presets as cache-free fallback. Consider separate designs for transmission, velvet/fur sheen, anatomical scales and emissive effects; do not promise those from a downloaded normal map.

Future implementation validation should cover unchanged palette/colour fetch, untouched regions, correct object/palette matching, missing-cache fallback, motion shimmer, animated UVs and the source-map publication boundary. This survey ran none of those checks and makes no visual-success claim.

## Unverified findings

ZIP transfer success, archive filenames/contents, actual dimensions and bit depths, per-asset GL/DX normal availability, physical scale, image hashes and measured statistics remain unverified. No published automation permission or numeric site rate limit was found; robots.txt could not be read. Direct HTML retrieval from the shell was blocked by sandbox DNS and its escalation request failed; public web browsing supplied the evidence instead. No exact Damascus, elemental-silver, bone or chitin set was confirmed. No in-game/studio renders, performance measurements, builds or tests were run. The CC0 conclusion covers the reviewed PBR-texture pages through the site's terms, not a complete audit of all site content or third-party marks.

