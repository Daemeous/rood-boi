You are helping to give physically based material layers to a weapon model from the 1999 PlayStation game Vagrant Story, for a modern renderer that replaces the old flat textures' look. You only look at the attached pictures and the facts below; do not run commands and do not read or write any files.

The weapon: {weapon} ({group}), game material: {material}. The game paints each weapon in a small palette, so one painted material (say, steel) is several shades of the same hue; a game material (Wood, Leather, Bronze, Iron, Hagane, Silver, Damascus) is a different palette for the same model.

The pictures, in the order attached:
{images}

The facts are in the JSON at the end: the numbered texture colours (RGB, texel count, the islands each appears in), the numbered UV islands (texel counts, the colours inside), and the presets available. Colour numbers and island numbers are the numbers drawn in the pictures' legends.

Your task: propose a short stack of material layers. Each layer is a set of texture colours (the several shades one real-world material uses) with a preset (or its own numbers) that says how that material reacts to light: metal (0 or 1 for metal), roughness (0 mirror-smooth to 1 matte), and emissive (glow strength 0..1, with a glow colour emissive_rgb as red, green, blue 0..1).

Rules:
- Every layer's mask is the union of its listed colours, restricted to only_islands when you give them (null for no limit), minus minus_islands. Use islands when the same colour appears in two different materials (say, a grey that is steel on the blade and leather on the grip): put it in a layer with only_islands for one, and in another layer with the other. Otherwise leave only_islands and minus_islands null.
- Cover every colour that appears on the model in exactly one layer unless you list it under "unclear". Do not list a colour in two layers unless an island split makes them disjoint.
- Choose the preset that fits from the preset list (use its id). Put overrides in "values" only when the preset is not right; leave each field null to keep the preset's value.
- Only give glow (emissive above 0) to parts that plausibly glow: gems, jewels, magic inlays, runes, a lit core. Never make plain metal, wood or leather glow. Give the glow a colour that matches the part.
- Metal in this game: the palette says which metal it is, from the game material. Look at the colours in the pictures, not at the material's name alone; a Bronze weapon may still have a leather grip and an iron fitting.
- Be honest about what you cannot tell: put anything you are unsure about in "unclear" (with the colour and island numbers) rather than guessing, and mark a layer's confidence "low" or "medium" when it is a guess. The pictures are small and the textures are 16 colour PlayStation art.
- Use few layers, one for each real material (typically 2 to 6); name each for what it is.

{hints}
Answer with the JSON object the schema asks for, nothing else.

Facts:
{facts}
