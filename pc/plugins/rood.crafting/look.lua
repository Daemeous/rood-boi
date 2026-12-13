-- How the crafting screens look and what they say: plain data (main.lua's M.look). Edit and save: the plugin reloads.
-- Both looks use one layout; a piece's `side` is the screen edge it holds in 16:9. Classic: the menus' own pieces (the combine title
-- bar and list rows by the game's row emit, its hand, gauges and stat panel, the information box) in the game's 320 x 240 pixels
-- (x from the left, as at 4:3: the right pieces are held to the right edge by the draw); only the typography may be upgraded
-- (Options > ui_text). Modern: the modern menus' dark panel and label font, the picture's square pixels, x the distance from the
-- piece's own side.
return {
  -- the words
  requires = "Requires",
  result = "Result",
  storage = "(Storage)",
  storage_n = "(Storage, %dx)",
  after = "After",
  reassemble = "Reassemble",
  loose = "Leave loose",
  equipped = "%s, equipped",
  item = "%s %s",             -- material, name
  step = "%d step",
  steps = "%d steps",
  make_head = "Make",
  any_head = "Any weapon",
  confirm_head = "Confirm",
  sort_label = "Sort: %s",
  title_fmt = "COMBINE: %s",    -- classic: the title bar, the screen
  heading_fmt = "%s  %s",       -- classic: the list's heading when it counts (Any weapon)
  missing_fmt = "Needs %s",
  no_change = "No change",
  more = "+%d",
  ellipsis = "..",            -- what a name too long for its place ends in
  count = "%d/%d",            -- the cursor's row of the rows
  head_right = "%s  %s",      -- the head window's right side: the sort, then the count
  compare_lines = 2,          -- Confirm: the lines the comparison may take
  overflow_w = 30,            -- the room of the "+n" a crowded column ends in
  cue_h = 4, cue_inset = 5, cue_top = 2, cue_bottom = 6, -- the scroll arrows: height (and half width), from the window's right, from its top and bottom
  others_info = "%d other routes (Right)", -- under INFORMATION, for the row with others
  others = "+%d",             -- on a row: the other routes to it (Right opens them, Left closes)
  nothing = "Nothing to make here",
  no_routes = "No route",
  planning = "Looking...",
  incomplete = "List may be incomplete",
  ready = "%d of %d ready",
  makeable = "(can make, %d)",
  material_pick = "Material: %s",
  any_material = "Any",
  picked = "[%s]",
  minus = "-",
  working = "Crafting...",
  done = "Done",
  stopped = "Stopped: %s",
  sort_names = { steps = "Steps", gain = "Gain", type = "Type" },
  kind_names = { blade = "Blades", shield = "Shields", armor = "Armor" },
  stops = {
    changed = "The items changed",
    room = "No room in the %s",
    material = "The workshop will not work %s",
    missing = "%s is gone",
    workshop = "Not at a workshop",
    not_workshop = "Not at a workshop",
    busy = "The game is busy",
    no_fit = "The grip does not fit",
    gems = "The gems do not fit",
    cancelled = "Cancelled",
    -- the codes the game's effects give (menu_effects.c; Extensions.md "Effects")
    full = "No room for it",
    no_item = "The item is gone",
    assembled = "It is part of a weapon",
    equipped = "It is worn",
    no_store = "No storage here",
    key = "A key item cannot move",
    no_combine = "Those cannot be combined",
    refused = "The bag is locked",
  },
  nothing_ready = "Nothing is ready to craft",
  hints = {
    ok = "Select", back = "Back", classic = "Classic", any = "Any", sort = "Sort",
    craft = "Craft", after = "After", kind = "Kind", material = "Material", go = "Go", again = "Continue",
    craft_ready = "Craft ready steps", routes = "Routes",
  },
  -- the pad (the game's names: Circle selects, Cross goes back; Triangle closes the menu and never reaches a plugin)
  keys = { ok = "circle", back = "cross", classic = "start", any = "r2", sort = "select", up = "up", down = "down",
    left = "left", right = "right", kind_prev = "l1", kind_next = "r1" },
  glyph_text = { left = "< >", right = "< >", start = "START", select = "SELECT" }, -- the prompt for a button the pad has no icon for
  glyphs = { ok = "circle", back = "cross", classic = "start", any = "r2", sort = "select", kind = "l1", after = "left",
    material = "left", routes = "right" },
  -- the screen
  sorts = { "steps", "gain", "type" },
  max_steps = 3,              -- the longest route, in combines (the planner's own tunable, set at open)
  stats = { { "dp", "DP" }, { "pp", "PP" }, { "str", "STR" }, { "int", "INT" }, { "agl", "AGL" } },
  gain = { "dp", "pp", "str", "int", "agl" }, -- what the Gain sort adds up
  slice = 2,                  -- planner pairs a slice (the planner's own `slice` is for a caller with a bigger budget)
  step_s = 0.0008,            -- real seconds of planner work a tick (a plugin handler has 4 ms)
  classic = {
    route_fmt = "%s -> %s",     -- A + B -> C (the menu font has no arrow)
    controls = "Select: Sort / R2: Any weapon / Start: Combine", -- under INFORMATION when a line is free
    confirm_rows = 9,           -- Confirm's rows above the INFORMATION band (a longer route leaves some Requires rows out)
    more_n = "+%d more",
    rows = 5,                   -- the list's rows (the ORG / EQP panel starts below the fifth)
    -- The pieces are the game's own menu pieces (the 320 x 240 pixels of the Equip and Combine lists): the teal title bar and the
    -- blue rows are its menu rows (d.menu_item: its own row emit), the hand is its own, the words under INFORMATION its info
    -- style. `side` is the screen edge a piece holds in 16:9 (left: the title and the stats; right: the list and the stat panel).
    title = { side = "left", x = 16, y = 18, w = 164, background = 8, icon = 24, gradient = 7 },   -- "COMBINE: Blade"
    heading = { side = "right", x = 176, y = 18, w = 144, icon = 0, material = 0, gradient = 7, color = 1 }, -- "COMBINE: Blades": the section
    section = { side = "right", x = 155, y = 18, w = 165, icon = 0, material = 0, gradient = 7, color = 1 }, -- Confirm's Requires, Result, After
    list = { side = "right", x = 169, y = 34, step = 16, w = 151, icon = 15, material = 1, gradient = 7 },
    hand = { dx = -20, dy = -8 },
    -- the row's icon by kind (the game's row icon numbers: a blade, a shield, an armour piece)
    icons = { blade = 2, shield = 15, armor = 17, route = 0, armor_base = 14 },
    materials = { "Wood", "Leather", "Bronze", "Iron", "Hagane", "Silver", "Damascus" }, -- the material marks 1..7
    -- The words under INFORMATION: two lines of the game's menu font. A line wider than `width` (game pixels, the font's own
    -- widths) is carried to the next.
    info = { lines = 2, width = 270 },
    sort_label = "STEPS",       -- the sort list's own row (the game's rows are the bag's: criteria, By name) and its description
    sort_help = "Sorts the results by the number of steps to make them.",
  },
  modern = {
    panel = 0x0E1014, alpha = 0.86, edge = 0xC8A860, edge_w = 0.75, focus = 0xC8A860, focus_alpha = 0.28,
    step_line = "%s + %s \u{2192} %s",
    pad = 4, line_h = 10, rows = 6, gap = 4, indent = 8, lower_lines = 4, cue_w = 8,
    cursor_room = 2, hint_gap = 6, prompt_gap = 6, entry_gap = 6, after_w = 44,
    cue = 0xC8A860,
    head = { side = "centre", x = 18, y = 46, w = 284, h = 30 },
    list = { side = "centre", x = 18, y = 80, w = 284, h = 68 },
    lower = { side = "centre", x = 18, y = 152, w = 284, h = 48 },
    page = { side = "centre", x = 18, y = 80, w = 284, h = 120, pad = 6 },
    text = { font = "labels", size = 7, color = 0xF0F0F0 },
    head_style = { font = "labels", size = 7, color = 0xE8D8A8 },
    dim = { font = "labels", size = 7, color = 0x8A8A94 },
    good = { font = "labels", size = 7, color = 0x80E080 },
    bad = { font = "labels", size = 7, color = 0xF07878 },
  },
}
