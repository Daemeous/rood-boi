-- How the crafting screens look and what they say: plain data (main.lua's M.look). Edit and save: the plugin reloads.
-- Classic: the menus' own pieces (the combine title bar and list rows by the game's row emit, its hand, gauges and stat panel, the
-- information box) in the game's 320 x 240 pixels (x from the left, as at 4:3; a piece's `side` is the screen edge it holds in 16:9);
-- only the typography may be upgraded (Options > ui_text). Modern: the modern Items screen's rows and card, in layout units under the
-- hand-off's frame, in the modern menus' own theme (modern.lua).
local planning, nothing = "Looking...", "Nothing to make here"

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
  route_sep = "; ",           -- between the steps of a route written step by step (one whose parentheses would nest)
  step = "%d step",
  steps = "%d steps",
  any_head = "Any weapon",
  confirm_head = "Confirm",
  title_fmt = "COMBINE: %s",    -- classic: the title bar, the screen
  heading_fmt = "%s  %s",       -- classic: the list's heading when it counts (Any weapon)
  missing_fmt = "Needs %s",
  more = "%d more steps",     -- the card's route lines that do not fit
  ellipsis = "..",            -- what a name too long for its place ends in
  count = "%d/%d",            -- the cursor's row of the rows
  others_info = "%d other routes (Right)", -- under INFORMATION, for the row with others
  nothing = nothing,
  no_routes = "No route",
  planning = planning,
  incomplete = "List may be incomplete",
  ready = "%d of %d ready",
  makeable = "(can make, %d)",
  material_pick = "Material: %s",
  any_material = "Any",
  picked = "[%s]",
  minus = "-",
  working = "Crafting...",
  -- the cue while the list fills and more results are still being looked for (the classic title bar's end, the modern strip's
  -- right): a frame every cue_s seconds
  cue_frames = { ".", "..", "..." },
  cue_s = 0.3,
  done = "Done",
  done_stored = "Done: %d sent to storage", -- (what the route had no room for in the bag)
  stopped = "Stopped: %s",
  kind_names = { blade = "Blades", shield = "Shields", armor = "Armor" },
  stops = {
    changed = "The items changed",
    room = "No room in the %s",
    storage_full = "No room for the %s in the bag or the storage",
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
  -- the pad (the game's names: Circle selects, Cross goes back; Triangle closes the menu and never reaches a plugin)
  keys = { ok = "circle", back = "cross", classic = "start", any = "r2", sort = "select", up = "up", down = "down",
    left = "left", right = "right", kind_prev = "l1", kind_next = "r1" },
  -- the screen
  max_steps = 3,              -- the longest route, in combines (the planner's own tunable, set at open)
  stats = { { "dp", "DP" }, { "pp", "PP" }, { "str", "STR" }, { "int", "INT" }, { "agl", "AGL" } },
  slice = 8,                  -- planner units a slice (the planner's own `slice` is for a caller with a bigger budget)
  step_s = 0.002,             -- seconds of planner work a tick at most, on the budget's clock (the plugin thread's CPU time;
                              -- Windows: real time; a plugin handler has 4 ms; the draw is a call of its own)
  room = 2,                   -- a tick stops its planner work while its budget left (rood.clock.budget) is under this times the
                              -- longest piece of it plus the tick's own work after it (main.lua step_job)
  tail_decay = 0.98,          -- that work after the planner's: the longest lately, this much less each tick
  piece_window = 30,          -- a job's longest piece lately (the room it asks for): the longest of its last this many calls
  merge_few = 64,             -- a snapshot of the rows with at most this many new or changed is merged into the list's order at
                              -- once (screens.order_merge); more, and they are all sorted anew, a piece at a time
  counts_left_ms = 0.5,       -- the strip's counts go on past a block of rows a tick only while this much budget is left
  stream_s = 0.12,            -- real seconds of searching between two snapshots of the list (the planner's stream_s)
  stream_growth = 2,          -- each wait between two snapshots is this times the one before (the planner's stream_growth)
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
  -- The modern look: the modern Items screen's rows (an icon in a ring, the name, a sub line, a tag at the right), a section strip
-- and the result's card, in the modern menus' own theme (rood.draw.theme(): colours, text sizes, fonts, the row height and the
-- margin; modern.lua reads them live). Only what the theme has no value for is here. Numbers are layout units (the menus'
-- 1280 or 960 by 720), drawn by the frame's `unit`.
  modern = {
    step_line = "%s + %s \u{2192} %s",
    route_fmt = "%s \u{2192} %s",   -- a route in one line (the opened row's other routes)
    sections = { "blade", "shield", "armor", "any" }, -- L2 / R2 move through them; the last is Any weapon (over the blade targets)
    section_names = { "BLADES", "SHIELDS", "ARMOR", "ANY WEAPON" },
    rows_default = 8,           -- the list's rows before its first draw has measured them
    card_w_wide = 660, card_w_narrow = 450, wide_w = 1100, -- the card's width, and the layout width from which it is the wide one
    frame_ticks = 30,           -- ticks between the footer's asks of the frame's width (narrow or wide)
    crumb_min_w = 1100,         -- a narrower frame (4:3) has the footer's breadcrumb keep only the page's own part (Sort, Details): the rest would be cut
    card_share = 0.7,           -- the card is never more than this share of the room the columns have between them
    details_w_wide = 800, details_w_narrow = 572, details_share = 0.8, -- Details: the wider card (two columns) and its share
    gap = 24,                   -- between the list and the card
    strip_h = 34, strip_gap = 14, bottom = 64, -- the section strip's height, the room under it, the footer's room under the body
    chip_gap = 28, count_gap = 6, underline = 2, rule_w = 1, -- the strip's chips: between them, name to count, the lit one's line; the hairlines
    -- a list row (the fractions are of the theme's row height)
    ring_r = 16, ring_pad = 14, ring_w = 1, glow_extra = 2, glow_w = 3, icon_size = 16, text_gap = 14,
    bar_inset = 8, bar_w = 2, right_pad = 12, tag_gap = 12,
    name_top = 0.12, name_h = 0.42, sub_top = 0.6, sub_h = 0.28,
    label_tracking = 0.22, sub_tracking = 0, label_h = 1.3, -- the label font's letter spacing (em), and a label's box height (its size times this)
    slack = 2, pad_small = 4, label_gap = 2, meter_label_share = 0.4, hint_glyph = 0.9, -- text-box slack, small gaps, a meter label's share of its width, a hint icon's share of its line
    head_h = 26,                -- Confirm: a section head's row
    -- the sort card (Items' own: the rows of the menus' sort list, the focused one's help under a rule)
    sort_keep = { "DP", "PP", "STR", "INT", "AGL", "RISK", "MP", "HP" }, -- words of a criterion's name that stay capitals
    sort_stat_labels = { [0] = "Category" }, -- a criterion the game names oddly, as the classic list labels it
    sort = { row_h = 30, row_pad = 4, head_gap = 12, rule_gap = 12, help_gap = 14, help_lines = 4, help_line_h = 1.4, scroll_w = 2,
      scroll_gap = 8, band_inset = 8, band_right = 12 },
    -- Details: the class, affinity and type bars of the card's right column (the Equipment compare card's bars)
    details = {
      col_gap = 28, row_h = 18, label_w = 74, value_w = 46, track_h = 4, tick_w = 1, tick_h = 8, zero_w = 1, zero_h = 6,
      group_gap = 12, head_gap = 8, range_step = 10,
      groups = {
        { key = "classes", head = "Class", colour = "gold",
          names = { "human", "beast", "undead", "phantom", "dragon", "evil" } },
        { key = "affinities", head = "Affinity", colour = "mp",
          names = { "physical", "air", "fire", "earth", "water", "light", "dark" } },
        { key = "types", head = "Type", colour = "ash", skip = { blade = true },
          names = { "blunt", "edged", "piercing" } },
      },
    },
    -- the card
    card = {
      pad = 20, gap = 8, name_scale = 1.3, name_h = 1.25, name_gap = 6, meta_gap = 14, bar_h = 3, bar_block = 30, bar_gap = 10,
      col_gap = 20, cell_gap = 6, section_gap = 14, line_gap = 4, lines_gap = 10, line_h = 1.5, value_scale = 1.15, value_h = 1.4,
    },
    -- the stats shown as changes, in the cells' order (keys of the comparison; the labels are `stats`')
    card_stats = { "str", "int", "agl" },
    words = {
      storage_tag = "STORAGE",
      storage_need = "%d from the storage",
      others = "%d other routes",
      sort_head = "Sort %s by", sort_steps = "Steps", sort_name = "Name",
      sort_steps_help = "Fewest steps first, then the least taken from the storage.",
      sort_name_help = "A to z by name.",
      crumb_sort = "Sort", crumb_details = "Details",
      others_row = "%d more routes",
      others_row_one = "1 more route",
      original = "Original Combine",
      planning = planning,
      nothing = nothing,
      searching = "Looking",  -- the strip's cue while more are looked for (the cue's dots after it)
      route_head = "ROUTE",
      range = "RANGE", risk = "RISK", damage = "DAMAGE",
      none = "\u{2014}",
      dot = " \u{b7} ",
      equipped = "Equipped",
    },
    kind_one = { blade = "Blade", shield = "Shield", armor = "Armor" },
    -- the footer's prompts a page sends (rood.game.workshop_screen.prompts): {button, text} or {button, button2, text}
    prompts = {
      make = { { "circle", "Select" }, { "square", "Details" }, { "select", "Sort" }, { "l2", "r2", "Section" }, { "cross", "Close" } },
      make_details = { { "circle", "Select" }, { "square", "Less" }, { "l2", "r2", "Section" }, { "cross", "Back" } },
      sort = { { "circle", "Apply" }, { "cross", "Back" } },
      pick = { { "circle", "Routes" }, { "left", "right", "Material" }, { "l2", "r2", "Section" }, { "start", "Original" }, { "cross", "Close" } },
      routes = { { "circle", "Craft ready steps" }, { "square", "Details" }, { "cross", "Back" } },
      routes_details = { { "circle", "Craft ready steps" }, { "square", "Less" }, { "cross", "Back" } },
      confirm = { { "circle", "Craft" }, { "left", "right", "After" }, { "cross", "Back" } },
      run = { { "circle", "Continue" } },
    },
    keys = { ok = "circle", back = "cross", classic = "start", sort = "select", details = "square", section_prev = "l2", section_next = "r2",
      up = "up", down = "down", left = "left", right = "right" },
    glyph_text = { left = "< >", right = "< >", start = "START", select = "SELECT" },
  },
}
