/* Developer control interface: JSON-RPC 2.0 over a Unix socket (or TCP).
 *
 * Enabled only when ROOD_RPC names a socket path; the socket is created with
 * mode 0600. ROOD_RPC=tcp:PORT listens on 127.0.0.1:PORT instead (Windows
 * has no Unix sockets for Python clients); lines that are not JSON objects
 * close such a connection. Any local program can reach a TCP port, so
 * every TCP connection's first request must be auth {token}. Supply it with
 * ROOD_RPC=tcp:PORT:TOKEN, or read the generated token from ROOD_OUT/rpc.token
 * (0600, next to the default Unix socket). ROOD_RPC_TOKEN_FILE overrides it.
 * Only ROOD_RPC_PRINT_TOKEN=1 prints the generated secret to stdout.
 * Each request is one JSON object per line and each response
 * is one line. The socket work (the listener, reading, auth, writing the
 * replies) is rpc_transport.c's, on a thread of its own, and a client that
 * stops reading its replies holds only its own connection. Where each method
 * is answered is the table rpc_methods (below; RPC methods lists it): a
 * `cut` method needs the game's state and is served here, on the game thread
 * at the field boundary (pc_rpc_poll, once per vsync), between fields with no
 * locking; a `host` method needs none and is answered on the RPC thread as
 * soon as it is read, so however long it takes, the game does not wait for
 * it. A host request that arrives while its connection still has requests
 * the game has not served waits its turn and is served at the boundary
 * instead (each connection's replies come in the order it asked).
 * Methods:
 *
 *   auth {token}                 every TCP connection's first request
 *   methods                      every method and where it is answered: {"methods": {name: "cut" | "host"}}
 *   symbols {prefix}             the layout table's symbols whose names start with prefix (name, address, size)
 *   status                       counters (vsync, battle frame, presents: images
 *                                presented, window_presents: of them, those that
 *                                reached a real window; device_lost: Vulkan
 *                                stopped rendering), pause state, display, start state
 *   reload {target}             reload engine (default) or zig at the next vsync
 *   owner {subsystem, owner}     list ownership routes, or set original|owned|shadow
 *   pause {paused}               stop (or resume) the game at vsync boundaries
 *   focus {focused}              a test's stand-in for the compositor: the window has (true) or has lost (false)
 *                                the input focus, through the same events; focused: null gives it back to the
 *                                platform. A window without the focus holds the game (settings key
 *                                pause_unfocused; status focus_hold) unless it is a test window
 *                                (ROOD_WINDOW_NOFOCUS)
 *   step {vsyncs}                run N vsyncs, then pause again (not while a
 *                                plugin's photo mode pause holds the game)
 *   save_picture_view {location,   the camera a save location's picture is taken from
 *                                position, target, room, preview, write, reload}
 *   photo {game2d_slots,         photo mode state (photo.cpp): phase, owners, renders,
 *          full_room, ...}       camera and hidden layers, with visibility controls
 *   wait {timeout_ms}            reply (as status) once the game is paused with
 *                                no step left, or after timeout_ms (default
 *                                1000, at most 60000): a step's end without
 *                                polling status (rood_rpc.Game.wait_paused)
 *   input {buttons, vsyncs}      hold buttons ("circle", "up", ...) for N vsyncs;
 *         {right_stick: [x, y]}  and/or hold the right stick (-1..1, down +y)
 *         {left_stick: [x, y]}   and/or the left stick (analog movement, analog_move.c)
 *         {triggers: [l2, r2]}   and/or the triggers' analog travel (0..1 past
 *                                the press point; the map's zoom, map_pad.h;
 *                                the L2 / R2 bits still come from buttons)
 *   camera_stick {...}           the right-stick camera (camera_stick.c):
 *                                settings (enabled, speed, deadzone, curve,
 *                                invert_x, invert_y, zoom, zoom_speed,
 *                                zoom_min, zoom_max, zoom_pitch, collision,
 *                                r3_reset, idle_reset, keys), menus (the
 *                                camera_stick_menus list, "none", "default"),
 *                                action "reset"; replies the settings and its
 *                                state (with the first-person look:
 *                                first_person, fp_looks, fp_step; the menus:
 *                                menu (the context now), menu_allowed,
 *                                menu_ticks, menu_places)
 *   camera_eye {...}             the eye view (camera_stick.c; a plugin's:
 *                                rood.fps_camera): set any field of
 *                                pc_camera_eye (engaged, up, forward, fov,
 *                                ...); replies them and its state (weight,
 *                                suspended, yaw, pitch, head_bone, eye,
 *                                reach, blocked, cutaway, lens {game, drawn}:
 *                                the projection distance the game set and
 *                                the one drawn, ...)
 *   camera_options {map_invert, map_controls, fp_invert_y}  settings
 *                                qol_map_invert (the map screen's panning),
 *                                qol_map_controls (its right stick and
 *                                triggers: 0 Modern, 1 Original) and
 *                                qol_fp_invert_y (first-person up/down):
 *                                sets them, replies all three
 *   button_roles {confirm_cross, field_cross_attack, symbol_exceptions}  settings
 *                                qol_confirm_cross and qol_field_cross_attack
 *                                (button_roles.c, battle builds): sets them;
 *                                replies them, the game's context now
 *                                (menus, field, targeting, game), whether
 *                                Circle and Cross are exchanged there (swap),
 *                                each role's button and the game's own ○ / ×
 *                                drawn since start (drawn: for text and
 *                                sprite, each as shown and how many were
 *                                swapped); symbol_exceptions false (tests)
 *                                exchanges the ○ / × that name buttons the
 *                                roles never move too
 *   weapon_slots {enabled, name_ticks}  the QoL weapon slots (weapon_slots.c,
 *                                settings keys qol_weapon_slots,
 *                                qol_weapon_slots_name_ticks): sets the
 *                                option and how long a swapped weapon's name
 *                                stays up; replies them, the labels' and the
 *                                hint's places (qol_weapon_slots_label<N>,
 *                                _hint), the name's ticks left (msg), the
 *                                overlay/assign/swap state, the field mode
 *                                and each inventory weapon's slot (gems[3])
 *                                and shield's slot bits (battle builds)
 *   skip_charging {mode, who, name, hold_mine, hold_enemy, kinds, reset}
 *                                battle charging skip
 *                                (charge_skip.c, settings keys
 *                                qol_skip_charging, qol_skip_charging_who,
 *                                qol_skip_charging_name: name, seconds 0..2
 *                                the name window stays up at least;
 *                                qol_skip_charging_hold_mine / _enemy:
 *                                hold_mine / hold_enemy, seconds of the
 *                                hold shown first: 0..1.5 in the menus,
 *                                here up to 10 for the tests);
 *                                mode 0/"off" or 1/"skip"; who 0/"mine"
 *                                (Ashley's actions) or 1/"all"; kinds (a
 *                                developer mask, default 15: 1 spells, 2
 *                                enemies' arts, 4 Break Arts, 8 items). Replies
 *                                them, whether this vsync is in a wind-up
 *                                (charging, its phase = _cameraMode 4..6),
 *                                skipped, hidden (not presented), and the
 *                                counters: wind-ups seen, their vsyncs (per
 *                                phase too), skipped, hidden, presented, wall
 *                                ms, the last one's actor and action, the
 *                                view at the last release (lookAt xyz,
 *                                position xyz, distance, yaw, the caster's
 *                                facing); reset: true zeroes them after the
 *                                reply. Tests: pin (a seed; -1 off) seeds the
 *                                random numbers whenever an action ends;
 *                                pump false loads the effect's files a step
 *                                a frame, as the game does (default true)
 *   prims                        the effect primitives (patches, polys, Lua) the newest frame drew, by kind
 *   effect_sites {on, reset}     which effect polygon call sites have run (typed draw items placed by the
 *                                EFFECT plugins), as return addresses, and the most items a frame held
 *   fast_travel {set, press, audit}  fast travel (fast_travel.c): set {enabled,
 *                                cost (0..3 or free / flat / scaled / game),
 *                                flat, scale, prompt} (settings qol_fast_travel*);
 *                                press: the Travel button once, as its key or
 *                                pad button; audit: each destination's Circle
 *                                object read from the disc; replies settings,
 *                                whose unlock (off / port / game), unlock, the
 *                                state, blocked and why (the Travel button's
 *                                reason, "" when it opens the list), each
 *                                point's state / raw / cost / current /
 *                                refused, counters, the last trip (battle builds)
 *   ui_menu {modern}             modern menus (pc/src/ui): sets ui_menus,
 *                                returns the shell (visible, menus, tab,
 *                                tabs, rows, row; loot while the Loot screen
 *                                shows; backdrop_kept: the presenter holds a
 *                                picture of the world for the Ashley tab;
 *                                backdrop_built: [keeps, need] at the
 *                                Ashley model's last build;
 *                                battle builds); {text, key}: typed
 *                                into the Workshop's name field as the
 *                                keyboard types (key: backspace, delete,
 *                                left, right, home, end, enter, escape)
 *   loot {hex, chest}            tests: open the loot menu as the game does
 *                                (whole 0x220-byte vs_battle_loot lists, as
 *                                after a battle; chest: the first as a
 *                                chest's); only while no menu is open
 *   system {window_mode, master_volume, brightness, bind, key, pad, virtual_pad, down,
 *           mouse: [x, y], button}   (mouse: window pixels, button 1-3 with
 *                                down, or 0: a wheel step of `wheel`)
 *                                The reply's "cursor" is the mouse cursor's state
 *                                (cursor_autohide.h): {autohide "off" | "controller",
 *                                last_device "none" | "pad" | "mouse" | "keyboard", hidden:
 *                                SDL's own cursor state, not only the wanted one}.
 *                                System settings (pc/src/ui/ui_settings.h hooks):
 *                                set window_mode (windowed | borderless |
 *                                fullscreen), master_volume, brightness; bind
 *                                "circle" starts the Bindings page's capture for
 *                                that button; key "m" / pad "east" with down
 *                                pushes that SDL event (real input path);
 *                                virtual_pad "back" with down sets that element
 *                                on an SDL virtual gamepad the game polls (tests);
 *                                returns the values, the window's state, the
 *                                audio gain (frames recorded with ROOD_AUDIO=wav)
 *                                and the capture state
 *   spu {stop_stream?}           keyed and sounding voices, reverb, XA and the effect stream.
 *                                stop_stream runs the driver's E2 command for tests.
 *   release                      drop all injected buttons
 *   screenshot {path}            write the displayed frame as a PPM
 *   present_dump {path}          the next presented window image (as seen) as a PPM
 *   present_dump_scene           that image's scene: the recording its picture under the UI
 *                                was drawn again from (redrawn, 0: none), the newest one and
 *                                the one on screen (shown: the one that drew the buffer shown)
 *   vertex_trace {path, count}   a few vertices' view/screen positions, floored and
 *                                not, of the next `count` presented images (text)
 *   anim_trace {path, count, effects}  the object instances (bone palettes, game frame,
 *                                blend) of the next `count` presented images to a
 *                                binary file (pc/tools/anim_trace.py; `effects`: the
 *                                effects' world-space lists too); no count:
 *                                the images still to trace
 *   end_screen_font {reload, save, on, <field>: value}  the end screen's font look
 *                                (pc/assets/ui/end_screen_font.json, ui_traced.h):
 *                                sets the fields given (clamped to their range),
 *                                reload reads the file again (its font: at the
 *                                next start if another is in use), save writes it;
 *                                returns on, the font (font_in_use: false until a
 *                                restart), every field and its range
 *   ui_bubbles {path}            vector talk bubbles (ui_bubbles.h): counters,
 *                                line segments drawn, recent bubbles (shape,
 *                                bounds drawn and the game's, outline);
 *                                path N: bubble N's outline points
 *   texmem {x, y, w, h, store}   the renderer's texture memory (VRAM words) in a
 *                                rectangle as hex (little-endian 16-bit; at most 16384 words);
 *                                store: read as the game's StoreImage (the drawn frame's pixels)
 *   gpu_dump {path, replay, composed}      write the scaled hardware VRAM target as a PPM
 *                                (replay: the last interpolated frame's)
 *   draw_state {reset}           the walk's running draw state, the commands the GPU
 *                                decoder took for draw items by class, and the
 *                                primitives drawn in the inherited mode by where
 *   item_draw {items, texture_x, texture_y, texture_w, texture_h, texture,
 *              area_x, area_y, area_w, area_h, offset_x, offset_y, frame,
 *              fill, then_frame, then_area_w, then_area_h, then_items, then_reset}
 *                                tests: load 16-bit texels (hex, little-endian)
 *                                into VRAM, set the drawing area and offset
 *                                (frame: in that frame's units, the frame named),
 *                                then draw items (draw_items.h's fields: kind,
 *                                xy, size, uv, rgb, mode, semi, raw, after, set;
 *                                15-bit texels: no palette; button_cell circle or
 *                                cross: a textured quad or sprite showing that
 *                                picture of the field UI sheet, button_roles.c)
 *                                through the item walk as a draw at once;
 *                                then_*: more items right after, in then_frame's
 *                                area (0, 0, w, h); the game's next frame resets
 *                                the area
 *   scene                        captured room: triangle count, bounds, camera
 *                                (the camera the presented picture was drawn with);
 *                                moving: the room's moving groups (at most 32):
 *                                group, the centre of its captured triangles where
 *                                captured and where the group is now
 *   gi_dump {path, count, light} Vulkan: the last GI update's world position,
 *                                normal and shadow visibility per GI pixel
 *                                (vk_rt.inc pc_vk_gi_dump; header: eye,
 *                                replay, camera); count: the next N updates
 *                                to path-000.bin, path-001.bin, ...;
 *                                light: the indirect light instead (raw,
 *                                displayed, NRD history; pc_vk_gi_dump_light)
 *                                motion: the surface motion instead (position
 *                                and previous position; pc_vk_gi_dump_motion)
 *   probe_gi {dump}              probe GI (gi_method probes, probe_gi.inc):
 *                                grid, probe count, active probes, backend
 *                                (1 Vulkan ray queries, 2 Vulkan compute BVH,
 *                                3 OpenGL compute BVH), updates, resets;
 *                                dump: the field to a file (pc_probe_dump)
 *   scene_dump {path}            captured room as OBJ with vertex colours; each face's comment: tpage, clut, group, flags,
 *                                its three vertices' texels (uv u0 v0 u1 v1 u2 v2), code, quad
 *   lights {action, baked}       room light list; action "suggest" (fit from
 *                                vertex colours), "save", "reload" (read the
 *                                room's files from disk now, dropping unsaved
 *                                edits; "loads" counts layer loads) or "add"
 *                                (a point light at position [x, y, z], selected);
 *                                select: a light's index; baked lighting scale
 *   room_settings {key: value}   the room's lighting and atmosphere settings
 *                                (haze_density, baked_shadow_level, ...): a value
 *                                overrides it for the room, "default" resets it;
 *                                reply: each one's value, default, room override
 *   actors {action, ...}         light actors (prefab instances) in the room:
 *                                list (default); add {prefab, position | x, y
 *                                | u, v, modes, rotation, params, glow, seed}
 *                                (without a position: placed by snapping at
 *                                the window pixel, as a drop would); set
 *                                {index, position, rotation, enabled, params
 *                                {key: value | null}, reset [keys] | true,
 *                                glow, prefab}; remove / select {index};
 *                                sample {index, time} (its lights at time t);
 *                                suggest {accept} (actors for the room's
 *                                glows); attach {glow, prefab}; save;
 *                                save_prefab {index, name}; apply_prefab
 *                                {index}; from_lights {name, lights};
 *                                time: fixes the animation clock (null: live);
 *                                animate; glows: true lists the emitters
 *   glows {action, id, ...}      the room's glows (glows.c): list (default),
 *                                select / solo / reset {id}, set {id, enabled,
 *                                intensity, tint, size, reach}; smoothing
 *                                (seconds); fragments: this update's glowing
 *                                triangles; replies selected, energy, glows
 *   prefabs {reload}             the prefab library (built-in and user)
 *   editor_place {item | prefab | light, phase, x, y | u, v}  a drag from
 *                                Place Actors: phase begin, move, drop,
 *                                cancel, double_click (at the view's centre)
 *                                or state
 *   graphics {scale, filter, aspect, ...}  get/set internal resolution
 *                                (1-8), presentation filter (0 nearest,
 *                                1 bilinear, 2 supersample), aspect (0 native,
 *                                1 stretch, 2 integer) and the flags
 *                                widescreen, perspective, show_depth,
 *                                subpixel, interpolate (tests only: false, no image between game frames, the reference; never saved), pin_tick (every image the game frame's own picture, drawn as at its
 *                                tick: a test's reference; the reply's arrivals: the vsyncs the two newest game frames
 *                                arrived at), present_rate (images per vsync, 0-8, 0 the display's refresh:
 *                                in-betweens at fractions of a vsync), aa (FXAA),
 *                                texture_filter, ui_upscale ("nearest" | "mmpx"),
 *                                ui_subpixel, ui_text ("original" | "font"),
 *                                ui_lines ("joined" | "legacy"),
 *                                ui_outline_boost (0-3), ui_bubbles
 *                                ("original" | "vector"), ui_bubble_outline,
 *                                post, drop_shadows; path-
 *                                traced GI: gi, gi_debug, gi_denoise
 *                                (on/off), gi_denoiser ("nrd": NVIDIA NRD
 *                                RELAX for the indirect light, Vulkan built
 *                                with NRD, else the filter; "filter": our
 *                                temporal + a-trous; "raw"), nrd_glow (the
 *                                glows' light through NRD too), nrd_frames,
 *                                nrd_tune ("key=value,..." RELAX settings,
 *                                vk_nrd.cpp; experiments),
 *                                gi_bounces, gi_rays, gi_strength,
 *                                gi_resolution, gi_baked_bounce,
 *                                gi_budget (ms of path tracer GPU time per
 *                                present before it runs every n-th present
 *                                and the rest reuse its result; 0 every
 *                                present, -1 auto; ptgi.c cadence);
 *                                rt_shadows (ray-traced, else cube maps),
 *                                baked_shadows, shadow_samples,
 *                                emitter_light, contact_radius, fog_density;
 *                                probe GI (gi_method probes; probe_spacing
 *                                and probe_rays are lighting keys):
 *                                probe_hysteresis, probe_budget, probe_show
 *                                (editor: 1 active, 2 all probes);
 *                                native_room (0 legacy room packets, 1 native
 *                                room meshes, 2 native without the reference
 *                                packets), native_occlusion, room_order, room_texture_lod
 *                                (coplanar room surfaces in PS1 order;
 *                                room_slack, room_slack_units: how far
 *                                behind the nearest surface still counts as
 *                                on it, relative and GTE units), native_actors
 *                                (0 legacy character/weapon/prop packets, 1
 *                                native meshes with bone palettes, 2 also
 *                                without the reference packets' CPU
 *                                rasterization; drop shadows and particles
 *                                follow it),
 *                                actor_order (native characters paint
 *                                themselves in PS1 order, else depth-test),
 *                                actor_window_units (0-1024: how far
 *                                behind a room surface, GTE units, a
 *                                character the PS1 painted after it still
 *                                shows; 0 depth alone),
 *                                menu_studio (the menu's model view lit by
 *                                its own studio light, 1 default; 0 the
 *                                game's colours and the room's light),
 *                                menu_light (its rig, ui/menu_light.h: an
 *                                object of fields to set, "reset", "save"
 *                                into the theme file, or true to read; the
 *                                reply's menu_light then has every field),
 *                                native_blend (0 semi-transparent room and
 *                                object polygons from packets, 1 native at
 *                                translucent markers), native_objects (0
 *                                other room blocks from packets, 1 native),
 *                                native_shadows (0 drop shadows from packets,
 *                                1 native), native_effects (0 particles from
 *                                packets, 1 native sprites), reconstruct
 *                                (1 keep the GTE projection log and the 3D
 *                                reconstruction of packets; 0 retire it
 *                                while every native switch is on);
 *                                gameplay_walls_angle (degrees, 0..45: wall
 *                                pieces in the way cut only while the camera
 *                                looks this near head-on; 45 the game's arcs),
 *                                gameplay_walls ("classic" / "cut" / "fade" /
 *                                "hole" / "circle": how walls in the way go;
 *                                the retired gameplay_walls_see_through true is
 *                                "fade"), gameplay_walls_see_radius, _softness,
 *                                _opacity, _style ("soft" / "dither"),
 *                                _dither_scale, _dither_noise, _enemies;
 *                                gameplay_walls_radius, gameplay_walls_near,
 *                                gameplay_walls_play_radius (world units: in
 *                                the way around Ashley, near the eye, the play
 *                                floor around him), gameplay_walls_play_share
 *                                (0..1: of that floor a piece may hide), gameplay_walls_fade_out,
 *                                gameplay_walls_fade_in, gameplay_walls_clear
 *                                (wall pieces' timing, game frames),
 *                                gameplay_walls_mount_distance, _size, _gap
 *                                (world units: what hangs on a wall goes with it),
 *                                gameplay_walls_outside_shade (0..255: a
 *                                cut wall's polygons this dark or darker are
 *                                its outside, never drawn),
 *                                gameplay_walls_reference (0 / 1, never saved:
 *                                the game's mask and the angle without
 *                                pieces, for tests);
 *                                every occlusion settings key (occlusion
 *                                "off" / "silhouette", occlusion_style
 *                                "dither" / "soft",
 *                                occlusion_dither_scale, _density,
 *                                _animate, occlusion_silhouette_brightness,
 *                                ...; as RPC occlusion, which also has
 *                                the subjects);
 *                                every see_player settings key (see_player
 *                                "off" / "auto"; "on" is gameplay_walls
 *                                "hole"), see_player_style
 *                                "soft" / "dither", see_player_radius,
 *                                ...; as RPC see_player, which also has
 *                                the hole's state);
 *                                editor_hide_masks, editor_game_cutaway,
 *                                editor_cutaway, editor_cutaway_radius (the
 *                                free camera's view into rooms); the editor
 *                                viewport's overlays and snapping (the
 *                                settings keys of editor_overlays.h):
 *                                editor_wireframe, editor_points,
 *                                editor_character_wireframe, editor_snap_show,
 *                                editor_occluded_opacity, editor_snap_grid,
 *                                editor_snap_move, editor_snap_point,
 *                                editor_snap_edge, editor_snap_midpoint,
 *                                editor_snap_surface, editor_snap_radius,
 *                                editor_snap_highlight, editor_snap_offset
 *   uv_effects {effect, speed, freeze}  the current room's texture effects
 *                                that move UVs (animated materials:
 *                                type, slot, polygon, stepped, running,
 *                                game/drawn offsets, motion, window); with
 *                                effect (1-based) sets its speed/freeze
 *                                override for the room
 *   flames {action, index, wick} the current room's flames (room_flames.h): each camera-facing
 *                                group's position, wick (found, a correction, or none), its
 *                                picture's bright centre and where it was drawn (world and the
 *                                render camera's view); action "set" {index, wick: [x, y, z]},
 *                                "keep" {index} (the game's place), "clear" {index} (the
 *                                search's again), "save" (the corrections file); "search"
 *                                {at: [x, y, z]}: the wick search at that position ({wick}
 *                                or {wick: null})
 *   room_effect {start}          starts the current room's effect `start` as
 *                                the game does (vs_field_startRoomEffect: a
 *                                texture effect below 64, a section D script
 *                                from 64); returns ok (0: no such effect)
 *   room_groups {hide, show, show_all}  the current room's groups (flags,
 *                                polygons, black shell, hidden, cutaway,
 *                                drawn in the latest frame) and the facing
 *                                mask that frame tested; hide/show take a
 *                                list of group indices (free camera view only);
 *                                room: "ready", or "loading" (no groups while
 *                                a room loads)
 *   render_thread               the mode and the renderer hooks the game thread called directly while the thread was on
 *   hw_calls                    each game-side request into the renderer once (hw_calls.h): native_texture, display, casters, lists
 *   editor_view {focus}         the free camera's cutaway focus: [x, y, z]
 *                                fixes it, null returns to the automatic one;
 *                                replies whether surfaces hide it (hidden) and
 *                                how far the ghosting cut has faded in (amount)
 *   editor_undo {action, steps, name, done}  the editor's undo history
 *                                (editor_undo.h): undo / redo (steps), list,
 *                                begin / end (one transaction across
 *                                requests, as a drag), jump (to `done`)
 *   editor_input {keys, text, ctrl, shift, focus}  keys pressed and released
 *                                through the window's event queue (as typed),
 *                                text typed, keyboard focus ("search": the
 *                                Outliner's search field, "none")
 *   editor_ui {visible, help, tab, details}  open or close the editor (as
 *                                Esc/F1) and its Keyboard shortcuts window; tab
 *                                "outliner" or "library" ("place" too) beside it;
 *                                details: a Details tab by name (details,
 *                                lighting, inspector, atmosphere, post, graphics,
 *                                emissive, material, diagnostics); replies the states and
 *                                the Details tab shown
 *   editor_shell {action "state" | "reset" | "palette" | "window", open, query, name}  the editor
 *                                shell (editor_shell.cpp): the dock layout's state (nodes,
 *                                the Game panel's rectangle, the inset, the view, the
 *                                palette), Reset layout, the command palette (open, its
 *                                query), one window's docking by name
 *   editor_command {action "list" | "query" | "run", query, id}  the command registry
 *                                (editor_commands.cpp): every command (query: ranked as
 *                                the palette ranks them), run one
 *   editor_select {action, ids, source, x, y | u, v, shift, ctrl, ...}  the
 *                                editor's selection (editor_scene.cpp): list,
 *                                set / add / toggle / remove {ids}, clear;
 *                                replies the selection, its primary, the
 *                                Outliner's row, the hidden set and every
 *                                object with its window pixel
 *   editor_schema {action, id, values, fields}  the editor's property schema
 *                                (editor_schema.cpp): kinds, lint, get {id},
 *                                set {id, values} (a field with Use global,
 *                                as a fog volume's disturb weights: "global",
 *                                null or a negative number follows it; get
 *                                replies the weight in effect), reset {id,
 *                                fields}; ui
 *                                (Details' state: its object, fields, their
 *                                window rectangles, the value ladder)
 *   lua {action, ...}            the extension system (pc/src/lua/lua_rpc.cpp,
 *                                pc/docs/Extensions.md): eval {code, plugin},
 *                                console {input}, plugins, reload {plugin},
 *                                rescan, enable {plugin, enabled}, grant
 *                                {plugin, capability, revoke, elevated} (dev
 *                                mode), budget {...}, test {plugin, filter},
 *                                test_status {run}, log {since}, audit, emit
 *                                {event, payload}, registry {kind}
 *   game_state {parts}           the player state as the rood.game queries give
 *                                it (lua_api_player.cpp, player_bridge.c;
 *                                pc/docs/Extensions.md "Player state"):
 *                                inventory, weapons, shields, armour,
 *                                accessories, equipment, workshop, labels,
 *                                craftable (default: all but craftable)
 *   combine_preview {kind, a, b} the game's combine of two records on copies
 *                                (or {a: {kind, record}, b: {...}}): result,
 *                                allowed, why, raw (the record it would store)
 *   hud {action, ...}            HUD elements plugins claim (pc/src/hud/hud.h,
 *                                lua_api_hud.cpp): list, show {kind, timing,
 *                                variant, age, hold}, clear {kind}, stats
 *                                {reset}, set {classic_override}
 *   editor_library {action, ...}  the editor's library (editor_library.cpp):
 *                                list | filter | favourite | view | thumbs |
 *                                save (Save as prefab) | edit_prefab |
 *                                rename | delete | file (an entry's menu)
 *   editor_overlay {points, edges, update}  the viewport overlays' state
 *                                (room points and edges shown, the occlusion
 *                                test, the last frame's cost) and up to N
 *                                shown points / edges (point_samples,
 *                                edge_samples) with their window pixels;
 *                                brings the occlusion up to date unless
 *                                update is false
 *   editor_snap {x, y | u, v, modes, apply, highlight, clear}  the snap
 *                                target at a window pixel (or u, v of the
 *                                view) as a light drag would find it: modes
 *                                a list of "point", "edge", "midpoint",
 *                                "surface" (default: the editor's toggles);
 *                                the snapped point, its type and the points
 *                                lit around it with their weights; apply
 *                                moves the selected light there, highlight
 *                                keeps it drawn (clear stops)
 *   render_stats                native vs legacy submissions in the last frame;
 *                                narrowed_triangles: widescreen 2D drawn as
 *                                projected (uncompressed)
 *                                restore_held: after a restore (a save state,
 *                                a rewind) the presenters still keep the image
 *                                of before it (gpu_hw.c pc_hw_restore_held);
 *                                restore_partial: the frames finished since the
 *                                last restore that were begun before it;
 *                                restore_frames: the frames finished since it
 *                                stale_outside: stale cells meeting no frame
 *                                in use (0: texture space is never stale)
 *                                tex_unresolved: what drew without its texture
 *                                resources current, by reader (gpu_hw.c UNRESOLVED_*; A5)
 *                                list_bytes: what the draw lists' arrays hold (list_bytes_unneeded: in arrays their list's kind does not
 *                                use; list_bytes_pooled: in the kinds' pools; list_array_events: their allocations, reallocations and frees since start)
 *                                (render.c, by list kind); lists_begun: the lists
 *                                begun since start (a host count, not an id)
 *                                recording_bytes: what the frame recordings' arrays hold (gpu_hw.c, fitted
 *                                to the frames' need); recording_array_events: their allocations,
 *                                reallocations and frees since start; recording_overflows: frames
 *                                closed that lost draws (only when memory ran out); derived_openings:
 *                                frames drawn again from the opening of the frame before (theirs lost)
 *   state                        Vagrant Story snapshot (zone, room, player, music)
 *   state_flag {id, value}       read (and with value, set) a story/state flag,
 *                                e.g. to get past the prologue in tests
 *   input_record                 recording/replay state (input_record.c):
 *                                mode, file, end vblank, current vblank
 *   snapshot {action, path}      save states (snapshot.c): save {path} at this
 *                                vsync; autosave: to the auto-snapshot
 *                                (ROOD_AUTOSNAP, default pc/build/resume/last.snap);
 *                                hash: hashes of the saved state and this build's
 *                                keys; available; kind: how a state taken
 *                                now resumes (stack, field or effects) and why
 *   restart {paused}             autosave, then run the executable again (a
 *                                rebuilt one) resuming it at this vsync
 *                                (pc/tools/dev_loop.sh), running unless paused;
 *                                replies {saved, vsync}
 *   restart {snapshot, paused}   run the executable again resuming that save
 *                                state (rood.dev.bench's gallery) instead;
 *                                refused when this build cannot resume it;
 *                                replies {restarting} first
 *   quit                         exit the game (with ROOD_AUTOSNAP set, after
 *                                an autosave at the next vsync, as a window
 *                                close does)
 *
 * pc/tools/rood_rpc.py is the client (CLI, Python API and a stdin/stdout
 * JSON-RPC bridge); it resolves symbol names to addresses with nm. */
#define _GNU_SOURCE
#include "frames.h"
#include "image_table.h" /* pc_image_name, pc_image_table_json */
#include "draw_items.h" /* pc_frame_view_last: it was called undeclared, returning int */
#include "psx_types.h"
#include "dev_layout.h"
#include "snapshot.h" /* PC_SNAPSHOT_NOT_NOW */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "hw_meter.h"
#ifdef _WIN32
#include <windows.h>
#define PLATFORM "windows" /* (RPC status) */
#else
#define PLATFORM "linux"
#endif
#include "pc_paths.h"
#include "rpc_json.h"
#include "rpc_transport.h"
#include "game_clock.h" /* the held game's wait */
#include "state_diff.h"
#include <limits.h>
#include "room_effects.h"
#include "scene_capture.h" /* scene: the moving groups */
#include "render.h"
#include "renderer_rq.h"
#include "room_editor.h"
#include "ui/container_store.h" /* the resident container, for the resident method */
#include "editor_overlays.h"
#include "probe_gi.h"
#include "ui_upscale.h"
#include "ui_text.h"
#define ROOD_UI_TRACED_GAME_ONLY /* (the look: ui_traced.h's first part) */
#include "ui_traced.h"
#include "classic/classic_records.h" /* RPC items, classic */
#include "ui_bubbles.h"
#include "button_prompts.h"
#include "boot_controller.h" /* pc_pad_button_index */
#include "input_latency.h" /* RPC input_latency */
#include <SDL3/SDL_init.h> /* SDL_WasInit (input_latency) */
#include "camera_stick.h"
#include <stddef.h>
#include "fast_travel.h"
#include "save_safe.h"
#include "ui/ui_settings.h" /* system: the Bindings page */
/* The editor (editor_overlays.cpp, lights.cpp). */
extern int pc_overlay_wire __attribute__((weak)), pc_overlay_points __attribute__((weak)),
    pc_overlay_actor_wire __attribute__((weak)), pc_overlay_snap_show __attribute__((weak)),
    pc_snap_point __attribute__((weak)), pc_snap_edge __attribute__((weak)), pc_snap_midpoint __attribute__((weak)),
    pc_snap_surface __attribute__((weak)), pc_lights_snap __attribute__((weak)), pc_lights_gizmo_space __attribute__((weak));
extern float pc_overlay_occluded __attribute__((weak)), pc_snap_radius __attribute__((weak)),
    pc_snap_highlight __attribute__((weak)), pc_snap_offset __attribute__((weak)), pc_lights_snap_move __attribute__((weak));
extern unsigned pc_snap_modes(int) __attribute__((weak));
extern void pc_overlay_update(const pc_overlay_view*) __attribute__((weak));
extern void pc_overlay_get_stats(pc_overlay_stats*) __attribute__((weak));
extern void pc_overlay_hold_snap(const pc_snap_result*) __attribute__((weak));
extern int pc_overlay_neighbours(const float*, float, float (*)[4], int) __attribute__((weak));
extern int pc_overlay_sample_points(const pc_overlay_view*, float (*)[3], float (*)[2], int*, int) __attribute__((weak));
extern int pc_overlay_sample_edges(const pc_overlay_view*, float (*)[6], float (*)[4], int*, int) __attribute__((weak));

/* fast_travel.c (battle builds) */
extern void pc_fast_travel_report(pc_ft_report* r, int audit) __attribute__((weak));
extern void pc_fast_travel_press(void) __attribute__((weak));
extern unsigned pc_battle_frame_count(void);
extern unsigned pc_vsync_count(void);
extern int pc_capture_display(const char* path, int* width, int* height);
extern void pc_window_tick(void);
extern void pc_window_redraw(void);
#include "hw_calls.h"
extern int pc_hw_dump(const char*, pc_hw_dump_target, int[4]) __attribute__((weak));
extern int pc_hw_set_scale(int scale) __attribute__((weak));
extern int pc_hw_active __attribute__((weak)), pc_hw_scale __attribute__((weak));
extern int pc_gl_filter __attribute__((weak)), pc_gl_aspect __attribute__((weak));
extern int pc_gim_text __attribute__((weak)); /* gim_text.cpp */
extern float pc_gim_text_size __attribute__((weak)), pc_gim_text_gradient __attribute__((weak)), pc_gim_text_caps __attribute__((weak)), pc_gim_text_glow __attribute__((weak));
extern char pc_gim_text_fill[1024] __attribute__((weak));
extern int pc_gim_text_fill_force __attribute__((weak));
extern int pc_gl_aa __attribute__((weak));
/* Anti-aliasing (antialias.h). */
extern int pc_aa_parse(const char*) __attribute__((weak));
extern const char* pc_aa_string(void) __attribute__((weak));
extern int pc_aa_downsample __attribute__((weak)), pc_aa_geometry_edges __attribute__((weak));
extern const char* const pc_aa_downsample_names[3] __attribute__((weak));
extern int pc_aa_msaa_active(void) __attribute__((weak)); /* gpu_hw.c: samples the 3D is drawn with now */
extern int pc_aa_msaa_max(void) __attribute__((weak)); /* gpu_hw.c: the most samples this backend runs */
extern int pc_gl_finish __attribute__((weak));
extern int pc_baked_estimate __attribute__((weak));
extern int pc_gl_view_mode __attribute__((weak));
extern int pc_glow_shadows __attribute__((weak));
extern int pc_hw_texture_filter __attribute__((weak));
extern int pc_gi_enabled __attribute__((weak)), pc_gi_debug __attribute__((weak)), pc_gi_bounces __attribute__((weak));
extern int pc_gi_rays __attribute__((weak)), pc_gi_denoise __attribute__((weak));
extern int pc_gi_denoiser_active(void) __attribute__((weak));
extern int pc_nrd_glow __attribute__((weak)), pc_nrd_max_frames __attribute__((weak));
extern int vk_nrd_built(void) __attribute__((weak));
extern int vk_nrd_available(void) __attribute__((weak));
extern int pc_gi_trace_debug __attribute__((weak)), pc_rt_shadows __attribute__((weak));
extern float pc_gi_strength __attribute__((weak)), pc_gi_resolution __attribute__((weak));
extern float pc_gi_baked_bounce __attribute__((weak));
extern int pc_baked_shadows __attribute__((weak)), pc_shadow_samples __attribute__((weak));
extern float pc_emitter_light __attribute__((weak)), pc_contact_radius __attribute__((weak));
extern float pc_fog_density __attribute__((weak));
extern int pc_haze_debug __attribute__((weak)), pc_haze_cell __attribute__((weak)); /* atmosphere.cpp */
/* Probe GI (probe_gi.inc). */
extern int pc_probe_rays __attribute__((weak)), pc_probe_budget __attribute__((weak));
extern int pc_probe_show __attribute__((weak));
extern float pc_probe_spacing __attribute__((weak)), pc_probe_hysteresis __attribute__((weak));
extern void pc_probe_get_stats(pc_probe_stats* out) __attribute__((weak));
extern int pc_probe_dump(const char* path) __attribute__((weak));
#include "view.h"
#include "dev_state.h" /* actor_body */
extern int pc_widescreen_scene __attribute__((weak)); /* gpu_hw.c: 2D of the 3D view fills 16:9 */
/* Lighting quality presets (lighting_quality.cpp; absent in unit probes). */
extern int pc_lighting_set(const char*, const char*) __attribute__((weak));
extern int pc_lighting_key_count(void) __attribute__((weak));
extern const char* pc_lighting_key_name(int) __attribute__((weak));
extern int pc_lighting_json(char*, int) __attribute__((weak));
extern void pc_lighting_sync(void) __attribute__((weak));
extern int pc_lighting_autodetect(int, int) __attribute__((weak));
extern const char* pc_lighting_preset_name(int) __attribute__((weak));
extern int pc_perf_json(char*, int, int) __attribute__((weak));
extern int pc_hw_perspective __attribute__((weak)), pc_gl_show_depth __attribute__((weak));
extern void pc_post_set_flags(int) __attribute__((weak)); /* post_profile.cpp */
extern int pc_post_rpc(const char*, char*, int) __attribute__((weak));
extern float pc_normal_smoothing __attribute__((weak));
extern int pc_hw_subpixel __attribute__((weak));
extern int pc_hw_interpolate __attribute__((weak));
extern int pc_hw_pin_tick __attribute__((weak)); /* gpu_hw.c: every image the game frame's own picture (a test's reference) */
extern int pc_drop_shadow_mode __attribute__((weak));
extern int pc_editor_hide_masks __attribute__((weak)), pc_editor_game_cutaway __attribute__((weak));
extern int pc_editor_cutaway __attribute__((weak));
/* editor_shell.cpp: the default layout's proportions and the palette's size (C names of rood_shell::'s) */
extern float pc_editor_shell_left __attribute__((weak)), pc_editor_shell_right __attribute__((weak)),
    pc_editor_shell_bottom __attribute__((weak)), pc_editor_palette_width __attribute__((weak));
extern float pc_editor_palette_rows __attribute__((weak));
extern float pc_editor_cutaway_radius __attribute__((weak));
extern float pc_editor_cutaway_opacity __attribute__((weak));
extern int pc_editor_cutaway_auto __attribute__((weak));
extern int pc_editor_cutaway_state(int*, float*) __attribute__((weak));
extern int pc_gameplay_walls_reference __attribute__((weak)), pc_gameplay_walls_outside_shade __attribute__((weak));
extern float pc_gameplay_walls_radius __attribute__((weak)), pc_gameplay_walls_angle __attribute__((weak)),
    pc_gameplay_walls_near __attribute__((weak)), pc_gameplay_walls_play_radius __attribute__((weak)),
    pc_gameplay_walls_play_share __attribute__((weak)), pc_gameplay_walls_mount_distance __attribute__((weak)),
    pc_gameplay_walls_mount_size __attribute__((weak)), pc_gameplay_walls_mount_gap __attribute__((weak));
extern int pc_gameplay_walls_play_cells(void) __attribute__((weak));
extern int pc_gameplay_walls_back(void) __attribute__((weak));
extern int pc_gameplay_walls __attribute__((weak)), pc_gameplay_walls_see_style __attribute__((weak)),
    pc_gameplay_walls_see_dither_noise __attribute__((weak)), pc_gameplay_walls_see_enemies __attribute__((weak));
extern float pc_gameplay_walls_see_radius __attribute__((weak)), pc_gameplay_walls_see_softness __attribute__((weak)),
    pc_gameplay_walls_see_opacity __attribute__((weak)), pc_gameplay_walls_see_dither_scale __attribute__((weak)),
    pc_gameplay_walls_see_whole __attribute__((weak));
extern int pc_gameplay_walls_yaw(unsigned) __attribute__((weak));
#include "gameplay_walls.h" /* PC_WALLS_* (gameplay_walls) */
extern int pc_gameplay_walls_mode(const char* word) __attribute__((weak));
extern const char* const pc_gameplay_walls_names[PC_WALLS_MODES] __attribute__((weak));
extern int pc_gameplay_walls_fade_out __attribute__((weak)), pc_gameplay_walls_fade_in __attribute__((weak)),
    pc_gameplay_walls_clear __attribute__((weak));
extern int pc_gameplay_walls_info(unsigned, int*, float*, int*, int*, int*) __attribute__((weak));
/* see_player.h (RPC see_player, graphics). */
extern int pc_see_player_setting(const char* key, const char* value) __attribute__((weak));
extern const char* pc_see_player_key(int index) __attribute__((weak));
extern int pc_see_player_json(char* out, int size) __attribute__((weak));
extern int pc_see_player_json_fields(char* out, int size) __attribute__((weak));
/* actor_rim.h (RPC actor_rim). */
extern int pc_actor_rim_setting(const char* key, const char* value) __attribute__((weak));
extern const char* pc_actor_rim_key(int index) __attribute__((weak));
extern int pc_actor_rim_json(char* out, int size) __attribute__((weak));
/* occlusion.h (RPC occlusion). */
extern int pc_occlusion_setting(const char* key, const char* value) __attribute__((weak));
extern const char* pc_occlusion_key(int index) __attribute__((weak));
extern int pc_occlusion_json(char* out, int size) __attribute__((weak));
extern int pc_occlusion_json_fields(char* out, int size) __attribute__((weak));
extern int pc_scene_triangles(void) __attribute__((weak));
extern int pc_lights_describe(char*, int) __attribute__((weak));
extern void pc_lights_suggest(void) __attribute__((weak));
extern void pc_lights_save(void) __attribute__((weak));
extern float pc_lights_baked __attribute__((weak));
extern int pc_scene_serial(void) __attribute__((weak));
extern int pc_scene_dump(const char*) __attribute__((weak));
extern void pc_scene_bounds(float*, float*) __attribute__((weak));
extern int pc_scene_motions(uint16_t*, float (*)[12], int, unsigned*) __attribute__((weak));
extern const scene_triangle* pc_scene_triangle_data(int*) __attribute__((weak));
extern int pc_scene_camera_get(float (*)[3], float*, float*, float*, float*) __attribute__((weak));
extern void pc_rpc_state(char* out, unsigned size) __attribute__((weak)); /* dev_state.c */
extern void pc_rpc_battle_state(char* out, unsigned size) __attribute__((weak)); /* dev_state.c */
extern int pc_qol_weapon_slots; /* project_settings.cpp */
extern int pc_qol_map_invert, pc_qol_fp_invert_y, pc_qol_map_controls; /* project_settings.cpp */
extern int pc_qol_confirm_cross, pc_qol_field_cross_attack; /* project_settings.cpp */
extern void pc_button_roles_json(char* out) __attribute__((weak)); /* button_roles.c */
extern int pc_battle_targets_json(char* out, int size) __attribute__((weak)); /* battle_targeting.c */
extern void pc_button_roles_symbol_exceptions(int on) __attribute__((weak));
extern void pc_weapon_slots_json(char* out, unsigned size) __attribute__((weak)); /* weapon_slots.c */
extern int pc_ui_menus; /* project_settings.cpp */
extern void pc_ui_shell_json(char* out, unsigned size); /* ui/ui_shell.cpp */
extern void pc_ui_draw_pointer(float x, float y, int click, int right, float wheel, int down, int middle,
    int shift); /* ui/ui_draw.cpp */
extern int pc_ui_menu_active(void) __attribute__((weak)); /* ui/menu_bridge.c (battle builds) */
/* gpu_hw.c: the game's afterimage left out of free-camera views; environment.cpp:
 * rain drops the game drew, of them hidden by room geometry (render_stats). */
extern void pc_hwc_renderer_stats(pc_renderer_stats* out) __attribute__((weak)); /* hw_cmd.c: the renderer's counts, asked of it (render_stats) */
extern long pc_weather_drops __attribute__((weak)), pc_weather_drops_hidden __attribute__((weak));
extern int pc_native_occlusion __attribute__((weak)), pc_native_actor_order __attribute__((weak)),
    pc_native_room_order __attribute__((weak)), pc_room_texture_lod __attribute__((weak)), pc_vertex_snap __attribute__((weak));
extern float pc_native_room_slack[2] __attribute__((weak));
extern float pc_native_actor_window __attribute__((weak));

#define LINE_MAX_BYTES 262144 /* the rooms list and lighting layers fit */

static int initialized;
/* What the game owes each connection (rpc_transport.c has the connections themselves), by the transport's slot. */
static struct client {
    pc_rpc_peer peer;     /* the connection it was for (0: none yet) */
    int waiting;          /* a deferred "wait" reply is owed (wait_id) */
    long long wait_until; /* its deadline, rpc_now_ms() */
    char wait_id[64];
} clients[PC_RPC_PEERS];
static struct client* current_client; /* the client whose request handle() runs */
static int client_open(pc_rpc_peer peer) { return peer && pc_rpc_transport_open(peer); }
static int handled_since_redraw; /* a request was served since the last paused redraw */
/* Milliseconds between paused redraws with no request served:
 * ROOD_PAUSED_REDRAW_HZ (1..60, default 60). The test runner lowers it: a
 * paused game the test is not talking to redraws the same picture, and with
 * many games at once those redraws take GPU time the stepping ones need. */
static int paused_redraw_ms(void)
{
    static int ms;
    if (!ms) {
        const char* env = getenv("ROOD_PAUSED_REDRAW_HZ");
        int hz = env ? atoi(env) : 60;
        hz = hz < 1 ? 1 : hz > 60 ? 60 : hz;
        ms = hz == 60 ? 16 : 1000 / hz;
    }
    return ms;
}
/* RPC snapshot save (snapshot.c): the pending request, and what follows it. */
extern int pc_snapshot_available(void);
extern int pc_snapshot_point(const char* path, char* error, int size);
extern int pc_snapshot_hash(char* out, int size, int encoded);
extern int pc_snapshot_census(char* out, int size, int skip, int limit, int pinned);
extern int pc_snapshot_resume_kind(char* out, int size);
extern size_t pc_snapshot_stale_links(int* complete), pc_snapshot_heap_links(int* complete);
extern int pc_snapshot_ranges(char* out, int size, int dump, const char* path);
extern const char* pc_snapshot_autosave_path(void);
extern void pc_snapshot_restart(const char* path, int paused);
extern int pc_snapshot_check(const char* path, char* why, int size);
static int restart_paused;
extern void pc_lua_settings_stop(void) __attribute__((weak)); /* lua_api_settings.cpp */
/* The executable run again resuming `path`: the plugins' settings files and the replies queued so far written first (no atexit
 * runs). Returns only when that failed. */
static void restart_from(const char* path, int paused_after)
{
    if (pc_lua_settings_stop)
        pc_lua_settings_stop();
    pc_rpc_transport_flush(1000);
    pc_snapshot_restart(path, paused_after);
}
void pc_quit(void);
static pc_rpc_peer snapshot_client;
static int snapshot_pending;
static enum { THEN_REPLY, THEN_EXIT, THEN_RESTART } snapshot_then;
/* A save for the session (the auto-snapshot, a restart, a lost device, the bench) waits for the field wait when the game
 * is outside it (the title's and a load's moments, PC_SNAPSHOT_NOT_NOW): for up to this many of the game's vsyncs (a
 * paused game's do not pass). An RPC save to a path answers at once with the refusal; a quit leaves without one. */
#define SNAPSHOT_WAIT_VSYNCS 600u
static int snapshot_waits;
static unsigned snapshot_wait_until; /* the vsync a waiting save gives up at (0: not waiting yet) */
static char snapshot_id[64], snapshot_path[1024];
/* snapshot mark/rewind: replies are deferred until on the game stack. */
extern int pc_snapshot_mark_point(char*, int);
extern int pc_snapshot_rewind(char*, int);
static pc_rpc_peer mark_client, rewind_client, rewound_client;
static char mark_id[64], rewind_id[64], rewound_id[64];
/* RPC reload (build_boot.py --engine-library): the engine library is swapped
 * at this vsync by the host (engine_host.c) once this poll returns; the new
 * library answers (pc_rpc_reloaded). Weak: the host's, absent from the
 * static build. */
extern int pc_engine_reload_request(void) __attribute__((weak));
extern int pc_engine_reload_wanted(void) __attribute__((weak));
extern int pc_engine_reload_status(char* out, int size) __attribute__((weak));
extern int pc_game_reload_request(void) __attribute__((weak));
extern int pc_game_reload_pending(void) __attribute__((weak));
extern int pc_game_reload_status(char* out, int size) __attribute__((weak));
extern int pc_engine_carry_put(const char* name, const void* data, size_t size) __attribute__((weak));
extern void* pc_engine_carry_take(const char* name, size_t* size) __attribute__((weak));
static pc_rpc_peer reload_client;
static char reload_id[64];
static int reload_zig;
static int reload_wanted(void)
{
    return (pc_engine_reload_wanted && pc_engine_reload_wanted()) ||
        (pc_game_reload_pending && pc_game_reload_pending());
}
static int bench_restart_pending(void);
/* The player's save state keys (savestate_slots.c): saved or loaded here, at the vsync boundary. */
extern void pc_savestate_poll(void) __attribute__((weak));
static long long rpc_now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int paused;
static long step_budget;
static struct hold {
    unsigned mask;
    long vsyncs;
} holds[16];
static float stick_hold[2]; /* input {right_stick: [x, y]} */
static long stick_vsyncs;
static float left_hold[2]; /* input {left_stick: [x, y]} (analog_move.c) */
static long left_vsyncs;
static float trigger_hold[2]; /* input {triggers: [l2, r2]} */
static long trigger_vsyncs;

/* ---- minimal JSON reading (rpc_json.h): enough for flat request objects ---- */

static int real_value(const char* v, double* out) { return v && sscanf(v, "%lf", out) == 1; }
static int number_value(const char* v, long long* out)
{
    if (!v)
        return 0;
    char* end;
    errno = 0;
    long long n = strtoll(v, &end, 0);
    if (end == v || errno)
        return 0;
    *out = n;
    return 1;
}
/* Digest masks are bounded pairs, parsed fully before changing the baseline. */
static int readable(uintptr_t address, uintptr_t length);
static int field_readable(uintptr_t address, uintptr_t length);
/* One mask by name: {"path": "vs_scratch_menu()->primitiveCursor"} (its range is the field's), optionally "size" (the bytes from its
 * address) and "deref": true (the range starts where the pointer there points: a frame's buffer, not the pointer).
 * Returns 1 and fills start and size, else 0. The ranges are the game's own names, so a step that moves state
 * leaves the masks as they are (memory lane S2). */
static int named_mask(const char* object, uintptr_t* start, size_t* size)
{
    char path[2048], error[128];
    long long wanted = 0;
    dev_layout_ref ref;
    if (!string_value(member(object, "path"), path, sizeof path)
        || !dev_layout_resolve(path, field_readable, &ref, error, sizeof error))
        return 0;
    int have_size = number_value(member(object, "size"), &wanted);
    const char* deref = member(object, "deref");
    uintptr_t address = ref.address;
    if (deref && !strncmp(deref, "true", 4)) {
        uintptr_t value = 0;
        size_t width = dev_layout_kind(ref.type) == 'P' ? 4 : sizeof value;
        if (!readable(address, width))
            return 0;
        memcpy(&value, (void*)address, width);
        address = value;
    }
    size_t length = have_size ? (size_t)wanted : ref.size;
    if (!length || length > SIZE_MAX - address)
        return 0;
    *start = address;
    *size = length;
    return 1;
}
static int digest_masks(const char* p, uintptr_t* starts, size_t* sizes)
{
    int count = 0;
    if (!p || *p++ != '[') return -1;
    p = skip(p);
    if (*p == ']') return 0;
    for (;;) {
        if (count == 64) return -1;
        if (*p == '{') {
            const char* end = value_end(p);
            if (!end || !named_mask(p, &starts[count], &sizes[count])) return -1;
            count++;
            p = skip(end);
            if (*p == ']') return count;
            if (*p++ != ',') return -1;
            p = skip(p);
            continue;
        }
        if (*p++ != '[') return -1;
        p = skip(p);
        if (*p < '0' || *p > '9') return -1;
        char* end;
        errno = 0;
        unsigned long long address = strtoull(p, &end, 10);
        if (errno || address > UINTPTR_MAX) return -1;
        p = skip(end);
        if (*p++ != ',') return -1;
        p = skip(p);
        if (*p < '0' || *p > '9') return -1;
        errno = 0;
        unsigned long long size = strtoull(p, &end, 10);
        if (errno || !size || size > SIZE_MAX || size > UINTPTR_MAX - address) return -1;
        p = skip(end);
        if (*p++ != ']') return -1;
        starts[count] = (uintptr_t)address;
        sizes[count++] = (size_t)size;
        p = skip(p);
        if (*p == ']') return count;
        if (*p++ != ',') return -1;
        p = skip(p);
    }
}
static int bool_value(const char* v, int* out)
{
    if (v && !strncmp(v, "true", 4))
        return *out = 1, 1;
    if (v && !strncmp(v, "false", 5))
        return *out = 0, 1;
    return 0;
}

/* ---- responses ---- */

/* In-process calls (pc_rpc_call: Lua's rood.dev.rpc) reply into this buffer instead of a socket. */
#define CAPTURE_PEER (-2)
static char* capture_out;
static size_t capture_size, capture_used;

/* A reply line: to the connection `peer` (queued: rpc_transport.c writes it), or captured for an in-process call. */
static void send_line(int peer, const char* text)
{
    size_t length = strlen(text);
    if (peer == CAPTURE_PEER) { /* the first line is the reply; anything after it is dropped */
        if (capture_out && !capture_used && capture_size) {
            size_t n = length < capture_size - 1 ? length : capture_size - 1;
            memcpy(capture_out, text, n);
            capture_out[n] = 0;
            capture_used = n ? n : 1;
        }
        return;
    }
    pc_rpc_transport_reply((pc_rpc_peer)peer, text, length);
}
/* Sounds played through vs_main_playSfxDefault (main.c's ROOD_PC hook: every menu sound, the original
 * screens' and the native menus' alike), counted for the smokes' sound parity (RPC sfx). */
static unsigned sfx_menu[32], sfx_menu_vsync[32], sfx_other;
void pc_sfx_played(int bank, int id)
{
    if (bank == 0x7E && id >= 0 && id < 32) {
        ++sfx_menu[id];
        sfx_menu_vsync[id] = pc_vsync_count(); /* the last time each was played */
    } else
        ++sfx_other;
}
/* Actor sounds (BATTLE vs_audio_playActorModelSound's ROOD_PC hook: the sound id of the actor's own AKAO block, and
 * whether it was heard: in range, its sound on), the last 128 in order. */
static struct { unsigned char slot, id, audible; } sfx_actor[128];
static unsigned sfx_actors;
void pc_actor_sfx_played(int slot, int id, int audible)
{
    sfx_actor[sfx_actors % 128].slot = (unsigned char)slot;
    sfx_actor[sfx_actors % 128].id = (unsigned char)id;
    sfx_actor[sfx_actors % 128].audible = (unsigned char)(audible != 0);
    ++sfx_actors;
}
/* Sounds with a place in the world (main.c pc_sound_seen), the last 64: the actor's slot (-1: a sound at a point), the place and what it was heard
 * at (vs_main_computeSfxPan: the pan << 16 | the volume, before an actor's override). */
static struct { unsigned vsync; int slot, heard; short at[3]; } sfx_placed[64];
static unsigned sfx_places;
void pc_sound_placed(int slot, const short* at, int heard)
{
    unsigned k = sfx_places++ % 64;
    sfx_placed[k].vsync = pc_vsync_count(), sfx_placed[k].slot = slot, sfx_placed[k].heard = heard;
    memcpy(sfx_placed[k].at, at, sizeof sfx_placed[k].at);
}

static void reply(int peer, const char* id, const char* result)
{
    static char line[LINE_MAX_BYTES + 256];
    snprintf(line, sizeof line, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":%s}\n", id, result);
    send_line(peer, line);
}
/* The same in one of a few rotating buffers so a reply can take two: the game thread's (host methods escape into their own). */
static const char* json_str(const char* text)
{
    static char buffers[4][1024];
    static int next;
    return json_escape(buffers[next++ & 3], sizeof buffers[0], text);
}


/* The action driver's captured states (action_driver.c): host data, so a rewind of the game's state keeps them. */
#define PC_ACTION_BYTES 0x2C10
#define PC_ACTION_KEYS 128 /* action_driver.c's key: the action's type (3 bits) and its shape of target (4) */
static struct {
    int have, kind, mode, menu, action;
    unsigned char state[PC_ACTION_BYTES];
} action_store[PC_ACTION_KEYS];
static int action_armed, action_pending = -1, action_actor = -1, action_started, action_kinds;
int pc_action_host_armed(void) { return action_armed; }
/* The captured states to a file and back (a developer's: capturing takes the menus' casts, replaying only the game). */
static int action_file(const char* path, int save)
{
    FILE* f = fopen(path, save ? "wb" : "rb");
    int ok = f != NULL;
    if (!f)
        return 0;
    if (save)
        ok = fwrite(action_store, sizeof action_store, 1, f) == 1;
    else if ((ok = fread(action_store, sizeof action_store, 1, f) == 1)) {
        action_kinds = 0;
        for (int k = 0; k < PC_ACTION_KEYS; k++)
            action_kinds += action_store[k].have != 0;
    }
    return fclose(f) == 0 && ok;
}
void pc_action_host_store(int key, const void* state, int kind, int mode, int menu, int action)
{
    if (key < 0 || key >= PC_ACTION_KEYS)
        return;
    if (!action_store[key].have)
        ++action_kinds;
    memcpy(action_store[key].state, state, PC_ACTION_BYTES);
    action_store[key].have = 1, action_store[key].kind = kind, action_store[key].mode = mode, action_store[key].menu = menu,
        action_store[key].action = action;
}
/* The captured key that serves `action` (its key `key`): its own, when the state was made by an action the replay can stand in for: a break
 * art of the same weapon category (the four of the equipped weapon's: the effect reads the weapon), any item or ability of the key;
 * for a spell (type 1) also the nearest shape of the spells captured, its effect not depending on the targets' shape beyond what the menus
 * built. -1: none (another shape of an item, or another weapon's art, crashes the effect). */
#define PC_FIRST_ART 184
int pc_action_host_serving(int key, int action)
{
    int best = -1;
    if (key < 0 || key >= PC_ACTION_KEYS)
        return -1;
    if (action_store[key].have) {
        if (key >> 4 == 3 && (action - PC_FIRST_ART) / 4 != (action_store[key].action - PC_FIRST_ART) / 4)
            return -1;
        return key;
    }
    if (key >> 4 != 1)
        return -1;
    for (int k = 0; k < PC_ACTION_KEYS; k++)
        if (action_store[k].have && k >> 4 == 1
            && (best < 0 || abs((k & 15) - (key & 15)) < abs((best & 15) - (key & 15))))
            best = k;
    return best;
}
const unsigned char* pc_action_host_get(int key, int action, int* kind, int* mode, int* menu)
{
    key = pc_action_host_serving(key, action);
    if (key < 0 || key >= PC_ACTION_KEYS || !action_store[key].have)
        return NULL;
    *kind = action_store[key].kind, *mode = action_store[key].mode, *menu = action_store[key].menu;
    return action_store[key].state;
}
int pc_action_host_take(int* actor)
{
    int id = action_pending;
    *actor = action_actor;
    action_pending = action_actor = -1;
    return id;
}
void pc_action_host_started(void) { ++action_started; }

static void fail(int peer, const char* id, int code, const char* message)
{
    char line[1024];
    snprintf(line, sizeof line,
        "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":%d,\"message\":\"%s\"}}\n", id, code,
        json_str(message));
    send_line(peer, line);
}

/* ---- methods ---- */

unsigned pc_rpc_buttons(void);
static int focus_holding(void);
static void status_json(char* out, size_t size)
{
    extern int pc_display_masked __attribute__((weak)); /* vs_main_setDisplayOn(0) */
    extern unsigned pc_presents __attribute__((weak)); /* gl_present.c: images presented */
    extern unsigned pc_window_presents __attribute__((weak)); /* gl_present.c: images that reached the window */
    extern int pc_vk_device_lost(void) __attribute__((weak)); /* vk_core.c */
    /* The file watchers' looks so far (tests: wait for the next look after an
     * edit, not for a guessed time): settings/lights/emitters/fog presets
     * (dev_overlay.cpp), plugin hot reload (lua_plugins.cpp), the UI theme (ui_theme.cpp). */
    extern unsigned pc_file_polls __attribute__((weak)), pc_lua_file_polls __attribute__((weak)),
        pc_ui_theme_checks __attribute__((weak));
    snprintf(out, size,
        "{\"platform\":\"" PLATFORM "\",\"vsync\":%u,\"battle_frame\":%u,\"paused\":%s,\"step_budget\":%ld,\"buttons\":%u,"
        "\"display_masked\":%s,\"presents\":%u,\"window_presents\":%u,\"device_lost\":%s,"
        "\"focus_hold\":%s,\"polls\":{\"files\":%u,\"plugins\":%u,\"theme\":%u}}",
        pc_vsync_count(), pc_battle_frame_count(), paused ? "true" : "false", step_budget,
        pc_rpc_buttons(), &pc_display_masked && pc_display_masked ? "true" : "false",
        &pc_presents ? pc_presents : 0u, &pc_window_presents ? pc_window_presents : 0u,
        pc_vk_device_lost && pc_vk_device_lost() ? "true" : "false", focus_holding() ? "true" : "false", &pc_file_polls ? pc_file_polls : 0u,
        &pc_lua_file_polls ? pc_lua_file_polls : 0u, &pc_ui_theme_checks ? pc_ui_theme_checks : 0u);
}
/* Deferred "wait" replies: owed once the step is over (paused, no budget)
 * or the deadline passed. */
static void serve_waiters(void)
{
    long long now = -1;
    for (int i = 0; i < PC_RPC_PEERS; i++) {
        struct client* c = &clients[i];
        if (!c->waiting)
            continue;
        if (!client_open(c->peer)) {
            c->waiting = 0;
            continue;
        }
        if (!(paused && step_budget == 0)) {
            if (now < 0)
                now = rpc_now_ms();
            if (now < c->wait_until)
                continue;
        }
        char result[512];
        status_json(result, sizeof result);
        c->waiting = 0;
        reply((int)c->peer, c->wait_id, result);
    }
}

static int parse_buttons(const char* v, unsigned* mask)
{
    char name[32];
    *mask = 0;
    if (!v)
        return 0;
    if (*v == '"') {
        string_value(v, name, sizeof name);
        for (int i = 0; i < PC_PAD_BUTTONS; i++) /* (the buttons' one table: button_prompt_ids.h, pad_input.h) */
            if (!strcmp(name, pc_pad_button_names[i]))
                return *mask = 1u << i, 1;
        return 0;
    }
    if (*v != '[')
        return 0;
    const char* p = skip(v + 1);
    while (*p == '"') {
        unsigned bit;
        if (!parse_buttons(p, &bit))
            return 0;
        *mask |= bit;
        p = skip(value_end(p));
        if (*p == ',')
            p = skip(p + 1);
    }
    return *p == ']';
}

/* The right stick the RPC holds (camera_stick.c), -1..1 (down is +y). */
/* RPC input {triggers}: the triggers' analog travel while held (ui/map_bridge.c). */
int pc_rpc_triggers(float out[2])
{
    if (trigger_vsyncs <= 0)
        return 0;
    out[0] = trigger_hold[0];
    out[1] = trigger_hold[1];
    return 1;
}
int pc_rpc_left_stick(float out[2])
{
    if (left_vsyncs <= 0)
        return 0;
    out[0] = left_hold[0];
    out[1] = left_hold[1];
    return 1;
}
int pc_rpc_stick(float out[2])
{
    if (stick_vsyncs <= 0)
        return 0;
    out[0] = stick_hold[0];
    out[1] = stick_hold[1];
    return 1;
}
/* [x, y] numbers. */
static int pair_value(const char* v, double out[2])
{
    if (!v || *v != '[')
        return 0;
    const char* p = skip(v + 1);
    for (int i = 0; i < 2; i++) {
        if (!real_value(p, &out[i]))
            return 0;
        p = value_end(p);
        if (!p)
            return 0;
        p = skip(p);
        if (i == 0) {
            if (*p != ',')
                return 0;
            p = skip(p + 1);
        }
    }
    return *p == ']';
}

unsigned pc_rpc_buttons(void)
{
    unsigned mask = 0;
    for (int i = 0; i < 16; i++)
        if (holds[i].vsyncs > 0)
            mask |= holds[i].mask;
    return mask;
}

/* Readable ranges: guest RAM (and its KSEG0 view), scratchpad, host data. */
#ifdef _WIN32
#define __data_start __data_start__
#define _end __bss_end__
#endif
extern char __data_start[], _end[];
static int readable(uintptr_t address, uintptr_t length)
{
    uintptr_t end = address + length;
    if (length > 65536 || end < address)
        return 0;
    if (rood_guest_memory(address, length))
        return 1;
    return address >= (uintptr_t)__data_start && end <= (uintptr_t)_end;
}
static int writable(uintptr_t address, uintptr_t length)
{
    uintptr_t end = address + length;
    return length <= 65536 && end >= address
        && (rood_guest_memory(address, length)
            /* host data: the game state that holds pointers (the battle menu's records) is defined natively */
            || (address >= (uintptr_t)__data_start && end <= (uintptr_t)_end));
}

/* ---- the layout table's methods: `field` and `symbol_info` (dev_layout.h) ---- */
static const char* kind_word(char kind)
{
    switch (kind) {
    case 'i': return "int";
    case 'n': return "uint";
    case 'f': return "float";
    case 'b': return "bool";
    case 'p': return "pointer";
    case 'P': return "guest_pointer";
    case 's': return "struct";
    case 'u': return "union";
    case 'a': return "array";
    case 'v': return "void";
    default: return "none";
    }
}
static int field_readable(uintptr_t address, uintptr_t length) { return readable(address, length); }

/* {path, offset?}: the value (scalars) and bytes (hex) at a named place, e.g. "vs_battle_actors[3]->stats.currentHP";
 * {path, value} or {path, hex} writes it first (hex may cover the members that follow, up to the end of the symbol). {path, length} sets how many bytes from the address
 * come back as hex (default: the field's size, at most 60000; 0: none). */
static void field_method(int peer, const char* id, const char* params, char* result, size_t size)
{
    char path[2048], error[256] = "", scalar[64];
    long long length = 0, value;
    static char hex[2 * 65536 + 2];
    dev_layout_ref ref;
    if (!params || !string_value(member(params, "path"), path, sizeof path)) {
        fail(peer, id, -32602, "field needs path");
        return;
    }
    if (!dev_layout_resolve(path, field_readable, &ref, error, sizeof error)) {
        fail(peer, id, -32000, error);
        return;
    }
    long long offset = 0;
    if (number_value(member(params, "offset"), &offset) && offset) {
        /* bytes from the named place: for a record whose layout is a file's (the save card's), where a name for each
         * member is not worth it; the typed answer (value, kind) is dropped, the range is checked as before */
        if (offset < 0 || (ref.limit != (size_t)~0 && (size_t)offset > ref.limit)) {
            fail(peer, id, -32000, "offset goes past the end of the object the path names");
            return;
        }
        ref.address += (uintptr_t)offset;
        if (ref.limit != (size_t)~0)
            ref.limit -= (size_t)offset;
        ref.size = ref.size > (unsigned)offset ? ref.size - (unsigned)offset : 0;
        ref.type = 0;
        ref.bitsize = ref.bitshift = 0;
    }
    int explicit_length = number_value(member(params, "length"), &length);
    size_t span = explicit_length ? (length < 0 ? 0 : (size_t)length) : ref.size;
    if (span > ref.limit) {
        fail(peer, id, -32000, "length goes past the end of the object the path names");
        return;
    }
    int can_read = readable(ref.address, span ? span : 1);
    if (span && !can_read) {
        fail(peer, id, -32000, "range not readable");
        return;
    }
    if (number_value(member(params, "value"), &value)) {
        if (!writable(ref.address, ref.size) || !dev_layout_store_value(&ref, value)) {
            fail(peer, id, -32000, "not a writable scalar");
            return;
        }
    } else if (string_value(member(params, "hex"), hex, sizeof hex)) {
        size_t bytes = strlen(hex) / 2;
        if (strlen(hex) % 2 || !bytes || bytes > ref.limit || !writable(ref.address, bytes)) {
            fail(peer, id, -32000, "hex must be 1 or more bytes, written from the address and within the object the path names");
            return;
        }
        for (size_t i = 0; i < bytes; i++) {
            unsigned byte;
            if (sscanf(hex + 2 * i, "%2x", &byte) != 1) {
                fail(peer, id, -32602, "bad hex");
                return;
            }
            ((unsigned char*)ref.address)[i] = (unsigned char)byte;
        }
    }
    char kind = dev_layout_kind(ref.type);
    size_t used = (size_t)snprintf(result, size, "{\"address\":%llu,\"size\":%u,\"kind\":\"%s\"",
        (unsigned long long)ref.address, ref.size, kind_word(kind));
    const char* name = dev_layout_type_name(ref.type);
    if (name)
        used += (size_t)snprintf(result + used, size - used, ",\"type\":\"%s\"", json_str(name));
    if (!can_read) {  /* read-only data, code: named and sized, not readable through this method */
        snprintf(result + used, size - used, ",\"readable\":false}");
        reply(peer, id, result);
        return;
    }
    if (ref.size && dev_layout_format_value(&ref, scalar, sizeof scalar))
        used += (size_t)snprintf(result + used, size - used, ",\"value\":%s", scalar);
    long long shown = explicit_length ? length : ref.size < 60000 ? ref.size : 60000;
    used += (size_t)snprintf(result + used, size - used, ",\"hex\":\"");
    for (long long i = 0; i < shown && used + 4 < size; i++)
        used += (size_t)snprintf(result + used, size - used, "%02x", ((unsigned char*)ref.address)[i]);
    snprintf(result + used, size - used, "\"}");
    reply(peer, id, result);
}

/* {name} (a symbol or a path): where it is, its size and type, and the members of its struct (an array's element,
 * a pointer's target) with offset, size and type: what a tool needs to name state without knowing a layout. */
static void symbol_info_method(int peer, const char* id, const char* params, char* result, size_t size)
{
    char path[2048], error[256] = "";
    dev_layout_ref ref;
    if (!params || !string_value(member(params, "name"), path, sizeof path)) {
        fail(peer, id, -32602, "symbol_info needs name");
        return;
    }
    if (!dev_layout_resolve(path, field_readable, &ref, error, sizeof error)) {
        fail(peer, id, -32000, error);
        return;
    }
    char kind = dev_layout_kind(ref.type);
    size_t used = (size_t)snprintf(result, size, "{\"address\":%llu,\"size\":%u,\"kind\":\"%s\"",
        (unsigned long long)ref.address, ref.size, kind_word(kind));
    const char* name = dev_layout_type_name(ref.type);
    if (name)
        used += (size_t)snprintf(result + used, size - used, ",\"type\":\"%s\"", json_str(name));
    int base = ref.type;
    unsigned count = 0;
    if (kind == 'a' || kind == 'p' || kind == 'P') {
        base = dev_layout_type_target(ref.type, &count);
        if (kind == 'a')
            used += (size_t)snprintf(result + used, size - used, ",\"count\":%u", count);
        used += (size_t)snprintf(result + used, size - used, ",\"%s\":{\"size\":%u,\"kind\":\"%s\"",
            kind == 'a' ? "element" : "target", dev_layout_type_size(base), kind_word(dev_layout_kind(base)));
        name = dev_layout_type_name(base);
        if (name)
            used += (size_t)snprintf(result + used, size - used, ",\"type\":\"%s\"", json_str(name));
        used += (size_t)snprintf(result + used, size - used, "}");
        while (dev_layout_kind(base) == 'a')  /* a matrix: the innermost element's members */
            base = dev_layout_type_target(base, &count);
    }
    char base_kind = dev_layout_kind(base);
    if (base_kind == 's' || base_kind == 'u') {
        used += (size_t)snprintf(result + used, size - used, ",\"fields\":[");
        const char* member_name;
        unsigned offset;
        int member_type, bits, bit_offset;
        for (int i = 0; dev_layout_member(base, i, &member_name, &offset, &member_type, &bits, &bit_offset)
            && used + 300 < size; i++) {
            used += (size_t)snprintf(result + used, size - used,
                "%s{\"name\":\"%s\",\"offset\":%u,\"size\":%u,\"kind\":\"%s\"", i ? "," : "",
                member_name ? json_str(member_name) : "", offset, dev_layout_type_size(member_type),
                kind_word(dev_layout_kind(member_type)));
            const char* member_type_name = dev_layout_type_name(member_type);
            if (member_type_name)
                used += (size_t)snprintf(result + used, size - used, ",\"type\":\"%s\"", json_str(member_type_name));
            if (bits)
                used += (size_t)snprintf(result + used, size - used, ",\"bits\":%d,\"bit_offset\":%d", bits, bit_offset);
            used += (size_t)snprintf(result + used, size - used, "}");
        }
        used += (size_t)snprintf(result + used, size - used, "]");
    }
    snprintf(result + used, size - used, "}");
    reply(peer, id, result);
}

/* ---- host methods: answered on the RPC thread (rpc_methods), or here when their connection's turn says so ----
 * Each builds its reply in a buffer of its own and reads nothing the game thread writes: two can run at once, one on each
 * thread. */
static void host_reply(int peer, const char* id, const char* result)
{
    size_t size = strlen(id) + strlen(result) + 64;
    char* line = malloc(size);
    if (!line)
        return;
    snprintf(line, size, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":%s}\n", id, result);
    send_line(peer, line);
    free(line);
}
static void host_fail(int peer, const char* id, int code, const char* message)
{
    char escaped[512], line[1024];
    snprintf(line, sizeof line, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":%d,\"message\":\"%s\"}}\n", id, code,
        json_escape(escaped, sizeof escaped, message));
    send_line(peer, line);
}

struct symbols_cursor {
    char *at, *end;
    int count;
};
static void symbols_each(void* context, const char* name, uintptr_t address, unsigned size, int type)
{
    (void)type;
    struct symbols_cursor* c = context;
    char escaped[1024];
    size_t room = (size_t)(c->end - c->at);
    int n = snprintf(c->at, room, "%s{\"name\":\"%s\",\"address\":%llu,\"size\":%u}", c->count ? "," : "",
        json_escape(escaped, sizeof escaped, name), (unsigned long long)address, size);
    if (n < 0 || (size_t)n >= room) {
        *c->at = 0; /* (it does not fit: the list stops before it) */
        c->end = c->at;
        return;
    }
    c->at += n;
    c->count++;
}

/* {prefix}: the symbols whose names start with it (name, address, size). The layout table does not change once loaded. */
static void symbols_method(int peer, const char* id, const char* params)
{
    char prefix[160] = "", why[400];
    if (params)
        string_value(member(params, "prefix"), prefix, sizeof prefix);
    if (!dev_layout_ready(why, sizeof why)) {
        host_fail(peer, id, -32000, why);
        return;
    }
    char* result = malloc(LINE_MAX_BYTES);
    if (!result) {
        host_fail(peer, id, -32000, "out of memory");
        return;
    }
    size_t used = (size_t)snprintf(result, LINE_MAX_BYTES, "{\"symbols\":[");
    struct symbols_cursor cursor = { result + used, result + LINE_MAX_BYTES - 8, 0 };
    dev_layout_each_symbol(prefix, symbols_each, &cursor);
    snprintf(cursor.at, 8, "]}");
    host_reply(peer, id, result);
    free(result);
}

static void methods_method(int peer, const char* id, const char* params);

/* ---- the game heap (RPC heap) ----
 * {}: its place, capacity (game state: the original's until it grows, main.c _growHeap), reservation and usable bytes,
 * the free list (blocks, bytes, the largest), a walk of its blocks (how many, where they end, whether they and the free
 * list are whole), the nonzero bytes from the layout's end to the end of what is committed (past_end_nonzero: none, as
 * vs_main_initHeap clears a grown heap's old layout and _growHeap zeroes what it adds), how often it grew and refused
 * (since boot), and what the RPC holds.
 * {action: "hold", bytes: n}: takes a block of n bytes (kind rpc_hold: it grows the heap when n does not fit);
 * {action: "hold", fill: true}: takes every free block whole, which leaves the heap full without growing it (the
 * original's heap at its end, for tests); {action: "release"}: frees what was held; {action: "forget"}: drops the list
 * without freeing (after a rewind or a load, which put the heap back to before the holds).
 * {action: "kinds"}: the blocks by kind (game_heap_kinds.h): how many each kind has, the handed-out blocks of no kind (a
 * state from before the kinds holds only those) with the first 16 listed, and two that are never right: a free block
 * with a kind and a kind no entry has. Only this walk reads the kinds: play does not. With scan: true, the blocks of the
 * kinds that hold plain words, now and as the frees saw them (ROOD_HEAP_KIND_SCAN), looked at for an address (snapshot.c
 * pc_snapshot_heap_kind_scan): by kind, how many blocks, and the first address of a kind that has one. */
#include "game_heap.h"
/* (weak: the studio links the RPC without the game) */
extern vs_main_HeapHeader heapA __attribute__((weak));
extern unsigned int vs_main_heapCapacity __attribute__((weak));
extern void* vs_main_allocHeapKind(unsigned int, unsigned int) __attribute__((weak));
extern void vs_main_freeHeap(void*) __attribute__((weak));
extern const char* vs_main_heapKindName(unsigned int) __attribute__((weak));
extern int pc_snapshot_heap_kind_scan(char* out, int size) __attribute__((weak));
extern unsigned rood_heap_grows, rood_heap_refusals; /* boot_runtime.c */
static void* heap_held[4096] __attribute__((section(".data.rood_host")));
static int heap_held_count __attribute__((section(".data.rood_host")));
static void heap_kinds(char* out, size_t size, int scan)
{
    enum { KINDS = 1024 };
    static unsigned counts[KINDS] __attribute__((section(".data.rood_host")));
    memset(counts, 0, sizeof counts);
    unsigned blocks = 0, untyped = 0, free_with_kind = 0, unknown = 0, listed = 0;
    unsigned long long untyped_bytes = 0;
    int used = snprintf(out, size, "{\"untyped_list\":[");
    vs_main_HeapHeader* at = (vs_main_HeapHeader*)ROOD_HEAP_BASE;
    vs_main_HeapHeader* const end = at + vs_main_heapCapacity / VS_HEAP_UNIT - 1;
    vs_main_HeapHeader* next_free = heapA.next;
    int whole = 1;
    while (at < end) {
        if (!at->blockSz || at->blockSz > (unsigned long long)(end - at)) {
            whole = 0;
            break;
        }
        ++blocks;
        if (at == next_free) {
            next_free = next_free->next;
            free_with_kind += at->kind != 0;
        } else if (!at->kind) {
            ++untyped;
            untyped_bytes += (unsigned long long)(at->blockSz - 1) * VS_HEAP_UNIT;
            if (listed < 16 && used < (int)size - 200)
                used += snprintf(out + used, size - (size_t)used, "%s{\"offset\":%llu,\"bytes\":%llu}", listed++ ? "," : "",
                    (unsigned long long)((char*)at - (char*)ROOD_HEAP_BASE), (unsigned long long)(at->blockSz - 1) * VS_HEAP_UNIT);
        } else if (at->kind >= KINDS || !vs_main_heapKindName || !vs_main_heapKindName(at->kind))
            ++unknown;
        else
            ++counts[at->kind];
        at += at->blockSz;
    }
    used += snprintf(out + used, size - (size_t)used,
        "],\"blocks\":%u,\"whole\":%s,\"untyped\":%u,\"untyped_bytes\":%llu,\"free_with_kind\":%u,\"unknown\":%u,\"by_kind\":{",
        blocks, whole && at == end && next_free == &heapA ? "true" : "false", untyped, untyped_bytes, free_with_kind, unknown);
    for (unsigned k = 1, first = 1; k < KINDS && used < (int)size - 100; k++)
        if (counts[k]) {
            used += snprintf(out + used, size - (size_t)used, "%s\"%s\":%u", first ? "" : ",", vs_main_heapKindName(k), counts[k]);
            first = 0;
        }
    used += snprintf(out + used, size - (size_t)used, "}");
    if (scan && pc_snapshot_heap_kind_scan && used < (int)size - 100) {
        used += snprintf(out + used, size - (size_t)used, ",\"scan\":");
        used += pc_snapshot_heap_kind_scan(out + used, (int)(size - (size_t)used) - 2);
    }
    snprintf(out + used, size - (size_t)used, "}");
}

static void heap_method(int peer, const char* id, const char* params, char* result, size_t size)
{
    char action[32] = "";
    if (!&heapA || !&vs_main_heapCapacity || !vs_main_allocHeapKind || !vs_main_freeHeap) {
        fail(peer, id, -32000, "heap: no game heap in this program");
        return;
    }
    if (params)
        string_value(member(params, "action"), action, sizeof action);
    long long bytes = 0;
    int fill = 0;
    if (!strcmp(action, "hold")) {
        if (params)
            bool_value(member(params, "fill"), &fill);
        if (!fill && (!params || !number_value(member(params, "bytes"), &bytes) || bytes <= 0 || bytes > 0x7FFFFFFF)) {
            fail(peer, id, -32602, "heap hold: bytes (1 .. 2^31 - 1) or fill: true");
            return;
        }
        for (int guard = 0; heap_held_count < (int)(sizeof heap_held / sizeof *heap_held) && guard < 4096; ++guard) {
            unsigned units = 0;
            if (fill) { /* the first free block, whole: it fits as it is, so nothing grows */
                if (heapA.next == &heapA)
                    break;
                units = heapA.next->blockSz;
            }
            void* block = VS_HEAP_BYTES(rpc_hold, fill ? (units - 1) * (unsigned)VS_HEAP_UNIT : (unsigned)bytes);
            if (!block)
                break;
            heap_held[heap_held_count++] = block;
            if (!fill)
                break;
        }
    } else if (!strcmp(action, "release")) {
        while (heap_held_count)
            vs_main_freeHeap(heap_held[--heap_held_count]);
    } else if (!strcmp(action, "forget")) {
        heap_held_count = 0;
    } else if (!strcmp(action, "kinds")) {
        int scan = 0;
        if (params)
            bool_value(member(params, "scan"), &scan);
        heap_kinds(result, size, scan);
        reply(peer, id, result);
        return;
    } else if (action[0]) {
        fail(peer, id, -32602, "heap: action is hold, release, forget or kinds (none: the status)");
        return;
    }
    unsigned long long free_bytes = 0, largest = 0;
    unsigned blocks = 0;
    for (vs_main_HeapHeader* h = heapA.next; h && h != &heapA && blocks < 0x100000; h = h->next, ++blocks) {
        free_bytes += (unsigned long long)h->blockSz * VS_HEAP_UNIT;
        if ((unsigned long long)h->blockSz * VS_HEAP_UNIT > largest)
            largest = (unsigned long long)h->blockSz * VS_HEAP_UNIT;
    }
    /* The blocks from the base and the free list beside them: whole when the blocks end one unit short of the capacity (as
     * vs_main_initHeap lays them out) and every free-list entry, in address order, is a block start. */
    vs_main_HeapHeader* at = (vs_main_HeapHeader*)ROOD_HEAP_BASE;
    vs_main_HeapHeader* const end = at + vs_main_heapCapacity / VS_HEAP_UNIT - 1;
    vs_main_HeapHeader* next_free = heapA.next;
    unsigned all_blocks = 0;
    int whole = 1;
    while (at < end) {
        if (!at->blockSz || at->blockSz > (unsigned long long)(end - at)) {
            whole = 0;
            break;
        }
        if (at == next_free)
            next_free = next_free->next;
        at += at->blockSz;
        ++all_blocks;
    }
    whole = whole && at == end && next_free == &heapA;
    unsigned long long past_end_nonzero = 0;
    for (const unsigned char* b = (const unsigned char*)end; b < (const unsigned char*)ROOD_HEAP_BASE + rood_heap_committed; b++)
        past_end_nonzero += *b != 0;
    snprintf(result, size,
        "{\"base\":%llu,\"capacity\":%u,\"original\":%u,\"reserve\":%llu,\"committed\":%llu,\"unit\":%u,"
        "\"free_blocks\":%u,\"free\":%llu,\"largest\":%llu,\"blocks\":%u,\"blocks_end\":%llu,\"whole\":%s,"
        "\"past_end_nonzero\":%llu,\"grows\":%u,\"refusals\":%u,\"held\":%d}",
        (unsigned long long)ROOD_HEAP_BASE, vs_main_heapCapacity, (unsigned)ROOD_HEAP_ORIGINAL,
        (unsigned long long)ROOD_HEAP_RESERVE, (unsigned long long)rood_heap_committed, (unsigned)VS_HEAP_UNIT, blocks,
        free_bytes, largest, all_blocks, (unsigned long long)((char*)at - (char*)ROOD_HEAP_BASE), whole ? "true" : "false",
        past_end_nonzero, rood_heap_grows, rood_heap_refusals, heap_held_count);
    reply(peer, id, result);
}

/* {button (a PS1 button's name, default "up"), probes (default 8, at most 64), hold_ms (100), timeout_ms (1000)}: input latency probes
 * (input_latency.h): the button's first bound key pressed through SDL's event queue at phases spread over a field (k / probes), each
 * one's steps in ms after its press: queued (the window thread put it in the game thread's queue), taken (the game thread took it),
 * snapshot (the first field's pad snapshot holding it), shown (that field's frame reached the screen), and the starts of the fields
 * it was taken and snapshotted in; null for a step not reached within timeout_ms. Answered on the RPC thread (it waits for each
 * probe; the game runs on): the binding table is read as it stands (a binding changed meanwhile is the next call's). */
static void input_latency_method(int peer, const char* id, const char* params)
{
    char button[32] = "up";
    long long probes = 8, hold = 100, timeout = 1000;
    string_value(member(params, "button"), button, sizeof button);
    number_value(member(params, "probes"), &probes);
    number_value(member(params, "hold_ms"), &hold);
    number_value(member(params, "timeout_ms"), &timeout);
    int slot = pc_bind_slot_index(button);
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        host_fail(peer, id, -32000, "input_latency: no window (its events are what it measures)");
        return;
    }
    if (slot < 0 || slot >= PC_PAD_BUTTONS || !pc_bind_keys[slot][0] || !pc_keyboard_bits(pc_bind_keys[slot][0])) {
        host_fail(peer, id, -32602, "input_latency: button is not a PS1 button with a key bound");
        return;
    }
    probes = probes < 1 ? 1 : probes > 64 ? 64 : probes;
    SDL_Keycode key = pc_bind_keys[slot][0];
    unsigned bit = pc_keyboard_bits(key);
    size_t size = 512 + (size_t)probes * 480, used = 0;
    char* out = malloc(size);
    if (!out)
        return;
    used += (size_t)snprintf(out, size, "{\"button\":\"%s\",\"bit\":%u,\"probes\":[", button, bit);
    for (long long k = 0; k < probes; k++) {
        pc_latency_record r;
        double phase = (double)k / (double)probes;
        int seen = pc_latency_probe(key, bit, phase, hold * 1000000LL, timeout * 1000000LL, &r);
        if (seen < 0) {
            free(out);
            host_fail(peer, id, -32000, "input_latency: a probe is already running");
            return;
        }
        char steps[5][24];
        const long long at[5] = { r.queued, r.taken, r.snapshot, r.shown, 0 };
        for (int s = 0; s < 4; s++)
            if (at[s])
                snprintf(steps[s], sizeof steps[s], "%.4f", (double)(at[s] - r.push) / 1e6);
            else
                strcpy(steps[s], "null");
        char starts[2][24];
        const long long st[2] = { r.taken ? r.taken_field_start : 0, r.snapshot ? r.snapshot_field_start : 0 };
        for (int s = 0; s < 2; s++)
            if (st[s])
                snprintf(starts[s], sizeof starts[s], "%.4f", (double)(st[s] - r.push) / 1e6);
            else
                strcpy(starts[s], "null");
        used += (size_t)snprintf(out + used, size - used,
            "%s{\"phase\":%.4f,\"seen\":%s,\"queued\":%s,\"taken\":%s,\"snapshot\":%s,\"shown\":%s,\"taken_field_start\":%s,"
            "\"snapshot_field_start\":%s,\"sim\":%s}",
            k ? "," : "", phase, seen ? "true" : "false", steps[0], steps[1], steps[2], steps[3], starts[0], starts[1],
            r.sim ? "true" : "false");
        static const char* const names[6] = { "posted", "drawing", "submitted", "drawn", "presented", "seen_at" };
        const long long then[6] = { r.posted, r.drawing, r.submitted, r.drawn, r.presented, r.seen };
        --used; /* (into the probe's object: its steps on a real display) */
        for (int s = 0; s < 6; s++)
            used += then[s] ? (size_t)snprintf(out + used, size - used, ",\"%s\":%.4f", names[s], (double)(then[s] - r.push) / 1e6)
                            : (size_t)snprintf(out + used, size - used, ",\"%s\":null", names[s]);
        used += (size_t)snprintf(out + used, size - used, "}");
    }
    snprintf(out + used, size - used, "],\"field_ms\":%.4f}", (double)pc_clock_field_ns() / 1e6);
    host_reply(peer, id, out);
    free(out);
}

/* ---- where each method is answered (T1 W3: pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md) ----
 * CUT: the method reads or changes what the game thread owns (game memory, the battle, saves and save states, input, pause and
 * step, Lua, the renderer's stream, the editor, settings the game or the renderer read each field, counters they write): served
 * at the field boundary by handle_method's chain. HOST: it needs none of that: answered by its function on the RPC thread as
 * soon as it is read (answer_on_rpc_thread). A method is answered nowhere else: a name missing here is an unknown method,
 * and a CUT name the chain does not handle is an error the RPC reports. */
#define CUT(name) { name, NULL }
#define HOST(name, fn) { name, fn }
static const struct rpc_method {
    const char* name;
    void (*host)(int peer, const char* id, const char* params); /* NULL: cut */
} rpc_methods[] = {
    CUT("action"), CUT("actor_body"), CUT("actor_rim"), CUT("actors"), CUT("anim_trace"), CUT("ashley"), CUT("asset_spans"), CUT("battle_state"), CUT("battle_targets"), CUT("bubbles"),
    CUT("button_prompts"), CUT("button_roles"), CUT("camera_eye"), CUT("camera_options"), CUT("camera_stick"), CUT("card"),
    CUT("chest"), CUT("classic"), CUT("combine_preview"), CUT("container"), CUT("cutscene"), CUT("data"), CUT("device_lose"),
    CUT("digest"), CUT("draw_state"), CUT("editor_camera"), CUT("editor_command"), CUT("editor_handles"), CUT("editor_input"),
    CUT("editor_inspect"), CUT("editor_library"), CUT("editor_overlay"), CUT("editor_place"), CUT("editor_schema"),
    CUT("editor_select"), CUT("editor_shell"), CUT("editor_snap"), CUT("editor_transform"), CUT("editor_ui"),
    CUT("editor_undo"), CUT("editor_view"), CUT("effect_sites"), CUT("emissive"), CUT("encounter"), CUT("end_screen_font"), CUT("ending"), CUT("environment"),
    CUT("fail_actor_textures"), CUT("fast_travel"), CUT("field"), CUT("fixtures"), CUT("flames"), CUT("focus"), CUT("game_state"), CUT("gi_dump"), CUT("gi_probe"),
    CUT("gim_text"), CUT("glows"), CUT("gpu_dump"), CUT("graphics"), CUT("heap"), CUT("hud"), CUT("hw_calls"),
    CUT("hw_meter"), CUT("images"), CUT("input"), HOST("input_latency", input_latency_method), CUT("input_record"), CUT("item_census"), CUT("item_draw"), CUT("item_placements"), CUT("items"),
    CUT("kept_runs"), CUT("lighting"),
    CUT("lighting_autodetect"), CUT("lights"), CUT("loot"), CUT("lua"), CUT("material"), CUT("material_graph"),
    CUT("material_instance"), CUT("material_preview"), CUT("material_review"), CUT("menuf"), HOST("methods", methods_method),
    CUT("occlusion"), CUT("options"), CUT("particles"), CUT("pause"), CUT("perf"), CUT("photo"), CUT("post"),
    CUT("prefabs"), CUT("present_dump"), CUT("present_dump_scene"), CUT("present_stats"), CUT("prims"), CUT("probe_gi"),
    CUT("quit"), CUT("record"), CUT("redraw"), CUT("release"), CUT("reload"), CUT("render_stats"),
    CUT("render_thread"), CUT("replay"), CUT("resident"), CUT("restart"), CUT("room_effect"), CUT("room_goto"), CUT("room_groups"), CUT("rooms"),
    CUT("room_settings"), CUT("rumble"), CUT("save_picture_view"), CUT("save_safe"), CUT("scene"), CUT("scene_dump"), CUT("screenshot"),
    CUT("see_player"), CUT("settings"), CUT("setup"), CUT("sfx"), CUT("shaders"), CUT("skip_charging"), CUT("sky"), CUT("snapshot"),
    CUT("spawn_enemy"), CUT("spu"), CUT("spu_banks"), CUT("spu_sample_dump"), CUT("state"), CUT("state_flag"), CUT("status"),
    CUT("step"), CUT("stream"), CUT("studio"), CUT("symbol_info"), HOST("symbols", symbols_method), CUT("system"),
    CUT("texmem"), CUT("text_glyphs"), CUT("trace"), CUT("ui_bubbles"), CUT("ui_menu"), CUT("ui_text"), CUT("ui_upscale"),
    CUT("uv_effects"), CUT("vertex_trace"), CUT("vram_census"), CUT("vram_stream"), CUT("wait"), CUT("weapon_slots"),
    CUT("weather"), CUT("weather_native"),
};
#undef CUT
#undef HOST
static const struct rpc_method* method_named(const char* name)
{
    for (size_t i = 0; i < sizeof rpc_methods / sizeof *rpc_methods; i++)
        if (!strcmp(rpc_methods[i].name, name))
            return &rpc_methods[i];
    return NULL;
}
/* {}: every method and where it is answered. */
static void methods_method(int peer, const char* id, const char* params)
{
    (void)params;
    char result[8192];
    size_t used = (size_t)snprintf(result, sizeof result, "{\"methods\":{");
    for (size_t i = 0; i < sizeof rpc_methods / sizeof *rpc_methods && used + 80 < sizeof result; i++)
        used += (size_t)snprintf(result + used, sizeof result - used, "%s\"%s\":\"%s\"", i ? "," : "", rpc_methods[i].name,
            rpc_methods[i].host ? "host" : "cut");
    snprintf(result + used, sizeof result - used, "}}");
    host_reply(peer, id, result);
}

/* ROOD_TEST_RPC_STALL=ms (tests: rpc_host_stall_smoke.py): every host method sleeps ms before it answers, as a slow one would
 * hold whichever thread answers it. Each stall is logged with the thread. Read before the RPC thread may answer anything
 * (open_listener). */
static int host_stall_ms, host_stalls;
static void host_stall(void)
{
    if (host_stall_ms <= 0)
        return;
    struct timespec at = { host_stall_ms / 1000, (long)(host_stall_ms % 1000) * 1000000L };
    nanosleep(&at, NULL);
    fprintf(stderr, "[test] rpc host stall %d (%d ms, on the %s thread)\n", __atomic_add_fetch(&host_stalls, 1, __ATOMIC_RELAXED),
        host_stall_ms, pc_rpc_transport_on_thread() ? "RPC" : "game");
}
static void host_method(int peer, const char* id, const struct rpc_method* m, const char* params)
{
    host_stall();
    m->host(peer, id, params);
}

/* The request's id as JSON (null when it has none). */
static void request_id(const char* request, char id[64])
{
    strcpy(id, "null");
    const char* idv = member(request, "id");
    const char* e = idv ? value_end(idv) : NULL;
    if (e && (size_t)(e - idv) < 64) {
        memcpy(id, idv, (size_t)(e - idv));
        id[e - idv] = 0;
    }
}

/* The RPC thread's question for each request line it reads (rpc_transport.c), when its connection has no request the game
 * has not served: 1 when it was answered here (a host method, or a method nobody has); 0 sends it to the game. */
static int answer_on_rpc_thread(pc_rpc_peer peer, const char* request)
{
    char method[64], id[64], text[160];
    if (!string_value(member(request, "method"), method, sizeof method))
        return 0; /* (the game answers what is not a request, as before) */
    const struct rpc_method* m = method_named(method);
    if (m && !m->host)
        return 0;
    request_id(request, id);
    if (!m) {
        snprintf(text, sizeof text, "unknown method %s", method);
        host_fail((int)peer, id, -32601, text);
    } else
        host_method((int)peer, id, m, member(request, "params"));
    return 1;
}

/* The integers of a JSON array (nested arrays read flat) into out: how many, -1 when it is not an array of at most `max` integers. */
static int json_ints(const char* v, int* out, int max)
{
    if (!v || *v != '[')
        return -1;
    int n = 0, depth = 0;
    for (; *v; ++v) {
        if (*v == '[')
            ++depth;
        else if (*v == ']') {
            if (--depth == 0)
                return n;
        } else if (*v == '-' || (*v >= '0' && *v <= '9')) {
            char* end;
            long x = strtol(v, &end, 10);
            if (n == max || x < INT_MIN || x > INT_MAX)
                return -1;
            out[n++] = (int)x, v = end - 1;
        } else if (*v != ',' && *v != ' ' && *v != '\t' && *v != '\n' && *v != '\r')
            return -1;
    }
    return -1;
}
static const char item_draw_usage[] = "items needs [{kind: tile|sprite|poly|line|mode|mask|copy, xy, size, uv, rgb, mode, semi, raw, after, "
                                      "set, button_cell}] (at most 256; a poly 3 or 4 corners, uv for a textured one, a button_cell (circle or "
                                      "cross) a 4-corner poly or a sprite with no uv; a line 2 ends)";
/* button_roles.c: a textured quad or a sprite made to show the ○ (0) or × (1) cell (RPC item_draw button_cell; battle builds). */
extern int pc_button_roles_cell_item(int cell, pc_item* it) __attribute__((weak));
/* One item of RPC item_draw from its JSON object (the fields as draw_items.h's pc_item has them): 0 when it is not one. */
static int item_json(const char* o, pc_item* it)
{
    char kind[16];
    int xy[8], uv[8], rgb[12], size[2], n = 0, nuv = 0, nrgb = 0, flag = 0;
    long long mode = PC_ITEM_INHERIT, after = -1;
    static const struct { const char* name; int kind; } kinds[] = { { "tile", PC_ITEM_TILE }, { "sprite", PC_ITEM_SPRITE },
        { "poly", PC_ITEM_POLY }, { "line", PC_ITEM_LINE }, { "mode", PC_ITEM_MODE_SET }, { "mask", PC_ITEM_MASK }, { "copy", PC_ITEM_COPY } };
    if (*o != '{' || !string_value(member(o, "kind"), kind, sizeof kind))
        return 0;
    memset(it, 0, sizeof *it);
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; ++k)
        if (!strcmp(kind, kinds[k].name))
            it->kind = (unsigned char)kinds[k].kind;
    if (it->kind == PC_ITEM_NONE)
        return 0;
    const char* v;
    if ((v = member(o, "xy")) && ((n = json_ints(v, xy, 8)) < 0 || n % 2))
        return 0;
    if ((v = member(o, "uv")) && ((nuv = json_ints(v, uv, 8)) < 0 || nuv != n))
        return 0;
    if ((v = member(o, "rgb")) && ((nrgb = json_ints(v, rgb, 12)) != 3 && nrgb != 3 * n / 2))
        return 0;
    if ((v = member(o, "size")) && json_ints(v, size, 2) != 2)
        return 0;
    if (!v)
        size[0] = size[1] = 0;
    number_value(member(o, "mode"), &mode);
    number_value(member(o, "after"), &after);
    for (int i = 0; i < n / 2; ++i)
        it->x[i] = (short)xy[2 * i], it->y[i] = (short)xy[2 * i + 1];
    for (int i = 0; i < nuv / 2; ++i)
        it->u[i] = (unsigned char)uv[2 * i], it->v[i] = (unsigned char)uv[2 * i + 1];
    for (int i = 0; i < nrgb / 3; ++i)
        for (int c = 0; c < 3; ++c)
            it->rgb[i][c] = (unsigned char)rgb[3 * i + c];
    it->w = (short)size[0], it->h = (short)size[1];
    it->mode = (unsigned short)mode;
    if (bool_value(member(o, "semi"), &flag) && flag)
        it->flags |= PC_ITEM_SEMI;
    if (bool_value(member(o, "raw"), &flag) && flag)
        it->flags |= PC_ITEM_RAW;
    if (after >= 0)
        it->flags |= PC_ITEM_AFTER, it->after = (unsigned short)after;
    char cell[8];
    if (string_value(member(o, "button_cell"), cell, sizeof cell)) { /* (the picture, not where it is) */
        const int which = !strcmp(cell, "circle") ? 0 : !strcmp(cell, "cross") ? 1 : -1;
        if (it->kind == PC_ITEM_POLY)
            it->verts = (unsigned char)(n / 2);
        return which >= 0 && !nuv && nrgb == 3 && (it->kind == PC_ITEM_POLY ? n == 8 : it->kind == PC_ITEM_SPRITE && n == 2 && size[0] > 0
            && size[1] > 0) && pc_button_roles_cell_item && pc_button_roles_cell_item(which, it);
    }
    switch (it->kind) {
    case PC_ITEM_POLY:
        if (n != 6 && n != 8)
            return 0;
        it->verts = (unsigned char)(n / 2);
        if (nuv)
            it->flags |= PC_ITEM_TEXTURED;
        else if (it->flags & PC_ITEM_RAW)
            return 0;
        if (nrgb > 3)
            it->flags |= PC_ITEM_SHADED;
        return nrgb > 0 && (!nuv || mode != PC_ITEM_INHERIT); /* (a textured polygon carries its page word) */
    case PC_ITEM_LINE:
        if (nrgb > 3)
            it->flags |= PC_ITEM_SHADED;
        return n == 4 && nrgb > 0 && !nuv;
    case PC_ITEM_TILE:
        return n == 2 && nrgb == 3 && !nuv && size[0] > 0 && size[1] > 0;
    case PC_ITEM_SPRITE:
        return n == 2 && nrgb == 3 && nuv == 2 && size[0] > 0 && size[1] > 0;
    case PC_ITEM_MODE_SET:
        return !n && mode != PC_ITEM_INHERIT;
    case PC_ITEM_MASK:
        it->x[0] = bool_value(member(o, "set"), &flag) && flag;
        return !n;
    case PC_ITEM_COPY:
        return n == 4 && size[0] > 0 && size[1] > 0;
    }
    return 0;
}
/* RPC item_draw's items (a JSON array of item_json's objects) added to the frame and drawn now, in the order given (draw_items.c
 * pc_frame_draw_now: as a draw at once, then given back); `check`: only read. How many, -1 when one is not an item. */
static int draw_items_json(const char* p, int check)
{
    if (*p != '[')
        return -1;
    const int first = pc_frame_count();
    int count = 0;
    for (p = skip(p + 1); *p != ']'; ++count) {
        pc_item item, *it;
        const char* end = value_end(p);
        if (count == 256 || !end || !item_json(p, &item))
            return -1;
        if (!check) {
            if (!(it = pc_frame_add(item.kind, 0)))
                break;
            *it = item;
        }
        p = skip(end);
        if (*p == ',')
            p = skip(p + 1);
        else if (*p != ']')
            return -1;
    }
    if (!check && count)
        pc_frame_draw_now(first);
    return count;
}
static void handle_method(int peer, const char* request)
{
    char id[64], method[64], text[512];
    request_id(request, id);
    if (!string_value(member(request, "method"), method, sizeof method)) {
        fail(peer, id, -32600, "invalid request");
        return;
    }
    const char* params = member(request, "params");
    const struct rpc_method* entry = method_named(method);
    if (!entry) {
        snprintf(text, sizeof text, "unknown method %s", method);
        fail(peer, id, -32601, text);
        return;
    }
    if (entry->host) { /* (its connection's turn, or an in-process call) */
        host_method(peer, id, entry, params);
        return;
    }
    long long n;
    static char result[LINE_MAX_BYTES];

    if (!strcmp(method, "status")) {
        status_json(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "digest")) {
        char action[16] = "result";
        long long ticks = 4000;
        const char* masks = params ? member(params, "masks") : NULL;
        if (params) {
            const char *a = member(params, "action"), *t = member(params, "ticks");
            if ((a && !string_value(a, action, sizeof action)) || (t && !number_value(t, &ticks))) {
                fail(peer, id, -32602, "invalid digest parameters");
                return;
            }
        }
        int record = !strcmp(action, "record"), compare = !strcmp(action, "compare");
        if ((!record && !compare && strcmp(action, "stop") && strcmp(action, "result")) ||
            ticks < 1 || ticks > INT_MAX || (masks && !record)) {
            fail(peer, id, -32602, "digest: record, compare, stop or result; masks only on record");
            return;
        }
        if (masks) {
            uintptr_t starts[64];
            size_t sizes[64];
            int count = digest_masks(masks, starts, sizes);
            if (count < 0 || pc_digest_record_masks((int)ticks, starts, sizes, count)) {
                fail(peer, id, -32602, "digest masks: idle game, up to 64 masks: [address, positive size] or {path, size?, deref?} (a name that resolves)");
                return;
            }
        }
        if (!masks && (record || compare) && pc_digest_start(compare, (int)ticks)) {
            fail(peer, id, -32000, "digest: stop current run first; needs valid baseline/ranges and capacity");
            return;
        }
        if (!strcmp(action, "stop")) pc_digest_stop();
        pc_digest_result(result, (int)sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "record") || !strcmp(method, "replay")) {
        extern int pc_input_record_rpc(const char*), pc_input_replay_rpc(const char*);
        char file[1024] = "";
        const char* path = params ? member(params, "path") : NULL;
        const char* end = path ? value_end(path) : NULL;
        if (path && strncmp(path, "null", 4) &&
            (!end || *path != '"' || (size_t)(end - path) > sizeof file ||
             !string_value(path, file, sizeof file))) {
            fail(peer, id, -32602, "record/replay path must be a bounded string or null");
            return;
        }
        int status = !strcmp(method, "record") ? pc_input_record_rpc(file) : pc_input_replay_rpc(file);
        if (status) {
            fail(peer, id, -32000, "record/replay failed (exclusive modes; check path and recording format)");
            return;
        }
        snprintf(result, sizeof result, "{\"%s\":\"%s\"}", method, json_str(file));
        reply(peer, id, result);
    } else if (!strcmp(method, "heap")) {
        heap_method(peer, id, params, result, sizeof result);
    } else if (!strcmp(method, "asset_spans")) {
        /* Tests: every zone (ZND) and room (MPD) file through the reader's record translation (asset_catalog.c pc_asset_spans). */
        extern void pc_asset_spans_census(int* files, int* zone_spans, int* room_spans);
        int files, zone_spans, room_spans;
        pc_asset_spans_census(&files, &zone_spans, &room_spans);
        snprintf(result, sizeof result, "{\"files\":%d,\"zone_spans\":%d,\"room_spans\":%d}", files, zone_spans, room_spans);
        reply(peer, id, result);
    } else if (!strcmp(method, "snapshot")) {
        char action[32] = "save";
        if (params)
            string_value(member(params, "action"), action, sizeof action);
        if (!strcmp(action, "hash")) {
            /* Encoded (links as region and offset, as a state file holds them): two processes hash one game state alike wherever each
             * placed the heap, the port arena and the stack. raw: the bytes in place, which only one mapping hashes alike. */
            int raw = 0;
            if (params)
                bool_value(member(params, "raw"), &raw);
            int by_name = 0, used = pc_snapshot_hash(result, (int)sizeof result, !raw);
            if (params)
                bool_value(member(params, "images"), &by_name);
            if (by_name && used > 1 && used < (int)sizeof result && result[used - 1] == '}') {
                /* images: true: each image's digest by name too ("images_by_name"), which tells which one two states differ in */
                extern int pc_vram_images_json(char* out, int size);
                int head = snprintf(result + used - 1, sizeof result - (size_t)used + 1, ",\"images_by_name\":");
                int body = head > 0 ? pc_vram_images_json(result + used - 1 + head, (int)sizeof result - used + 1 - head - 1) : -1;
                if (body > 0)
                    snprintf(result + used - 1 + head + body, sizeof result - (size_t)(used - 1 + head + body), "}");
                else
                    result[used - 1] = '}', result[used] = 0;
            }
            reply(peer, id, result);
        } else if (!strcmp(action, "stale")) {
            int complete = 0, previewed = 0;
            const size_t stale = pc_snapshot_stale_links(&complete);
            const size_t heap_links = pc_snapshot_heap_links(&previewed);
            snprintf(result, sizeof result, "{\"stale\":%zu,\"heap_links\":%zu,\"complete\":%s}", stale, heap_links,
                complete && previewed ? "true" : "false");
            reply(peer, id, result);
        } else if (!strcmp(action, "kind")) {
            pc_snapshot_resume_kind(result, (int)sizeof result);
            reply(peer, id, result);
        } else if (!strcmp(action, "census")) {
            long long limit = 200, skip = 0;
            int pinned = 0;
            if (params) {
                number_value(member(params, "limit"), &limit);
                number_value(member(params, "skip"), &skip); /* (a page: the words listed after the first `skip`) */
                bool_value(member(params, "pinned"), &pinned);
            }
            pc_snapshot_census(result, (int)sizeof result, (int)skip, (int)limit, pinned);
            reply(peer, id, result);
        } else if (!strcmp(action, "ranges")) {
            long long dump = -1;
            char dump_path[512] = "";
            if (params) {
                number_value(member(params, "dump"), &dump);
                string_value(member(params, "path"), dump_path, sizeof dump_path);
            }
            pc_snapshot_ranges(result, (int)sizeof result, (int)dump, dump_path);
            reply(peer, id, result);
        } else if (!strcmp(action, "available")) {
            reply(peer, id, pc_snapshot_available() ? "{\"available\":true}" : "{\"available\":false}");
        } else if (!strcmp(action, "save") || !strcmp(action, "autosave")) {
            if (!pc_snapshot_available()) {
                fail(peer, id, -32000, "save states are unavailable in this process (see the log)");
                return;
            }
            if (!strcmp(action, "autosave"))
                snprintf(snapshot_path, sizeof snapshot_path, "%s", pc_snapshot_autosave_path());
            else if (!params || !string_value(member(params, "path"), snapshot_path, sizeof snapshot_path))
                snapshot_path[0] = 0;
            if (!snapshot_path[0] || !current_client || strlen(id) >= sizeof snapshot_id) {
                fail(peer, id, -32602, "snapshot save needs a path");
                return;
            }
            /* Taken by pc_rpc_poll once this request's handling is over (on
             * the game stack, between frames); the reply comes from there. */
            snapshot_client = current_client->peer;
            snapshot_pending = 1;
            snapshot_then = THEN_REPLY;
            snapshot_waits = !strcmp(action, "autosave");
            strcpy(snapshot_id, id);
        } else if (!strcmp(action, "mark") || !strcmp(action, "rewind")) {
            if (!pc_snapshot_available() || !current_client || strlen(id) >= sizeof mark_id) {
                fail(peer, id, -32000, "in-memory snapshots unavailable");
                return;
            }
            if (!paused || step_budget || mark_client || rewind_client || snapshot_client) {
                fail(peer, id, -32000, "mark/rewind needs an idle paused game");
                return;
            }
            if (action[0] == 'm')
                mark_client = current_client->peer, strcpy(mark_id, id);
            else
                rewind_client = current_client->peer, strcpy(rewind_id, id);
        } else
            fail(peer, id, -32602, "snapshot action: save, autosave, mark, rewind, hash or available");
    } else if (!strcmp(method, "reload")) {
        char target[32] = "engine";
        if (params && member(params, "target") &&
            (!string_value(member(params, "target"), target, sizeof target) ||
                (strcmp(target, "engine") && strcmp(target, "zig")))) {
            fail(peer, id, -32602, "reload target: engine or zig");
            return;
        }
        int zig = !strcmp(target, "zig");
        int (*request)(void) = zig ? pc_game_reload_request : pc_engine_reload_request;
        if (!request) {
            fail(peer, id, -32000, zig ? "Zig reload is unavailable in this build" :
                "reload needs the engine library build (pc/run-game.sh --reload)");
            return;
        }
        if (!current_client || strlen(id) >= sizeof reload_id || reload_client || reload_wanted()) {
            fail(peer, id, -32000, reload_client || reload_wanted() ? "a reload is already pending" : "reload: request id too long");
            return;
        }
        if (snapshot_pending || mark_client || rewind_client || rewound_client || bench_restart_pending()) {
            fail(peer, id, -32000, "reload: a save state or rewind is pending");
            return;
        }
        if (!request()) {
            fail(peer, id, -32000, "reload is unavailable");
            return;
        }
        reload_zig = zig;
        reload_client = current_client->peer;
        strcpy(reload_id, id); /* the host swaps at vsync after this poll returns */
    } else if (!strcmp(method, "device_lose")) {
        /* Tests: the Vulkan device taken as lost (vk_device_lost), as a driver fault does: rendering stops and the
         * game's own handling runs (a message, the session saved, a restart; boot_window.c). */
        extern void vk_device_lost(const char*) __attribute__((weak));
        if (!vk_device_lost) {
            fail(peer, id, -32000, "no Vulkan device");
            return;
        }
        vk_device_lost("RPC device_lose");
        reply(peer, id, "{\"lost\":true}");
    } else if (!strcmp(method, "restart")) {
        if (!pc_snapshot_available() || !current_client || strlen(id) >= sizeof snapshot_id) {
            fail(peer, id, -32000, "restart needs save states (see the log)");
            return;
        }
        /* paused: the new process stays paused (tests); else it runs on. */
        int keep_paused = 0;
        char from[1024] = "", why[256];
        if (params)
            bool_value(member(params, "paused"), &keep_paused);
        if (params && string_value(member(params, "snapshot"), from, sizeof from) && from[0]) {
            char result[1200];
            if (!pc_snapshot_check(from, why, (int)sizeof why)) {
                fail(peer, id, -32000, why);
                return;
            }
            snprintf(result, sizeof result, "{\"restarting\":\"%s\",\"vsync\":%u}", json_str(from), pc_vsync_count());
            reply(peer, id, result);
            restart_from(from, keep_paused);
            return;
        }
        restart_paused = keep_paused;
        snprintf(snapshot_path, sizeof snapshot_path, "%s", pc_snapshot_autosave_path());
        snapshot_client = current_client->peer;
        snapshot_pending = 1;
        snapshot_then = THEN_RESTART;
        snapshot_waits = 1;
        strcpy(snapshot_id, id);
    } else if (!strcmp(method, "wait")) {
        long long timeout = 1000;
        if (params && number_value(member(params, "timeout_ms"), &n))
            timeout = n < 0 ? 0 : n > 60000 ? 60000 : n;
        if (!current_client || strlen(id) >= sizeof current_client->wait_id) {
            fail(peer, id, -32602, "wait: request id too long");
            return;
        }
        current_client->waiting = 1;
        current_client->wait_until = rpc_now_ms() + timeout;
        strcpy(current_client->wait_id, id);
        serve_waiters(); /* at once when the game is paused already */
    } else if (!strcmp(method, "pause")) {
        int value = 1;
        if (params)
            bool_value(member(params, "paused"), &value);
        paused = value;
        step_budget = 0;
        reply(peer, id, paused ? "{\"paused\":true}" : "{\"paused\":false}");
    } else if (!strcmp(method, "focus")) {
        extern void pc_window_test_focus(int) __attribute__((weak));
        int value = -1;
        const char* member_value = params ? member(params, "focused") : NULL;
        if (member_value && strncmp(skip(member_value), "null", 4))
            bool_value(member_value, &value);
        if (!pc_window_test_focus) {
            fail(peer, id, -32000, "no window");
            return;
        }
        pc_window_test_focus(value);
        reply(peer, id, "{}");
    } else if (!strcmp(method, "step")) {
        if (!params || !number_value(member(params, "vsyncs"), &n) || n < 1 || n > 100000) {
            fail(peer, id, -32602, "step needs vsyncs 1..100000");
            return;
        }
        paused = 1;
        step_budget = (long)n;
        snprintf(result, sizeof result, "{\"until_vsync\":%u}", pc_vsync_count() + (unsigned)n);
        reply(peer, id, result);
    } else if (!strcmp(method, "input")) {
        unsigned mask;
        double stick[2], trig[2];
        int has_stick = params && pair_value(member(params, "right_stick"), stick);
        n = 2;
        if (params)
            number_value(member(params, "vsyncs"), &n);
        if (params && pair_value(member(params, "left_stick"), stick)) {
            /* The left stick for N vsyncs (analog movement, analog_move.c). */
            if (n < 1) {
                fail(peer, id, -32602, "bad vsyncs");
                return;
            }
            for (int k = 0; k < 2; k++)
                left_hold[k] = (float)(stick[k] < -1 ? -1 : stick[k] > 1 ? 1 : stick[k]);
            left_vsyncs = (long)n;
            if (!has_stick && !member(params, "buttons") && !member(params, "triggers")) {
                snprintf(result, sizeof result, "{\"left_stick\":[%g,%g],\"vsyncs\":%lld}", left_hold[0],
                    left_hold[1], n);
                reply(peer, id, result);
                return;
            }
        }
        if (params && pair_value(member(params, "triggers"), trig)) {
            if (n < 1) {
                fail(peer, id, -32602, "bad vsyncs");
                return;
            }
            for (int k = 0; k < 2; k++)
                trigger_hold[k] = (float)(trig[k] < 0 ? 0 : trig[k] > 1 ? 1 : trig[k]);
            trigger_vsyncs = (long)n;
            if (!has_stick && !member(params, "buttons")) {
                snprintf(result, sizeof result, "{\"triggers\":[%g,%g],\"vsyncs\":%lld}", trigger_hold[0],
                    trigger_hold[1], n);
                reply(peer, id, result);
                return;
            }
        }
        if (has_stick) {
            /* The right stick for N vsyncs (the camera, camera_stick.c);
             * buttons are optional with it. */
            if (n < 1) {
                fail(peer, id, -32602, "bad vsyncs");
                return;
            }
            for (int k = 0; k < 2; k++)
                stick_hold[k] = (float)(stick[k] < -1 ? -1 : stick[k] > 1 ? 1 : stick[k]);
            stick_vsyncs = (long)n;
            if (!member(params, "buttons")) {
                snprintf(result, sizeof result, "{\"right_stick\":[%g,%g],\"vsyncs\":%lld}", stick_hold[0],
                    stick_hold[1], n);
                reply(peer, id, result);
                return;
            }
        }
        if (!params || !parse_buttons(member(params, "buttons"), &mask)) {
            fail(peer, id, -32602, "input needs buttons (name or list of names) or right_stick [x, y]");
            return;
        }
        int slot = 0;
        while (slot < 16 && holds[slot].vsyncs > 0)
            ++slot;
        if (slot == 16 || n < 1) {
            fail(peer, id, -32000, "too many held inputs or bad vsyncs");
            return;
        }
        holds[slot].mask = mask;
        holds[slot].vsyncs = (long)n;
        snprintf(result, sizeof result, "{\"mask\":%u,\"vsyncs\":%lld}", mask, n);
        reply(peer, id, result);
    } else if (!strcmp(method, "camera_stick")) {
        /* The right-stick camera (camera_stick.c): settings and state. */
        static const struct {
            const char* key;
            int* ints;
            float* floats;
        } keys[] = {
            { "enabled", &pc_camera_stick, NULL }, { "speed", NULL, &pc_camera_stick_speed },
            { "deadzone", NULL, &pc_camera_stick_deadzone }, { "curve", NULL, &pc_camera_stick_curve },
            { "invert_x", &pc_camera_stick_invert_x, NULL }, { "invert_y", &pc_camera_stick_invert_y, NULL },
            { "zoom", &pc_camera_stick_zoom, NULL }, { "zoom_speed", NULL, &pc_camera_stick_zoom_speed },
            { "zoom_min", NULL, &pc_camera_stick_zoom_min }, { "zoom_max", NULL, &pc_camera_stick_zoom_max },
            { "zoom_pitch", NULL, &pc_camera_stick_zoom_pitch },
            { "collision", &pc_camera_stick_collision, NULL }, { "r3_reset", &pc_camera_stick_r3, NULL },
            { "idle_reset", NULL, &pc_camera_stick_idle_reset }, { "keys", &pc_camera_stick_keys, NULL },
            { "action_release", NULL, &pc_camera_stick_action_release },
            { "action_camera", &pc_action_camera, NULL }, { "action_camera_margin", NULL, &pc_action_camera_margin },
            { "action_camera_size", NULL, &pc_action_camera_size }, { "action_camera_ease", NULL, &pc_action_camera_ease },
            { "action_camera_room", NULL, &pc_action_camera_room }, { "action_camera_effects", &pc_action_camera_effects, NULL },
        };
        for (size_t i = 0; params && i < sizeof keys / sizeof *keys; i++) {
            const char* v = member(params, keys[i].key);
            double real;
            int flag;
            if (!v)
                continue;
            if (keys[i].ints && bool_value(v, &flag))
                *keys[i].ints = flag;
            else if (real_value(v, &real)) {
                if (keys[i].ints)
                    *keys[i].ints = (int)real;
                else
                    *keys[i].floats = (float)real;
            }
        }
        {
            /* menus: the camera_stick_menus list ("none": nowhere; "default"). */
            char list[256];
            if (params && string_value(member(params, "menus"), list, sizeof list)
                && pc_camera_stick_menus_set(strcmp(list, "default") ? list : pc_camera_stick_menus_default)) {
                fail(peer, id, -32602, "camera_stick menus: unknown menu name (camera_stick.h)");
                return;
            }
        }
        char action[32] = "";
        if (params)
            string_value(member(params, "action"), action, sizeof action);
        if (!strcmp(action, "reset"))
            pc_camera_stick_reset();
        pc_camera_stick_json(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "actor_body")) {
        /* Every actor's body as last drawn: its feet (world units, y down) and the middle of each bone's vertices from them. */
        struct pc_dev_actor list[17];
        int count = pc_dev_actors ? pc_dev_actors(list, 17) : 0, used = snprintf(result, sizeof result, "{\"bodies\":["), told = 0;
        for (int i = 0; i < count; i++) {
            static struct pc_dev_body body;
            if (!pc_dev_actor_body || !pc_dev_actor_body(list[i].slot, &body) || used + body.points * 40 + 200 > (int)sizeof result)
                continue;
            used += snprintf(result + used, sizeof result - (size_t)used, "%s{\"slot\":%d,\"feet\":[%.2f,%.2f,%.2f],\"points\":[", told++ ? "," : "",
                list[i].slot, list[i].pos[0], list[i].pos[1], list[i].pos[2]);
            for (int p = 0; p < body.points; p++)
                used += snprintf(result + used, sizeof result - (size_t)used, "%s[%.1f,%.1f,%.1f]", p ? "," : "", body.point[p][0],
                    body.point[p][1], body.point[p][2]);
            used += snprintf(result + used, sizeof result - (size_t)used, "]}");
        }
        snprintf(result + used, sizeof result - (size_t)used, "]}");
        reply(peer, id, result);
    } else if (!strcmp(method, "camera_eye")) {
        /* The eye view (camera_stick.c "the eye view"; a plugin's, rood.follow_camera.eye): its settings (any field of
         * pc_camera_eye; a plugin that owns it sets them again on its next tick) and its state. */
        pc_camera_eye c;
        pc_camera_eye_get(&c);
        static const struct {
            const char* key;
            size_t offset;
        } fields[] = { { "up", offsetof(pc_camera_eye, up) }, { "forward", offsetof(pc_camera_eye, forward) },
            { "fov", offsetof(pc_camera_eye, fov) }, { "bob", offsetof(pc_camera_eye, bob) },
            { "smoothing", offsetof(pc_camera_eye, smoothing) }, { "body_lag", offsetof(pc_camera_eye, body_lag) },
            { "pitch_up", offsetof(pc_camera_eye, pitch_up) }, { "pitch_down", offsetof(pc_camera_eye, pitch_down) },
            { "turn_speed", offsetof(pc_camera_eye, turn_speed) }, { "radius", offsetof(pc_camera_eye, radius) },
            { "near", offsetof(pc_camera_eye, near) }, { "ease_in", offsetof(pc_camera_eye, ease_in) },
            { "ease_out", offsetof(pc_camera_eye, ease_out) }, { "head_depth", offsetof(pc_camera_eye, head_depth) } };
        int changed = 0, flag;
        double real;
        for (size_t i = 0; params && i < sizeof fields / sizeof *fields; i++)
            if (real_value(member(params, fields[i].key), &real))
                *(float*)((char*)&c + fields[i].offset) = (float)real, changed = 1;
        if (params && bool_value(member(params, "engaged"), &flag))
            c.engaged = flag, changed = 1;
        if (params && bool_value(member(params, "hide_head"), &flag))
            c.hide_head = flag, changed = 1;
        if (changed)
            pc_camera_eye_set(&c);
        pc_camera_eye_json(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "camera_options")) {
        /* Map panning, the map's stick and triggers (0 Modern, 1 Original; ui/map_pad.h) and
         * first-person up/down (MENU5, BATTLE vs_field_updateFirstPersonCamera). */
        int flag;
        if (params && bool_value(member(params, "map_invert"), &flag))
            pc_qol_map_invert = flag;
        if (params && number_value(member(params, "map_controls"), &n) && n >= 0 && n <= 1)
            pc_qol_map_controls = (int)n;
        if (params && bool_value(member(params, "fp_invert_y"), &flag))
            pc_qol_fp_invert_y = flag;
        snprintf(result, sizeof result, "{\"map_invert\":%d,\"map_controls\":%d,\"fp_invert_y\":%d}",
            pc_qol_map_invert != 0, pc_qol_map_controls, pc_qol_fp_invert_y != 0);
        reply(peer, id, result);
    } else if (!strcmp(method, "rumble")) {
        /* The gamepad's motors (boot_gamepad.c): {reset: true} clears; replies the game's actuator bytes and the
         * SDL motor values last sent (the recording backend without a gamepad). */
        extern void pc_controller_rumble_state(unsigned out[5]) __attribute__((weak));
        extern void pc_controller_rumble_reset(void) __attribute__((weak));
        int flag;
        unsigned r[5] = { 0 };
        if (!pc_controller_rumble_state) {
            fail(peer, id, -32000, "no gamepad layer");
            return;
        }
        if (params && bool_value(member(params, "reset"), &flag) && flag)
            pc_controller_rumble_reset();
        pc_controller_rumble_state(r);
        snprintf(result, sizeof result, "{\"small\":%u,\"large\":%u,\"low\":%u,\"high\":%u,\"calls\":%u}", r[0],
            r[1], r[2], r[3], r[4]);
        reply(peer, id, result);
    } else if (!strcmp(method, "button_roles")) {
        /* Circle and Cross exchanged by the game's context (button_roles.c). */
        int flag;
        if (!pc_button_roles_json) {
            fail(peer, id, -32000, "button_roles needs the battle build");
            return;
        }
        if (params && bool_value(member(params, "confirm_cross"), &flag))
            pc_qol_confirm_cross = flag;
        if (params && bool_value(member(params, "field_cross_attack"), &flag))
            pc_qol_field_cross_attack = flag;
        if (params && bool_value(member(params, "symbol_exceptions"), &flag))
            pc_button_roles_symbol_exceptions(flag);
        pc_button_roles_json(result);
        reply(peer, id, result);
    } else if (!strcmp(method, "battle_targets")) {
        /* The battle's target list and its plugin hooks (battle_targeting.c, rood.battle): the list, action mode, counts. */
        if (!pc_battle_targets_json) {
            fail(peer, id, -32000, "battle_targets needs the battle build");
            return;
        }
        if (pc_battle_targets_json(result, sizeof result) < 0) {
            fail(peer, id, -32000, "battle_targets: the reply is too long");
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "fail_actor_textures")) {
        /* A test's: {who: "others" | "ashley" | "none"} every actor texture load of the records but Ashley's, of his, or none fails
         * from now on, as a file that does not decode would (enemy_spawn.c pc_actor_textures_fail). */
        extern void pc_actor_textures_fail(int) __attribute__((weak));
        char who[16] = "";
        string_value(member(params, "who"), who, sizeof who);
        int mask = !strcmp(who, "others") ? 2 : !strcmp(who, "ashley") ? 1 : !strcmp(who, "none") ? 0 : -1;
        if (mask < 0 || !pc_actor_textures_fail) {
            fail(peer, id, -32602, "who: \"others\", \"ashley\" or \"none\"");
            return;
        }
        pc_actor_textures_fail(mask);
        reply(peer, id, "{\"ok\":true}");
    } else if (!strcmp(method, "spawn_enemy")) {
        /* Training spawns (enemy_spawn.c): {entry, cell: [x, z] | position: [x, z], facing, passive, slot, fail_texture} spawns bestiary
         * entry `entry` (0-77) into the current room from the free field ({zone, record} in place of entry: that zone's enemy
         * record, MAP/Z<zone>U<record>.ZUD, a boss's or a part's that no entry names; fail_texture, a test's: its texture
         * load fails as a file that does not decode would); {action: "status"} the job, {action: "table"}
         * the bestiary table (entry -> ZONExxx.ZND record yy, MAP/ZxxxUyy.ZUD, the record's stats); {action: "remove",
         * slot} removes the actor in the slot the game's way at the next free-field frame. */
        extern int pc_enemy_spawn_json(int, char*, int) __attribute__((weak));
        extern int pc_enemy_spawn_request(int, const int[2], const int[2], int, int, int, int, char*, int) __attribute__((weak));
        static char table[96 * 1024];
        char action[16] = "", why[200] = "";
        if (!pc_enemy_spawn_json) {
            fail(peer, id, -32000, "spawn_enemy needs the battle build");
            return;
        }
        if (params)
            string_value(member(params, "action"), action, sizeof action);
        if (!strcmp(action, "remove")) {
            extern int pc_enemy_spawn_remove(int, char*, int) __attribute__((weak));
            long long which = 0;
            if (!pc_enemy_spawn_remove || !number_value(member(params, "slot"), &which) || !pc_enemy_spawn_remove((int)which, why, sizeof why)) {
                fail(peer, id, -32602, why[0] ? why : "remove needs slot");
                return;
            }
            snprintf(result, sizeof result, "{\"removing\":%lld}", which);
            reply(peer, id, result);
            return;
        }
        if (!strcmp(action, "table") || !strcmp(action, "status")) {
            if (pc_enemy_spawn_json(!strcmp(action, "table"), table, sizeof table) < 0) {
                fail(peer, id, -32000, "spawn_enemy: the reply is too long");
                return;
            }
            reply(peer, id, table);
            return;
        }
        long long entry = -1, number, zone = -1, record = -1;
        int cell[2] = { -1, 0 }, place[2] = { 0, 0 }, has_place = 0, passive = 0, facing = -1, slot = 0;
        if (params && number_value(member(params, "zone"), &zone) && number_value(member(params, "record"), &record)) {
            extern int pc_enemy_spawn_zone_entry(int, int, char*, int) __attribute__((weak));
            if (!pc_enemy_spawn_zone_entry || (entry = pc_enemy_spawn_zone_entry((int)zone, (int)record, why, sizeof why)) < 0) {
                fail(peer, id, -32602, why[0] ? why : "no zone records in this build");
                return;
            }
        } else if (!params || !number_value(member(params, "entry"), &entry)) {
            fail(peer, id, -32602, "spawn_enemy needs entry, or zone and record (or action status/table)");
            return;
        }
        const char* pair[2] = { member(params, "cell"), member(params, "position") };
        for (int k = 0; k < 2; k++) {
            if (!pair[k] || *pair[k] != '[')
                continue;
            const char* at = pair[k] + 1;
            int v[2];
            for (int i = 0; i < 2; i++) {
                while (*at == ' ' || *at == ',')
                    at++;
                v[i] = (int)strtol(at, (char**)&at, 10);
            }
            if (k == 0)
                cell[0] = v[0], cell[1] = v[1];
            else
                place[0] = v[0], place[1] = v[1], has_place = 1;
        }
        if (number_value(member(params, "facing"), &number))
            facing = (int)number;
        if (number_value(member(params, "slot"), &number))
            slot = (int)number;
        bool_value(member(params, "passive"), &passive);
        int got = pc_enemy_spawn_request((int)entry, cell, place, has_place, facing, passive, slot, why, sizeof why);
        int fail_texture = 0; /* (a test's: the spawn's texture load fails, as a file that does not decode would) */
        extern void pc_enemy_spawn_fail_texture(void) __attribute__((weak));
        if (got && bool_value(member(params, "fail_texture"), &fail_texture) && fail_texture && pc_enemy_spawn_fail_texture)
            pc_enemy_spawn_fail_texture();
        if (!got) {
            fail(peer, id, -32602, why);
            return;
        }
        snprintf(result, sizeof result, "{\"queued\":true,\"slot\":%d}", got);
        reply(peer, id, result);
    } else if (!strcmp(method, "weapon_slots")) {
        /* The QoL weapon slots (weapon_slots.c): the option and the state. */
        int flag;
        if (!pc_weapon_slots_json) {
            fail(peer, id, -32000, "weapon_slots needs the battle build");
            return;
        }
        if (params && bool_value(member(params, "enabled"), &flag))
            pc_qol_weapon_slots = flag;
        if (params && number_value(member(params, "name_ticks"), &n)) {
            extern int pc_qol_weapon_slots_name_ticks; /* project_settings.cpp */
            pc_qol_weapon_slots_name_ticks = n < 1 ? 1 : n > 3600 ? 3600 : (int)n;
        }
        pc_weapon_slots_json(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "gim_text")) {
        /* GIM pictures as real text (gim_text.cpp): replies {drawn}, the pictures' lines drawn as carriers so far (the fill, size, small capitals and the
         * pictures typography are the graphics keys gim_text_*; tests). */
        extern unsigned pc_gim_text_drawn __attribute__((weak));
        char text[96];
        snprintf(text, sizeof text, "{\"drawn\":%u}", &pc_gim_text_drawn ? pc_gim_text_drawn : 0u);
        reply(peer, id, text);
    } else if (!strcmp(method, "weather")) {
        /* Starts the room's weather of kind 0..4 as the room's script command does (BATTLE vs_field_setRoomWeather: the room needs its
         * weather section); 1 rain, 2 snow, 3 motes, 4 falling particles. */
        extern void vs_field_setRoomWeather(int) __attribute__((weak));
        if (!vs_field_setRoomWeather || !params || !number_value(member(params, "kind"), &n) || n < 0 || n > 4) {
            fail(peer, id, -32602, "weather needs the battle build and kind 0..4");
            return;
        }
        vs_field_setRoomWeather((int)n);
        reply(peer, id, "{\"ok\":true}");
    } else if (!strcmp(method, "action")) {
        /* The player's action driver (action_driver.c): {capture: true} arms the capture of menu-driven actions (one state per
         * kind of action), {capture: false} stops it; {id: N} starts action N with the captured state of its kind, in the
         * battle loop's next free frame (accepted: false when no such state was captured); {id: N, actor: A} starts it for actor A
         * by the game's own entry for an actor's action (the base attack's, the enemies' abilities'), with no state, from the entry of
         * the actor's ability table that carries it (carried: false, one with no sequence of its own when it carries none: an
         * effect whose cues come from its carrier's own sequence, as Bloody Sin's do, then waits for them and does not end);
         * {save: path}, {load: path} the captured states. A refused id says why (why: "", when not refused). */
        extern int pc_action_kind(int) __attribute__((weak));
        extern int pc_action_unused(int) __attribute__((weak));
        extern const char* pc_action_actor_refusal(int, int, int*) __attribute__((weak));
        int flag, accepted = 1, exact = 1, carried = 0;
        const char* why = NULL;
        if (!pc_action_kind) {
            fail(peer, id, -32000, "action needs the battle build");
            return;
        }
        if (params && bool_value(member(params, "capture"), &flag))
            action_armed = flag;
        char path[512];
        if (params && string_value(member(params, "save"), path, sizeof path) && !action_file(path, 1)) {
            fail(peer, id, -32000, "action save: cannot write the file");
            return;
        }
        if (params && string_value(member(params, "load"), path, sizeof path) && !action_file(path, 0)) {
            fail(peer, id, -32000, "action load: cannot read the file");
            return;
        }
        long long who;
        if (params && number_value(member(params, "id"), &n) && number_value(member(params, "actor"), &who)) {
            /* by the game's own start of an actor's action (vs_battle_beginActorActionSelection: the base attack's, the actor commands' that run the enemies'
             * abilities): no captured state; any actor, any action but an unused slot of the table */
            why = n < 0 || n >= 256 || who < 0 || who >= 16 ? "the id is 0..255 and the actor 0..15"
                                                             : pc_action_actor_refusal((int)who, (int)n, &carried);
            accepted = why == NULL;
            if (accepted)
                action_pending = (int)n, action_actor = (int)who;
        } else if (params && number_value(member(params, "id"), &n)) {
            int key = n >= 0 && n < 256 ? pc_action_kind((int)n) : -1;
            accepted = pc_action_host_serving(key, (int)n) >= 0;
            if (key >= 0 && pc_action_unused((int)n))
                accepted = 0, why = "an unused slot of the action table (no hits, no actor carries it): the game never starts it";
            else if (!accepted)
                why = "no state of its kind was captured";
            exact = accepted && action_store[key].have;
            if (accepted)
                action_pending = (int)n;
        }
        {
            char keys[PC_ACTION_KEYS * 48 + 4];
            int used = 0;
            for (int k = 0; k < PC_ACTION_KEYS; k++)
                if (action_store[k].have)
                    used += snprintf(keys + used, sizeof keys - (size_t)used, "%s{\"key\":%d,\"entry\":%d,\"mode\":%d,\"menu\":%d}",
                        used ? "," : "", k, action_store[k].kind, action_store[k].mode, action_store[k].menu);
            keys[used] = 0;
            snprintf(result, sizeof result,
                "{\"accepted\":%s,\"exact\":%s,\"carried\":%s,\"why\":\"%s\",\"kinds_captured\":%d,\"keys\":[%s],\"pending\":%d,"
                "\"started\":%d}",
                accepted ? "true" : "false", exact ? "true" : "false", carried ? "true" : "false", why ? json_str(why) : "",
                action_kinds, keys, action_pending, action_started);
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "skip_charging")) {
        /* Battle charging skip (charge_skip.c, charge_skip.inc). */
        extern int pc_qol_skip_charging, pc_qol_skip_charging_who; /* project_settings.cpp */
        extern int pc_charge_skip_kinds; /* charge_skip.c */
        extern void pc_charge_skip_stats(char*, int, int);
        char name[16] = "";
        int reset = 0, flag;
        if (params && number_value(member(params, "mode"), &n) && n >= 0 && n <= 1)
            pc_qol_skip_charging = (int)n;
        else if (params && string_value(member(params, "mode"), name, sizeof name)) {
            if (strcmp(name, "off") && strcmp(name, "skip")) {
                fail(peer, id, -32602, "skip_charging mode: 0, 1, off or skip");
                return;
            }
            pc_qol_skip_charging = name[0] == 's';
        }
        if (params && number_value(member(params, "who"), &n) && n >= 0 && n <= 1)
            pc_qol_skip_charging_who = (int)n;
        else if (params && string_value(member(params, "who"), name, sizeof name)) {
            if (strcmp(name, "mine") && strcmp(name, "all")) {
                fail(peer, id, -32602, "skip_charging who: 0, 1, mine or all");
                return;
            }
            pc_qol_skip_charging_who = name[0] == 'a';
        }
        if (params && number_value(member(params, "kinds"), &n) && n >= 0 && n <= 15)
            pc_charge_skip_kinds = (int)n;
        extern float pc_qol_skip_charging_name; /* project_settings.cpp */
        double seconds;
        if (params && real_value(member(params, "name"), &seconds) && seconds >= 0 && seconds <= 2)
            pc_qol_skip_charging_name = (float)seconds;
        extern float pc_qol_skip_charging_hold_mine, pc_qol_skip_charging_hold_enemy; /* project_settings.cpp */
        if (params && real_value(member(params, "hold_mine"), &seconds) && seconds >= 0 && seconds <= 10)
            pc_qol_skip_charging_hold_mine = (float)seconds;
        if (params && real_value(member(params, "hold_enemy"), &seconds) && seconds >= 0 && seconds <= 10)
            pc_qol_skip_charging_hold_enemy = (float)seconds;
        extern int pc_charge_skip_pump __attribute__((weak)); /* charge_skip.inc (battle builds) */
        if (params && bool_value(member(params, "pump"), &flag) && &pc_charge_skip_pump)
            pc_charge_skip_pump = flag;
        if (params && number_value(member(params, "pin"), &n)) {
            extern void pc_charge_skip_pin(int, int);
            pc_charge_skip_pin(n >= 0, n >= 0 ? (int)n : 0);
        }
        if (params)
            bool_value(member(params, "reset"), &reset);
        pc_charge_skip_stats(result, sizeof result, reset);
        reply(peer, id, result);
    } else if (!strcmp(method, "fast_travel")) {
        /* Fast travel (fast_travel.c, fast_travel_rules.c pc_ft_json). */
        static pc_ft_report report;
        const char* set = params ? member(params, "set") : NULL;
        int flag, audit = 0, press = 0;
        double real;
        if (!pc_fast_travel_report) {
            fail(peer, id, -32000, "fast_travel needs the battle build");
            return;
        }
        if (set) {
            char name[16] = "";
            if (bool_value(member(set, "enabled"), &flag))
                pc_qol_fast_travel = flag;
            if (number_value(member(set, "cost"), &n) && n >= 0 && n < PC_FT_COST_MODES)
                pc_qol_fast_travel_cost = (int)n;
            else if (string_value(member(set, "cost"), name, sizeof name)) {
                int k;
                for (k = 0; k < PC_FT_COST_MODES && strcmp(name, pc_ft_cost_names[k]); k++)
                    ;
                if (k == PC_FT_COST_MODES) {
                    fail(peer, id, -32602, "fast_travel cost: 0..3 or free, flat, scaled, game");
                    return;
                }
                pc_qol_fast_travel_cost = k;
            }
            if (number_value(member(set, "flat"), &n) && n >= 0 && n <= PC_FT_COST_MAX)
                pc_qol_fast_travel_flat = (int)n;
            if (real_value(member(set, "scale"), &real) && real >= 0 && real <= 10)
                pc_qol_fast_travel_scale = (float)real;
            if (bool_value(member(set, "prompt"), &flag))
                pc_qol_fast_travel_prompt = flag;
            /* the prompt's place: anchor 0..8, offsets in fractions of the picture, size */
            if (number_value(member(set, "prompt_anchor"), &n) && n >= 0 && n <= 8)
                pc_qol_fast_travel_prompt_anchor = (int)n;
            if (real_value(member(set, "prompt_offset_x"), &real) && real >= -1 && real <= 1)
                pc_qol_fast_travel_prompt_offset_x = (float)real;
            if (real_value(member(set, "prompt_offset_y"), &real) && real >= -1 && real <= 1)
                pc_qol_fast_travel_prompt_offset_y = (float)real;
            if (real_value(member(set, "prompt_scale"), &real) && real >= 0.1 && real <= 4)
                pc_qol_fast_travel_prompt_scale = (float)real;
            if (real_value(member(set, "prompt_seconds"), &real) && real > 0 && real <= 10)
                pc_qol_fast_travel_prompt_seconds = (float)real;
            /* its look (as the settings qol_fast_travel_prompt_backdrop, _size, _stroke) */
            if (bool_value(member(set, "prompt_backdrop"), &flag))
                pc_qol_fast_travel_prompt_backdrop = flag;
            if (real_value(member(set, "prompt_size"), &real) && real >= 4 && real <= 96)
                pc_qol_fast_travel_prompt_size = (float)real;
            if (real_value(member(set, "prompt_stroke"), &real) && real >= 0 && real <= 20)
                pc_qol_fast_travel_prompt_stroke = (float)real;
        }
        if (params && bool_value(member(params, "press"), &press) && press && pc_fast_travel_press)
            pc_fast_travel_press();
        if (params)
            bool_value(member(params, "audit"), &audit);
        pc_fast_travel_report(&report, audit);
        if (pc_ft_json(&report, result, (int)sizeof result) < 0) {
            fail(peer, id, -32000, "fast_travel: the report does not fit");
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "save_safe")) {
        /* {}: whether the game can be saved now and why not (save_safe.c): {ok, code, field_code (the field a menu is open
         * over), hostiles, room, save_point, autosave (how many files the one asked for and not yet written may use, 0 none), kinds (the room's state), changes (what makes it
         * "mechanisms"), supported (what a save records of it)}. */
        if (!pc_save_safe_json || pc_save_safe_json(result, (int)sizeof result) < 0) {
            fail(peer, id, -32000, "save_safe needs the battle build");
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "ui_menu")) {
        /* Modern menus (pc/src/ui): {modern} sets ui_menus; the shell's state. */
        int flag;
        if (!pc_ui_menu_active) {
            fail(peer, id, -32000, "ui_menu needs the battle build");
            return;
        }
        if (params && bool_value(member(params, "modern"), &flag))
            pc_ui_menus = flag;
        /* {model_heap_extra: bytes, at most 1 GB}: the Ashley model's heap check asks for this much more (more than
         * the heap's reservation plays a heap that cannot grow enough; ashley_bridge.c) */
        extern int pc_ui_ashley_heap_extra __attribute__((weak));
        if (params && number_value(member(params, "model_heap_extra"), &n) && &pc_ui_ashley_heap_extra)
            pc_ui_ashley_heap_extra = n < 0 ? 0 : n > (1 << 30) ? (1 << 30) : (int)n;
        /* {pointer: {x, y, click, right, wheel, down, middle, shift}}: the next
         * drawn frame's pointer in layout units (hit tests as a moved mouse;
         * down: the left button held, middle: the middle one, drags; shift:
         * Shift held; ui_draw.cpp) */
        const char* pointer = params ? member(params, "pointer") : NULL;
        if (pointer) {
            double x = -1, y = -1, wheel = 0;
            int click = 0, right = 0, down = 0, middle = 0, shift = 0;
            real_value(member(pointer, "x"), &x);
            real_value(member(pointer, "y"), &y);
            real_value(member(pointer, "wheel"), &wheel);
            bool_value(member(pointer, "click"), &click);
            bool_value(member(pointer, "right"), &right);
            bool_value(member(pointer, "down"), &down);
            bool_value(member(pointer, "middle"), &middle);
            bool_value(member(pointer, "shift"), &shift);
            pc_ui_draw_pointer((float)x, (float)y, click, right, (float)wheel, down, middle, shift);
        }
        /* {score_tune: {key, index, value} | {reset: true}}: the Score screen's theme group over the file
         * (ui/ui_theme.cpp ui::score_tune; key "row_h", or a rect's end "wide.titles_list" with index 0 / 1) */
        extern int pc_ui_score_tune(const char* key, int index, double value) __attribute__((weak));
        const char* tune = params ? member(params, "score_tune") : NULL;
        if (tune && pc_ui_score_tune) {
            char key[64];
            double value = 0;
            long long index = 0;
            int reset = 0;
            if (bool_value(member(tune, "reset"), &reset) && reset) {
                pc_ui_score_tune(NULL, 0, 0);
            } else if (!string_value(member(tune, "key"), key, sizeof key) || !real_value(member(tune, "value"), &value)
                || (number_value(member(tune, "index"), &index), !pc_ui_score_tune(key, (int)index, value))) {
                fail(peer, id, -32602, "score_tune needs a known key (and index for a rect) and a value");
                return;
            }
        }
        /* {text, key}: the Workshop's name field, as typed on the keyboard (ui/ui_workshop.cpp) */
        extern void pc_ui_workshop_text(const char* utf8) __attribute__((weak));
        extern void pc_ui_workshop_key(int key) __attribute__((weak));
        char typed[128];
        if (params && string_value(member(params, "text"), typed, sizeof typed) && pc_ui_workshop_text)
            pc_ui_workshop_text(typed);
        if (params && string_value(member(params, "key"), typed, sizeof typed) && pc_ui_workshop_key) {
            static const char* const keys[] = { "backspace", "delete", "left", "right", "home", "end", "enter",
                "escape" };
            for (int k = 0; k < (int)(sizeof keys / sizeof keys[0]); ++k)
                if (!strcmp(typed, keys[k]))
                    pc_ui_workshop_key(k);
        }
        /* {reequip: true}: tests re-equip the equipped weapon and shield from their records
         * (ui/workshop_bridge.c pc_ui_workshop_debug_reequip; only with no menu open) */
        extern int pc_ui_workshop_debug_reequip(void) __attribute__((weak));
        if (params && bool_value(member(params, "reequip"), &flag) && flag && pc_ui_workshop_debug_reequip
            && pc_ui_workshop_debug_reequip() < 0) {
            fail(peer, id, -32000, "reequip: a menu is open");
            return;
        }
        pc_ui_shell_json(result, sizeof result);
        /* backdrop_kept: the presenter holds a picture of the world for the Ashley tab's model view
         * (gl_present.c / vk_present.c "The modern menu's backdrop") */
        extern int pc_gl_menu_backdrop_kept(void) __attribute__((weak));
        extern int pc_vk_menu_backdrop_kept(void) __attribute__((weak));
        extern void pc_ui_ashley_backdrop_built(int* kept, int* need); /* ui/ashley_bridge.c */
        size_t len = strlen(result);
        if (len > 1 && result[len - 1] == '}' && len + 160 < sizeof result) {
            /* (only the active presenter keeps one) */
            int kept = (pc_gl_menu_backdrop_kept && pc_gl_menu_backdrop_kept() != 0)
                    || (pc_vk_menu_backdrop_kept && pc_vk_menu_backdrop_kept() != 0);
            int built_kept, built_need;
            pc_ui_ashley_backdrop_built(&built_kept, &built_need);
            /* at_rest: the last drawn frame's glides all at their targets (ui/ui_draw.cpp; real time) */
            extern int pc_ui_draw_at_rest(void) __attribute__((weak));
            int at_rest = !pc_ui_draw_at_rest || pc_ui_draw_at_rest();
            /* mainmenu: MAINMENU.PRG drives the top level now; the shell's ticks waiting for it (ui/menu_bridge.c) */
            extern void pc_ui_menu_mainmenu(int* resident, int* waited, int* longest) __attribute__((weak));
            int mm_resident = 0, mm_waited = 0, mm_longest = 0;
            if (pc_ui_menu_mainmenu)
                pc_ui_menu_mainmenu(&mm_resident, &mm_waited, &mm_longest);
            snprintf(result + len - 1, sizeof result - len + 1,
                ",\"backdrop_kept\":%d,\"backdrop_built\":[%d,%d],\"at_rest\":%s,"
                "\"mainmenu\":{\"resident\":%s,\"waited\":%d,\"longest\":%d}}", kept, built_kept,
                built_need, at_rest ? "true" : "false", mm_resident ? "true" : "false", mm_waited, mm_longest);
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "loot")) {
        /* Tests: the loot menu opened as the game opens it (ui/loot_bridge.c
         * pc_ui_loot_debug_open): hex = loot lists of 0x220 bytes each (BATTLE
         * vs_battle_loot), chest = open the first as a chest's. Only while no
         * menu is open. */
        extern int pc_ui_loot_debug_open(const unsigned char* data, int nodes, int chest) __attribute__((weak));
        enum { LOOT_BYTES = 0x220, LOOT_MAX = 8 };
        static char hex[2 * LOOT_BYTES * LOOT_MAX + 2];
        static unsigned char data[LOOT_BYTES * LOOT_MAX];
        int chest = 0;
        size_t length;
        if (!pc_ui_loot_debug_open) {
            fail(peer, id, -32000, "loot needs the battle build");
            return;
        }
        if (!params || !string_value(member(params, "hex"), hex, sizeof hex) || !(length = strlen(hex) / 2)
            || strlen(hex) % (2 * LOOT_BYTES)) {
            fail(peer, id, -32602, "loot needs hex: whole loot lists of 0x220 bytes (at most 8)");
            return;
        }
        for (size_t i = 0; i < length; i++) {
            unsigned byte;
            if (sscanf(hex + 2 * i, "%2x", &byte) != 1) {
                fail(peer, id, -32602, "bad hex");
                return;
            }
            data[i] = (unsigned char)byte;
        }
        bool_value(member(params, "chest"), &chest);
        snprintf(result, sizeof result, "{\"opened\":%s}",
            pc_ui_loot_debug_open(data, (int)(length / LOOT_BYTES), chest) ? "true" : "false");
        reply(peer, id, result);
    } else if (!strcmp(method, "chest")) {
        /* Tests: the room's chests (ui/loot_bridge.c pc_ui_loot_debug_chest);
         * open = index opens that one through the field's own chest flow
         * (vs_field_beginChestInteraction, as the field's Cross at a chest). */
        extern int pc_ui_loot_debug_chest(int index, int out[12]) __attribute__((weak));
        extern int pc_ui_loot_debug_chest_open(int index) __attribute__((weak));
        int v[12], n, open = -1, len;
        long long number;
        if (!pc_ui_loot_debug_chest) {
            fail(peer, id, -32000, "chest needs the battle build");
            return;
        }
        if (params && number_value(member(params, "open"), &number))
            open = (int)number;
        if (open >= 0) {
            snprintf(result, sizeof result, "{\"opened\":%s}", pc_ui_loot_debug_chest_open(open) ? "true" : "false");
            reply(peer, id, result);
            return;
        }
        n = pc_ui_loot_debug_chest(-1, v);
        len = snprintf(result, sizeof result, "{\"field_free\":%s,\"chests\":[", v[11] ? "true" : "false");
        for (int i = 0; i < n && len < (int)sizeof result - 256; ++i) {
            pc_ui_loot_debug_chest(i, v);
            len += snprintf(result + len, sizeof result - len,
                "%s{\"index\":%d,\"x\":%d,\"z\":%d,\"floor\":%d,\"flag\":%d,\"opened\":%d,\"key\":%d,"
                "\"weapon\":%d,\"shield\":%d,\"armor\":%d,\"gem\":%d,\"misc\":%d}",
                i ? "," : "", i, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10]);
        }
        snprintf(result + len, sizeof result - len, "]}");
        reply(peer, id, result);
    } else if (!strcmp(method, "container")) {
        /* Tests: the save room's container opened as the field opens it
         * (ui/loot_bridge.c pc_ui_container_debug_open; location: the container's
         * number, default the room's save point), where the room has no container
         * object for RPC chest open=. */
        extern int pc_ui_container_debug_open(int location) __attribute__((weak));
        long long number = -1;
        if (!pc_ui_container_debug_open) {
            fail(peer, id, -32000, "container needs the battle build");
            return;
        }
        if (params)
            number_value(member(params, "location"), &number);
        snprintf(result, sizeof result, "{\"opened\":%s}",
            pc_ui_container_debug_open((int)number) ? "true" : "false");
        reply(peer, id, result);
    } else if (!strcmp(method, "resident")) {
        /* Tests: the resident storage container (ui/container_store.h): whether the game holds one for this journey
         * (a loaded save's, a new game's, or what the container menu made) and its counts per category, the
         * references' extent (the highest position any reference names) and what the container menu staged for the next
         * save (counts, or null). Params: invalidate / new (below), send_category + send_slot (the bag's item sent as the menus'
         * the store_bag_item effect does: "sent" is its PC_MOVE_* result, -1 when nothing was asked). */
        extern pc_store* pc_store_resident(void) __attribute__((weak));
        extern pc_store* pc_resident_get(void) __attribute__((weak));
        extern pc_store* pc_resident_staged(void) __attribute__((weak));
        extern void pc_resident_invalidate(void) __attribute__((weak));
        extern void pc_resident_new_game(void) __attribute__((weak));
        const pc_store* staged = pc_resident_staged ? pc_resident_staged() : NULL;
        const pc_store* held;
        const pc_store* any = pc_store_resident ? pc_store_resident() : NULL;
        int len, maxref = 0;
        if (!any) {
            fail(peer, id, -32000, "resident needs the battle build");
            return;
        }
        /* Tests: {invalidate: true} the game knows no container for the journey (what a restored save state can leave: the
         * menus offer none), {new: true} an empty one begins (a new game's) */
        if (params && pc_resident_invalidate && !strncmp(member(params, "invalidate") ? member(params, "invalidate") : "", "true", 4))
            pc_resident_invalidate();
        if (params && pc_resident_new_game && !strncmp(member(params, "new") ? member(params, "new") : "", "true", 4))
            pc_resident_new_game();
        /* {send_category, send_slot}: the bag's item into the container as the core's container.store_bag_item effect does (menu_effects.h) */
        extern int pc_effect_store_bag_item(int category, int slot) __attribute__((weak));
        long long send_category = -1, send_slot = -1;
        int sent = -1;
        if (params && pc_effect_store_bag_item && number_value(member(params, "send_category"), &send_category)
            && number_value(member(params, "send_slot"), &send_slot))
            sent = pc_effect_store_bag_item((int)send_category, (int)send_slot);
        held = pc_resident_get ? pc_resident_get() : NULL;
        for (int c = 0; c < PC_STORE_CATEGORIES; ++c)
            for (int i = 0; i < any->count[c]; ++i) {
                const pc_store_item* it = &any->item[c][i];
                for (int f = 0; f < 5; ++f)
                    maxref = it->ref[f] > maxref ? it->ref[f] : maxref;
                maxref = it->parent > maxref ? it->parent : maxref;
            }
        len = snprintf(result, sizeof result, "{\"valid\":%s,\"held\":%s,\"max_ref\":%d,\"sent\":%d,\"counts\":[",
            any->valid ? "true" : "false", held ? "true" : "false", maxref, sent);
        for (int c = 0; c < PC_STORE_CATEGORIES; ++c)
            len += snprintf(result + len, sizeof result - len, "%s%d", c ? "," : "", any->count[c]);
        len += snprintf(result + len, sizeof result - len, "],\"staged\":");
        if (staged) {
            len += snprintf(result + len, sizeof result - len, "[");
            for (int c = 0; c < PC_STORE_CATEGORIES; ++c)
                len += snprintf(result + len, sizeof result - len, "%s%d", c ? "," : "", staged->count[c]);
            len += snprintf(result + len, sizeof result - len, "]");
        } else {
            len += snprintf(result + len, sizeof result - len, "null");
        }
        snprintf(result + len, sizeof result - len, "}");
        reply(peer, id, result);
    } else if (!strcmp(method, "menuf")) {
        /* Tests: MAINMENU's screen 15 (MENUF) opened as BATTLE opens it after a fight (ui/loot_bridge.c
         * pc_ui_menuf_debug_open): submenu = vs_main_stateFlags.menuFSubmenu (0 congratulations, 1 / 2 the time
         * attack's start / end, 3 the heal bonus (nothing drawn), 4 / 5 / 6 the cube puzzle's start / end / quit);
         * boss = timeAttackBoss (the course, 0..6; default kept). Only in the field with Ashley free to act. */
        extern int pc_ui_menuf_debug_open(int submenu, int boss) __attribute__((weak));
        long long submenu = -1, boss = -1;
        if (!pc_ui_menuf_debug_open) {
            fail(peer, id, -32000, "menuf needs the battle build");
            return;
        }
        if (params) {
            number_value(member(params, "submenu"), &submenu);
            number_value(member(params, "boss"), &boss);
        }
        snprintf(result, sizeof result, "{\"opened\":%s}",
            pc_ui_menuf_debug_open((int)submenu, (int)boss) ? "true" : "false");
        reply(peer, id, result);
    } else if (!strcmp(method, "release")) {
        memset(holds, 0, sizeof holds);
        stick_vsyncs = trigger_vsyncs = left_vsyncs = 0;
        reply(peer, id, "{}");
    } else if (!strcmp(method, "screenshot")) {
        char path[400];
        snprintf(path, sizeof path, "%s", pc_out_path("rpc-screenshot.ppm"));
        int width, height;
        if (params)
            string_value(member(params, "path"), path, sizeof path);
        if (pc_capture_display(path, &width, &height)) {
            fail(peer, id, -32000, "cannot write screenshot");
            return;
        }
        /* (and the frame shown, frames.h, with the size it was made with: -1 the movie's picture or none) */
        extern int pc_display_frame_shown(void);
        int frame = pc_display_frame_shown(), frame_w = 0, frame_h = 0;
        if (frame >= 0)
            pc_frames_size(frame, &frame_w, &frame_h);
        snprintf(result, sizeof result, "{\"path\":\"%s\",\"width\":%d,\"height\":%d,\"frame\":%d,\"frame_size\":[%d,%d]}",
            json_str(path), width, height, frame, frame_w, frame_h);
        reply(peer, id, result);
    } else if (!strcmp(method, "see_player")) {
        /* Seeing Ashley through walls (see_player.h): any of its settings keys (see_player "off" | "auto"; the retired
         * "on" sets gameplay_walls hole),
         * see_player_style "soft" | "dither", see_player_radius, ...); camera: a weight (0..1) asks for the hole as a
         * camera does for this game frame (pc_see_player_camera); the reply: every setting and this frame's state
         * (strength, the last request and how many game frames ago, Ashley's chest and feet). */
        if (!pc_see_player_json) {
            fail(peer, id, -32000, "no see_player in this build");
            return;
        }
        for (int k = 0; params && pc_see_player_key(k); k++) {
            const char* v = member(params, pc_see_player_key(k));
            if (v)
                pc_see_player_setting(pc_see_player_key(k), v);
        }
        double weight;
        if (params && real_value(member(params, "camera"), &weight) && pc_see_player_camera)
            pc_see_player_camera((float)weight);
        pc_see_player_json(result, (int)sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "occlusion")) {
        /* Occlusion in play (occlusion.h): any of its settings keys
         * (occlusion "off" | "silhouette", the retired "fade" | "fade_silhouette"
         * read as off | silhouette: the fade is gameplay_walls "circle", RPC graphics;
         * occlusion_visibility, ... occlusion_tint_ashley [r, g, b]); the
         * reply: every setting and this game frame's subjects (slot, enemy,
         * center, ellipse half axes, fade, hidden, rays blocked of 5). */
        if (!pc_occlusion_json) {
            fail(peer, id, -32000, "no occlusion in this build");
            return;
        }
        for (int k = 0; params && pc_occlusion_key(k); k++) {
            const char* v = member(params, pc_occlusion_key(k));
            if (v)
                pc_occlusion_setting(pc_occlusion_key(k), v);
        }
        pc_occlusion_json(result, (int)sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "actor_rim")) {
        /* The characters' rim light (actor_rim.h): any of its settings keys (actor_rim_strength, _width, _softness,
         * _side); the reply: every setting and the last game frame's character bodies (slot, how many times drawn,
         * whether the rim is on, its colour and offset). */
        if (!pc_actor_rim_json) {
            fail(peer, id, -32000, "no rim light in this build");
            return;
        }
        for (int k = 0; params && pc_actor_rim_key(k); k++) {
            const char* v = member(params, pc_actor_rim_key(k));
            if (v)
                pc_actor_rim_setting(pc_actor_rim_key(k), v);
        }
        pc_actor_rim_json(result, (int)sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "present_stats")) {
        /* The presents the service made: counts, per second, and the time between them (mean, deviation, min, max over the
         * last 600); field_start_late_ms: how late the game reached its paced fields' deadlines; {reset: true} starts again. */
        extern int pc_present_stats_json(char*, int) __attribute__((weak));
        extern void pc_present_stats_reset(void) __attribute__((weak));
        if (!pc_present_stats_json) {
            fail(peer, id, -32000, "no presenter");
            return;
        }
        int reset = 0;
        if (params && bool_value(member(params, "reset"), &reset) && reset && pc_present_stats_reset)
            pc_present_stats_reset();
        pc_present_stats_json(result, (int)sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "graphics")) {
        static const char* const denoiser_names[3] = { "raw", "filter", "nrd" };
        double real_emissive;
        if (!&pc_gl_filter || !&pc_hw_scale) {
            fail(peer, id, -32000, "no OpenGL presentation");
            return;
        }
        extern int pc_present_rate __attribute__((weak));
        if (params && number_value(member(params, "present_rate"), &n) && &pc_present_rate && n >= 0 && n <= 8)
            pc_present_rate = (int)n;
        extern int pc_present_pacing __attribute__((weak)); /* boot_window.c: 0 classic, 1 display */
        if (params && number_value(member(params, "present_pacing"), &n) && &pc_present_pacing && n >= 0 && n <= 1)
            pc_present_pacing = (int)n;
        if (params && number_value(member(params, "scale"), &n) && pc_hw_set_scale)
            pc_hw_set_scale((int)n);
        if (params && number_value(member(params, "filter"), &n) && n >= 0 && n <= 2)
            pc_gl_filter = (int)n;
        if (params && number_value(member(params, "aspect"), &n) && n >= 0 && n <= 2)
            pc_gl_aspect = (int)n;
        int flag;
        if (params && bool_value(member(params, "widescreen"), &flag))
            pc_view_mode = flag; /* (the old switch: 16:9 / 4:3) */
        {
            char shape[40];
            if (params && string_value(member(params, "view_aspect"), shape, sizeof shape)) /* 4:3 | 16:9 | auto | 21:9 | a ratio */
                pc_view_parse(shape);
            if (params && number_value(member(params, "view_aspect_min"), &n))
                pc_view_aspect_min = (float)n;
            if (params && number_value(member(params, "view_aspect_max"), &n))
                pc_view_aspect_max = (float)n;
        }
        /* Widescreen fixes, off for before/after comparisons (gpu_hw.c). */
        extern int pc_widescreen_cover __attribute__((weak)), pc_widescreen_layout __attribute__((weak));
        if (params && bool_value(member(params, "widescreen_cover"), &flag) && &pc_widescreen_cover)
            pc_widescreen_cover = flag;
        if (params && bool_value(member(params, "widescreen_layout"), &flag) && &pc_widescreen_layout)
            pc_widescreen_layout = flag;

        if (params && bool_value(member(params, "widescreen_scene"), &flag) && &pc_widescreen_scene)
            pc_widescreen_scene = flag;
        /* Diagnostic: pixels a frame does not draw show magenta (boot_sdk.c vs_main_setDrawArea). */
        extern int pc_undrawn_debug __attribute__((weak));
        if (params && bool_value(member(params, "undrawn_debug"), &flag) && &pc_undrawn_debug)
            pc_undrawn_debug = flag;
        extern int pc_widescreen_trace __attribute__((weak));
        if (params && number_value(member(params, "widescreen_trace"), &n) && &pc_widescreen_trace && n >= 0)
            pc_widescreen_trace = (int)n + 1; /* log the next N ordering tables' 2D */
        if (params && bool_value(member(params, "perspective"), &flag) && &pc_hw_perspective)
            pc_hw_perspective = flag;
        if (params && bool_value(member(params, "show_depth"), &flag) && &pc_gl_show_depth)
            pc_gl_show_depth = flag;
        if (params && bool_value(member(params, "subpixel"), &flag) && &pc_hw_subpixel)
            pc_hw_subpixel = flag;
        if (params && bool_value(member(params, "interpolate"), &flag) && &pc_hw_interpolate)
            pc_hw_interpolate = flag;
        if (params && bool_value(member(params, "pin_tick"), &flag) && &pc_hw_pin_tick)
            pc_hw_pin_tick = flag;
        /* aa: true/false (FXAA/off, as before) or "msaa4+smaa" ... (antialias.h). */
        if (params && bool_value(member(params, "aa"), &flag) && &pc_gl_aa) {
            pc_gl_aa = flag ? 1 : 0;
        } else if (params && pc_aa_parse) {
            char text[64];
            if (string_value(member(params, "aa"), text, sizeof text) && !pc_aa_parse(text)) {
                fail(peer, id, -32602, "aa: off, fxaa, smaa, msaa2/4/8, ssaa[factor], joined by '+'");
                return;
            }
        }
        if (params && &pc_aa_downsample) {
            char text[32];
            if (string_value(member(params, "aa_downsample"), text, sizeof text))
                for (int k = 0; k < 3; k++)
                    if (!strcmp(text, pc_aa_downsample_names[k]))
                        pc_aa_downsample = k;
            if (bool_value(member(params, "aa_geometry_edges"), &flag))
                pc_aa_geometry_edges = flag;
        }
        if (params && bool_value(member(params, "finish"), &flag) && &pc_gl_finish)
            pc_gl_finish = flag;
        if (params && bool_value(member(params, "baked_estimate"), &flag) && &pc_baked_estimate)
            pc_baked_estimate = flag;
        if (params && bool_value(member(params, "glow_shadows"), &flag) && &pc_glow_shadows)
            pc_glow_shadows = flag;
        if (params && number_value(member(params, "view_mode"), &n) && &pc_gl_view_mode)
            pc_gl_view_mode = (int)n;
        if (params && bool_value(member(params, "texture_filter"), &flag) && &pc_hw_texture_filter)
            pc_hw_texture_filter = flag;
        /* 2D / UI (ui_upscale.h): ui_upscale "nearest" | "mmpx" (or 0/1), ui_subpixel. */
        if (params) {
            char name[16];
            if (string_value(member(params, "ui_upscale"), name, sizeof name)) {
                for (int k = 0; k < 2; k++)
                    if (!strcmp(name, pc_ui_upscale_names[k]))
                        pc_ui_upscale = k;
            } else if (number_value(member(params, "ui_upscale"), &n) && n >= 0 && n <= 1)
                pc_ui_upscale = (int)n;
            if (bool_value(member(params, "ui_subpixel"), &flag))
                pc_ui_subpixel = flag;
            else if (number_value(member(params, "ui_subpixel"), &n))
                pc_ui_subpixel = n != 0;
            /* ui_text "original" | "font" (or 0/1; ui_text.h). */
            if (string_value(member(params, "ui_text"), name, sizeof name)) {
                for (int k = 0; k < 2; k++)
                    if (!strcmp(name, pc_ui_text_names[k]))
                        pc_ui_text = k;
            } else if (number_value(member(params, "ui_text"), &n) && n >= 0 && n <= 1)
                pc_ui_text = (int)n;
            /* ui_text_layout "line" | "glyph" (or 1/0). */
            if (string_value(member(params, "ui_text_layout"), name, sizeof name)) {
                for (int k = 0; k < 2; k++)
                    if (!strcmp(name, pc_ui_text_layout_names[k]))
                        pc_ui_text_layout = k;
            } else if (number_value(member(params, "ui_text_layout"), &n) && n >= 0 && n <= 1)
                pc_ui_text_layout = (int)n;
            /* ui_text_overlay "auto" | "off" (or 1/0). */
            if (string_value(member(params, "ui_text_overlay"), name, sizeof name))
                pc_ui_text_setting("ui_text_overlay", name);
            else if (number_value(member(params, "ui_text_overlay"), &n) && n >= 0 && n <= 1)
                pc_ui_text_overlay = (int)n;
            /* ui_text_snap 1 | 0. */
            if (number_value(member(params, "ui_text_snap"), &n) && n >= 0 && n <= 1)
                pc_ui_text_setting("ui_text_snap", n ? "1" : "0");
            /* ui_text_field "msdf" | "sdf" (or 1/0). */
            if (string_value(member(params, "ui_text_field"), name, sizeof name))
                pc_ui_text_setting("ui_text_field", name);
            else if (number_value(member(params, "ui_text_field"), &n) && n >= 0 && n <= 1)
                pc_ui_text_setting("ui_text_field", n ? "msdf" : "sdf");
            /* ui_text_bubble_align "left" | "centre" (or 0/1). */
            if (string_value(member(params, "ui_text_bubble_align"), name, sizeof name))
                pc_ui_text_setting("ui_text_bubble_align", name);
            else if (number_value(member(params, "ui_text_bubble_align"), &n) && n >= 0 && n <= 1)
                pc_ui_text_bubble_align = (int)n;
            /* ui_lines "joined" | "legacy", ui_outline_boost 0-3, ui_bubbles
             * "original" | "vector", ui_bubble_outline (ui_bubbles.h). */
            if (string_value(member(params, "ui_lines"), name, sizeof name)) {
                for (int k = 0; k < 2; k++)
                    if (!strcmp(name, pc_ui_lines_names[k]))
                        pc_ui_lines = k;
            } else if (number_value(member(params, "ui_lines"), &n) && n >= 0 && n <= 1)
                pc_ui_lines = (int)n;
            if (number_value(member(params, "ui_outline_boost"), &n) && n >= 0 && n <= 3)
                pc_ui_outline_boost = (int)n;
            if (string_value(member(params, "ui_bubbles"), name, sizeof name)) {
                for (int k = 0; k < 2; k++)
                    if (!strcmp(name, pc_ui_bubbles_names[k]))
                        pc_ui_bubbles = k;
            } else if (number_value(member(params, "ui_bubbles"), &n) && n >= 0 && n <= 1)
                pc_ui_bubbles = (int)n;
            double outline;
            if (real_value(member(params, "ui_bubble_outline"), &outline) && outline >= 0.25 && outline <= 8)
                pc_ui_bubble_outline = (float)outline;
            if (real_value(member(params, "ui_wire_width"), &outline) && outline >= 0 && outline <= 8)
                pc_ui_wire_width = (float)outline;
            /* GIM pictures of text as real text (gim_text.cpp): gim_text 0/1, gim_text_size 0.1..3, gim_text_gradient 0..1, gim_text_glow 0..5, gim_text_caps 0..1, gim_text_bold 0..2,
             * gim_text_font (a TrueType file; "" the default). */
            if (&pc_gim_text) {
                if (number_value(member(params, "gim_text"), &n))
                    pc_gim_text = n != 0;
                else if (bool_value(member(params, "gim_text"), &flag))
                    pc_gim_text = flag;
                if (real_value(member(params, "gim_text_size"), &outline) && outline >= 0.1 && outline <= 3)
                    pc_gim_text_size = (float)outline;
                if (real_value(member(params, "gim_text_gradient"), &outline) && outline >= 0 && outline <= 1)
                    pc_gim_text_gradient = (float)outline;
                if (real_value(member(params, "gim_text_glow"), &outline) && outline >= 0 && outline <= 5)
                    pc_gim_text_glow = (float)outline;
                if (real_value(member(params, "gim_text_caps"), &outline) && outline >= 0 && outline <= 1)
                    pc_gim_text_caps = (float)outline;
                /* gim_text_fill: the global fill of the words, `[STEM-or-glob=]type [angle=N] [scope=block|line] [strength=X] | pos:rrggbb ...; ...` ("" none);
                 * gim_text_fill_force 0/1: it wins over the pack's fills */
                char fill[sizeof pc_gim_text_fill];
                if (string_value(member(params, "gim_text_fill"), fill, sizeof fill))
                    snprintf(pc_gim_text_fill, sizeof pc_gim_text_fill, "%s", fill);
                if (bool_value(member(params, "gim_text_fill_force"), &flag))
                    pc_gim_text_fill_force = flag;
            }
        }
        if (&pc_gi_enabled && params) {
            double real;
            if (bool_value(member(params, "gi"), &flag))
                pc_gi_enabled = flag;
            if (number_value(member(params, "gi_debug"), &n))
                pc_gi_debug = (int)n;
            else if (bool_value(member(params, "gi_debug"), &flag))
                pc_gi_debug = flag;
            if (bool_value(member(params, "gi_denoise"), &flag))
                pc_gi_denoise = flag ? 2 : 0;
            char name[16];
            if (string_value(member(params, "gi_denoiser"), name, sizeof name)) {
                if (!strcmp(name, "nrd"))
                    pc_gi_denoise = 2;
                else if (!strcmp(name, "filter"))
                    pc_gi_denoise = 1;
                else if (!strcmp(name, "raw"))
                    pc_gi_denoise = 0;
            } else if (number_value(member(params, "gi_denoiser"), &n) && n >= 0 && n <= 2)
                pc_gi_denoise = (int)n;
            if (&pc_nrd_glow && bool_value(member(params, "nrd_glow"), &flag))
                pc_nrd_glow = flag;
            if (&pc_nrd_max_frames && number_value(member(params, "nrd_frames"), &n) && n >= 1 && n <= 255)
                pc_nrd_max_frames = (int)n;
            extern char pc_nrd_tune[160] __attribute__((weak));
            if (pc_nrd_tune)
                string_value(member(params, "nrd_tune"), pc_nrd_tune, 160);
            if (number_value(member(params, "gi_bounces"), &n))
                pc_gi_bounces = (int)n;
            if (bool_value(member(params, "rt_shadows"), &flag))
                pc_rt_shadows = flag;
            if (bool_value(member(params, "baked_shadows"), &flag))
                pc_baked_shadows = flag;
            if (number_value(member(params, "shadow_samples"), &n))
                pc_shadow_samples = (int)n;
            if (real_value(member(params, "emitter_light"), &real))
                pc_emitter_light = (float)real;
            if (real_value(member(params, "contact_radius"), &real))
                pc_contact_radius = (float)real;
            if (real_value(member(params, "fog_density"), &real))
                pc_fog_density = (float)real;
            /* haze_debug 1: the haze's light alone; haze_cell: the froxel size (atmosphere.h). */
            if (&pc_haze_debug && number_value(member(params, "haze_debug"), &n))
                pc_haze_debug = (int)n;
            if (&pc_haze_cell && number_value(member(params, "haze_cell"), &n) && n >= 1 && n <= 16)
                pc_haze_cell = (int)n;
            if (number_value(member(params, "gi_trace_debug"), &n))
                pc_gi_trace_debug = (int)n;
            if (number_value(member(params, "gi_rays"), &n))
                pc_gi_rays = (int)n;
            if (real_value(member(params, "gi_strength"), &real))
                pc_gi_strength = (float)real;
            if (real_value(member(params, "gi_resolution"), &real))
                pc_gi_resolution = (float)real;
            extern float pc_gi_budget_ms __attribute__((weak));
            if (&pc_gi_budget_ms && real_value(member(params, "gi_budget"), &real))
                pc_gi_budget_ms = real < 0 ? -1.0f : (float)real;
            if (real_value(member(params, "gi_baked_bounce"), &real))
                pc_gi_baked_bounce = (float)real;
        }
        if (params && &pc_probe_spacing) {
            double real;
            if (real_value(member(params, "probe_hysteresis"), &real) && real >= 0 && real < 1)
                pc_probe_hysteresis = (float)real;
            if (number_value(member(params, "probe_budget"), &n) && n >= 8 && n <= 16384)
                pc_probe_budget = (int)n;
            if (number_value(member(params, "probe_show"), &n))
                pc_probe_show = (int)n;
            else if (bool_value(member(params, "probe_show"), &flag))
                pc_probe_show = flag;
        }
        if (params && number_value(member(params, "post"), &n) && pc_post_set_flags)
            pc_post_set_flags((int)n & 7); /* the user's gameplay layer (post.h) */
        double value;
        const char* v = params ? member(params, "normal_smoothing") : NULL;
        if (v && sscanf(v, "%lf", &value) == 1 && &pc_normal_smoothing)
            pc_normal_smoothing = (float)value;
        if (params && number_value(member(params, "drop_shadows"), &n) && n >= 0 && n <= 3 && &pc_drop_shadow_mode)
            pc_drop_shadow_mode = (int)n;
        if (params && &pc_native_occlusion) {
            if (bool_value(member(params, "native_occlusion"), &flag))
                pc_native_occlusion = flag;
            if (&pc_vertex_snap) {
                if (bool_value(member(params, "vertex_snap"), &flag))
                    pc_vertex_snap = flag;
                else if (number_value(member(params, "vertex_snap"), &n))
                    pc_vertex_snap = n != 0;
            }
            if (&pc_native_room_order) {
                if (bool_value(member(params, "room_order"), &flag))
                    pc_native_room_order = flag;
                else if (number_value(member(params, "room_order"), &n))
                    pc_native_room_order = n != 0;
            }
            if (&pc_room_texture_lod) {
                if (bool_value(member(params, "room_texture_lod"), &flag))
                    pc_room_texture_lod = flag;
                else if (number_value(member(params, "room_texture_lod"), &n))
                    pc_room_texture_lod = n != 0;
            }
            if (pc_native_room_slack) {
                double slack; /* fractions: read as integers, 0.004 became 0 */
                if (real_value(member(params, "room_slack"), &slack) && slack >= 0 && slack <= 0.1)
                    pc_native_room_slack[0] = (float)slack;
                if (real_value(member(params, "room_slack_units"), &slack) && slack >= 0 && slack <= 64)
                    pc_native_room_slack[1] = (float)slack;
            }
        }
        if (params && &pc_native_actor_order) {
            if (bool_value(member(params, "actor_order"), &flag) && &pc_native_actor_order)
                pc_native_actor_order = flag;
            else if (number_value(member(params, "actor_order"), &n) && &pc_native_actor_order)
                pc_native_actor_order = n != 0;
            double window; /* GTE units (render.h pc_native_actor_window; 0: depth alone) */
            if (&pc_native_actor_window && real_value(member(params, "actor_window_units"), &window) && window >= 0
                && window <= 1024)
                pc_native_actor_window = (float)window;
        }
        /* Occlusion in play (occlusion.h): its settings keys, as RPC occlusion takes them. */
        for (int k = 0; params && pc_occlusion_key && pc_occlusion_key(k); k++) {
            const char* v = member(params, pc_occlusion_key(k));
            if (v)
                pc_occlusion_setting(pc_occlusion_key(k), v);
        }
        /* Seeing Ashley through walls (see_player.h): its settings keys, as RPC see_player takes them. */
        for (int k = 0; params && pc_see_player_key && pc_see_player_key(k); k++) {
            const char* v = member(params, pc_see_player_key(k));
            if (v)
                pc_see_player_setting(pc_see_player_key(k), v);
        }
        /* Cutaway walls in gameplay: wall pieces (gameplay_walls.h). */
        if (params && &pc_gameplay_walls_reference) {
            char word[32] = "";
            if (bool_value(member(params, "gameplay_walls_reference"), &flag))
                pc_gameplay_walls_reference = flag;
            else if (number_value(member(params, "gameplay_walls_reference"), &n))
                pc_gameplay_walls_reference = n != 0;
            /* The choice (gameplay_walls classic | cut | fade | hole | circle, or 0..4); the retired see-through switch:
             * true is fade, false classic. */
            if (string_value(member(params, "gameplay_walls"), word, sizeof word)) {
                int mode = pc_gameplay_walls_mode(word);
                if (mode >= 0)
                    pc_gameplay_walls = mode;
            } else if (number_value(member(params, "gameplay_walls"), &n) && n >= 0 && n < PC_WALLS_MODES)
                pc_gameplay_walls = n;
            if (bool_value(member(params, "gameplay_walls_see_through"), &flag))
                pc_gameplay_walls = flag ? PC_WALLS_FADE : pc_gameplay_walls == PC_WALLS_FADE ? PC_WALLS_CLASSIC : pc_gameplay_walls;
            /* See-through cut walls: its look's numbers, soft or dither, the dither's pattern, enemies. */
            int* see_flags[] = { &pc_gameplay_walls_see_dither_noise, &pc_gameplay_walls_see_enemies };
            const char* see_flag_keys[] = { "gameplay_walls_see_dither_noise", "gameplay_walls_see_enemies" };
            for (int k = 0; k < 2; k++) {
                if (bool_value(member(params, see_flag_keys[k]), &flag))
                    *see_flags[k] = flag;
                else if (number_value(member(params, see_flag_keys[k]), &n))
                    *see_flags[k] = n != 0;
            }
            if (string_value(member(params, "gameplay_walls_see_style"), word, sizeof word)) {
                if (!strcmp(word, "soft") || !strcmp(word, "dither"))
                    pc_gameplay_walls_see_style = !strcmp(word, "dither");
            } else if (number_value(member(params, "gameplay_walls_see_style"), &n))
                pc_gameplay_walls_see_style = n != 0;
            double real;
            float* see_numbers[] = { &pc_gameplay_walls_see_radius, &pc_gameplay_walls_see_softness, &pc_gameplay_walls_see_opacity,
                &pc_gameplay_walls_see_dither_scale, &pc_gameplay_walls_see_whole };
            const char* see_number_keys[] = { "gameplay_walls_see_radius", "gameplay_walls_see_softness", "gameplay_walls_see_opacity",
                "gameplay_walls_see_dither_scale", "gameplay_walls_see_whole" };
            const float see_low[] = { 0, 0.01f, 0, 1, 0 }, see_high[] = { 1024, 1, 1, 16, 1 };
            for (int k = 0; k < 5; k++)
                if (real_value(member(params, see_number_keys[k]), &real))
                    *see_numbers[k] = real < see_low[k] ? see_low[k] : real > see_high[k] ? see_high[k] : (float)real;
            if (real_value(member(params, "gameplay_walls_radius"), &real))
                pc_gameplay_walls_radius = (float)real;
            if (number_value(member(params, "gameplay_walls_outside_shade"), &n))
                pc_gameplay_walls_outside_shade = n < 0 ? 0 : n > 255 ? 255 : (int)n;
            if (real_value(member(params, "gameplay_walls_near"), &real))
                pc_gameplay_walls_near = real < 0 ? 0 : (float)real;
            if (real_value(member(params, "gameplay_walls_play_radius"), &real))
                pc_gameplay_walls_play_radius = real < 0 ? 0 : (float)real;
            if (real_value(member(params, "gameplay_walls_play_share"), &real))
                pc_gameplay_walls_play_share = real < 0 ? 0 : real > 1 ? 1 : (float)real;
            if (real_value(member(params, "gameplay_walls_angle"), &real))
                pc_gameplay_walls_angle = real < 0 ? 0 : real > 45 ? 45 : (float)real;
            float* mounts[] = { &pc_gameplay_walls_mount_distance, &pc_gameplay_walls_mount_size, &pc_gameplay_walls_mount_gap };
            const char* mount_keys[] = { "gameplay_walls_mount_distance", "gameplay_walls_mount_size", "gameplay_walls_mount_gap" };
            for (int k = 0; k < 3; k++)
                if (real_value(member(params, mount_keys[k]), &real))
                    *mounts[k] = real < 0 ? 0 : real > 4096 ? 4096 : (float)real;
            /* Wall pieces' timing (game frames): fade out, fade in, frames clear before a piece is back. */
            int* timings[] = { &pc_gameplay_walls_fade_out, &pc_gameplay_walls_fade_in, &pc_gameplay_walls_clear };
            const char* timing_keys[] = { "gameplay_walls_fade_out", "gameplay_walls_fade_in", "gameplay_walls_clear" };
            for (int k = 0; k < 3; k++)
                if (number_value(member(params, timing_keys[k]), &n))
                    *timings[k] = n < 1 ? 1 : n > 600 ? 600 : (int)n;
        }
        /* The editor's view into rooms (free camera only; room_editor.h). */
        if (params && &pc_editor_cutaway) {
            int* switches[] = { &pc_editor_hide_masks, &pc_editor_game_cutaway, &pc_editor_cutaway };
            const char* names[] = { "editor_hide_masks", "editor_game_cutaway", "editor_cutaway" };
            for (int k = 0; k < 3; k++) {
                if (bool_value(member(params, names[k]), &flag))
                    *switches[k] = flag;
                else if (number_value(member(params, names[k]), &n))
                    *switches[k] = n != 0;
            }
            double radius;
            if (real_value(member(params, "editor_cutaway_radius"), &radius))
                pc_editor_cutaway_radius = (float)radius;
            if (&pc_editor_cutaway_opacity && real_value(member(params, "editor_cutaway_opacity"), &radius))
                pc_editor_cutaway_opacity = (float)radius;
            if (&pc_editor_cutaway_auto) {
                if (bool_value(member(params, "editor_cutaway_auto"), &flag))
                    pc_editor_cutaway_auto = flag;
                else if (number_value(member(params, "editor_cutaway_auto"), &n))
                    pc_editor_cutaway_auto = n != 0;
            }
        }
        /* The editor viewport's overlays and snapping (editor_overlays.h). */
        struct {
            const char* name;
            int* flag;
            float* value;
        } editor_keys[] = {
            { "editor_wireframe", &pc_overlay_wire, NULL },
            { "editor_points", &pc_overlay_points, NULL },
            { "editor_character_wireframe", &pc_overlay_actor_wire, NULL },
            { "editor_snap_show", &pc_overlay_snap_show, NULL },
            { "editor_occluded_opacity", NULL, &pc_overlay_occluded },
            { "editor_snap_grid", &pc_lights_snap, NULL },
            { "editor_gizmo_space", &pc_lights_gizmo_space, NULL },
            { "editor_snap_move", NULL, &pc_lights_snap_move },
            { "editor_snap_point", &pc_snap_point, NULL },
            { "editor_snap_edge", &pc_snap_edge, NULL },
            { "editor_snap_midpoint", &pc_snap_midpoint, NULL },
            { "editor_snap_surface", &pc_snap_surface, NULL },
            { "editor_snap_radius", NULL, &pc_snap_radius },
            { "editor_snap_highlight", NULL, &pc_snap_highlight },
            { "editor_snap_offset", NULL, &pc_snap_offset },
            { "editor_shell_left", NULL, &pc_editor_shell_left },
            { "editor_shell_right", NULL, &pc_editor_shell_right },
            { "editor_shell_bottom", NULL, &pc_editor_shell_bottom },
            { "editor_palette_width", NULL, &pc_editor_palette_width },
            { "editor_palette_rows", NULL, &pc_editor_palette_rows },
        };
        int editor_count = &pc_overlay_wire ? (int)(sizeof editor_keys / sizeof editor_keys[0]) : 0;
        /* Lighting quality (lighting_quality.h): the preset first, then any
         * key (changing a key makes the preset Custom). */
        if (params && pc_lighting_set) {
            for (int k = -1; k < pc_lighting_key_count(); k++) {
                const char* name = k < 0 ? "lighting_preset" : pc_lighting_key_name(k);
                const char* v = member(params, name);
                char text[64];
                if (!v || (*v == '"' ? !string_value(v, text, sizeof text) : 0))
                    continue;
                if (*v != '"') {
                    size_t n = 0;
                    while (v[n] && v[n] != ',' && v[n] != '}' && v[n] != ' ' && n + 1 < sizeof text)
                        text[n] = v[n], n++;
                    text[n] = 0;
                }
                if (!pc_lighting_set(name, text)) {
                    char message[160];
                    snprintf(message, sizeof message, "bad value for %s: %s", name, text);
                    fail(peer, id, -32602, message);
                    return;
                }
            }
        }
        if (pc_lighting_sync)
            pc_lighting_sync();
        for (int k = 0; k < editor_count && params; k++) {
            double real;
            if (editor_keys[k].flag && bool_value(member(params, editor_keys[k].name), &flag))
                *editor_keys[k].flag = flag;
            else if (editor_keys[k].flag && number_value(member(params, editor_keys[k].name), &n))
                *editor_keys[k].flag = n != 0;
            else if (editor_keys[k].value && real_value(member(params, editor_keys[k].name), &real))
                *editor_keys[k].value = (float)real;
        }
        /* The game's glows by category (glows.c, room settings of the same
         * names): glow_<fixtures|magic|effects>_<enabled|intensity|reach|
         * shadows|smoothing> (effects' shadows stay off). */
        static const char* glow_kinds[3] = { "fixtures", "magic", "effects" };
        static const char* glow_fields[5] = { "enabled", "intensity", "reach", "shadows", "smoothing" };
        extern float pc_glow_category[3][5];
        for (int c = 0; c < 3 && params; c++)
            for (int f = 0; f < 5; f++) {
                char key[48];
                double real;
                snprintf(key, sizeof key, "glow_%s_%s", glow_kinds[c], glow_fields[f]);
                if (c == 2 && f == 3)
                    continue; /* transient effects never cast shadows */
                if (bool_value(member(params, key), &flag))
                    pc_glow_category[c][f] = flag ? 1.0f : 0.0f;
                else if (real_value(member(params, key), &real))
                    pc_glow_category[c][f] = (float)real;
            }
        /* Emissive texels' strength (emissive.cpp: 0 off, up to 2 in the menus, 4 here). */
        extern float pc_emissive __attribute__((weak));
        if (params && &pc_emissive && real_value(member(params, "emissive"), &real_emissive) && real_emissive >= 0
            && real_emissive <= 4)
            pc_emissive = (float)real_emissive;
        /* Dust motes (particles.cpp: 0 off, 1 low, 2 high). */
        extern int pc_dust __attribute__((weak));
        if (params && &pc_dust && number_value(member(params, "dust"), &n) && n >= 0 && n <= 2)
            pc_dust = (int)n;
        int used = snprintf(result, sizeof result,
            "{\"hardware\":%s,\"scale\":%d,\"filter\":%d,\"aspect\":%d,\"widescreen\":%s,\"view\":{\"aspect\":%.5f,\"n\":%d,\"margin\":%d,\"mode\":%d},\"widescreen_scene\":%d,"
            "\"perspective\":%s,\"show_depth\":%s,\"native_occlusion\":%s,"
            "\"room_order\":%s,\"vertex_snap\":%s,\"room_slack\":%g,\"room_slack_units\":%g,"
            "\"actor_order\":%s,\"actor_window_units\":%g,"
            "\"gi_denoiser\":\"%s\",\"gi_denoiser_active\":\"%s\",\"nrd_built\":%s,\"nrd_available\":%s,"
            "\"nrd_glow\":%s}",
            pc_hw_active ? "true" : "false", pc_hw_scale, pc_gl_filter, pc_gl_aspect,
            pc_view_n() ? "true" : "false", pc_view_aspect(), pc_view_n(), pc_view_margin_now(), pc_view_mode, &pc_widescreen_scene ? pc_widescreen_scene : -2,
            pc_hw_perspective ? "true" : "false",
            pc_gl_show_depth ? "true" : "false",
            &pc_native_occlusion && pc_native_occlusion ? "true" : "false",
            &pc_native_room_order && pc_native_room_order ? "true" : "false",
            &pc_vertex_snap && pc_vertex_snap ? "true" : "false",
            pc_native_room_slack ? (double)pc_native_room_slack[0] : 0.0,
            pc_native_room_slack ? (double)pc_native_room_slack[1] : 0.0,
            &pc_native_actor_order && pc_native_actor_order ? "true" : "false",
            &pc_native_actor_window ? (double)pc_native_actor_window : 0.0,
            denoiser_names[&pc_gi_denoise ? (pc_gi_denoise < 0 ? 0 : pc_gi_denoise > 2 ? 2 : pc_gi_denoise) : 1],
            denoiser_names[pc_gi_denoiser_active ? pc_gi_denoiser_active() : 1],
            vk_nrd_built && vk_nrd_built() ? "true" : "false", vk_nrd_available && vk_nrd_available() ? "true" : "false",
            &pc_nrd_glow && pc_nrd_glow ? "true" : "false");
        if (&pc_emissive && used < (int)sizeof result - 64)
            used += snprintf(result + used - 1, sizeof result - used + 1, ",\"emissive\":%g}", (double)pc_emissive) - 1;
        if (&pc_dust && used < (int)sizeof result - 64)
            used += snprintf(result + used - 1, sizeof result - used + 1, ",\"dust\":%d}", pc_dust) - 1;
        extern int pc_hw_menu_studio __attribute__((weak)); /* gpu_hw.c */
        if (&pc_hw_menu_studio) {
            if (params && bool_value(member(params, "menu_studio"), &flag))
                pc_hw_menu_studio = flag;
            else if (params && number_value(member(params, "menu_studio"), &n))
                pc_hw_menu_studio = n != 0;
            if (used < (int)sizeof result - 64)
                used += snprintf(result + used - 1, sizeof result - used + 1, ",\"menu_studio\":%d}", pc_hw_menu_studio) - 1;
        }
        /* Fullscreen artwork's declared matte. */
        extern int pc_screen_owner __attribute__((weak)), pc_screen_owner_fill[3] __attribute__((weak));
        if (&pc_screen_owner) {
            if (params && bool_value(member(params, "screen_owner"), &flag))
                pc_screen_owner = flag;
            if (used < (int)sizeof result - 160)
                used += snprintf(result + used - 1, sizeof result - used + 1,
                            ",\"screen_owner\":%d,\"screen_owner_fill\":[%d,%d,%d]}",
                            pc_screen_owner, pc_screen_owner_fill[0], pc_screen_owner_fill[1], pc_screen_owner_fill[2]) - 1;
        }
        /* The studio light's rig (ui/menu_light.h): read, set fields, "reset", "save"; only when asked. */
        extern int pc_ui_menu_light_rpc(const char*, char*, int) __attribute__((weak));
        const char* menu_light = params ? member(params, "menu_light") : NULL;
        const char* menu_light_end = menu_light ? value_end(menu_light) : NULL;
        if (menu_light_end && pc_ui_menu_light_rpc) {
            char value[2048], rig[2048];
            snprintf(value, sizeof value, "%.*s", (int)(menu_light_end - menu_light), menu_light);
            if (pc_ui_menu_light_rpc(value, rig, sizeof rig)) {
                fail(peer, id, -32602, rig);
                return;
            }
            if (used < (int)sizeof result - (int)strlen(rig) - 32)
                used += snprintf(result + used - 1, sizeof result - used + 1, ",\"menu_light\":%s}", rig) - 1;
        }
        if (&pc_gameplay_walls_reference && used < (int)sizeof result - 600)
            used += snprintf(result + used - 1, sizeof result - used + 1,
                        ",\"gameplay_walls_reference\":%d,\"gameplay_walls_outside_shade\":%d,\"gameplay_walls_radius\":%g,"
                        "\"gameplay_walls_near\":%g,\"gameplay_walls_play_radius\":%g,\"gameplay_walls_play_share\":%g,"
                        "\"gameplay_walls_fade_out\":%d,"
                        "\"gameplay_walls_fade_in\":%d,\"gameplay_walls_clear\":%d,\"gameplay_walls_angle\":%g,"
                        "\"gameplay_walls\":\"%s\",\"gameplay_walls_see_radius\":%g,\"gameplay_walls_see_softness\":%g,"
                        "\"gameplay_walls_see_opacity\":%g,\"gameplay_walls_see_whole\":%g,\"gameplay_walls_see_style\":\"%s\",\"gameplay_walls_see_dither_scale\":%g,"
                        "\"gameplay_walls_see_dither_noise\":%d,\"gameplay_walls_see_enemies\":%d,"
                        "\"gameplay_walls_mount_distance\":%g,\"gameplay_walls_mount_size\":%g,\"gameplay_walls_mount_gap\":%g}",
                        pc_gameplay_walls_reference, pc_gameplay_walls_outside_shade, pc_gameplay_walls_radius, pc_gameplay_walls_near,
                        pc_gameplay_walls_play_radius, pc_gameplay_walls_play_share, pc_gameplay_walls_fade_out,
                        pc_gameplay_walls_fade_in, pc_gameplay_walls_clear, pc_gameplay_walls_angle,
                        pc_gameplay_walls_names[(unsigned)pc_gameplay_walls % PC_WALLS_MODES],
                        pc_gameplay_walls_see_radius, pc_gameplay_walls_see_softness, pc_gameplay_walls_see_opacity,
                        pc_gameplay_walls_see_whole, pc_gameplay_walls_see_style ? "dither" : "soft", pc_gameplay_walls_see_dither_scale,
                        pc_gameplay_walls_see_dither_noise, pc_gameplay_walls_see_enemies, pc_gameplay_walls_mount_distance,
                        pc_gameplay_walls_mount_size, pc_gameplay_walls_mount_gap)
                - 1;
        if (pc_occlusion_json_fields && used < (int)sizeof result - 1400) {
            char fields[1400];
            pc_occlusion_json_fields(fields, (int)sizeof fields);
            used += snprintf(result + used - 1, sizeof result - used + 1, ",%s}", fields) - 1;
        }
        if (pc_see_player_json_fields && used < (int)sizeof result - 600) {
            char fields[600];
            pc_see_player_json_fields(fields, (int)sizeof fields);
            used += snprintf(result + used - 1, sizeof result - used + 1, ",%s}", fields) - 1;
        }
        if (&pc_probe_spacing && used < (int)sizeof result - 200)
            used += snprintf(result + used - 1, sizeof result - used + 1,
                        ",\"probe_hysteresis\":%g,\"probe_budget\":%d,\"probe_show\":%d}",
                        pc_probe_hysteresis, pc_probe_budget, pc_probe_show)
                - 1;
        if (used < (int)sizeof result - 100)
            used += snprintf(result + used - 1, sizeof result - used + 1,
                        ",\"ui_upscale\":\"%s\",\"ui_subpixel\":%d,\"ui_text\":\"%s\",\"ui_text_layout\":\"%s\","
                        "\"ui_text_bubble_align\":\"%s\",\"ui_text_overlay\":\"%s\",\"ui_text_field\":\"%s\",\"ui_text_snap\":%d}",
                        pc_ui_upscale_names[pc_ui_upscale ? 1 : 0], pc_ui_subpixel, pc_ui_text_names[pc_ui_text ? 1 : 0],
                        pc_ui_text_layout_names[pc_ui_text_layout ? 1 : 0],
                        pc_ui_text_bubble_align_names[pc_ui_text_bubble_align ? 1 : 0],
                        pc_ui_text_overlay_names[pc_ui_text_overlay ? 1 : 0],
                        pc_ui_text_field_names[pc_ui_text_field ? 1 : 0], pc_ui_text_snap ? 1 : 0)
                - 1;
        if (used < (int)sizeof result - 160)
            used += snprintf(result + used - 1, sizeof result - used + 1,
                        ",\"ui_lines\":\"%s\",\"ui_outline_boost\":%d,\"ui_bubbles\":\"%s\",\"ui_bubble_outline\":%g,\"ui_wire_width\":%g,\"gim_text\":%d,\"gim_text_size\":%g,\"gim_text_gradient\":%g,\"gim_text_glow\":%g,\"gim_text_caps\":%g}",
                        pc_ui_lines_names[pc_ui_lines ? 1 : 0], pc_ui_outline_boost,
                        pc_ui_bubbles_names[pc_ui_bubbles ? 1 : 0], pc_ui_bubble_outline, pc_ui_wire_width,
                        &pc_gim_text ? pc_gim_text : 0, &pc_gim_text_size ? (double)pc_gim_text_size : 0.0, &pc_gim_text_gradient ? (double)pc_gim_text_gradient : 0.0,
                        &pc_gim_text_glow ? (double)pc_gim_text_glow : 0.0, &pc_gim_text_caps ? (double)pc_gim_text_caps : 0.0)
                - 1;
        extern int pc_hw_scale_setting __attribute__((weak)), pc_hw_scale_x __attribute__((weak)), pc_hw_scale_auto __attribute__((weak));
        /* scale_setting: what `scale` takes to come back to this choice (0: auto, whose scales follow the window), not the scale in use */
        int scale_setting = &pc_hw_scale_auto && pc_hw_scale_auto ? 0 : &pc_hw_scale_setting ? pc_hw_scale_setting : 0;
        if (pc_aa_string && used < (int)sizeof result - 200)
            used += snprintf(result + used - 1, sizeof result - used + 1,
                        ",\"aa\":\"%s\",\"aa_downsample\":\"%s\",\"aa_geometry_edges\":%d,\"msaa_active\":%d,\"msaa_max\":%d,"
                        "\"scale_setting\":%d,\"scale_fixed\":%d,\"scale_x\":%d}",
                        pc_aa_string(), pc_aa_downsample_names[pc_aa_downsample], pc_aa_geometry_edges,
                        pc_aa_msaa_active ? pc_aa_msaa_active() : 0, pc_aa_msaa_max ? pc_aa_msaa_max() : 0, scale_setting,
                        &pc_hw_scale_setting ? pc_hw_scale_setting : 0 /* (scale_fixed: the fixed choice auto keeps, which the overlay's Match window off returns to) */,
                        &pc_hw_scale_x ? pc_hw_scale_x : 0)
                - 1;
        extern void vk_image_bytes(uint64_t* held, uint64_t* most, int reset) __attribute__((weak)); /* vk_core.h; {image_bytes_reset}: the most from now */
        if (vk_image_bytes && used < (int)sizeof result - 100) {
            uint64_t held, most;
            vk_image_bytes(&held, &most, params && member(params, "image_bytes_reset"));
            used += snprintf(result + used - 1, sizeof result - used + 1, ",\"image_bytes\":%llu,\"image_bytes_most\":%llu}", (unsigned long long)held, (unsigned long long)most) - 1;
        }
        extern void pc_hw_arrivals(unsigned*) __attribute__((weak));
        if (pc_hw_arrivals && used < (int)sizeof result - 64) {
            unsigned at[2];
            pc_hw_arrivals(at);
            used += snprintf(result + used - 1, sizeof result - used + 1, ",\"arrivals\":[%u,%u]}", at[0], at[1]) - 1;
        }
        extern void pc_hw_recorded_frames(int counts[2][PC_FRAME_COUNT + 1]) __attribute__((weak));
        if (pc_hw_recorded_frames && used < (int)sizeof result - 32 * (PC_FRAME_COUNT + 1)) { /* (the newest frame's ops by frame: [none, frame 0, ...]) */
            int counts[2][PC_FRAME_COUNT + 1];
            pc_hw_recorded_frames(counts);
            for (int k = 0; k < 2; k++) {
                char list[16 * (PC_FRAME_COUNT + 1)];
                int at = 0;
                for (int f = 0; f <= PC_FRAME_COUNT; f++)
                    at += snprintf(list + at, sizeof list - (size_t)at, "%s%d", f ? "," : "", counts[k][f]);
                used += snprintf(result + used - 1, sizeof result - used + 1, ",\"recorded_%s\":[%s]}", k ? "sampled" : "areas", list) - 1;
            }
        }
        for (int k = 0; k < editor_count && used < (int)sizeof result - 64; k++)
            used += editor_keys[k].flag
                ? snprintf(result + used - 1, sizeof result - used + 1, ",\"%s\":%d}", editor_keys[k].name,
                      *editor_keys[k].flag) - 1
                : snprintf(result + used - 1, sizeof result - used + 1, ",\"%s\":%g}", editor_keys[k].name,
                      *editor_keys[k].value) - 1;
        for (int c = 0; c < 3; c++)
            for (int f = 0; f < 5 && used < (int)sizeof result - 64; f++)
                used += snprintf(result + used - 1, sizeof result - used + 1, ",\"glow_%s_%s\":%g}", glow_kinds[c],
                            glow_fields[f], c == 2 && f == 3 ? 0.0 : pc_glow_category[c][f])
                    - 1;
        if (pc_lighting_json && used < (int)sizeof result - 4096) {
            used += pc_lighting_json(result + used - 1, (int)sizeof result - used) - 1;
            snprintf(result + used, sizeof result - used, "}");
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "ui_bubbles")) {
        /* ui_bubbles.h: vector talk bubbles drawn, each recent bubble's
         * shape, placement (outline bounds as drawn and the game's whole
         * pixels) and outline; {path: N} adds bubble N's outline points. */
        pc_ui_bubbles_stats st;
        pc_ui_bubbles_get_stats(&st);
        int used = snprintf(result, sizeof result,
            "{\"ui_bubbles\":\"%s\",\"frames\":%ld,\"verified\":%ld,\"mismatched\":%ld,\"drawn\":%ld,"
            "\"native_per_output\":%g,\"lines_drawn\":%ld,\"bubbles\":[",
            pc_ui_bubbles_names[pc_ui_bubbles ? 1 : 0], st.frames, st.verified, st.mismatched, st.drawn,
            pc_hw_native_per_output(), pc_hw_lines_drawn);
        for (int i = 0; i < st.count && used < (int)sizeof result - 400; i++) {
            char game[64] = "null"; /* (the frame drawn is no longer kept) */
            if (st.bubble[i].game_bounds_found)
                snprintf(game, sizeof game, "[%d,%d,%d,%d]", st.bubble[i].game_bounds[0], st.bubble[i].game_bounds[1],
                    st.bubble[i].game_bounds[2], st.bubble[i].game_bounds[3]);
            used += snprintf(result + used, sizeof result - used,
                "%s{\"id\":%d,\"shape\":%d,\"flip\":%d,\"tail\":%d,\"points\":%d,\"bounds\":[%g,%g,%g,%g],"
                "\"game_bounds\":%s,\"frame\":%u,\"newest_frame\":%u,\"thickness\":%g,\"line_rgb\":%u}",
                i ? "," : "", st.bubble[i].id, st.bubble[i].shape, st.bubble[i].flip, st.bubble[i].tail,
                st.bubble[i].points, st.bubble[i].bounds[0], st.bubble[i].bounds[1], st.bubble[i].bounds[2],
                st.bubble[i].bounds[3], game, st.bubble[i].frame, st.bubble[i].newest_frame, st.bubble[i].thickness,
                st.bubble[i].line_rgb);
        }
        used += snprintf(result + used, sizeof result - used, "]");
        {
            long balloons, dots, marks; /* emote bubbles drawn again (ui_emotes.c) */
            pc_ui_emote_stats(&balloons, &dots, &marks);
            used += snprintf(result + used, sizeof result - used,
                ",\"emotes\":{\"balloons\":%ld,\"dots\":%ld,\"marks\":%ld}", balloons, dots, marks);
        }
        long long which;
        if (params && number_value(member(params, "path"), &which)) {
            float pts[128][2];
            int count = pc_ui_bubble_path((int)which, pts, 128);
            used += snprintf(result + used, sizeof result - used, ",\"path\":[");
            for (int i = 0; i < count && used < (int)sizeof result - 64; i++)
                used += snprintf(result + used, sizeof result - used, "%s[%g,%g]", i ? "," : "", pts[i][0], pts[i][1]);
            used += snprintf(result + used, sizeof result - used, "]");
        }
        snprintf(result + used, sizeof result - used, "}");
        reply(peer, id, result);
    } else if (!strcmp(method, "end_screen_font")) {
        /* The end screen's font look (ui_traced.h): {reload, save, on, <field>: value}, then every field. */
        char result[4096];
        int flag;
        double value;
        if (params && bool_value(member(params, "reload"), &flag) && flag)
            pc_ui_traced_look_reload();
        if (params && bool_value(member(params, "on"), &flag))
            pc_ui_traced_look_on(flag);
        const char* keys[64];
        float values[64];
        int given = 0;
        for (int i = 0; params && i < pc_ui_traced_look_count() && given < 64; i++) {
            const char* key = pc_ui_traced_look_field(i, NULL, NULL, NULL, NULL, NULL);
            if (real_value(member(params, key), &value)) {
                if (!isfinite(value)) {
                    fail(peer, id, -32602, "end_screen_font: the fields are finite numbers");
                    return;
                }
                keys[given] = key, values[given++] = (float)value;
            }
        }
        if (pc_ui_traced_look_set_many(given, keys, values) < 0) { /* (one change: the fields together) */
            fail(peer, id, -32602, "end_screen_font: the fields are finite numbers");
            return;
        }
        if (params && bool_value(member(params, "save"), &flag) && flag) {
            char error[300] = "";
            if (!pc_ui_traced_look_save(error, sizeof error)) {
                fail(peer, id, -32000, *error ? error : "end_screen_font: not saved");
                return;
            }
        }
        char font[256], font_json[256 * 6 + 8];
        const int font_in_use = pc_ui_traced_look_font(font, sizeof font);
        size_t used = (size_t)snprintf(result, sizeof result, "{\"on\":%s,\"font\":\"%s\",\"font_in_use\":%s,\"fields\":{",
            pc_ui_traced_look_on(-1) ? "true" : "false", json_escape(font_json, sizeof font_json, font), font_in_use ? "true" : "false");
        for (int i = 0; i < pc_ui_traced_look_count() && used + 120 < sizeof result; i++) {
            float v, lo, hi;
            const char* key = pc_ui_traced_look_field(i, &v, &lo, &hi, NULL, NULL);
            used += (size_t)snprintf(result + used, sizeof result - used, "%s\"%s\":{\"value\":%.6g,\"min\":%.6g,\"max\":%.6g}",
                i ? "," : "", key, (double)v, (double)lo, (double)hi);
        }
        snprintf(result + used, sizeof result - used, "}}");
        reply(peer, id, result);
    } else if (!strcmp(method, "ui_text")) {
        /* ui_text.h: the option, its styles (font, placement), fonts loaded,
         * glyph fields made, regions and labels drawn, the status words laid
         * out; {style, font, stretch, slant, embolden, aspect, small_caps,
         * outline, size, stroke, tracking, match_strokes} changes a style and {word_space,
         * edge_margin, popup_scale, descender_lift, info_words, info_slack,
         * info_tracking, word_gap, line_slack, min_gap, box_margin,
         * unboxed_room, align_tolerance, align_edge, stem_darkening, darken_full,
         * darken_none, icon_height, icon_weight, stroke_match, stroke_match_cap, stroke_match_angle} a tunable, as the settings keys do; {verify: true}
         * checks the glyph fields (pc_ui_text_verify). */
        char style[32], text[300];
        if (params && string_value(member(params, "style"), style, sizeof style)) {
            static const char* const keys[] = { "font", "stretch", "slant", "embolden", "aspect", "small_caps",
                "outline", "size", "stroke", "tracking", "match_strokes" };
            int known = 0;
            for (int i = 0; i < PC_UI_TEXT_STYLES; i++)
                known |= !strcmp(style, pc_ui_text_styles[i].name);
            if (!known) {
                fail(peer, id, -32602, "style: dialogue, menu, info, digits, status or labels");
                return;
            }
            for (int k = 0; k < (int)(sizeof keys / sizeof keys[0]); k++) {
                char key[64];
                double value;
                int flag;
                snprintf(key, sizeof key, "ui_text_%s_%s", style, keys[k]);
                if (k == 0 && string_value(member(params, "font"), text, sizeof text))
                    pc_ui_text_setting(key, text);
                else if (k && bool_value(member(params, keys[k]), &flag))
                    pc_ui_text_setting(key, flag ? "1" : "0");
                else if (k && real_value(member(params, keys[k]), &value)) {
                    snprintf(text, sizeof text, "%.6g", value);
                    pc_ui_text_setting(key, text);
                }
            }
        }
        {
            static const char* const tunables[] = { "word_space", "edge_margin", "popup_scale", "descender_lift",
                "info_words", "info_slack", "info_tracking", "word_gap", "line_slack", "min_gap", "box_margin",
                "unboxed_room", "align_tolerance", "align_edge", "stem_darkening", "darken_full", "darken_none", "icon_height",
                "icon_weight", "stroke_match", "stroke_match_cap", "stroke_match_angle" };
            for (int k = 0; k < (int)(sizeof tunables / sizeof tunables[0]); k++) {
                double value;
                char key[64];
                if (params && real_value(member(params, tunables[k]), &value)) {
                    snprintf(key, sizeof key, "ui_text_%s", tunables[k]);
                    snprintf(text, sizeof text, "%.6g", value);
                    pc_ui_text_setting(key, text);
                }
            }
        }
        if (params && string_value(member(params, "ui_text"), style, sizeof style))
            pc_ui_text_setting("ui_text", style);
        if (params && string_value(member(params, "layout"), style, sizeof style))
            pc_ui_text_setting("ui_text_layout", style);
        if (params && string_value(member(params, "bubble_align"), style, sizeof style))
            pc_ui_text_setting("ui_text_bubble_align", style);
        {
            double scale; /* the UI text scale (no setting yet; tests) */
            if (params && real_value(member(params, "scale"), &scale))
                pc_ui_text_set_scale((float)scale);
        }
        {
            int forget = 0;
            if (params && bool_value(member(params, "forget_signs"), &forget) && forget)
                pc_ui_text_forget_signs();
        }
        {
            int verify = 0; /* {verify: true}: every field made again on the drawing thread and compared ("verify" in the reply, next frame on) */
            if (params && bool_value(member(params, "verify"), &verify) && verify)
                pc_ui_text_verify();
        }
        /* {lines: PATH}: the lines laid out in the newest frame that drew
         * text (ui_text_layout line), as JSON into PATH. Tests. */
        long lines_bytes = -1;
        {
            char path[512];
            if (params && string_value(member(params, "lines"), path, sizeof path)) {
                int cap = 8 << 20;
                char* text_out = malloc((size_t)cap);
                FILE* out = text_out ? fopen(path, "wb") : NULL;
                if (out) {
                    lines_bytes = pc_ui_text_lines_json(text_out, cap);
                    fwrite(text_out, 1, (size_t)lines_bytes, out);
                    fclose(out);
                }
                free(text_out);
            }
        }
        /* {render: [tpage, clut, u0, v0, u1, v1], factor, path}: that 2D
         * region drawn from the font as the atlas would (a glyph or a
         * label; PS1 colours, little-endian u16, row by row) into PATH;
         * the reply's "render" has its size (ok 0: not text). Tests. */
        const char* render = params ? member(params, "render") : NULL;
        int rendered = -1, rw = 0, rh = 0;
        if (render) {
            int r[6];
            long long factor = 8;
            char path[512];
            number_value(member(params, "factor"), &factor);
            if (sscanf(render, " [ %d , %d , %d , %d , %d , %d ]", &r[0], &r[1], &r[2], &r[3], &r[4], &r[5]) != 6
                || r[2] < 0 || r[3] < 0 || r[4] > 255 || r[5] > 255 || r[4] < r[2] || r[5] < r[3] || factor < 1
                || factor > 16 || !string_value(member(params, "path"), path, sizeof path)) {
                fail(peer, id, -32602, "render needs [tpage, clut, u0, v0, u1, v1] in a page, factor 1-16 and path");
                return;
            }
            extern pc_tex_view pc_renderer_tex_view(int);
            rw = (r[4] - r[2] + 1) * (int)factor, rh = (r[5] - r[3] + 1) * (int)factor;
            uint32_t* texels = malloc((size_t)rw * rh * sizeof *texels);
            pc_tex_view vram = pc_renderer_tex_view(0);
            rendered = texels && pc_tex_view_valid(vram)
                    && pc_ui_text_render(vram, (unsigned)r[0], (unsigned)r[1], r[2], r[3], r[4], r[5], (int)factor,
                        texels);
            if (rendered) /* distance texels as the PS1 colours drawn at that factor */
                pc_ui_text_resolve(vram, (unsigned)r[1], texels, rw * rh, (int)factor, -1.0f);
            FILE* out = rendered ? fopen(path, "wb") : NULL;
            for (int i = 0; out && i < rw * rh; i++) {
                unsigned char b[2] = { (unsigned char)(texels[i] & 255), (unsigned char)(texels[i] >> 8 & 255) };
                fwrite(b, 1, 2, out);
            }
            if (out)
                fclose(out);
            free(texels);
        }
        int used = pc_ui_text_json(result, (int)sizeof result);
        {
            /* The text overlay (gpu_hw.c): triangles held back now (-1: not holding), drawn into the
             * picture since (baked; baked_own: by a draw of their own line) and presented at the window's resolution; the presented view in
             * the window (x, y from its top-left, width, height). */
            extern void pc_hw_text_overlay_stats(long*, long*, long*, long*) __attribute__((weak));
            extern int pc_gl_view[4] __attribute__((weak));
            long held = -1, baked = 0, presented = 0, own = 0;
            if (pc_hw_text_overlay_stats)
                pc_hw_text_overlay_stats(&held, &baked, &presented, &own);
            int view[4] = { 0, 0, 0, 0 };
            if (&pc_gl_view)
                memcpy(view, pc_gl_view, sizeof view);
            if (used > 1 && used < (int)sizeof result - 160)
                used += snprintf(result + used - 1, sizeof result - used + 1,
                            ",\"overlay\":{\"held\":%ld,\"baked\":%ld,\"baked_own\":%ld,\"presented\":%ld,\"view\":[%d,%d,%d,%d]}}",
                            held, baked, own, presented, view[0], view[1], view[2], view[3])
                      - 1;
        }
        if (rendered >= 0 && used > 1 && used < (int)sizeof result - 64)
            used += snprintf(result + used - 1, sizeof result - used + 1,
                        ",\"render\":{\"ok\":%d,\"w\":%d,\"h\":%d}}", rendered, rw, rh)
                  - 1;
        if (lines_bytes >= 0 && used > 1 && used < (int)sizeof result - 64)
            snprintf(result + used - 1, sizeof result - used + 1, ",\"lines_bytes\":%ld}", lines_bytes);
        reply(peer, id, result);
    } else if (!strcmp(method, "button_prompts")) {
        /* button_prompts.h: {button_prompts: mode} sets the mode; {device:
         * "keyboard" | "playstation" | "xbox" | "nintendo", variant} stands in
         * for the device used last; {bind: {"bind_key_circle": "c",
         * "bind_pad_circle": "south", ...}} applies binding settings lines;
         * {colors: {...}, dim_mix} the icons' colours (below). */
        char text[96];
        if (params && string_value(member(params, "button_prompts"), text, sizeof text)
            && !pc_button_prompts_setting("button_prompts", text)) {
            fail(peer, id, -32602, "button_prompts: auto, playstation, xbox, nintendo, keyboard or original");
            return;
        }
        /* {style: solid | outline | color_solid | color_outline, scale: 0.4-1}. */
        if (params && string_value(member(params, "style"), text, sizeof text)) {
            int found = -1;
            for (int k = 0; k < PC_PROMPTS_STYLES; k++)
                if (!strcmp(text, pc_button_prompts_style_names[k]))
                    found = k;
            if (found < 0) {
                fail(peer, id, -32602, "style: solid, outline, color_solid or color_outline");
                return;
            }
            pc_button_prompts_style = found;
        }
        /* {dpad: cross | dim | lit} (the shortcut cross's D-pad);
         * {cross_actions: 0-15} stands in for the arms with a usable action
         * (bits up, left, right, down) whatever the game reports, -1 ends it. */
        if (params && string_value(member(params, "dpad"), text, sizeof text)) {
            int found = -1;
            for (int k = 0; k < PC_PROMPTS_DPADS; k++)
                if (!strcmp(text, pc_button_prompts_dpad_names[k]))
                    found = k;
            if (found < 0) {
                fail(peer, id, -32602, "dpad: cross, dim or lit");
                return;
            }
            pc_button_prompts_dpad = found;
        }
        long long actions;
        if (params && number_value(member(params, "cross_actions"), &actions))
            pc_button_prompts_cross_override((int)actions);
        double prompt_scale;
        if (params && real_value(member(params, "scale"), &prompt_scale)) {
            if (prompt_scale < 0.4 || prompt_scale > 1.0) {
                fail(peer, id, -32602, "scale: 0.4-1");
                return;
            }
            pc_button_prompts_scale = (float)prompt_scale;
        }
        if (params && string_value(member(params, "device"), text, sizeof text)) {
            long long variant = 0;
            number_value(member(params, "variant"), &variant);
            int family = 0;
            for (int k = PC_PROMPTS_PLAYSTATION; k <= PC_PROMPTS_KEYBOARD; k++)
                if (!strcmp(text, pc_button_prompts_names[k]))
                    family = k;
            if (!family) {
                fail(peer, id, -32602, "device: playstation, xbox, nintendo or keyboard");
                return;
            }
            pc_button_prompts_device(family, (int)variant);
        }
        int clear = 0;
        if (params && bool_value(member(params, "clear_shown"), &clear) && clear)
            pc_button_prompts_shown_reset();
        const char* bind = params ? member(params, "bind") : NULL;
        if (bind && *(bind = skip(bind)) == '{') {
            const char* p = skip(bind + 1);
            while (*p == '"') {
                char key[64], value[96];
                string_value(p, key, sizeof key);
                p = skip(value_end(p));
                if (*p != ':' || !string_value(skip(p + 1), value, sizeof value)) {
                    fail(peer, id, -32602, "bind: an object of setting keys and string values");
                    return;
                }
                if (strncmp(key, "bind_", 5) || !pc_button_prompts_setting(key, value)) {
                    fail(peer, id, -32602, "bind: keys are bind_key_<button> or bind_pad_<button>");
                    return;
                }
                p = skip(value_end(skip(p + 1)));
                if (*p == ',')
                    p = skip(p + 1);
            }
        }
        /* {colors: {"playstation_circle": "#rrggbb", ...}} (settings button_prompts_color_<name>), {dim_mix: 0-1}. */
        const char* colors = params ? member(params, "colors") : NULL;
        if (colors && *(colors = skip(colors)) == '{') {
            const char* p = skip(colors + 1);
            while (*p == '"') {
                char key[64], name[40], value[32];
                string_value(p, name, sizeof name);
                p = skip(value_end(p));
                snprintf(key, sizeof key, "button_prompts_color_%s", name);
                if (*p != ':' || !string_value(skip(p + 1), value, sizeof value) || !pc_button_prompts_setting(key, value)) {
                    fail(peer, id, -32602, "colors: an object of colour names (neutral, playstation_triangle, ..., "
                                         "xbox_y, dim) and \"#rrggbb\" values");
                    return;
                }
                p = skip(value_end(skip(p + 1)));
                if (*p == ',')
                    p = skip(p + 1);
            }
        }
        double dim_mix;
        if (params && real_value(member(params, "dim_mix"), &dim_mix)) {
            if (dim_mix < 0 || dim_mix > 1) {
                fail(peer, id, -32602, "dim_mix: 0-1");
                return;
            }
            snprintf(text, sizeof text, "%.9g", dim_mix);
            pc_button_prompts_setting("button_prompts_dim_mix", text);
        }
        int used = pc_button_prompts_json(result, (int)sizeof result);
        /* {icon: button name, size}: the native menus' image (pc_prompt_glyph). */
        extern pc_prompt_image pc_prompt_glyph(int, float) __attribute__((weak));
        if (params && string_value(member(params, "icon"), text, sizeof text) && pc_prompt_glyph
            && used < (int)sizeof result - 300) {
            long long size = 24;
            number_value(member(params, "size"), &size);
            int button = pc_pad_button_index(text);
            pc_prompt_image g = pc_prompt_glyph(button, (float)size);
            snprintf(result + used - 1, sizeof result - used + 1,
                ",\"icon\":{\"button\":%d,\"texture\":%s,\"w\":%g,\"h\":%g,\"uv0\":[%g,%g],\"uv1\":[%g,%g],"
                "\"generation\":%u,\"device\":%d}}",
                button, g.texture ? "true" : "false", g.w, g.h, g.uv0[0], g.uv0[1], g.uv1[0], g.uv1[1],
                pc_button_prompts_generation(), pc_button_prompts_family());
        }
        /* {icon_color: button name}: the icon's mean ink colour (alpha-weighted 0..255 r, g, b; the native
         * menus' RGBA icon at 32 px), null without an icon (tests: button_prompts_color_*). */
        if (params && string_value(member(params, "icon_color"), text, sizeof text)) {
            static uint32_t rgba[32 * 128];
            int w = 0, h = 0, button = pc_pad_button_index(text);
            double sum[4] = { 0, 0, 0, 0 };
            if (pc_button_prompts_icon_rgba(button, 32, rgba, 128, &w, &h))
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        uint32_t c = rgba[y * 128 + x];
                        double a = (c >> 24) / 255.0;
                        sum[0] += (c & 255) * a, sum[1] += (c >> 8 & 255) * a, sum[2] += (c >> 16 & 255) * a, sum[3] += a;
                    }
            used = (int)strlen(result) - 1;
            if (sum[3] > 0)
                snprintf(result + used, sizeof result - used, ",\"icon_color\":[%.1f,%.1f,%.1f]}", sum[0] / sum[3],
                    sum[1] / sum[3], sum[2] / sum[3]);
            else
                snprintf(result + used, sizeof result - used, ",\"icon_color\":null}");
        }
        /* {mask: [u0, v0, u1, v1, factor, scale]}: which texels the icon of
         * that region of the field UI page (768, 0; CLUT 944, 223) has at that
         * atlas factor and internal scale, as rows of 0/1 (tests). */
        const char* mask_param = params ? member(params, "mask") : NULL;
        int m[6];
        if (mask_param
            && sscanf(mask_param, " [ %d , %d , %d , %d , %d , %d ]", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
            extern pc_tex_view pc_renderer_tex_view(int);
            static unsigned char bits[256 * 256];
            pc_tex_view view = pc_renderer_tex_view(0);
            int n = pc_tex_view_valid(view)
                      ? pc_button_prompts_mask(view, 12, 223u << 6 | 944 / 16, m[0], m[1], m[2], m[3], m[4],
                            m[5], bits)
                      : 0;
            int w = n ? (m[2] - m[0] + 1) * m[4] : 0, h = w ? n / w : 0;
            used = (int)strlen(result) - 1;
            used += snprintf(result + used, sizeof result - used, ",\"mask\":{\"w\":%d,\"h\":%d,\"rows\":[", w, h);
            for (int y = 0; y < h && used < (int)sizeof result - w - 16; y++) {
                result[used++] = y ? ',' : ' ', result[used++] = '"';
                for (int x = 0; x < w; x++)
                    result[used++] = bits[y * w + x] ? '1' : '0';
                result[used++] = '"';
            }
            snprintf(result + used, sizeof result - used, "]}}");
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "ui_upscale")) {
        /* 2D / UI magnification statistics; {verify: true} also reads the
         * atlas back and checks it against the CPU reference of MMPX; {full:
         * "sprite" | "glyph"}: the next sprite or glyph image found
         * mid-frame is taken as not fitting (its caller starts the atlas afresh
         * there: gpu_hw.c restart_atlas); {remake_fails: true}: the next change of the atlas's factor finds its first font-drawn image
         * not drawn again (the frames let go as when it cannot be). */
        int flag = 0;
        long mismatches = -1, foreign = -1;
        int checked = -1;
        if (params && bool_value(member(params, "verify"), &flag) && flag)
            checked = pc_ui_upscale_verify(&mismatches, &foreign);
        if (params && bool_value(member(params, "reset"), &flag) && flag)
            pc_ui_upscale_reset();
        if (params && bool_value(member(params, "remake_fails"), &flag) && flag)
            pc_ui_upscale_fail_remake();
        extern void pc_hw_ask_atlas_full(int kind) __attribute__((weak));
        char full[16];
        if (params && &pc_hw_ask_atlas_full && string_value(member(params, "full"), full, sizeof full))
            pc_hw_ask_atlas_full(!strcmp(full, "sprite") ? 1 : !strcmp(full, "glyph") ? 2 : 0);
        char path[400];
        int area[4] = { 0, 0, 0, 0 };
        /* {poke: [x, y, w, h, value]}: native VRAM rectangle set to `value`
         * and uploaded as LoadImage would (tests: a texture page changing
         * under the cache). */
        const char* poke = params ? member(params, "poke") : NULL;
        if (poke) {
            int r[5];
            if (sscanf(poke, " [ %d , %d , %d , %d , %d ]", &r[0], &r[1], &r[2], &r[3], &r[4]) != 5 || r[0] < 0
                || r[1] < 0 || r[2] < 1 || r[3] < 1 || r[0] + r[2] > 1024 || r[1] + r[3] > 512) {
                fail(peer, id, -32602, "poke needs [x, y, w, h, value] inside VRAM");
                return;
            }
            extern void pc_vram_poke(int x, int y, int w, int h, unsigned value); /* a stream upload (boot_runtime.c) */
            pc_vram_poke(r[0], r[1], r[2], r[3], (unsigned)r[4]);
        }
        /* {mask: PATH}: where magnified 2D was drawn since the last mask
         * (1024 x 512 PGM). */
        if (params && string_value(member(params, "mask"), path, sizeof path) && pc_ui_upscale_mask(path)) {
            fail(peer, id, -32000, "cannot write the mask");
            return;
        }
        /* {redraw: PATH}: the newest frame drawn again as recorded (with the
         * current options) and the scaled target written there (PPM);
         * scene: true, its own draws alone from its opening (no records, no
         * held text: what the live target holds for it). */

        if (params && string_value(member(params, "redraw"), path, sizeof path)) {
            extern int pc_hw_redraw(int area[4]);
            extern int pc_hw_redraw_scene;
            int scene = 0;
            bool_value(member(params, "scene"), &scene);
            pc_hw_redraw_scene = scene;
            const int failed = pc_hw_redraw(area);
            pc_hw_redraw_scene = 0;
            if (failed || !pc_hw_dump || pc_hw_dump(path, PC_HW_DUMP_REPLAY, NULL)) {
                fail(peer, id, -32000, "nothing recorded to redraw");
                return;
            }
        }
        pc_ui_upscale_stats st;
        pc_ui_upscale_get_stats(&st);
        extern void pc_hw_display_rect(int r[4]);
        int display[4];
        pc_hw_display_rect(display);
        snprintf(result, sizeof result,
            "{\"display\":[%d,%d,%d,%d],\"area\":[%d,%d,%d,%d],\"mode\":\"%s\",\"factor\":%d,\"backend\":\"%s\",\"lookups\":%ld,\"hits\":%ld,\"misses\":%ld,"
            "\"bypassed\":%ld,\"over_budget\":%ld,\"resets\":%ld,\"entries\":%ld,\"texels\":%ld,"
            "\"frame_lookups\":%ld,\"frame_misses\":%ld,\"frame_ms\":%.4f,\"miss_ms\":%.4f,\"verified\":%d,"
            "\"mismatches\":%ld,\"foreign\":%ld,\"precise\":%ld,\"fractional\":%ld,\"recorded\":%ld}",
            display[0], display[1], display[2], display[3], area[0], area[1], area[2], area[3], pc_ui_upscale_names[pc_ui_upscale ? 1 : 0], st.factor,
            st.gpu == 1 ? "vulkan" : st.gpu == 2 ? "gl" : "cpu", st.lookups, st.hits, st.misses, st.bypassed,
            st.over_budget, st.resets, st.entries, st.texels, st.frame_lookups, st.frame_misses, st.frame_ms,
            st.miss_ms, checked, mismatches, foreign, st.precise, st.fractional, st.recorded);
        long long want = 0;
        if (params && number_value(member(params, "regions"), &want) && want > 0) {
            static int regions[64][5];
            int count = pc_ui_upscale_regions(regions, want > 64 ? 64 : (int)want);
            size_t used = strlen(result) - 1;
            used += snprintf(result + used, sizeof result - used, ",\"regions\":[");
            for (int k = 0; k < count && used < sizeof result - 64; k++)
                used += snprintf(result + used, sizeof result - used, "%s[%d,%d,%d,%d,%d]", k ? "," : "", regions[k][0],
                    regions[k][1], regions[k][2], regions[k][3], regions[k][4]);
            snprintf(result + used, sizeof result - used, "]}");
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "card")) {
        /* Tests that save (memory_card.c): {fail_writes: 0|1} refuses the card's writes (as the Room
         * Browser's warp does), {unformatted: 0|1} makes the cards read as unformatted until one is
         * formatted; the result: data writes made so far ("writes") and the flags. */
        extern unsigned pc_card_write_count(void);
        extern void pc_card_test_flags(int fail, int new_card);
        extern void pc_card_test_state(int* fail, int* new_card);
        int fail = -1, fresh = -1, flag;
        if (params && bool_value(member(params, "fail_writes"), &flag))
            fail = flag;
        else if (params && number_value(member(params, "fail_writes"), &n))
            fail = n != 0;
        if (params && bool_value(member(params, "unformatted"), &flag))
            fresh = flag;
        else if (params && number_value(member(params, "unformatted"), &n))
            fresh = n != 0;
        pc_card_test_flags(fail, fresh);
        pc_card_test_state(&fail, &fresh);
        /* {slot: 0|1, export: "path"} writes the slot's saves as a card image (a file that is not there yet);
         * {slot, import: "path"} adds a card image's saves to the native store: "message" says what happened. */
        extern int pc_save_export_card(int slot, const char* path, char* msg, unsigned size);
        extern int pc_save_import_card(int slot, const char* path, char* msg, unsigned size);
        char path[512], message[400] = "", escaped[800];
        long long slot = 0;
        int done = 0;
        if (params)
            number_value(member(params, "slot"), &slot);
        if (params && string_value(member(params, "export"), path, sizeof path))
            done = pc_save_export_card((int)slot, path, message, sizeof message) == 0 ? 1 : -1;
        else if (params && string_value(member(params, "import"), path, sizeof path))
            done = pc_save_import_card((int)slot, path, message, sizeof message) >= 0 ? 1 : -1;
        for (size_t i = 0, o = 0; ; i++) { /* the message (400 bytes at most) as a JSON string: 800 hold it */
            if (!message[i]) {
                escaped[o] = 0;
                break;
            }
            if (message[i] == '"' || message[i] == '\\')
                escaped[o++] = '\\';
            escaped[o++] = (unsigned char)message[i] < 0x20 ? ' ' : message[i];
        }
        snprintf(result, sizeof result,
            "{\"writes\":%u,\"fail_writes\":%d,\"unformatted\":%d,\"done\":%d,\"message\":\"%s\"}",
            pc_card_write_count(), fail, fresh, done, escaped);
        reply(peer, id, result);
    } else if (!strcmp(method, "spu")) {
        extern int pc_spu_status_json(char*, int) __attribute__((weak)); /* audio_spu.cpp */
        if (!pc_spu_status_json) {
            fail(peer, id, -32000, "spu needs the audio build");
            return;
        }
        int stop_stream = 0;
        if (params && bool_value(member(params, "stop_stream"), &stop_stream) && stop_stream) {
            extern void vs_audio_controlStopCutsceneStream(void) __attribute__((weak));
            if (!vs_audio_controlStopCutsceneStream) {
                fail(peer, id, -32000, "stop_stream needs the sound driver");
                return;
            }
            vs_audio_controlStopCutsceneStream();
        }
        pc_spu_status_json(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "spu_sample_dump") && getenv("ROOD_TEST_SAMPLE_DUMP")) {
        extern int pc_sound_bank_dump_sample(int, unsigned, const char*) __attribute__((weak));
        char path[1024];
        long long bank, instrument;
        if (!pc_sound_bank_dump_sample || !params ||
            !number_value(member(params, "bank"), &bank) || bank < 0 || bank > 9999 ||
            !number_value(member(params, "instrument"), &instrument) ||
            instrument < 0 || instrument > UINT32_MAX ||
            !string_value(member(params, "path"), path, sizeof path)) {
            fail(peer, id, -32602, "spu_sample_dump needs a bank id, instrument number and raw PCM output path");
            return;
        }
        int frames = pc_sound_bank_dump_sample((int)bank, (unsigned)instrument, path);
        if (frames < 0) {
            fail(peer, id, -32000, "sample is unavailable or has no End block in the bank");
            return;
        }
        snprintf(result, sizeof result, "{\"frames\":%d}", frames);
        reply(peer, id, result);
    } else if (!strcmp(method, "spu_banks")) {
        extern int pc_sound_bank_status_json(char*, int) __attribute__((weak)); /* sound_bank.c */
        if (!pc_sound_bank_status_json || pc_sound_bank_status_json(result, sizeof result) < 0) {
            fail(peer, id, -32000, "SPU bank status unavailable");
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "system")) {
        /* System settings that live outside project_settings' variables (window mode: boot_window.c, master
         * volume: audio_output.c, brightness: gl_present.c) and the binding capture. */
        extern int pc_window_mode_get(void), pc_master_volume_get(void), pc_brightness_get(void);
        extern void pc_window_mode_set(int), pc_master_volume_set(int), pc_brightness_set(int);
        extern int pc_window_mode_json(char*, int), pc_capture_json(char*, int);
        extern int pc_window_inject_key(const char*, int), pc_window_inject_pad(const char*, int);
        extern int pc_window_inject_mouse(float, float, int, int);
        extern float pc_master_gain(void);
        extern unsigned pc_audio_output_recorded(void);
        static const char* const modes[3] = { "windowed", "borderless", "fullscreen" };
        char text[32];
        int flag = 1;
        if (params && string_value(member(params, "window_mode"), text, sizeof text))
            for (int k = 0; k < 3; k++)
                if (!strcmp(text, modes[k]))
                    pc_window_mode_set(k);
        /* the display back-ends (boot_window.c): display "<index> <name>", fullscreen_mode "WxH@Hz" | desktop,
         * vsync, remember_window; applied directly (no "Keep these settings?": tests) */
        extern void pc_display_choose(const char*), pc_fullscreen_mode_choose(const char*), pc_vsync_set(int),
            pc_window_remember_set(int);
        extern int pc_window_display_json(char*, int);
        char value[128];
        if (params && string_value(member(params, "display"), value, sizeof value))
            pc_display_choose(value);
        if (params && string_value(member(params, "fullscreen_mode"), value, sizeof value))
            pc_fullscreen_mode_choose(value);
        if (params && bool_value(member(params, "vsync"), &flag))
            pc_vsync_set(flag);
        if (params && bool_value(member(params, "remember_window"), &flag))
            pc_window_remember_set(flag);
        flag = 1;
        if (params && number_value(member(params, "master_volume"), &n))
            pc_master_volume_set((int)n);
        if (params && number_value(member(params, "brightness"), &n))
            pc_brightness_set((int)n);
        if (params && string_value(member(params, "bind"), text, sizeof text)) {
            char row_id[48];
            snprintf(row_id, sizeof row_id, "bind_%s", text);
            int i = pc_ui_settings_catalog_index(row_id);
            pc_ui_setting_row row;
            if (i < 0 || !pc_ui_settings_catalog_row(i, &row) || row.kind != PC_UI_SET_BINDING
                || !pc_ui_settings_catalog_activate(i)) {
                fail(peer, id, -32000, "no binding capture for that button");
                return;
            }
        }
        if (params)
            bool_value(member(params, "down"), &flag);
        if (params && string_value(member(params, "key"), text, sizeof text) && pc_window_inject_key(text, flag)) {
            fail(peer, id, -32602, "key: a settings key name (bind_key_*)");
            return;
        }
        if (params && string_value(member(params, "pad"), text, sizeof text) && pc_window_inject_pad(text, flag)) {
            fail(peer, id, -32602, "pad: a gamepad element name (bind_pad_*)");
            return;
        }
        /* virtual_pad: the element on an SDL virtual gamepad (boot_gamepad.c), read
         * by the game as a real pad's (system {pad} only reaches the capture) */
        if (params && string_value(member(params, "virtual_pad"), text, sizeof text)) {
            extern int pc_pad_element_from_name(const char*);
            extern int pc_controller_virtual_set(int, int) __attribute__((weak));
            int element = pc_pad_element_from_name(text);
            if (!pc_controller_virtual_set || element < 0 || pc_controller_virtual_set(element, flag)) {
                fail(peer, id, -32602, "virtual_pad: a gamepad element name, and SDL virtual joysticks available");
                return;
            }
        }
        const char* mouse = params ? member(params, "mouse") : NULL;
        if (mouse) {
            double xy[2] = { 0, 0 }, button = 1, wheel = 0;
            int got = 0;
            const char* q = mouse;
            while (*q == ' ' || *q == '[')
                q++;
            for (; got < 2 && *q; got++) {
                char* end;
                xy[got] = strtod(q, &end);
                if (end == q)
                    break;
                q = end;
                while (*q == ' ' || *q == ',')
                    q++;
            }
            real_value(member(params, "button"), &button);
            real_value(member(params, "wheel"), &wheel);
            if (got < 2 || pc_window_inject_mouse((float)xy[0], (float)xy[1], (int)button,
                               button == 0 ? (int)wheel : flag)) {
                fail(peer, id, -32602, "mouse: [x, y] in window pixels");
                return;
            }
        }
        char window_json[512], capture_json[512], display_json[1024], cursor_json[192];
        extern int pc_cursor_state_json(char*, int);
        pc_cursor_state_json(cursor_json, sizeof cursor_json);
        pc_window_mode_json(window_json, sizeof window_json);
        pc_capture_json(capture_json, sizeof capture_json);
        pc_window_display_json(display_json, sizeof display_json);
        snprintf(result, sizeof result,
            "{\"window_mode\":\"%s\",\"master_volume\":%d,\"gain\":%g,\"audio_recorded\":%u,\"brightness\":%d,"
            "\"window\":%s,\"capture\":%s,\"display\":%s,\"cursor\":%s}",
            modes[pc_window_mode_get() % 3], pc_master_volume_get(), pc_master_gain(), pc_audio_output_recorded(),
            pc_brightness_get(), window_json, capture_json, display_json, cursor_json);
        reply(peer, id, result);
    } else if (!strcmp(method, "options")) {
        /* The Option pages (pc/docs/Extensions.md "Option pages"): the classic screen in the game's own Option
         * screen (pc/src/ui/classic_options.c, battle builds: {screen, ready, page, title, depth, focus,
         * focus_id, top, rows, entries, confirm, info}); {keep: true} / {revert: true} answer "Keep these
         * settings?" (display_confirm.h) whichever screen asks; {style: {name: value, ...}} sets look and feel
         * values (option_style.h; {style_reset: true} the defaults); the reply's "style" has them all. */
        extern int pc_options_json(char*, int) __attribute__((weak));
        extern int pc_display_confirm_pending(void);
        extern void pc_display_confirm_keep(void), pc_display_confirm_revert(void);
        extern int pc_option_style_count(void), pc_option_style_set(const char*, double);
        extern const char* pc_option_style_name(int);
        extern void pc_option_style_reset(void);
        extern int pc_option_style_json(char*, int);
        int flag = 0;
        double v;
        if (params && bool_value(member(params, "keep"), &flag) && flag)
            pc_display_confirm_keep();
        if (params && bool_value(member(params, "revert"), &flag) && flag)
            pc_display_confirm_revert();
        if (params && bool_value(member(params, "style_reset"), &flag) && flag)
            pc_option_style_reset();
        const char* style = params ? member(params, "style") : NULL;
        for (int i = 0; style && i < pc_option_style_count(); i++)
            if (real_value(member(style, pc_option_style_name(i)), &v))
                pc_option_style_set(pc_option_style_name(i), v);
        static char classic[65536];
        char style_json[1024];
        if (pc_options_json)
            pc_options_json(classic, sizeof classic);
        else
            snprintf(classic, sizeof classic, "null");
        pc_option_style_json(style_json, sizeof style_json);
        snprintf(result, sizeof result, "{\"classic\":%s,\"pending\":%s,\"style\":%s}", classic,
            pc_display_confirm_pending() ? "true" : "false", style_json);
        reply(peer, id, result);
    } else if (!strcmp(method, "settings")) {
        /* The user settings file (ROOD_SETTINGS): {action: "save" | "load"}; {apply: "key value" or a list of
         * them} applies settings lines now (any key, as the file has them; not saved); {get: "key"} replies
         * its line as pc_settings_write gives it. */
        extern void pc_settings_save(void) __attribute__((weak));
        extern void pc_settings_load(void) __attribute__((weak));
        extern const char* pc_settings_status(void) __attribute__((weak));
        extern const char* pc_settings_path(void) __attribute__((weak));
        extern void pc_settings_apply(const char*) __attribute__((weak));
        extern int pc_settings_line(const char*, char*, int) __attribute__((weak));
        char action[16] = "", key[64] = "";
        static char lines[4096];
        if (params)
            string_value(member(params, "action"), action, sizeof action);
        if (!pc_settings_save) {
            fail(peer, id, -32000, "no settings (overlay)");
            return;
        }
        if (!strcmp(action, "save"))
            pc_settings_save();
        else if (!strcmp(action, "load"))
            pc_settings_load();
        const char* apply = params ? member(params, "apply") : NULL;
        if (apply && *(apply = skip(apply)) == '[') { /* a list: one line each */
            size_t used_lines = 0;
            const char* p = skip(apply + 1);
            lines[0] = 0;
            while (*p == '"' && used_lines + 2 < sizeof lines) {
                string_value(p, lines + used_lines, sizeof lines - used_lines - 1);
                used_lines += strlen(lines + used_lines);
                lines[used_lines++] = '\n';
                lines[used_lines] = 0;
                if (!(p = value_end(p)))
                    break;
                p = skip(p);
                if (*p == ',')
                    p = skip(p + 1);
            }
            pc_settings_apply(lines);
        } else if (string_value(apply, lines, sizeof lines))
            pc_settings_apply(lines);
        if (pc_lighting_sync)
            pc_lighting_sync(); /* a loaded preset applies now */
        const char* path = pc_settings_path();
        int used = snprintf(result, sizeof result, "{\"status\":\"%s\",\"path\":\"%s\"", json_str(pc_settings_status()),
            json_str(path));
        if (params && string_value(member(params, "get"), key, sizeof key)) {
            char line[1024];
            int found = pc_settings_line(key, line, sizeof line);
            used += snprintf(result + used, sizeof result - (size_t)used, ",\"line\":%s%s%s", found ? "\"" : "",
                found ? json_str(line) : "null", found ? "\"" : "");
        }
        snprintf(result + used, sizeof result - (size_t)used, "}");
        reply(peer, id, result);
    } else if (!strcmp(method, "sfx")) {
        /* The sounds played since the last {reset: true}: bank 0x7E (the menus') by name, every id of it,
         * and the other banks' total; actors: the last 128 actor sounds, [slot, id, heard]; placed: the last 64 sounds with a
         * place in the world, [vsync, slot or -1, x, y, z, pan, volume]. */
        int flag = 0, n;
        if (params)
            bool_value(member(params, "reset"), &flag);
        n = snprintf(result, sizeof result,
            "{\"change\":%u,\"select\":%u,\"leave\":%u,\"invalid\":%u,\"other\":%u,\"menu\":[", sfx_menu[4],
            sfx_menu[5], sfx_menu[6], sfx_menu[7], sfx_other);
        for (int k = 0; k < 32 && n > 0 && n < (int)sizeof result - 16; ++k)
            n += snprintf(result + n, sizeof result - (size_t)n, k ? ",%u" : "%u", sfx_menu[k]);
        n += snprintf(result + n, sizeof result - (size_t)n, "],\"actor_count\":%u,\"actors\":[", sfx_actors);
        for (unsigned k = sfx_actors > 128 ? sfx_actors - 128 : 0; k < sfx_actors && n > 0 && n < (int)sizeof result - 24; ++k)
            n += snprintf(result + n, sizeof result - (size_t)n, "%s[%u,%u,%u]", k == (sfx_actors > 128 ? sfx_actors - 128 : 0) ? "" : ",",
                sfx_actor[k % 128].slot, sfx_actor[k % 128].id, sfx_actor[k % 128].audible);
        n += snprintf(result + n, sizeof result - (size_t)n, "],\"placed_count\":%u,\"placed\":[", sfx_places);
        for (unsigned k = sfx_places > 64 ? sfx_places - 64 : 0, first = k; k < sfx_places && n > 0 && n < (int)sizeof result - 80; ++k)
            n += snprintf(result + n, sizeof result - (size_t)n, "%s[%u,%d,%d,%d,%d,%d,%d]", k == first ? "" : ",", sfx_placed[k % 64].vsync,
                sfx_placed[k % 64].slot, sfx_placed[k % 64].at[0], sfx_placed[k % 64].at[1], sfx_placed[k % 64].at[2],
                sfx_placed[k % 64].heard >> 16, sfx_placed[k % 64].heard & 0xFFFF);
        /* menu_vsync: the vsync each menu sound was last played; running: the menu sounds still running on an effect
         * channel now; file_cue: the file screens' last wait after the select sound (main.c pc_file_cue_hold): the
         * vsync it began, the select sound last seen running, the file step went on, and the waits so far. */
        extern unsigned pc_file_cue_report[4] __attribute__((weak));  /* main.c */
        extern int pc_sfx_id_running(unsigned id) __attribute__((weak)); /* 25AC.c */
        static const unsigned no_report[4];
        const unsigned* cue = pc_file_cue_report ? pc_file_cue_report : no_report;
        n += snprintf(result + n, sizeof result - (size_t)n, "],\"menu_vsync\":[");
        for (int k = 0; k < 32 && n > 0 && n < (int)sizeof result - 16; ++k)
            n += snprintf(result + n, sizeof result - (size_t)n, k ? ",%u" : "%u", sfx_menu_vsync[k]);
        n += snprintf(result + n, sizeof result - (size_t)n, "],\"running\":[");
        for (int k = 0, first = 1; k < 32 && n > 0 && n < (int)sizeof result - 16; ++k)
            if (pc_sfx_id_running && pc_sfx_id_running((unsigned)k)) {
                n += snprintf(result + n, sizeof result - (size_t)n, first ? "%d" : ",%d", k);
                first = 0;
            }
        snprintf(result + n, sizeof result - (size_t)n,
            "],\"file_cue\":{\"begin\":%u,\"select_end\":%u,\"release\":%u,\"waits\":%u}}", cue[0], cue[1],
            cue[2], cue[3]);
        if (flag) {
            memset(sfx_menu, 0, sizeof sfx_menu);
            memset(sfx_menu_vsync, 0, sizeof sfx_menu_vsync);
            sfx_other = 0;
            sfx_actors = 0;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "texmem")) {
        /* {x, y, w, h}: a rectangle of the renderer's texture memory (the game keeps no copy), little-endian words as hex. */
        extern int pc_hwc_texmem_read(int, int, int, int, uint16_t*);
        long long x = 0, y = 0, w = 0, h = 0;
        static uint16_t words[16384];
        if (!params || !number_value(member(params, "x"), &x) || !number_value(member(params, "y"), &y)
            || !number_value(member(params, "w"), &w) || !number_value(member(params, "h"), &h)
            || x < 0 || y < 0 || w < 1 || h < 1 || x + w > 1024 || y + h > 512 || w * h > 16384) {
            fail(peer, id, -32602, "texmem needs x, y, w, h inside 1024 x 512 and at most 16384 words");
            return;
        }
        int store = 0; /* (store: the renderer's answer to the game's StoreImage of the rectangle instead: the drawn frame's pixels where frames are in use) */
        bool_value(member(params, "store"), &store);
        extern int pc_hwc_frame_read(int, int, int, int, uint16_t*) __attribute__((weak));
        if (store ? !pc_hwc_frame_read || !pc_hwc_frame_read((int)x, (int)y, (int)w, (int)h, words)
                  : !pc_hwc_texmem_read((int)x, (int)y, (int)w, (int)h, words)) {
            fail(peer, id, -32000, "no renderer holds the texture memory");
            return;
        }
        size_t used = (size_t)snprintf(result, sizeof result, "{\"hex\":\"");
        for (long long i = 0; i < w * h; i++)
            used += (size_t)snprintf(result + used, sizeof result - used, "%02x%02x", words[i] & 255, words[i] >> 8);
        snprintf(result + used, sizeof result - used, "\"}");
        reply(peer, id, result);
    } else if (!strcmp(method, "vram_stream")) {
        /* The VRAM stream's digest (boot_runtime.c, T5 S0): the last completed frame's and the running one. */
        extern int pc_vram_stream_json(char*, int) __attribute__((weak));
        extern void pc_vram_stream_reset(void) __attribute__((weak));
        if (!pc_vram_stream_json) {
            fail(peer, id, -32000, "no VRAM stream in this build");
            return;
        }
        if (params && pc_vram_stream_reset) { /* {reset: true}: the running digest starts again */
            int reset = 0;
            bool_value(member(params, "reset"), &reset);
            if (reset)
                pc_vram_stream_reset();
        }
        pc_vram_stream_json(result, (int)sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "images")) {
        /* The images of the VRAM stream (boot_runtime.c, native renderer plan K2): {on, reset, from, limit}. {table: true, reset}: instead, the image
         * table (image_table.h, T5): the owners of the texture space by name, kind and rectangle, and the writes no call named; `reset` starts its
         * counters again. */
        extern int pc_images_json(char*, int, int, int, int, int) __attribute__((weak));
        long long on = -1, reset = 0, from = 0, limit = 0;
        int table = 0, allocations = 0;
        if (params && member(params, "allocations"))
            bool_value(member(params, "allocations"), &allocations);
        int twins = 0;
        if (params && member(params, "twins") && bool_value(member(params, "twins"), &twins) && twins) {
            /* {twins: true}: the actors' twins (images.h pc_image_twins_stats, S2): how many are live, their copies and bytes so far by reason
             * (placed, moved, restored), the twins refused with the pool full, the actor texels no image held (a room gimmick's too) and
             * the twin faults (actor meshes drawn from the space for want of a twin: 0 in every test). {force: "none"|"full"|"off"}: a
             * test's, every lookup from then on as if no image held the texels, or every twin were taken (images.h pc_image_twins_forced). */
            extern int pc_image_twins_stats(unsigned long long*, unsigned long long*, unsigned long long*, unsigned long long*, unsigned long long*)
                __attribute__((weak));
            extern void pc_image_twins_forced(int) __attribute__((weak));
            unsigned long long c[3], by[3], refused, unowned, faults;
            if (!pc_image_twins_stats || !pc_image_twins_forced) {
                fail(peer, id, -32000, "no images in this build");
                return;
            }
            const char* force = member(params, "force");
            if (force) {
                char how[8] = "";
                string_value(force, how, sizeof how);
                if (strcmp(how, "none") && strcmp(how, "full") && strcmp(how, "off")) {
                    fail(peer, id, -32602, "force: \"none\", \"full\" or \"off\"");
                    return;
                }
                pc_image_twins_forced(!strcmp(how, "none") ? 1 : !strcmp(how, "full") ? 2 : 0);
            }
            int live = pc_image_twins_stats(c, by, &refused, &unowned, &faults);
            snprintf(result, sizeof result, "{\"live\":%d,\"copies\":{\"placed\":%llu,\"moved\":%llu,\"restored\":%llu},"
                "\"bytes\":{\"placed\":%llu,\"moved\":%llu,\"restored\":%llu},\"refused\":%llu,\"unowned\":%llu,\"faults\":%llu}", live,
                c[0], c[1], c[2], by[0], by[1], by[2], refused, unowned, faults);
            reply(peer, id, result);
            return;
        }
        if (params && (member(params, "host") || member(params, "read"))) {
            /* Host images and any image's words (images.h pc_image_host, pc_image_read; pc/docs/plans/2026-12-29-actors-by-image-handle.md S1):
             * {host: {name, w, h, kind, depth, words}} makes a host image (no place in the space; at most 64 words by 256 rows) and writes
             * `words` (w * h, row by row) into it if given ({handle}); it is given up by {unplace: handle}. {read: {name, x, y, w, h}}: the
             * words of a rectangle of any image, pinned, placed or host (at most 16,384), as {x, y, w, h, words}. A refusal is an RPC
             * error with the reason, never a fault. */
            extern int pc_image_host_place(const char*, int, int, pc_image_kind, int, const char**) __attribute__((weak));
            extern int pc_image_size_named(const char*, int*, int*) __attribute__((weak));
            extern void pc_image_write(int, int, int, int, int, const void*) __attribute__((weak));
            extern void pc_image_read(int, int, int, int, int, void*) __attribute__((weak));
            static uint16_t words[64 * 256];
            const char* host = member(params, "host");
            const char* read = member(params, "read");
            const char* why = NULL;
            char name[64] = "";
            long long x = 0, y = 0, w = 0, h = 0, kind = PC_IMAGE_TEXTURE, depth = 0;
            const char* from = host ? host : read;
            string_value(member(from, "name"), name, sizeof name);
            number_value(member(from, "x"), &x), number_value(member(from, "y"), &y);
            number_value(member(from, "w"), &w), number_value(member(from, "h"), &h);
            number_value(member(from, "kind"), &kind), number_value(member(from, "depth"), &depth);
            if (!pc_image_host_place || !pc_image_size_named) {
                fail(peer, id, -32000, "no images in this build");
                return;
            }
            if (host) {
                int n = 0, given = 0;
                const char* list = member(host, "words");
                if (list && *list == '[') {
                    given = 1;
                    for (const char* at = list + 1;;) {
                        while (*at == ' ' || *at == ',')
                            at++;
                        if (*at < '0' || *at > '9')
                            break;
                        long value = strtol(at, (char**)&at, 0);
                        if (n < (int)(sizeof words / sizeof *words))
                            words[n] = (uint16_t)value;
                        n++;
                    }
                }
                long long handle = 0;
                if (w <= 0 || w > 64 || h <= 0 || h > 256 || kind < 0 || kind > 255 || depth < 0 || depth > 255)
                    why = "a host image is at most 64 words by 256 rows, of a kind and texel size in range";
                else if (given && n != w * h)
                    why = "words: w * h of them, row by row";
                else if ((handle = pc_image_host_place(name, (int)w, (int)h, (pc_image_kind)kind, (int)depth, &why)) && given)
                    pc_image_write((int)handle, 0, 0, (int)w, (int)h, words);
                if (why) {
                    fail(peer, id, -32000, why);
                    return;
                }
                snprintf(result, sizeof result, "{\"handle\":%lld}", handle);
                reply(peer, id, result);
                return;
            }
            int iw = 0, ih = 0;
            int image = pc_image_size_named(name, &iw, &ih);
            if (!image)
                why = "no image of this name";
            else if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > iw || y + h > ih)
                why = "a rectangle inside the image";
            else if (w * h > (long long)(sizeof words / sizeof *words))
                why = "at most 16,384 words a read";
            if (why) {
                fail(peer, id, -32000, why);
                return;
            }
            pc_image_read(image, (int)x, (int)y, (int)w, (int)h, words);
            int k = snprintf(result, sizeof result, "{\"x\":%lld,\"y\":%lld,\"w\":%lld,\"h\":%lld,\"words\":[", x, y, w, h);
            for (long long i = 0; i < w * h && k < (int)sizeof result - 16; i++)
                k += snprintf(result + k, sizeof result - (size_t)k, "%s%u", i ? "," : "", (unsigned)words[i]);
            snprintf(result + k, sizeof result - (size_t)k, "]}");
            reply(peer, id, result);
            return;
        }
        if (params && (member(params, "place") || member(params, "unplace") || member(params, "release") || member(params, "claim")
                           || member(params, "unclaim") || allocations)) {
            /* The images the host places (images.h, T5 S4): {allocations: true} lists them; {place: {name, w, h, kind, depth, x, y, near?}} places
             * one ({handle}; near: [x, y, ...] the places it may go where its own is held only by retiring images, pc_image_alloc_near);
             * {unplace: handle} frees one; {release: name} gives one up (freed after the game's retirement frames); {claim: {name, x, y, w, h}}
             * claims the rectangle from the models' textures as a GIM picture's load does (pc_image_claim_from_models: each moves to a lent
             * page with its slot, or is parked), before an image is placed there; {unclaim: name} gives the claim up (its claimer never
             * comes: the textures parked under it go back), as an image of that name asked for ends it. A refusal is an RPC error with the reason, never a fault. */
            /* (weak: the studio links this unit without the game's images, boot_sdk.c) */
            extern int pc_image_place_near(const char*, int, int, pc_image_kind, int, int, int, const short*, int, const char**) __attribute__((weak));
            extern int pc_image_unplace(int, const char**) __attribute__((weak));
            extern void pc_image_release_named(const char*) __attribute__((weak));
            extern int pc_image_allocations_json(char*, int) __attribute__((weak));
            extern void pc_image_claim_from_models(const char*, int, int, int, int) __attribute__((weak));
            extern void pc_image_unclaim(const char*) __attribute__((weak));
            const char* why = NULL;
            const char* place = member(params, "place");
            if (!pc_image_place_near) {
                fail(peer, id, -32000, "no images in this build");
                return;
            }
            long long handle = 0;
            if (place) {
                char name[64] = "";
                long long w = 0, h = 0, kind = PC_IMAGE_TEXTURE, depth = 0, x = -1, y = -1;
                string_value(member(place, "name"), name, sizeof name);
                number_value(member(place, "w"), &w), number_value(member(place, "h"), &h);
                number_value(member(place, "kind"), &kind), number_value(member(place, "depth"), &depth);
                number_value(member(place, "x"), &x), number_value(member(place, "y"), &y);
                short near[16];
                int n = 0;
                const char* list = member(place, "near");
                if (list && *list == '[')
                    for (const char* at = list + 1; n < 16;) {
                        while (*at == ' ' || *at == ',')
                            at++;
                        if (*at < '0' || *at > '9')
                            break;
                        long value = strtol(at, (char**)&at, 10);
                        near[n++] = (short)(value > 1024 ? 1024 : value);
                    }
                if (w < 0 || w > 1024 || h < 0 || h > 512 || x < -1 || x > 1024 || y < -1 || y > 512 || kind < 0 || kind > 255 || depth < 0
                    || depth > 255)
                    why = "a size, place, kind or depth out of range";
                else
                    handle = pc_image_place_near(name, (int)w, (int)h, (pc_image_kind)kind, (int)depth, (int)x, (int)y, near, n / 2, &why);
            } else if (member(params, "claim")) {
                const char* claim = member(params, "claim");
                char name[64] = "";
                long long x = -1, y = -1, w = 0, h = 0;
                string_value(member(claim, "name"), name, sizeof name);
                number_value(member(claim, "x"), &x), number_value(member(claim, "y"), &y);
                number_value(member(claim, "w"), &w), number_value(member(claim, "h"), &h);
                if (!name[0] || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > 1024 || y + h > 512)
                    why = "a claim needs a name and a rectangle in the space";
                else if (!pc_image_claim_from_models)
                    why = "no models' images in this build";
                else
                    pc_image_claim_from_models(name, (int)x, (int)y, (int)w, (int)h);
            } else if (member(params, "unclaim")) {
                char name[64] = "";
                string_value(member(params, "unclaim"), name, sizeof name);
                if (!pc_image_unclaim)
                    why = "no models' images in this build";
                else
                    pc_image_unclaim(name);
            } else if (member(params, "release")) {
                char name[64] = "";
                string_value(member(params, "release"), name, sizeof name);
                pc_image_release_named(name);
            } else if (member(params, "unplace")) {
                number_value(member(params, "unplace"), &handle);
                if (handle <= 0 || handle > 0x7FFFFFFF)
                    why = "no image";
                else if (!pc_image_unplace((int)handle, &why))
                    handle = 0;
            }
            if (why) {
                fail(peer, id, -32000, why);
                return;
            }
            if (allocations)
                pc_image_allocations_json(result, (int)sizeof result);
            else
                snprintf(result, sizeof result, "{\"handle\":%lld}", handle);
            reply(peer, id, result);
            return;
        }
        if (params && member(params, "table"))
            bool_value(member(params, "table"), &table);
        if (table) {
            int clear = 0;
            if (member(params, "reset"))
                bool_value(member(params, "reset"), &clear);
            pc_image_table_json(result, (int)sizeof result, clear);
            reply(peer, id, result);
            return;
        }
        if (!pc_images_json) {
            fail(peer, id, -32000, "no image log in this build");
            return;
        }
        if (params) {
            int v = 0;
            if (member(params, "on"))
                bool_value(member(params, "on"), &v), on = v;
            if (member(params, "reset"))
                bool_value(member(params, "reset"), &v), reset = v;
            if (member(params, "from"))
                number_value(member(params, "from"), &from);
            if (member(params, "limit"))
                number_value(member(params, "limit"), &limit);
        }
        pc_images_json(result, (int)sizeof result, (int)on, (int)reset, (int)from, (int)limit);
        reply(peer, id, result);
    } else if (!strcmp(method, "vram_census")) {
        /* What touches each 64 x 64 block of VRAM (boot_runtime.c, T5-0): {on: true|false} counts from now, {reset: true} zeroes the counts. */
        extern int pc_vram_census_json(char* out, int size, int on, int reset) __attribute__((weak));
        int on_flag = -1, reset = 0;
        if (!pc_vram_census_json) {
            fail(peer, id, -32000, "no VRAM census in this build");
            return;
        }
        if (params) {
            int v = 0;
            if (member(params, "on")) {
                bool_value(member(params, "on"), &v);
                on_flag = v;
            }
            bool_value(member(params, "reset"), &reset);
        }
        static char census_json[60000];
        pc_vram_census_json(census_json, (int)sizeof census_json, on_flag, reset);
        reply(peer, id, census_json);
    } else if (!strcmp(method, "sky")) {
        /* The renderer's sky (draw_items.c, sky_native.inc): which sky the game last handed over (none, sphere, flat, panorama), its ring
         * colours, the dome it is drawn on, and how many polygons the last frame made of it. */
        extern int pc_sky_json(char* out, int size) __attribute__((weak));
        static char sky_json[1024];
        if (!pc_sky_json) {
            fail(peer, id, -32000, "no sky in this build");
            return;
        }
        pc_sky_json(sky_json, (int)sizeof sky_json);
        reply(peer, id, sky_json);
    } else if (!strcmp(method, "weather_native")) {
        /* The renderer's weather (draw_items.c, weather_native.inc): what the game last handed over, the tiles the last frame made of it and
         * the look settings (weather_density, weather_size, weather_brightness). */
        extern int pc_weather_json(char* out, int size) __attribute__((weak));
        static char weather_json[1024];
        if (!pc_weather_json) {
            fail(peer, id, -32000, "no weather in this build");
            return;
        }
        pc_weather_json(weather_json, (int)sizeof weather_json);
        reply(peer, id, weather_json);
    } else if (!strcmp(method, "bubbles")) {
        /* The renderer's talk bubbles (draw_items.c, bubble_native.inc): the boxes and face cells the game handed over last frame and the look
         * settings (bubble_shadow_dx, bubble_shadow_dy, bubble_shadow_color, bubble_outline_color, bubble_outline_width). */
        extern int pc_bubble_json(char* out, int size) __attribute__((weak));
        static char bubble_json[320];
        if (!pc_bubble_json) {
            fail(peer, id, -32000, "no bubbles in this build");
            return;
        }
        pc_bubble_json(bubble_json, (int)sizeof bubble_json);
        reply(peer, id, bubble_json);
    } else if (!strcmp(method, "item_census")) {
        /* Which game code made the frame's draw items (draw_items.c; pc/tools/effect_census.py): {on: true|false} counts from now,
         * {reset: true} zeroes the counts. Sites are return-address chains; the tool names them from the binary's symbols. */
        extern int pc_item_census_json(char* out, int size, int on, int reset) __attribute__((weak));
        int on_flag = -1, reset = 0;
        if (!pc_item_census_json) {
            fail(peer, id, -32000, "no item census in this build");
            return;
        }
        if (params) {
            int v = 0;
            if (member(params, "on")) {
                bool_value(member(params, "on"), &v);
                on_flag = v;
            }
            bool_value(member(params, "reset"), &reset);
        }
        static char item_census_json[LINE_MAX_BYTES - 1024]; /* (the reply's line must hold it: one cut short has no end, and its client waits for good) */
        pc_item_census_json(item_census_json, (int)sizeof item_census_json, on_flag, reset);
        /* raw_control: [x, y], one sprite drawn outside any item that reads the texels at (x, y), after the census is on: the
         * raw count's control (in the next reply) */
        extern void pc_item_census_raw_control(int x, int y) __attribute__((weak));
        const char* control = params ? member(params, "raw_control") : NULL;
        int cx, cy;
        if (control && pc_item_census_raw_control && sscanf(control, " [ %d , %d ]", &cx, &cy) == 2)
            pc_item_census_raw_control(cx, cy);
        reply(peer, id, item_census_json);
    } else if (!strcmp(method, "item_placements")) {
        /* The frame's items' placements under the settings now and its placement events (draw_items.c; item_frame_settings_smoke):
         * {on: true|false} logs the events from the next frame. */
        extern int pc_item_placements_json(char* out, int size, int on) __attribute__((weak));
        int on_flag = -1;
        if (!pc_item_placements_json) {
            fail(peer, id, -32000, "no item placements in this build");
            return;
        }
        if (params && member(params, "on")) {
            int v = 0;
            bool_value(member(params, "on"), &v);
            on_flag = v;
        }
        static char item_placements_json[LINE_MAX_BYTES - 1024];
        if (pc_item_placements_json(item_placements_json, (int)sizeof item_placements_json, on_flag) < 0) {
            fail(peer, id, -32000, "the frame's placements do not fit the reply");
            return;
        }
        reply(peer, id, item_placements_json);
    } else if (!strcmp(method, "kept_runs")) {
        /* The draws at once kept as items (draw_items.c pc_frame_kept_close; pc/tests/kept_runs_smoke.py): the runs made, the game frames
         * closed, and the runs drawn in a later game frame than their own (late) or open when the game began a frame (open). {reset: true}
         * zeroes the counts after the reply. */
        extern int pc_frame_kept_runs_json(char* out, int size, int reset) __attribute__((weak));
        int reset = 0;
        if (!pc_frame_kept_runs_json) {
            fail(peer, id, -32000, "no draw items in this build");
            return;
        }
        if (params)
            bool_value(member(params, "reset"), &reset);
        char json[160];
        pc_frame_kept_runs_json(json, (int)sizeof json, reset);
        reply(peer, id, json);
    } else if (!strcmp(method, "hw_calls")) {
        /* Every game-side request into the renderer once (hw_calls.h), from this thread: what each answers (the native VRAM texture's
         * handle, the display rectangle, the casters, the present lists, the overlay's text counts). A request whose definition is
         * missing would abort here. */
        extern unsigned pc_hw_native_texture(void) __attribute__((weak));
        extern void pc_hw_display_rect(int r[4]) __attribute__((weak));
        extern float pc_hw_native_per_output(void) __attribute__((weak));
        extern const float* pc_hw_casters(int*, int*) __attribute__((weak));
        extern int pc_hw_present_all_lists(uint32_t*, int) __attribute__((weak));
        extern int pc_hw_present_lists(uint32_t*, int, float*) __attribute__((weak));
        extern void pc_hw_text_overlay_stats(long*, long*, long*, long*) __attribute__((weak));
        if (!pc_hw_native_texture || !pc_hw_display_rect || !pc_hw_casters) {
            fail(peer, id, -32000, "needs the hardware renderer's requests");
            return;
        }
        int rect[4] = { 0 }, casters = 0, serial = 0;
        uint32_t lists[64];
        float t = 0;
        long held = 0, baked = 0, presented = 0, own = 0;
        unsigned texture = pc_hw_native_texture();
        pc_hw_display_rect(rect);
        float per_output = pc_hw_native_per_output();
        pc_hw_casters(&casters, &serial);
        int all = pc_hw_present_all_lists(lists, 64);
        int present = pc_hw_present_lists(lists, 64, &t);
        pc_hw_text_overlay_stats(&held, &baked, &presented, &own);
        snprintf(result, sizeof result,
            "{\"native_texture\":%u,\"display\":[%d,%d,%d,%d],\"native_per_output\":%.4f,\"casters\":%d,\"caster_serial\":%d,"
            "\"all_lists\":%d,\"present_lists\":%d,\"overlay_held\":%ld}",
            texture, rect[0], rect[1], rect[2], rect[3], per_output, casters, serial, all, present, held);
        reply(peer, id, result);
    } else if (!strcmp(method, "render_thread")) {
        /* The renderer thread's mode and the renderer hooks the game thread called directly while it was on (render_thread.c): in mode 2 the list
         * is to be empty; the test harness (rood_rpc.py close) fails a run that ends with one. */
        extern int pc_rt_direct_json(char*, int) __attribute__((weak));
        if (!pc_rt_direct_json) {
            fail(peer, id, -32000, "needs the render thread module");
            return;
        }
        pc_rt_direct_json(result, (int)sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "draw_state")) {
        /* The walk's running draw state (boot_runtime.c: the draw mode's page and blend, the texture window, the mask bits, the drawing
         * area), the items drawn from their fields by class, the items no draw took (undrawn: none), and the primitives drawn in the
         * inherited mode by where (draw_items.c). {reset: true} zeroes the counts. */
        extern int pc_draw_state_json(char* out, int size, int reset) __attribute__((weak));
        extern void pc_frame_inherited(unsigned long long out[4], int reset) __attribute__((weak));
        extern unsigned long long pc_frame_undrawn(int reset) __attribute__((weak));
        int flag = 0;
        if (params)
            bool_value(member(params, "reset"), &flag);
        if (!pc_draw_state_json || !pc_frame_inherited || !pc_frame_undrawn) {
            fail(peer, id, -32000, "no draw walk in this build");
            return;
        }
        unsigned long long inherit[4];
        int n = pc_draw_state_json(result, (int)sizeof result, flag);
        pc_frame_inherited(inherit, flag);
        snprintf(result + n, sizeof result - (size_t)n, ",\"undrawn\":%llu,\"inherited\":{\"walk\":%llu,\"published\":%llu,\"kept\":%llu,\"now\":%llu}}",
            pc_frame_undrawn(flag), inherit[0], inherit[1], inherit[2], inherit[3]);
        reply(peer, id, result);
    } else if (!strcmp(method, "hw_meter")) {
        /* The renderer hook meter (hw_meter.h, T1 plan R0; ROOD_HW_METER=1): every pc_hw_* hook's calls, those made inside the
         * draw walk and from other threads, per-frame rates, time (with ROOD_PERF=1), what the return-value hooks answered and
         * why, and the previous frame's calls in order. {reset: true} zeroes the counts. */
        int flag = 0;
        if (params)
            bool_value(member(params, "reset"), &flag);
        static char meter[200000];
        pc_hw_meter_json(meter, (int)sizeof meter, flag);
        reply(peer, id, meter);
    } else if (!strcmp(method, "perf")) {
        /* GPU time per presented frame since the last {reset: true} (ROOD_PERF=1). */
        int flag = 0;
        if (params)
            bool_value(member(params, "reset"), &flag);
        if (!pc_perf_json) {
            fail(peer, id, -32000, "no renderer");
            return;
        }
        pc_perf_json(result, (int)sizeof result, flag);
        reply(peer, id, result);
    } else if (!strcmp(method, "stream")) {
        /* The drawing stream digest (boot_runtime.c, T4 slice S0): {on, reset, count}; replies how many frames closed,
         * the chain over all of them and the last `count` (default 64, at most 256) frames' vsync, words, records and
         * digest, oldest first. Two builds that describe each frame the same way agree on every one. */
        extern int pc_stream_read(int, int, unsigned*, uint64_t*, unsigned*, unsigned*, unsigned*, uint64_t*, int);
        static unsigned vs[256], words[256], records[256];
        static uint64_t digests[256];
        int on = -1, reset = 0, want = 64, n, used;
        unsigned closed;
        uint64_t chain;
        long long count;
        if (params) {
            bool_value(member(params, "on"), &on);
            bool_value(member(params, "reset"), &reset);
            if (number_value(member(params, "count"), &count) && count >= 0 && count <= 256)
                want = (int)count;
        }
        n = pc_stream_read(on, reset, &closed, &chain, vs, words, records, digests, want);
        used = snprintf(result, sizeof result, "{\"closed\":%u,\"chain\":\"%016llx\",\"frames\":[", closed,
            (unsigned long long)chain);
        for (int i = 0; i < n && used < (int)sizeof result - 96; i++)
            used += snprintf(result + used, sizeof result - used, "%s[%u,%u,%u,\"%016llx\"]", i ? "," : "", vs[i], words[i],
                records[i], (unsigned long long)digests[i]);
        snprintf(result + used, sizeof result - used, "]}");
        reply(peer, id, result);
    } else if (!strcmp(method, "prims")) {
        /* The effect primitives (draw_items.c prim_native.inc): what each kind drew in the newest frame and the retained Lua ones. */
        extern int pc_prim_json(char*, int);
        pc_prim_json(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "effect_sites")) {
        /* Effect polygon call sites that ran (draw_items.c): {on, reset}; replies the return addresses
         * (pc/tools/build_compare.py maps them to plugin functions) and the most items a frame held. */
        extern int pc_frame_sites(int, int, const void***, int*);
        const void** list;
        int on = 1, reset = 0, peak, count, used;
        if (params) {
            bool_value(member(params, "on"), &on);
            bool_value(member(params, "reset"), &reset);
        }
        count = pc_frame_sites(on, reset, &list, &peak);
        used = snprintf(result, sizeof result, "{\"on\":%d,\"peak_items\":%d,\"sites\":[", on, peak);
        for (int i = 0; i < count && used < (int)sizeof result - 32; i++)
            used += snprintf(result + used, sizeof result - used, "%s%llu", i ? "," : "", (unsigned long long)(uintptr_t)list[i]);
        snprintf(result + used, sizeof result - used, "]}");
        reply(peer, id, result);
    } else if (!strcmp(method, "redraw")) {
        /* The newest frame drawn again as recorded with the current drawing options (MSAA, scale, ...)
         * and presented until the game draws another (pause first): compare options on one frame. */
        extern int pc_hw_redraw_present(void) __attribute__((weak));
        if (!pc_hw_redraw_present || pc_hw_redraw_present()) {
            fail(peer, id, -32000, "nothing recorded to redraw");
            return;
        }
        reply(peer, id, "{}");
    } else if (!strcmp(method, "lighting_autodetect")) {
        /* The first-run rule for given capabilities (unit check): {ray_query, integrated}. */
        int rq = 0, integrated = 0;
        if (params) {
            bool_value(member(params, "ray_query"), &rq);
            bool_value(member(params, "integrated"), &integrated);
        }
        if (!pc_lighting_autodetect) {
            fail(peer, id, -32000, "no lighting presets");
            return;
        }
        snprintf(result, sizeof result, "{\"preset\":\"%s\"}",
            pc_lighting_preset_name(pc_lighting_autodetect(rq, integrated)));
        reply(peer, id, result);
    } else if (!strcmp(method, "uv_effects")) {
        long long which, freeze = 0;
        double speed = 1;
        int flag;
        if (params && number_value(member(params, "effect"), &which)) {
            real_value(member(params, "speed"), &speed);
            if (bool_value(member(params, "freeze"), &flag))
                freeze = flag;
            else
                number_value(member(params, "freeze"), &freeze);
            pc_uv_effect_override((int)which, (float)speed, freeze != 0);
        }
        int count = 0;
        const pc_uv_effect* e = pc_uv_effects(&count);
        extern int pc_rt_uv_updates __attribute__((weak));
        extern int pc_scene_uv_serial(void) __attribute__((weak));
        int used = snprintf(result, sizeof result,
            "{\"scene_uv_serial\":%d,\"rt_uv_updates\":%d,\"drawn\":[",
            pc_scene_uv_serial ? pc_scene_uv_serial() : 0,
            &pc_rt_uv_updates ? pc_rt_uv_updates : 0);
        /* the first effect's offsets as drawn (frame interpolation) since the last call: [t, u, v, the recording (the one in progress, or
         * the one drawn again for the screen), 1 if drawn again] */
        extern int render_uv_trace(float (*)[5], int) __attribute__((weak));
        static float trace[512][5];
        int traced = render_uv_trace ? render_uv_trace(trace, 512) : 0;
        for (int i = 0; i < traced && used < (int)sizeof result - 16384; i++)
            used += snprintf(result + used, sizeof result - used, "%s[%.3f,%.3f,%.3f,%u,%d]", i ? "," : "", trace[i][0],
                trace[i][1], trace[i][2], (unsigned)trace[i][3], (int)trace[i][4]);
        used += snprintf(result + used, sizeof result - used, "],\"effects\":[");
        for (int i = 0; i < count && used < (int)sizeof result - 400; i++)
            used += snprintf(result + used, sizeof result - used,
                "%s{\"type\":%d,\"slot\":%d,\"polygon\":%u,\"quad\":%d,\"stepped\":%d,\"running\":%d,"
                "\"delay\":%d,\"tick\":%d,\"game_offset\":[%d,%d],\"offset\":[%d,%d],\"shift\":[%g,%g],"
                "\"base\":[%d,%d],\"size\":[%d,%d],\"window\":[%d,%d],\"step\":[%d,%d],\"period\":[%d,%d],"
                "\"frame\":%d,\"speed\":%g,\"freeze\":%d}",
                i ? "," : "", e[i].type, e[i].slot, e[i].polygon, e[i].quad, e[i].stepped, e[i].running, e[i].delay,
                e[i].tick, e[i].game_offset[0], e[i].game_offset[1], e[i].offset[0], e[i].offset[1], e[i].shift[0],
                e[i].shift[1], e[i].base[0], e[i].base[1], e[i].size[0], e[i].size[1], e[i].window[0], e[i].window[1],
                e[i].step[0], e[i].step[1], e[i].period[0], e[i].period[1], e[i].frame, e[i].speed, e[i].freeze);
        snprintf(result + used, sizeof result - used, "]}");
        reply(peer, id, result);
    } else if (!strcmp(method, "flames")) {
        extern int pc_room_flames_json(char*, int) __attribute__((weak));
        extern int pc_room_flames_set(int, const float*, int) __attribute__((weak));
        extern int pc_room_flames_save(char*, int) __attribute__((weak));
        if (!pc_room_flames_json) {
            fail(peer, id, -32000, "flames need the native room");
            return;
        }
        char action[16] = "", message[256];
        long long index = -1;
        if (params) {
            string_value(member(params, "action"), action, sizeof action);
            number_value(member(params, "index"), &index);
        }
        if (!strcmp(action, "search")) {
            extern int pc_room_flames_search(const float*, float*) __attribute__((weak));
            float at[3], wick[3];
            const char* list = params ? member(params, "at") : NULL;
            if (!list || *list != '[' || sscanf(list, "[%f , %f , %f", &at[0], &at[1], &at[2]) != 3) {
                fail(peer, id, -32602, "flames: action search {at: [x, y, z]}");
                return;
            }
            int found = pc_room_flames_search(at, wick);
            if (found < 0) {
                fail(peer, id, -32000, "flames: no room");
                return;
            }
            char result[160];
            if (found)
                snprintf(result, sizeof result, "{\"wick\":[%.3f,%.3f,%.3f]}", wick[0], wick[1], wick[2]);
            else
                snprintf(result, sizeof result, "{\"wick\":null}");
            reply(peer, id, result);
            return;
        }
        if (!strcmp(action, "save")) {
            if (!pc_room_flames_save(message, sizeof message)) {
                fail(peer, id, -32000, message);
                return;
            }
        } else if (*action) {
            float wick[3];
            int keep = !strcmp(action, "keep") ? 1 : !strcmp(action, "clear") ? -1 : 0;
            const char* list = params ? member(params, "wick") : NULL;
            if (!keep && (strcmp(action, "set") || !list || *list != '['
                    || sscanf(list, "[%f , %f , %f", &wick[0], &wick[1], &wick[2]) != 3)) {
                fail(peer, id, -32602, "flames: action set {index, wick: [x, y, z]}, keep {index}, clear {index} or save");
                return;
            }
            if (!pc_room_flames_set((int)index, keep ? NULL : wick, keep)) {
                fail(peer, id, -32602, "flames: no flame group of that index in the current room");
                return;
            }
        }
        static char out[LINE_MAX_BYTES / 2];
        if (pc_room_flames_json(out, sizeof out) < 0) {
            fail(peer, id, -32000, "flames: reply too long");
            return;
        }
        reply(peer, id, out);
    } else if (!strcmp(method, "room_effect")) {
        extern int vs_field_startRoomEffect(int) __attribute__((weak));
        long long n = -1;
        if (!params || !number_value(member(params, "start"), &n) || n < 0 || n >= 96) {
            fail(peer, id, -32602, "start: an effect index (0-95)");
            return;
        }
        if (!vs_field_startRoomEffect) {
            fail(peer, id, -32000, "needs the field");
            return;
        }
        char result[32];
        snprintf(result, sizeof result, "{\"ok\":%d}", vs_field_startRoomEffect((int)n));
        reply(peer, id, result);
    } else if (!strcmp(method, "room_groups")) {
        extern int pc_room_editor_groups(pc_room_group_info*, int) __attribute__((weak));
        extern void pc_room_editor_set_hidden(int, int) __attribute__((weak));
        if (!pc_room_editor_groups) {
            fail(peer, id, -32000, "needs the native room");
            return;
        }
        int flag;
        if (params && bool_value(member(params, "show_all"), &flag) && flag)
            pc_room_editor_set_hidden(-1, 0);
        for (int hide = 1; hide >= 0 && params; hide--) {
            const char* list = member(params, hide ? "hide" : "show");
            if (!list || *list != '[')
                continue;
            for (const char* c = list + 1; *c && *c != ']';) {
                char* end;
                long index = strtol(c, &end, 10);
                if (end == c) {
                    ++c;
                    continue;
                }
                pc_room_editor_set_hidden((int)index, hide);
                c = end;
            }
        }
        static pc_room_group_info groups[4096];
        static unsigned char drawn[4096];
        extern int pc_room_drawn_groups(unsigned char*, int, unsigned*) __attribute__((weak));
        int count = pc_room_editor_groups(groups, 4096);
        unsigned facing = 0;
        int drawn_count = pc_room_drawn_groups ? pc_room_drawn_groups(drawn, 4096, &facing) : 0;
        /* see: drawn as a see-through cut wall (gameplay_walls_see_through): 1 both faces (instead of the room), 2
         * its back faces (a wall the cutaway angle keeps), 0 not. */
        static unsigned char see[4096];
        extern int pc_room_see_groups(unsigned char*, int) __attribute__((weak));
        int see_count = pc_room_see_groups ? pc_room_see_groups(see, 4096) : 0;
        /* drawn: vs_render_drawRoomGeometry drew the group in the latest frame (either
         * path); facing: the mask it tested (the game's, or the free
         * camera's while it flies; 0x10000: every group). */
        /* room: "ready" when the groups are the loaded room's, "loading"
         * while a room loads (or none is loaded): no groups then. */
        extern int pc_room_editor_ready(void) __attribute__((weak));
        int ready = pc_room_editor_ready && pc_room_editor_ready();
        /* yaw: the view yaw the facing bits came from, which the cutaway angle narrows about (-1: none). */
        int yaw = pc_gameplay_walls_yaw ? pc_gameplay_walls_yaw(facing) : -1;
        /* play_cells: the play floor in view this frame (wall pieces), grid cells. */
        /* back_shade: the shade a cut wall's faces drawn from behind are capped at (pc_gameplay_walls_back) */
        int used = snprintf(result, sizeof result,
            "{\"facing\":%u,\"yaw\":%d,\"room\":\"%s\",\"play_cells\":%d,\"back_shade\":%d,\"groups\":[", facing, yaw,
            ready ? "ready" : "loading", pc_gameplay_walls_play_cells ? pc_gameplay_walls_play_cells() : 0,
            ready && pc_gameplay_walls_back ? pc_gameplay_walls_back() : -1);
        for (int i = 0; i < count && used < (int)sizeof result - 300; i++) {
            used += snprintf(result + used, sizeof result - used,
                "%s{\"flags\":%u,\"polygons\":%d,\"black\":%d,\"hidden\":%d,\"room_hides\":%d,\"cutaway\":%d,"
                "\"drawn\":%d,\"see\":%d,\"position\":[%d,%d,%d]",
                i ? "," : "", groups[i].flags, groups[i].polygons, groups[i].black, groups[i].hidden,
                groups[i].game_hidden, groups[i].cutaway, i < drawn_count ? drawn[i] : -1, i < see_count ? see[i] : 0,
                groups[i].position[0],
                groups[i].position[1], groups[i].position[2]);
            /* Wall pieces (gameplay_walls.c), while they decide: piece (-1 none); for a piece's group its shown
             * (drawn share, 1 solid), candidate (the mask and the angle cut it), masked (the mask cuts it),
             * in_way (after hysteresis) and this frame's grid cells in the way, near the eye and of the play
             * floor it hides. */
            float shown = 1;
            int piece = -1, state = 0, cells[3] = { 0, 0, 0 }, anchor = -1;
            if (pc_gameplay_walls_info && pc_gameplay_walls_info((unsigned)i, &piece, &shown, &state, cells, &anchor) == 1) {
                used += snprintf(result + used, sizeof result - used, ",\"piece\":%d", piece);
                /* mount: the wall group it hangs on; joined: it follows that wall's piece; anchor_gone: the never-cut
                 * wall it hangs on looks away from the eye, so it goes. */
                if (piece >= 0)
                    used += snprintf(result + used, sizeof result - used,
                        ",\"shown\":%.3f,\"candidate\":%d,\"masked\":%d,\"in_way\":%d,\"cells\":[%d,%d,%d],\"mount\":%d,"
                        "\"joined\":%d,\"anchor_gone\":%d",
                        shown, state & 1, state >> 1 & 1, state >> 2 & 1, cells[0], cells[1], cells[2], anchor, state >> 3 & 1,
                        state >> 4 & 1);
                else /* cover: a roof, ceiling or overhang (it lies flat): the mask decides it */
                    used += snprintf(result + used, sizeof result - used, ",\"cover\":%d", state >> 5 & 1);
            }
            used += snprintf(result + used, sizeof result - used, "}");
        }
        snprintf(result + used, sizeof result - used, "]}");
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_view")) {
        extern void pc_editor_set_focus(int, const float*) __attribute__((weak));
        extern int pc_editor_cutaway_focus(float*) __attribute__((weak));
        if (!pc_editor_set_focus) {
            fail(peer, id, -32000, "needs the editor");
            return;
        }
        const char* f = params ? member(params, "focus") : NULL;
        float point[3] = { 0, 0, 0 };
        if (f && *f == '[' && sscanf(f, "[%f , %f , %f", &point[0], &point[1], &point[2]) == 3)
            pc_editor_set_focus(1, point);
        else if (f && !strncmp(f, "null", 4))
            pc_editor_set_focus(0, NULL);
        int has = pc_editor_cutaway_focus(point);
        /* hidden: room surfaces hide the focus from the eye (after
         * hysteresis); amount: how far the ghosting cut has faded in. */
        int hidden = 0;
        float amount = 0;
        if (pc_editor_cutaway_state)
            pc_editor_cutaway_state(&hidden, &amount);
        snprintf(result, sizeof result,
            "{\"focus\":%s[%.1f,%.1f,%.1f],\"hide_masks\":%d,\"game_cutaway\":%d,\"cutaway\":%d,\"radius\":%g,"
            "\"opacity\":%g,\"auto\":%d,\"hidden\":%d,\"amount\":%g}",
            has ? "" : "null,\"_\":", point[0], point[1], point[2], &pc_editor_hide_masks ? pc_editor_hide_masks : 0,
            &pc_editor_game_cutaway ? pc_editor_game_cutaway : 0, &pc_editor_cutaway ? pc_editor_cutaway : 0,
            &pc_editor_cutaway_radius ? pc_editor_cutaway_radius : 0,
            &pc_editor_cutaway_opacity ? pc_editor_cutaway_opacity : 0, &pc_editor_cutaway_auto ? pc_editor_cutaway_auto : 0,
            hidden, amount);
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_ui")) {
        extern int pc_overlay_set_visible(int) __attribute__((weak));
        if (!pc_overlay_set_visible) {
            fail(peer, id, -32000, "needs the overlay");
            return;
        }
        extern int pc_overlay_set_help(int) __attribute__((weak));
        extern int pc_overlay_set_tab(int) __attribute__((weak));
        extern int pc_overlay_set_details_tab(const char*) __attribute__((weak));
        extern const char* pc_overlay_details_tab(void) __attribute__((weak));
        extern void pc_lighting_open_menu(void) __attribute__((weak));
        int flag = -1, help = -1, tab = -1, menu = 0;
        char tab_name[32] = "";
        if (params) {
            bool_value(member(params, "visible"), &flag);
            bool_value(member(params, "help"), &help);
            if (string_value(member(params, "tab"), tab_name, sizeof tab_name))
                tab = !strcmp(tab_name, "place") || !strcmp(tab_name, "library") ? 1 : 0;
            /* details: a Details tab (lighting, inspector, atmosphere, post, graphics, diagnostics) */
            if (string_value(member(params, "details"), tab_name, sizeof tab_name) && pc_overlay_set_details_tab
                && !pc_overlay_set_details_tab(tab_name)) {
                fail(peer, id, -32602, "unknown details tab");
                return;
            }
            /* lighting_menu: open the toolbar's lighting quality dropdown (screenshots) */
            if (bool_value(member(params, "lighting_menu"), &menu) && menu && pc_lighting_open_menu)
                pc_lighting_open_menu();
            /* rooms: show or hide the Room Browser window */
            extern void pc_room_browser_show(int) __attribute__((weak));
            int rooms_window;
            if (bool_value(member(params, "rooms"), &rooms_window) && pc_room_browser_show)
                pc_room_browser_show(rooms_window);
        }
        int open = pc_overlay_set_visible(flag);
        int shown = pc_overlay_set_tab ? pc_overlay_set_tab(tab) : 0;
        snprintf(result, sizeof result, "{\"visible\":%s,\"help\":%s,\"tab\":\"%s\",\"details\":\"%s\"}",
            open ? "true" : "false", pc_overlay_set_help && pc_overlay_set_help(help) ? "true" : "false",
            shown ? "library" : "outliner", pc_overlay_details_tab ? pc_overlay_details_tab() : "");
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_select") || !strcmp(method, "editor_schema") || !strcmp(method, "editor_transform")
        || !strcmp(method, "editor_handles") || !strcmp(method, "editor_library") || !strcmp(method, "editor_shell")
        || !strcmp(method, "editor_command") || !strcmp(method, "editor_inspect")
        || !strcmp(method, "material_instance") || !strcmp(method, "material_preview")
        || !strcmp(method, "material_graph")) {
        /* The editor's selection (editor_scene.cpp), property schema
         * (editor_schema.cpp) and transform tools (lights.cpp); they parse the
         * params object themselves. */
        extern int pc_editor_select_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_editor_schema_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_editor_transform_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_editor_handles_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_editor_library_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_editor_shell_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_editor_command_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_editor_inspect_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_material_instance_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_material_preview_rpc(const char*, char*, int) __attribute__((weak));
        extern int pc_material_graph_rpc(const char*, char*, int) __attribute__((weak));
        int (*handler)(const char*, char*, int) = !strcmp(method, "editor_select") ? pc_editor_select_rpc
            : !strcmp(method, "material_graph")                                    ? pc_material_graph_rpc
            : !strcmp(method, "editor_inspect")                                    ? pc_editor_inspect_rpc
            : !strcmp(method, "material_instance")                                 ? pc_material_instance_rpc
            : !strcmp(method, "material_preview")                                  ? pc_material_preview_rpc
            : !strcmp(method, "editor_schema")                                     ? pc_editor_schema_rpc
            : !strcmp(method, "editor_transform")                                  ? pc_editor_transform_rpc
            : !strcmp(method, "editor_library")                                    ? pc_editor_library_rpc
            : !strcmp(method, "editor_shell")                                      ? pc_editor_shell_rpc
            : !strcmp(method, "editor_command")                                    ? pc_editor_command_rpc
                                                                                   : pc_editor_handles_rpc;
        if (!handler) {
            fail(peer, id, -32000, "needs the editor");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (handler(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "lua")) {
        /* The extension system; lua_rpc.cpp parses the params object itself. */
        extern int pc_lua_rpc(const char*, char*, int) __attribute__((weak));
        if (!pc_lua_rpc) {
            fail(peer, id, -32000, "no Lua runtime in this build");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_lua_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "game_state") || !strcmp(method, "combine_preview")) {
        /* The player state (lua_api_player.cpp, the rood.game queries' structures as JSON):
         * game_state {parts}, combine_preview {kind, a, b} or {a: {kind, record}, b}. */
        extern int pc_player_rpc(const char*, const char*, char*, int) __attribute__((weak));
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (!pc_player_rpc) {
            fail(peer, id, -32000, "no Lua runtime in this build");
            return;
        }
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_player_rpc(method, args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "items")) {
        /* The classic layer's captures (pc/src/classic/classic_parity.h) as records, by {kind}: a site's last (status, chain, buff,
         * damage, gauges, status_panel; sites capture from the first call on, so the first may find none), with the Lua draw's in the
         * parity mode; panels: the classic panels' items of the last game frame (hud_bridge.c pc_hud_panels_classic, rood.draw.panel
         * with {classic = true}). */
        static char out[LINE_MAX_BYTES / 2];
        char kind[32];
        if (!params || !string_value(member(params, "kind"), kind, sizeof kind)) {
            fail(peer, id, -32602, "items: {kind} (status, chain, buff, damage, gauges, status_panel, panels)");
            return;
        }
        if (!strcmp(kind, "panels")) {
            extern void pc_hud_panel_range(int*, int*) __attribute__((weak)); /* hud.h */
            static pc_classic_record records[PC_CLASSIC_CAPTURE];
            pc_classic_list list = pc_classic_list_of(records, PC_CLASSIC_CAPTURE);
            pc_classic_walker guest = pc_classic_guest();
            int first = 0, end = 0;
            if (pc_hud_panel_range)
                pc_hud_panel_range(&first, &end);
            pc_frame_view_last(1); /* (they are the last frame's, set aside when this frame's began) */
            pc_classic_walk_items(&guest, first, end, 1, &list);
            pc_frame_view_last(0);
            int used = snprintf(out, sizeof out, "{\"count\":%d,\"records\":", list.n);
            used += pc_classic_records_json(records, list.n, out + used, (int)sizeof out - used - 2);
            snprintf(out + used, sizeof out - (size_t)used, "}");
        } else if (pc_classic_items_rpc(kind, out, sizeof out) < 0) {
            fail(peer, id, -32602, out);
            return;
        }
        reply(peer, id, out);
    } else if (!strcmp(method, "classic")) {
        /* The parity gate (pc/src/classic/classic_parity.h): {parity: true|false} turns the parity mode
         * on or off (the game draws; each classic Lua draw is compared with it), {reset: true} clears the
         * counters; the reply: per kind frames compared, matched, mismatched (by field), skipped, the
         * first difference. */
        static char out[65536];
        int on;
        if (params && bool_value(member(params, "parity"), &on))
            pc_classic_parity_set(on);
        if (params && bool_value(member(params, "reset"), &on) && on)
            pc_classic_parity_reset();
        pc_classic_parity_json(out, sizeof out);
        reply(peer, id, out);
    } else if (!strcmp(method, "hud")) {
        /* HUD elements plugins claim (pc/src/hud/hud.h); lua_api_hud.cpp parses the params. */
        extern int pc_hud_rpc(const char*, char*, int) __attribute__((weak));
        if (!pc_hud_rpc) {
            fail(peer, id, -32000, "no HUD layer in this build");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_hud_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_overlay")) {
        extern int pc_lights_tools_view(pc_overlay_view*, pc_overlay_pick*) __attribute__((weak));
        pc_overlay_view view;
        if (!pc_lights_tools_view || !&pc_overlay_wire || !pc_lights_tools_view(&view, NULL)) {
            fail(peer, id, -32000, "no editor view (hardware renderer and a room needed)");
            return;
        }
        int update = 1;
        if (params)
            bool_value(member(params, "update"), &update);
        if (update)
            pc_overlay_update(&view);
        pc_overlay_stats st;
        pc_overlay_get_stats(&st);
        int used = snprintf(result, sizeof result,
            "{\"points\":%d,\"edges\":%d,\"shown_points\":%d,\"shown_edges\":%d,\"visible_samples\":%d,"
            "\"occluded_samples\":%d,\"pending_samples\":%d,\"bvh_triangles\":%d,\"character_triangles\":%d,"
            "\"occlusion_ms\":%.3f,\"draw_ms\":%.3f,\"drawn_lines\":%d,\"drawn_points\":%d,"
            "\"view\":[%g,%g,%g,%g]",
            st.points, st.edges, st.shown_points, st.shown_edges, st.visible_samples, st.occluded_samples,
            st.pending_samples, st.bvh_triangles, st.character_triangles, st.occlusion_ms, st.draw_ms, st.drawn_lines,
            st.drawn_points, view.rect[0], view.rect[1], view.rect[2], view.rect[3]);
        long long want = 0;
        static float world[256][6], screen[256][4];
        static int hidden[256];
        for (int kind = 0; kind < 2 && params; kind++) {
            if (!number_value(member(params, kind ? "edges" : "points"), &want) || want <= 0)
                continue;
            int got = kind ? pc_overlay_sample_edges(&view, world, screen, hidden, want > 256 ? 256 : (int)want)
                           : pc_overlay_sample_points(&view, (float(*)[3])world, (float(*)[2])screen, hidden,
                               want > 256 ? 256 : (int)want);
            used += snprintf(result + used, sizeof result - used, ",\"%s\":[", kind ? "edge_samples" : "point_samples");
            for (int i = 0; i < got && used < (int)sizeof result - 200; i++) {
                if (kind)
                    used += snprintf(result + used, sizeof result - used,
                        "%s{\"a\":[%.2f,%.2f,%.2f],\"b\":[%.2f,%.2f,%.2f],\"screen\":[%.1f,%.1f,%.1f,%.1f],\"hidden\":%d}",
                        i ? "," : "", world[i][0], world[i][1], world[i][2], world[i][3], world[i][4], world[i][5],
                        screen[i][0], screen[i][1], screen[i][2], screen[i][3], hidden[i]);
                else {
                    const float* w = ((float(*)[3])world)[i];
                    const float* q = ((float(*)[2])screen)[i];
                    used += snprintf(result + used, sizeof result - used,
                        "%s{\"position\":[%.2f,%.2f,%.2f],\"screen\":[%.1f,%.1f],\"hidden\":%d}", i ? "," : "", w[0],
                        w[1], w[2], q[0], q[1], hidden[i]);
                }
            }
            used += snprintf(result + used, sizeof result - used, "]");
        }
        snprintf(result + used, sizeof result - used, "}");
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_snap")) {
        extern int pc_lights_tools_view(pc_overlay_view*, pc_overlay_pick*) __attribute__((weak));
        extern int pc_lights_snap_at(float, float, unsigned, int, pc_snap_result*) __attribute__((weak));
        pc_overlay_view view;
        if (!pc_lights_snap_at || !pc_lights_tools_view || !pc_lights_tools_view(&view, NULL)) {
            fail(peer, id, -32000, "no editor view (hardware renderer and a room needed)");
            return;
        }
        int flag = 0;
        if (params && bool_value(member(params, "clear"), &flag) && flag) {
            pc_overlay_hold_snap(NULL);
            reply(peer, id, "{\"cleared\":true}");
            return;
        }
        double x = view.rect[0] + view.rect[2] * 0.5, y = view.rect[1] + view.rect[3] * 0.5, u, v;
        if (params && real_value(member(params, "u"), &u))
            x = view.rect[0] + view.rect[2] * u;
        if (params && real_value(member(params, "v"), &v))
            y = view.rect[1] + view.rect[3] * v;
        if (params)
            real_value(member(params, "x"), &x), real_value(member(params, "y"), &y);
        unsigned modes = pc_snap_modes(0);
        const char* list = params ? member(params, "modes") : NULL;
        if (list && *list == '[') {
            const char* close = strchr(list, ']');
            size_t length = close ? (size_t)(close - list) : strlen(list);
            char names[256];
            snprintf(names, sizeof names, "%.*s", (int)(length < 255 ? length : 255), list);
            modes = (strstr(names, "\"point\"") ? PC_SNAP_MODE_POINT : 0) | (strstr(names, "\"edge\"") ? PC_SNAP_MODE_EDGE : 0)
                | (strstr(names, "\"midpoint\"") ? PC_SNAP_MODE_MIDPOINT : 0)
                | (strstr(names, "\"surface\"") ? PC_SNAP_MODE_SURFACE : 0);
        }
        int apply = 0, highlight = 0;
        if (params) {
            bool_value(member(params, "apply"), &apply);
            bool_value(member(params, "highlight"), &highlight);
        }
        pc_snap_result r;
        int type = pc_lights_snap_at((float)x, (float)y, modes, apply, &r);
        if (highlight)
            pc_overlay_hold_snap(type ? &r : NULL);
        static const char* types[] = { "none", "point", "midpoint", "edge", "surface" };
        int used = snprintf(result, sizeof result,
            "{\"type\":\"%s\",\"cursor\":[%.1f,%.1f],\"modes\":%u", types[type], x, y, modes);
        if (type) {
            used += snprintf(result + used, sizeof result - used,
                ",\"position\":[%.3f,%.3f,%.3f],\"screen\":[%.1f,%.1f],\"distance\":%.2f,\"depth\":%.1f,"
                "\"index\":%d,\"hidden\":%d,\"surface\":[%.3f,%.3f,%.3f],\"normal\":[%.4f,%.4f,%.4f]",
                r.position[0], r.position[1], r.position[2], r.screen[0], r.screen[1], r.distance, r.depth, r.index,
                r.occluded, r.surface[0], r.surface[1], r.surface[2], r.normal[0], r.normal[1], r.normal[2]);
            static float near[256][4];
            int count = type == PC_SNAP_SURFACE ? 0 : pc_overlay_neighbours(r.position, pc_snap_highlight, near, 256);
            used += snprintf(result + used, sizeof result - used, ",\"highlight_radius\":%g,\"neighbours\":[",
                pc_snap_highlight);
            for (int i = 0; i < count && used < (int)sizeof result - 100; i++)
                used += snprintf(result + used, sizeof result - used, "%s{\"position\":[%.2f,%.2f,%.2f],\"weight\":%.4f}",
                    i ? "," : "", near[i][0], near[i][1], near[i][2], near[i][3]);
            used += snprintf(result + used, sizeof result - used, "]");
        }
        snprintf(result + used, sizeof result - used, "}");
        reply(peer, id, result);
    } else if (!strcmp(method, "gi_probe")) {
        /* The inspector's GI probe at (u, v) of the display area. */
        extern int pc_gi_probe(float u, float v, float out[8]) __attribute__((weak));
        /* {x, y, z}: where that world point is on screen (ptgi.c) */
        extern int pc_gi_probe_world(const float p[3], float out[8], float uv[2]) __attribute__((weak));
        double pu = 0.5, pv = 0.5, wx, wy, wz;
        float out[8], uv[2];
        int world = params && real_value(member(params, "x"), &wx) && real_value(member(params, "y"), &wy)
            && real_value(member(params, "z"), &wz);
        if (params && !world) {
            real_value(member(params, "u"), &pu);
            real_value(member(params, "v"), &pv);
        }
        uv[0] = (float)pu, uv[1] = (float)pv;
        float p[3] = { world ? (float)wx : 0, world ? (float)wy : 0, world ? (float)wz : 0 };
        if (world ? !pc_gi_probe_world || !pc_gi_probe_world(p, out, uv)
                  : !pc_gi_probe || !pc_gi_probe((float)pu, (float)pv, out)) {
            fail(peer, id, -32000, "no GI result");
            return;
        }
        snprintf(result, sizeof result,
            "{\"indirect\":[%.4f,%.4f,%.4f],\"visibility\":%.4f,\"baked_visibility\":%.4f,\"extra\":[%.4f,%.4f,%.4f],"
            "\"u\":%.4f,\"v\":%.4f}",
            out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], uv[0], uv[1]);
        reply(peer, id, result);
    } else if (!strcmp(method, "gi_dump")) {
        /* Vulkan: the last GI update's world positions and shadow
         * visibility per GI pixel (vk_rt.inc pc_vk_gi_dump). */
        extern int pc_vk_gi_dump(const char* path) __attribute__((weak));
        extern void pc_vk_gi_dump_burst(const char* path, int count, int motion) __attribute__((weak));
        char path[400];
        snprintf(path, sizeof path, "%s", pc_out_path("gi-dump.bin"));
        if (params)
            string_value(member(params, "path"), path, sizeof path);
        long long count = 0;
        if (params)
            number_value(member(params, "count"), &count);
        extern int pc_vk_gi_dump_light(const char* path) __attribute__((weak));
        int light = 0;
        if (params)
            bool_value(member(params, "light"), &light);
        extern int pc_vk_gi_dump_motion(const char* path) __attribute__((weak));
        int motion = 0;
        if (params)
            bool_value(member(params, "motion"), &motion);
        if (motion && count <= 0) {
            if (!pc_vk_gi_dump_motion || pc_vk_gi_dump_motion(path)) {
                fail(peer, id, -32000, "no GI result (needs Vulkan ray tracing)");
                return;
            }
        } else if (light) {
            if (!pc_vk_gi_dump_light || pc_vk_gi_dump_light(path)) {
                fail(peer, id, -32000, "no GI result (needs Vulkan ray tracing)");
                return;
            }
        } else if (count > 0 && pc_vk_gi_dump_burst)
            pc_vk_gi_dump_burst(path, (int)count, motion);
        else if (!pc_vk_gi_dump || pc_vk_gi_dump(path)) {
            fail(peer, id, -32000, "no GI result (needs Vulkan ray tracing)");
            return;
        }
        snprintf(result, sizeof result, "{\"path\":\"%s\"}", json_str(path));
        reply(peer, id, result);
    } else if (!strcmp(method, "probe_gi")) {
        if (!pc_probe_get_stats) {
            fail(peer, id, -32000, "no probe GI in this build");
            return;
        }
        char path[400] = "";
        if (params && string_value(member(params, "dump"), path, sizeof path) && pc_probe_dump(path)) {
            fail(peer, id, -32000, "no probe field to dump (gi_method probes, a room and some light)");
            return;
        }
        pc_probe_stats s;
        pc_probe_get_stats(&s);
        snprintf(result, sizeof result,
            "{\"available\":%s,\"valid\":%s,\"backend\":%d,\"counts\":[%d,%d,%d],\"probes\":%d,"
            "\"active\":%d,\"rays\":%d,\"origin\":[%.2f,%.2f,%.2f],\"spacing\":[%.3f,%.3f,%.3f],"
            "\"updates\":%u,\"converged\":%u,\"rebuilds\":%u,\"light_resets\":%u,\"sampled\":%s%s%s%s}",
            pc_probe_gi_available() ? "true" : "false", s.valid ? "true" : "false", s.backend, s.counts[0], s.counts[1],
            s.counts[2], s.probes, s.active, s.rays, s.origin[0], s.origin[1], s.origin[2], s.spacing[0],
            s.spacing[1], s.spacing[2], s.updates, s.converged, s.rebuilds, s.light_resets,
            s.sampled ? "true" : "false", *path ? ",\"dump\":\"" : "", path, *path ? "\"" : "");
        reply(peer, id, result);
    } else if (!strcmp(method, "render_stats")) {
        pc_renderer_stats r; /* (asked of the renderer: every record before applied, read on its side) */
        memset(&r, 0, sizeof r);
        if (pc_hwc_renderer_stats)
            pc_hwc_renderer_stats(&r);
        const render_stats st = r.frame;
        snprintf(result, sizeof result,
            "{\"lists\":%d,\"instances\":%d,\"native_triangles\":%d,"
            "\"meshes\":%d,\"mesh_polygons\":%d,\"mesh_updates\":%d,"
            "\"object_lists\":%d,\"object_instances\":%d,\"object_triangles\":%d,"
            "\"object_meshes_built\":%d,"
            "\"interpolated_instances\":%d,\"translucent_markers\":%d,"
            "\"translucent_polygons\":%d,"
            "\"layered_lists\":%d,\"layered_instances\":%d,\"legacy_other_triangles\":%d,"
            "\"shadow_markers\":%d,\"shadow_polygons\":%d,"
            "\"effect_markers\":%d,\"effect_polygons\":%d,\"skipped_effect_triangles\":%d,"
            "\"legacy_effect_triangles\":%d,\"vram_syncs\":%d,\"stale_rects\":%d,\"uv_effects\":%d,"
            "\"narrowed_triangles\":%d,\"frame_serial\":%u,\"afterimages_skipped\":%ld,"
            "\"rain_drops\":%ld,\"rain_drops_hidden\":%ld,\"gi_tex_pairs\":%d,\"gi_tex_pairs_dropped\":%d,\"gi_tex_images\":%d,\"gi_mover_entries\":%d,\"page_fills\":%llu,\"palette_fills\":%llu,\"fills_refused\":%llu,\"layers_peak\":%d,\"image_layers_peak\":%d,\"layer_pool\":%d,\"image_cells\":{\"areas\":%d,\"room_areas\":%d,\"areas_peak\":%d,\"rows\":%d,\"copies\":%llu,\"bytes\":%llu,\"refused\":%llu,\"differ\":%llu,\"gpu_differ\":%llu},\"recordings_forgotten\":%llu,\"restore_held\":%d,\"restore_partial\":%u,\"restore_frames\":%u,\"list_bytes\":%lld,\"list_bytes_unneeded\":%lld,\"list_bytes_pooled\":%lld,\"list_array_events\":%llu,\"lists_begun\":%u,\"stale_outside\":%d,\"recording_bytes\":%lld,\"recording_array_events\":%llu,\"recording_overflows\":%llu,\"derived_openings\":%llu,\"tex_unresolved\":{\"draws\":%llu,\"text\":%llu,\"lists\":%llu,\"atlas\":%llu,\"rays_full\":%llu}}",
            st.lists, st.instances, st.native_triangles,
            st.meshes, st.mesh_polygons, st.mesh_updates,
            st.object_lists, st.object_instances, st.object_triangles,
            st.object_meshes_built,
            st.interpolated_instances, st.translucent_markers,
            st.translucent_polygons,
            st.layered_lists, st.layered_instances,
            st.legacy_other_triangles, st.shadow_markers,
            st.shadow_polygons, st.effect_markers, st.effect_polygons,
            st.skipped_effect_triangles, st.legacy_effect_triangles, st.vram_syncs, st.stale_rects, st.uv_effects,
            st.narrowed_triangles, r.frame_serial, r.afterimages_skipped,
            &pc_weather_drops ? pc_weather_drops : 0, &pc_weather_drops_hidden ? pc_weather_drops_hidden : 0,
            r.gi_tex_pairs, r.gi_tex_pairs_dropped, r.gi_tex_images, r.gi_mover_entries, r.page_fills, r.palette_fills, r.fills_refused, r.layers_peak, r.image_layers_peak, r.layer_pool, r.cell_areas, r.cell_room_areas, r.cell_areas_peak, r.cell_rows, r.cell_copies, r.cell_bytes, r.cell_refused, r.cell_differ, r.cell_gpu_differ, r.recordings_forgotten,
            r.restore_held, r.restore_partial, r.restore_frames, st.list_bytes, st.list_bytes_unneeded, st.list_bytes_pooled, st.list_array_events, st.lists_begun,
            r.stale_outside, r.recording_bytes, r.recording_array_events, r.recording_overflows, r.derived_openings, r.tex_unresolved[0], r.tex_unresolved[1], r.tex_unresolved[2], r.tex_unresolved[3], r.tex_unresolved[4]);
        reply(peer, id, result);
    } else if (!strcmp(method, "scene")) {
        if (!pc_scene_triangles) {
            fail(peer, id, -32000, "scene capture needs the battle build");
            return;
        }
        float lo[3], hi[3], rot[3][3] = { { 0 } }, t[3] = { 0 }, h = 0, ox = 0, oy = 0;
        pc_scene_bounds(lo, hi);
        int camera = pc_scene_camera_get(rot, t, &h, &ox, &oy);
        snprintf(result, sizeof result,
            "{\"serial\":%d,\"triangles\":%d,\"bounds\":[[%g,%g,%g],[%g,%g,%g]],"
            "\"camera\":%s{\"rotation\":[[%g,%g,%g],[%g,%g,%g],[%g,%g,%g]],"
            "\"translation\":[%g,%g,%g],\"h\":%g,\"offset\":[%g,%g]}}",
            pc_scene_serial(), pc_scene_triangles(), lo[0], lo[1], lo[2], hi[0], hi[1], hi[2],
            camera ? "" : "null,\"_\":", rot[0][0], rot[0][1], rot[0][2], rot[1][0], rot[1][1],
            rot[1][2], rot[2][0], rot[2][1], rot[2][2], t[0], t[1], t[2], h, ox, oy);
        enum { MOVING_MAX = 32 };
        uint16_t groups[MOVING_MAX];
        float motion[MOVING_MAX][12];
        unsigned signature;
        int moving = pc_scene_motions(groups, motion, MOVING_MAX, &signature), count = 0;
        const scene_triangle* tris = pc_scene_triangle_data(&count);
        size_t at = strlen(result) - 1; /* (before the closing brace) */
        at += (size_t)snprintf(result + at, sizeof result - at, ",\"moving\":[");
        for (int g = 0; g < moving && at < sizeof result; g++) {
            double sum[3] = { 0 };
            int n = 0;
            for (int i = 0; i < count; i++)
                if (tris[i].moving && tris[i].group == groups[g])
                    for (int j = 0; j < 3; j++, n++)
                        for (int k = 0; k < 3; k++)
                            sum[k] += tris[i].vertex[j].position[k];
            float c[3] = { 0 }, now[3];
            for (int k = 0; n && k < 3; k++)
                c[k] = (float)(sum[k] / n);
            pc_scene_motion_apply(motion[g], c, now); /* (as the renderer's readers do: pc_ph_scene_motions) */
            at += (size_t)snprintf(result + at, sizeof result - at, "%s{\"group\":%d,\"captured\":[%g,%g,%g],\"now\":[%g,%g,%g]}",
                g ? "," : "", groups[g], c[0], c[1], c[2], now[0], now[1], now[2]);
        }
        if (at + 3 < sizeof result)
            snprintf(result + at, sizeof result - at, "]}");
        reply(peer, id, result);
    } else if (!strcmp(method, "room_settings")) {
        /* The room's lighting and atmosphere settings (room_settings.cpp): {key: value} overrides
         * one for this room as the editor does, {key: "default"} returns it to the project
         * default; the reply: every setting's value, default and whether the room overrides it. */
        extern int pc_room_settings_key(int, const char**) __attribute__((weak));
        extern void pc_room_settings_set(const char*, float, int) __attribute__((weak));
        extern int pc_room_settings_json(char*, int) __attribute__((weak));
        if (!pc_room_settings_json) {
            fail(peer, id, -32000, "room settings need the editor (hardware renderer)");
            return;
        }
        const char* key;
        for (int k = 0; params && pc_room_settings_key(k, &key); k++) {
            const char* v = member(params, key);
            double value;
            if (v && !strncmp(v, "\"default\"", 9))
                pc_room_settings_set(key, 0, 1);
            else if (v && real_value(v, &value))
                pc_room_settings_set(key, (float)value, 0);
        }
        if (pc_room_settings_json(result, sizeof result)) {
            fail(peer, id, -32000, "room settings reply too long");
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "lights")) {
        if (!pc_lights_describe) {
            fail(peer, id, -32000, "lights need the editor (hardware renderer)");
            return;
        }
        double baked;
        char action[32] = "";
        if (params) {
            string_value(member(params, "action"), action, sizeof action);
            const char* b = member(params, "baked");
            if (b && sscanf(b, "%lf", &baked) == 1)
                pc_lights_baked = (float)baked;
        }
        extern int pc_lights_add(const float*) __attribute__((weak));
        extern void pc_lights_select(int) __attribute__((weak));
        float position[3];
        const char* at = params ? member(params, "position") : NULL;
        if (!strcmp(action, "suggest"))
            pc_lights_suggest();
        else if (!strcmp(action, "save"))
            pc_lights_save();
        else if (!strcmp(action, "reload")) {
            extern void pc_lights_reload_disk(void) __attribute__((weak));
            if (pc_lights_reload_disk)
                pc_lights_reload_disk();
        } else if (!strcmp(action, "add")) {
            if (!at || sscanf(at, "[%f , %f , %f", &position[0], &position[1], &position[2]) != 3) {
                fail(peer, id, -32602, "add needs position [x, y, z]");
                return;
            }
            if (pc_lights_add)
                pc_lights_add(position);
        } else if (action[0]) {
            fail(peer, id, -32602, "lights action: suggest, save, reload or add");
            return;
        }
        if (params && number_value(member(params, "select"), &n) && pc_lights_select)
            pc_lights_select((int)n);
        pc_lights_describe(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "actors") || !strcmp(method, "prefabs") || !strcmp(method, "editor_place")
               || !strcmp(method, "glows") || !strcmp(method, "fixtures")) {
        /* Light actors (light_actors.cpp parses the params object itself). */
        extern int pc_actors_rpc(const char* method, const char* params, char* out, int size) __attribute__((weak));
        if (!pc_actors_rpc) {
            fail(peer, id, -32000, "light actors need the editor (hardware renderer)");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_actors_rpc(method, args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "trace")) {
        /* The fight trace (fight_trace.c): {action: "start", path, frames (0: until
         * stopped), note (any JSON string)}, {action: "stop"}; replies with the status. */
        extern int pc_fight_trace_start(const char*, unsigned, const char*) __attribute__((weak));
        extern void pc_fight_trace_stop(void) __attribute__((weak));
        extern int pc_fight_trace_status(char*, int) __attribute__((weak));
        char action[16] = "", to[512] = "", note[256] = "";
        long long frames = 0;
        if (!pc_fight_trace_start) {
            fail(peer, id, -32000, "trace needs the battle build");
            return;
        }
        if (params)
            string_value(member(params, "action"), action, sizeof action);
        if (!strcmp(action, "start")) {
            if (!string_value(member(params, "path"), to, sizeof to) || !*to) {
                fail(peer, id, -32602, "trace start needs a path");
                return;
            }
            number_value(member(params, "frames"), &frames);
            if (string_value(member(params, "note"), note + 1, sizeof note - 2)) {
                note[0] = '"';
                for (char* c = note + 1; *c; c++)
                    if (*c == '"' || *c == '\\' || *c < ' ')
                        *c = ' ';
                strcat(note, "\"");
            }
            if (frames < 0 || !pc_fight_trace_start(to, (unsigned)frames, note)) {
                fail(peer, id, -32000, "trace: cannot write that file");
                return;
            }
        } else if (!strcmp(action, "stop"))
            pc_fight_trace_stop();
        pc_fight_trace_status(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "ashley")) {
        /* Ashley setups for a test (encounter_lab.c pc_ashley_setup): {profile:
         * "post-prologue" | "post-minotaur" | "all-spells" | "all-abilities" |
         * "all-break-arts", max_hp, max_mp, strength, intelligence, agility (1..999)}. */
        extern int pc_ashley_setup(int, const int[5], char*, int) __attribute__((weak));
        static const char* profiles[] = { "", "post-prologue", "post-minotaur", "all-spells", "all-abilities",
            "all-break-arts" };
        static const char* names[5] = { "max_hp", "max_mp", "strength", "intelligence", "agility" };
        char name[32] = "";
        int profile = 0, stats[5] = { 0 };
        if (!pc_ashley_setup) {
            fail(peer, id, -32000, "ashley needs the battle build");
            return;
        }
        if (params && string_value(member(params, "profile"), name, sizeof name) && *name) {
            for (profile = 5; profile > 0 && strcmp(name, profiles[profile]); profile--)
                ;
            if (!profile) {
                fail(peer, id, -32602, "ashley: unknown profile");
                return;
            }
        }
        for (int k = 0; k < 5; k++) {
            long long v = 0;
            if (params && number_value(member(params, names[k]), &v)) {
                if (v < 1 || v > 999) {
                    fail(peer, id, -32602, "ashley: stats are 1..999");
                    return;
                }
                stats[k] = (int)v;
            }
        }
        if (!pc_ashley_setup(profile, stats, result, sizeof result)) {
            fail(peer, id, -32000, "ashley: not applied");
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "encounter")) {
        /* The encounter lab (encounter_lab.c, pc/tools/encounter.py): {zone,
         * room, records: [hex of 0x28-byte MPD enemy records], seed} arms the
         * next arrival there (room_goto, enemies on) to spawn these instead of
         * the room's enemies; {action: "cancel"}; otherwise the status. */
        extern int pc_encounter_set(int, int, const unsigned char*, int, int, unsigned) __attribute__((weak));
        extern void pc_encounter_cancel(void) __attribute__((weak));
        extern int pc_encounter_status(char*, int) __attribute__((weak));
        char action[16] = "";
        if (!pc_encounter_set) {
            fail(peer, id, -32000, "encounter needs the battle build");
            return;
        }
        if (params)
            string_value(member(params, "action"), action, sizeof action);
        if (!strcmp(action, "cancel"))
            pc_encounter_cancel();
        else if (params && member(params, "records")) {
            static unsigned char records[8 * 0x28];
            long long zone = -1, room = -1, seed = 0;
            int count = 0, seeded;
            const char* at = member(params, "records");
            if (!number_value(member(params, "zone"), &zone) || !number_value(member(params, "room"), &room)) {
                fail(peer, id, -32602, "encounter needs zone and room");
                return;
            }
            seeded = number_value(member(params, "seed"), &seed);
            if (*at == '[')
                at++;
            while (*at && *at != ']') {
                char hex[2 * 0x28 + 1];
                const char* end;
                while (*at == ' ' || *at == ',')
                    at++;
                if (*at != '"')
                    break;
                end = strchr(at + 1, '"');
                if (!end || end - at - 1 != 2 * 0x28 || count == 8) {
                    fail(peer, id, -32602, "records: up to 8 strings of 80 hex digits");
                    return;
                }
                memcpy(hex, at + 1, 2 * 0x28);
                hex[2 * 0x28] = 0;
                for (int k = 0; k < 0x28; k++) {
                    unsigned v;
                    if (sscanf(hex + 2 * k, "%2x", &v) != 1) {
                        fail(peer, id, -32602, "records: not hex");
                        return;
                    }
                    records[count * 0x28 + k] = (unsigned char)v;
                }
                count++;
                at = end + 1;
            }
            pc_encounter_set((int)zone, (int)room, records, count, seeded, (unsigned)seed);
        }
        pc_encounter_status(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "emissive")) {
        /* Emissive texels (emissive_editor.cpp parses the params object). */
        extern int pc_emissive_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_emissive_rpc) {
            fail(peer, id, -32000, "emissive needs the hardware renderer");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_emissive_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "material")) {
        /* Material response (material_editor.cpp parses the params object). */
        extern int pc_material_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_material_rpc) {
            fail(peer, id, -32000, "material needs the hardware renderer");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_material_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "shaders")) {
        /* Shader hot reload (shader_reload.cpp): status, reload, reset. */
        extern int pc_shader_reload_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_shader_reload_rpc) {
            fail(peer, id, -32000, "shaders needs the Vulkan renderer's build (64-bit)");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_shader_reload_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "material_review")) {
        /* The Material review (material_review.cpp parses the params object). */
        extern int pc_material_review_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_material_review_rpc) {
            fail(peer, id, -32000, "material_review needs the hardware renderer");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_material_review_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "ending")) {
        /* Developer jump: the field's next frame plays the ending (credits,
         * score and rank) and returns to the title (room_warp.c). The game
         * state it changes is only in memory unless the title's clear-data
         * save is accepted. */
        extern volatile int pc_ending_request __attribute__((weak));
        if (!&pc_ending_request) {
            fail(peer, id, -32000, "ending needs the battle build");
            return;
        }
        pc_ending_request = 1;
        reply(peer, id, "{\"requested\":true}");
    } else if (!strcmp(method, "rooms") || !strcmp(method, "room_goto")) {
        /* The Room Browser (room_warp.c): rooms lists every zone and room
         * read from the disc (and the warp's state); room_goto {zone, room, hold,
         * entry, enemies, scripts, block_saves} asks the game to load one,
         * {action: "return"} goes back where the warps started, "clear"
         * ends the warped state, "cancel" drops a request. */
        extern int pc_rooms_json(char*, int) __attribute__((weak));
        extern int pc_room_browser_go(int, int, int, char*, int) __attribute__((weak));
        extern int pc_room_warp_request(int, int, int, char*, int) __attribute__((weak));
        extern int pc_room_warp_warped(int*, int*) __attribute__((weak));
        extern void pc_room_warp_clear(void) __attribute__((weak));
        extern void pc_room_warp_cancel(void) __attribute__((weak));
        extern int pc_room_warp_phase(void) __attribute__((weak));
        extern void pc_room_warp_acknowledge(void) __attribute__((weak));
        extern const char* pc_room_warp_message(void) __attribute__((weak));
        extern int pc_room_warp_points_held(void) __attribute__((weak)); /* the savePointStates snapshot */
        extern int pc_room_warp_enemies __attribute__((weak)), pc_room_warp_scripts __attribute__((weak)),
            pc_room_warp_block_saves __attribute__((weak));
        if (!pc_rooms_json || !pc_room_warp_request) {
            fail(peer, id, -32000, "rooms need the battle build");
            return;
        }
        if (!strcmp(method, "rooms")) {
            if (pc_room_warp_phase() == 4 && !pc_room_browser_go)
                pc_room_warp_acknowledge(); /* (no editor to finish it) */
            pc_rooms_json(result, sizeof result);
            reply(peer, id, result);
            return;
        }
        char action[32] = "", why[200] = "";
        int flag, ok = 1;
        if (params) {
            string_value(member(params, "action"), action, sizeof action);
            if (bool_value(member(params, "enemies"), &flag))
                pc_room_warp_enemies = flag;
            if (bool_value(member(params, "scripts"), &flag))
                pc_room_warp_scripts = flag;
            if (bool_value(member(params, "block_saves"), &flag))
                pc_room_warp_block_saves = flag;
            extern int pc_room_warp_cell[4] __attribute__((weak));
            const char* cell = member(params, "cell");
            if (cell && *cell == '[' && pc_room_warp_cell) {
                long long v[4] = { -1, 0, 0, 0 };
                const char* at = cell + 1;
                for (int k = 0; k < 4; k++) {
                    while (*at == ' ' || *at == ',')
                        at++;
                    if (*at != '-' && (*at < '0' || *at > '9'))
                        break;
                    v[k] = strtoll(at, (char**)&at, 10);
                }
                for (int k = 0; k < 4; k++)
                    pc_room_warp_cell[k] = (int)v[k];
            }
        }
        long long zone = -1, room = -1, entry = 0;
        int oz = -1, orr = -1;
        int warped = pc_room_warp_warped(&oz, &orr);
        if (!strcmp(action, "clear"))
            pc_room_warp_clear();
        else if (!strcmp(action, "cancel"))
            pc_room_warp_cancel();
        else if (!strcmp(action, "status"))
            ;
        else {
            if (!strcmp(action, "return")) {
                if (!warped) {
                    fail(peer, id, -32602, "not warped");
                    return;
                }
                zone = oz, room = orr;
            } else if (!params || !number_value(member(params, "zone"), &zone)
                || !number_value(member(params, "room"), &room)) {
                fail(peer, id, -32602, "room_goto needs zone and room (or action return/clear/cancel/status)");
                return;
            }
            if (params)
                number_value(member(params, "entry"), &entry);
            /* A cell off the room's floor would crash the arrival: an error. */
            extern int pc_room_warp_cell_valid(int, int, char*, int) __attribute__((weak));
            extern int pc_room_warp_cell[4] __attribute__((weak));
            if (pc_room_warp_cell_valid && !pc_room_warp_cell_valid((int)zone, (int)room, why, sizeof why)) {
                pc_room_warp_cell[0] = -1;
                fail(peer, id, -32602, why);
                return;
            }
            /* hold: true keeps a paused game paused (its steps then carry the warp, vsync by vsync). Without it the
             * Room Browser's way: the game runs free until the arrival and pauses at whatever vsync the host
             * reaches by then, so the game's state is not the same on every run. */
            int hold = 0;
            if (params)
                bool_value(member(params, "hold"), &hold);
            ok = pc_room_browser_go && !(hold && paused && step_budget == 0)
                ? pc_room_browser_go((int)zone, (int)room, (int)entry, why, sizeof why)
                : pc_room_warp_request((int)zone, (int)room, (int)entry, why, sizeof why);
        }
        warped = pc_room_warp_warped(&oz, &orr);
        snprintf(text, sizeof text, "%s", why[0] ? why : pc_room_warp_message());
        for (char* c = text; *c; c++)
            if (*c == '"' || *c == '\\')
                *c = '\'';
        snprintf(result, sizeof result,
            "{\"ok\":%s,\"phase\":%d,\"warped\":%s,\"origin\":[%d,%d],\"enemies\":%d,\"scripts\":%d,"
            "\"block_saves\":%d,\"points_held\":%d,\"message\":\"%s\"}",
            ok ? "true" : "false", pc_room_warp_phase(), warped ? "true" : "false", oz, orr, pc_room_warp_enemies,
            pc_room_warp_scripts, pc_room_warp_block_saves, pc_room_warp_points_held ? pc_room_warp_points_held() : 0,
            text);
        reply(peer, id, result);
    } else if (!strcmp(method, "lighting")) {
        /* Lighting packs: the room's layers (lighting_editor.cpp). */
        extern int pc_lighting_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_lighting_rpc) {
            fail(peer, id, -32000, "lighting needs the editor (hardware renderer)");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_lighting_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "post")) {
        /* Post-processing profiles and the post stack (post_profile.cpp, post.h). */
        if (!pc_post_rpc) {
            fail(peer, id, -32000, "post needs the editor (hardware renderer)");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_post_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "environment")) {
        /* The room's sun and sky (environment.cpp): read, set, remove. */
        extern int pc_environment_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_environment_rpc) {
            fail(peer, id, -32000, "environment needs the editor (hardware renderer)");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_environment_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "setup")) {
        /* The first-run setup screen (ui/ui_setup.h): {action: state | image | next | back | ...}. */
        extern int pc_setup_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_setup_rpc) {
            fail(peer, id, -32000, "setup needs the overlay");
            return;
        }
        static char args[LINE_MAX_BYTES], setup_out[32768];
        const char* end = params ? value_end(params) : NULL;
        snprintf(args, sizeof args, "%.*s", params && end ? (int)(end - params) : 2, params && end ? params : "{}");
        if (pc_setup_rpc(args, setup_out, sizeof setup_out) < 0) {
            fail(peer, id, -32000, setup_out);
            return;
        }
        reply(peer, id, setup_out);
    } else if (!strcmp(method, "studio")) {
        /* The model studio (studio.cpp; pc/docs/plans/2026-11-22-model-studio-and-paint-channels-design.md): enter, leave,
         * summon {kind: character | enemy | weapon, id}, clear, camera, look, get, list, state. */
        extern int pc_studio_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_studio_rpc) {
            fail(peer, id, -32000, "studio needs the editor (hardware renderer)");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        static char studio_out[65536];
        if (pc_studio_rpc(args, studio_out, sizeof studio_out) < 0) {
            fail(peer, id, -32000, studio_out);
            return;
        }
        reply(peer, id, studio_out);
    } else if (!strcmp(method, "particles")) {
        /* The port's particle system (particles.cpp): settings, emitters, motes. */
        extern int pc_particles_rpc(const char* params, char* out, int size) __attribute__((weak));
        if (!pc_particles_rpc) {
            fail(peer, id, -32000, "particles needs the editor (hardware renderer)");
            return;
        }
        static char args[LINE_MAX_BYTES];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (pc_particles_rpc(args, result, sizeof result) < 0) {
            fail(peer, id, -32000, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_undo")) {
        /* The editor's undo history (editor_undo.h): undo, redo (steps
         * times), list, begin/end (hold one transaction open across
         * requests, as a mouse drag does), jump (to `done` steps). */
        extern int pc_undo_json(char*, int) __attribute__((weak));
        extern int pc_undo_undo(void) __attribute__((weak));
        extern int pc_undo_redo(void) __attribute__((weak));
        extern void pc_undo_begin(const char*) __attribute__((weak));
        extern void pc_undo_end(void) __attribute__((weak));
        extern void pc_undo_jump(int) __attribute__((weak));
        if (!pc_undo_json) {
            fail(peer, id, -32000, "needs the editor");
            return;
        }
        char action[16] = "list", name[96] = "";
        long long steps = 1, target;
        if (params) {
            string_value(member(params, "action"), action, sizeof action);
            string_value(member(params, "name"), name, sizeof name);
            number_value(member(params, "steps"), &steps);
        }
        int moved = 0;
        if (!strcmp(action, "undo"))
            for (long long i = 0; i < steps && pc_undo_undo(); i++)
                ++moved;
        else if (!strcmp(action, "redo"))
            for (long long i = 0; i < steps && pc_undo_redo(); i++)
                ++moved;
        else if (!strcmp(action, "begin"))
            pc_undo_begin(name);
        else if (!strcmp(action, "end"))
            pc_undo_end();
        else if (!strcmp(action, "jump") && params && number_value(member(params, "done"), &target))
            pc_undo_jump((int)target);
        else if (strcmp(action, "list")) {
            fail(peer, id, -32602, "action: undo, redo, list, begin, end or jump");
            return;
        }
        int used = pc_undo_json(result, (int)sizeof result - 32);
        snprintf(result + used - 1, sizeof result - (size_t)used + 1, ",\"moved\":%d}", moved);
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_input")) {
        /* Keys and text as the keyboard would send them (through the
         * window's event queue, the overlay's filter and Dear ImGui), and
         * keyboard focus (focus "search": the Outliner's search field;
         * "none": nothing). */
        extern int pc_overlay_input(const char* keys, const char* text, int ctrl, int shift, const char* focus,
            const char* hold, int release, char* out, int size) __attribute__((weak));
        if (!pc_overlay_input) {
            fail(peer, id, -32000, "needs the overlay");
            return;
        }
        char keys[256] = "", typed[128] = "", focus[16] = "", hold[64] = "";
        int ctrl = 0, shift = 0, release = 0;
        if (params) {
            const char* list = member(params, "keys");
            const char* end = list ? value_end(list) : NULL;
            if (list && end && (size_t)(end - list) < sizeof keys) {
                memcpy(keys, list, (size_t)(end - list));
                keys[end - list] = 0;
            }
            string_value(member(params, "text"), typed, sizeof typed);
            string_value(member(params, "focus"), focus, sizeof focus);
            bool_value(member(params, "ctrl"), &ctrl);
            bool_value(member(params, "shift"), &shift);
            const char* held = member(params, "hold");
            const char* held_end = held ? value_end(held) : NULL;
            if (held && held_end && (size_t)(held_end - held) < sizeof hold) {
                memcpy(hold, held, (size_t)(held_end - held));
                hold[held_end - held] = 0;
            }
            bool_value(member(params, "release"), &release);
        }
        if (pc_overlay_input(keys, typed, ctrl, shift, focus, hold, release, result, (int)sizeof result) < 0) {
            fail(peer, id, -32602, result);
            return;
        }
        reply(peer, id, result);
    } else if (!strcmp(method, "scene_dump")) {
        char path[400];
        snprintf(path, sizeof path, "%s", pc_out_path("scene.obj"));
        if (params)
            string_value(member(params, "path"), path, sizeof path);
        if (!pc_scene_dump || pc_scene_dump(path)) {
            fail(peer, id, -32000, "scene dump failed");
            return;
        }
        snprintf(result, sizeof result, "{\"path\":\"%s\"}", json_str(path));
        reply(peer, id, result);
    } else if (!strcmp(method, "anim_trace")) {
        /* Object instances (bone palettes as drawn, the game frame's and the
         * previous one's) of the next `count` presented images to a file. */
        extern int render_anim_trace(const char*, int) __attribute__((weak));
        extern int render_anim_trace_remaining(void) __attribute__((weak));
        if (!render_anim_trace) {
            fail(peer, id, -32000, "needs the native renderer");
            return;
        }
        char path[400];
        snprintf(path, sizeof path, "%s", pc_out_path("anim-trace.bin"));
        double count = -1;
        if (params) {
            string_value(member(params, "path"), path, sizeof path);
            real_value(member(params, "count"), &count);
            int effects = 0;
            bool_value(member(params, "effects"), &effects);
            render_anim_trace_effects = effects;
        }
        if (count >= 0 && render_anim_trace(path, (int)count)) {
            fail(peer, id, -32000, "cannot open the trace file");
            return;
        }
        snprintf(result, sizeof result, "{\"path\":\"%s\",\"remaining\":%d}", json_str(path), render_anim_trace_remaining());
        reply(peer, id, result);
    } else if (!strcmp(method, "vertex_trace")) {
        /* A few vertices' view and screen positions, snapped and not, of the next `count` presented images (render_vertex_trace). */
        extern int render_vertex_trace(const char*, int) __attribute__((weak));
        extern int render_vertex_trace_remaining(void) __attribute__((weak));
        if (!render_vertex_trace) {
            fail(peer, id, -32000, "needs the native renderer");
            return;
        }
        char path[400];
        snprintf(path, sizeof path, "%s", pc_out_path("vertex-trace.txt"));
        double count = -1;
        if (params) {
            string_value(member(params, "path"), path, sizeof path);
            real_value(member(params, "count"), &count);
        }
        if (count >= 0 && render_vertex_trace(path, (int)count)) {
            fail(peer, id, -32000, "cannot open the trace file");
            return;
        }
        snprintf(result, sizeof result, "{\"path\":\"%s\",\"remaining\":%d}", json_str(path), render_vertex_trace_remaining());
        reply(peer, id, result);
    } else if (!strcmp(method, "cutscene")) {
        /* The cutscene player (cutscene.cpp; pc/docs/Cutscene_Player.md): {action, ...}; the reply is its
         * status (action list: the catalogued scenes). */
        extern int pc_take_rpc(const char*, char*, int) __attribute__((weak));
        static char args[4096], out[LINE_MAX_BYTES / 2]; /* (the story's scene list) */
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (!pc_take_rpc) {
            fail(peer, id, -32000, "no cutscene player in this build");
            return;
        }
        if (pc_take_rpc(args, out, (int)sizeof out)) {
            fail(peer, id, -32000, out);
            return;
        }
        reply(peer, id, out);
    } else if (!strcmp(method, "data")) {
        /* The data layer engine (data_layers.cpp; pc/docs/Extensions.md "Data layers"): {action: get | base |
         * layers | list, path, context: play | preview}. */
        extern int pc_data_rpc(const char*, char*, int) __attribute__((weak));
        static char args[4096], out[LINE_MAX_BYTES / 2];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (!pc_data_rpc) {
            fail(peer, id, -32000, "no data layer engine in this build");
            return;
        }
        if (pc_data_rpc(args, out, (int)sizeof out)) {
            fail(peer, id, -32000, out);
            return;
        }
        reply(peer, id, out);
    } else if (!strcmp(method, "save_picture_view")) {
        /* The camera each save location's picture is taken from (save_picture.cpp): {location} reads it, {location,
         * room: [zone, room], position: [x, y, z], target: [x, y, z]} sets it (world units, y down), {preview: true,
         * location | position and target} holds the view the picture is taken from (the HUD, the save point and
         * Ashley left out as in the capture) until {preview: false}, {write: true} writes the table to its file,
         * {reload: true} reads it again. */
        extern int pc_save_picture_rpc(const char*, char*, int) __attribute__((weak));
        static char args[2048], out[4096];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (!pc_save_picture_rpc || pc_save_picture_rpc(args, out, (int)sizeof out)) {
            fail(peer, id, -32000, out[0] ? out : "no save pictures in this build");
            return;
        }
        reply(peer, id, out);
    } else if (!strcmp(method, "photo")) {
        /* The photo mode's state (photo.cpp): {phase, owners, renders, camera, ...}; params
         * {game2d_slots, hud_words, hud_timer, actors_held, full_room} tune it. */
        extern int pc_photo_rpc(const char*, char*, int) __attribute__((weak));
        static char args[4096], out[4096];
        const char* end = params ? value_end(params) : NULL;
        if (params && end && (size_t)(end - params) < sizeof args) {
            memcpy(args, params, (size_t)(end - params));
            args[end - params] = 0;
        } else {
            strcpy(args, "{}");
        }
        if (!pc_photo_rpc || pc_photo_rpc(args, out, (int)sizeof out)) {
            fail(peer, id, -32000, "no photo mode in this build");
            return;
        }
        reply(peer, id, out);
    } else if (!strcmp(method, "text_glyphs")) {
        /* {start: true} clears the log and records, {start: false} stops it; {offset, limit} pages the records (gpu_hw.c glyph_record):
         * [layout call, game vsync, layout (tag >> 29: 1 glyph, 2 cell, 4 line), piece, glyph image, x, y, path, id] of each laid-out
         * glyph's quad drawn into the target, x and y in target pixels as the batch holds them. */
        extern int pc_hw_text_glyphs(int) __attribute__((weak));
        extern int pc_hw_text_glyph_at(int, double*) __attribute__((weak));
        if (!pc_hw_text_glyphs) {
            fail(peer, id, -32000, "no renderer");
            return;
        }
        int flag = 0;
        long long offset = 0, limit = 2000;
        if (params && bool_value(member(params, "start"), &flag))
            pc_hw_text_glyphs(flag);
        number_value(params ? member(params, "offset") : NULL, &offset);
        number_value(params ? member(params, "limit") : NULL, &limit);
        char* out = malloc(256 * 1024);
        if (!out) {
            fail(peer, id, -32000, "out of memory");
            return;
        }
        int used = snprintf(out, 256 * 1024, "{\"offset\":%lld,\"glyphs\":[", offset), got = 0;
        double v[9];
        while (got < limit && used < 256 * 1024 - 200 && pc_hw_text_glyph_at((int)(offset + got), v)) {
            used += snprintf(out + used, 256 * 1024 - used, "%s[%.0f,%.0f,%.0f,%.0f,%.0f,%.4f,%.4f,%.0f,%.0f]", got ? "," : "", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
            got++;
        }
        snprintf(out + used, 256 * 1024 - used, "],\"next_offset\":%lld,\"done\":%d}", offset + got, !pc_hw_text_glyph_at((int)(offset + got), v));
        reply(peer, id, out);
        free(out);
    } else if (!strcmp(method, "present_dump")) {
        /* The next presented window image (as displayed) to a PPM. */
        extern void pc_present_dump_request(const char*, int, int) __attribute__((weak));
        if (!pc_present_dump_request) {
            fail(peer, id, -32000, "needs the OpenGL renderer");
            return;
        }
        char path[400];
        snprintf(path, sizeof path, "%s", pc_out_path("rpc-present.ppm"));
        if (params)
            string_value(member(params, "path"), path, sizeof path);
        double count = 0;
        int has_count = params && real_value(member(params, "count"), &count);
        pc_present_dump_request(path, has_count, (int)count);
        snprintf(result, sizeof result, "{\"path\":\"%s\"}", json_str(path));
        reply(peer, id, result);
    } else if (!strcmp(method, "present_dump_scene")) {
        extern unsigned pc_present_capture_scene[3] __attribute__((weak));
        if (!pc_present_capture_scene) {
            fail(peer, id, -32000, "no presenter");
            return;
        }
        snprintf(result, sizeof result, "{\"redrawn\":%u,\"newest\":%u,\"shown\":%u}", pc_present_capture_scene[0], pc_present_capture_scene[1],
            pc_present_capture_scene[2]);
        reply(peer, id, result);
    } else if (!strcmp(method, "editor_camera")) {
        /* The editor's free camera: {x, y, z, yaw, pitch} sets it (and turns
         * it on: the game renders from it); no params reads it. */
        extern int pc_editor_camera(int, float*, float*, float*) __attribute__((weak));
        extern void pc_editor_toggle(void) __attribute__((weak));
        extern int pc_editor_active(void) __attribute__((weak));
        if (!pc_editor_camera) {
            fail(peer, id, -32000, "needs the editor");
            return;
        }
        float p[3] = { 0, 0, 0 }, yaw = 0, pitch = 0;
        double v;
        int set = 0;
        if (params && real_value(member(params, "off"), &v) && v != 0) {
            if (pc_editor_active())
                pc_editor_toggle();
        } else if (params && real_value(member(params, "x"), &v)) {
            p[0] = (float)v;
            set = real_value(member(params, "y"), &v) ? (p[1] = (float)v, 1) : 0;
            set &= real_value(member(params, "z"), &v) ? (p[2] = (float)v, 1) : 0;
            if (real_value(member(params, "yaw"), &v))
                yaw = (float)v;
            if (real_value(member(params, "pitch"), &v))
                pitch = (float)v;
        }
        int on = pc_editor_camera(set, p, &yaw, &pitch);
        snprintf(result, sizeof result, "{\"active\":%s,\"x\":%.1f,\"y\":%.1f,\"z\":%.1f,\"yaw\":%.1f,\"pitch\":%.1f}",
            on ? "true" : "false", p[0], p[1], p[2], yaw, pitch);
        reply(peer, id, result);
    } else if (!strcmp(method, "item_draw")) {
        extern void pc_vram_transfer(int, int, int, int, const void*) __attribute__((weak));
        extern void pc_draw_env(int, const int*, const int*, int) __attribute__((weak));
        static char hex[2 * 65536 + 2];
        static uint16_t texels[16384];
        if (!pc_vram_transfer || !pc_draw_env || !params) {
            fail(peer, id, -32000, "item_draw needs the game's GPU and params");
            return;
        }
        long long t[4] = { 0, 0, 0, 0 }, area[6] = { 0, 0, 1024, 512, 0, 0 };
        static const char* const texture_keys[4] = { "texture_x", "texture_y", "texture_w", "texture_h" };
        static const char* const area_keys[6] = { "area_x", "area_y", "area_w", "area_h", "offset_x", "offset_y" };
        for (int i = 0; i < 4; i++)
            number_value(member(params, texture_keys[i]), &t[i]);
        for (int i = 0; i < 6; i++)
            number_value(member(params, area_keys[i]), &area[i]);
        if (string_value(member(params, "texture"), hex, sizeof hex)) {
            size_t n = strlen(hex) / 4;
            if (t[2] <= 0 || t[3] <= 0 || t[0] < 0 || t[1] < 0 || t[0] + t[2] > 1024 || t[1] + t[3] > 512
                || n != (size_t)(t[2] * t[3]) || n > sizeof texels / 2) {
                fail(peer, id, -32602, "texture needs texture_x/y/w/h inside VRAM and w*h hex texels");
                return;
            }
            for (size_t i = 0; i < n; i++) {
                unsigned lo, hi;
                if (sscanf(hex + 4 * i, "%2x%2x", &lo, &hi) != 2) {
                    fail(peer, id, -32602, "bad texture hex");
                    return;
                }
                texels[i] = (uint16_t)(lo | hi << 8);
            }
            pc_image_name((int)t[0], (int)t[1], (int)t[2], (int)t[3], texels, PC_IMAGE_TEXTURE, "rpc.item_draw");
            pc_vram_transfer((int)t[0], (int)t[1], (int)t[2], (int)t[3], texels);
        }
        const char *items = member(params, "items"), *then_items = member(params, "then_items");
        if (items && draw_items_json(items, 1) < 0) {
            fail(peer, id, -32602, item_draw_usage);
            return;
        }
        long long frame = -1, then = -1, then_size[2] = { 0, 0 }; /* (frame: the area and offset in that frame's units, the frame named; else where they lie, the frame looked up) */
        number_value(member(params, "frame"), &frame);
        number_value(member(params, "then_frame"), &then);
        number_value(member(params, "then_area_w"), &then_size[0]);
        number_value(member(params, "then_area_h"), &then_size[1]);
        if (frame >= PC_FRAME_COUNT || then >= PC_FRAME_COUNT) {
            fail(peer, id, -32602, "frame is not one of frames.h's");
            return;
        }
        if (then >= 0 && (!then_items || draw_items_json(then_items, 1) <= 0)) {
            fail(peer, id, -32602, then_items ? item_draw_usage : "then_frame needs then_items");
            return;
        }
        const char* fill = member(params, "fill"); /* (fill: [x, y, w, h, r, g, b], a VRAM fill as the game's ClearImage of 16-aligned x and w) */
        int f[7];
        if (fill && (sscanf(fill, " [ %d , %d , %d , %d , %d , %d , %d ]", &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6]) != 7 || f[0] < 0
                || f[1] < 0 || f[2] <= 0 || f[3] <= 0 || f[0] + f[2] > 1024 || f[1] + f[3] > 512 || (f[0] & 15) || (f[2] & 15))) {
            fail(peer, id, -32602, "fill needs [x, y, w, h, r, g, b] inside VRAM, x and w multiples of 16");
            return;
        }
        if (frame >= 0)
            pc_frames_use((int)frame);
        pc_draw_env(frame < 0 ? -1 : (int)frame, (const int[4]) { (int)area[0], (int)area[1], (int)area[2], (int)area[3] },
            (const int[2]) { (int)area[4], (int)area[5] }, 0);
        if (fill) {
            extern void pc_vram_clear(int x, int y, int w, int h, int r, int g, int b);
            pc_vram_clear(f[0], f[1], f[2], f[3], f[4] & 255, f[5] & 255, f[6] & 255);
        }
        int count = items ? draw_items_json(items, 0) : 0;
        if (then >= 0) { /* (what the first items left open is still open when the second's area is named) */
            pc_frames_use((int)then);
            pc_draw_env((int)then, (const int[4]) { 0, 0, (int)then_size[0], (int)then_size[1] }, (const int[2]) { 0, 0 }, 0);
            count += draw_items_json(then_items, 0);
        }
        int then_reset = 0; /* (then_reset: the frames in use back to the buffers alone, as vs_main_setFrames, with what was drawn still batched) */
        if (bool_value(member(params, "then_reset"), &then_reset) && then_reset)
            pc_frames_reset();
        snprintf(result, sizeof result, "{\"items\":%d}", count);
        reply(peer, id, result);
    } else if (!strcmp(method, "gpu_dump")) {
        char path[400];
        snprintf(path, sizeof path, "%s", pc_out_path("rpc-gpu.ppm"));
        int replay = 0, composed = 0;
        if (params) {
            string_value(member(params, "path"), path, sizeof path);
            bool_value(member(params, "replay"), &replay);
            bool_value(member(params, "composed"), &composed);
        }
        const pc_hw_dump_target target = composed ? PC_HW_DUMP_COMPOSED : replay ? PC_HW_DUMP_REPLAY : PC_HW_DUMP_LIVE;
        int rect[4];
        if (!pc_hw_dump || pc_hw_dump(path, target, rect)) {
            fail(peer, id, -32000, "hardware renderer inactive or dump failed");
            return;
        }
        snprintf(result, sizeof result, "{\"path\":\"%s\",\"display\":[%d,%d,%d,%d]}",
            json_str(path), rect[0], rect[1], rect[2], rect[3]);
        reply(peer, id, result);
    } else if (!strcmp(method, "input_record")) {
        /* Input recording/replay (input_record.c, ROOD_RECORD / ROOD_REPLAY):
         * mode off|recording|replaying|replayed, the file, the replay's end. */
        extern int pc_input_record_state(const char**, unsigned*);
        static const char* const modes[] = { "off", "recording", "replaying", "replayed" };
        const char* file;
        unsigned end;
        int mode = pc_input_record_state(&file, &end);
        snprintf(result, sizeof result, "{\"mode\":\"%s\",\"file\":\"%s\",\"end\":%u,\"vsync\":%u}",
            modes[mode < 0 || mode > 3 ? 0 : mode], json_str(file), end, pc_vsync_count());
        reply(peer, id, result);
    } else if (!strcmp(method, "state_flag")) {
        /* The game's story/state flags (as room scripts read and set them;
         * 4A0A8.c): {id} reads one, {id, value} sets it first. For tests
         * that jump ahead, e.g. past the prologue. */
        extern char vs_battle_getStateFlag(short) __attribute__((weak));
        extern void vs_battle_setStateFlag(short, char) __attribute__((weak));
        long long flag, value;
        if (!vs_battle_getStateFlag || !vs_battle_setStateFlag) {
            fail(peer, id, -32000, "state_flag needs the battle build");
            return;
        }
        if (!params || !number_value(member(params, "id"), &flag) || flag < 0 || flag >= 0x440) {
            fail(peer, id, -32602, "state_flag needs id (0-0x43F)");
            return;
        }
        if (number_value(member(params, "value"), &value))
            vs_battle_setStateFlag((short)flag, (char)value);
        snprintf(result, sizeof result, "{\"id\":%lld,\"value\":%d}", flag,
            (unsigned char)vs_battle_getStateFlag((short)flag));
        reply(peer, id, result);
    } else if (!strcmp(method, "field")) {
        field_method(peer, id, params, result, sizeof result);
    } else if (!strcmp(method, "symbol_info")) {
        symbol_info_method(peer, id, params, result, sizeof result);
    } else if (!strcmp(method, "state")) {
        if (!pc_rpc_state) {
            fail(peer, id, -32000, "state needs the battle build");
            return;
        }
        pc_rpc_state(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "battle_state")) {
        /* {} every actor slot's named fields (actor record, stats, object, AI state), for comparing two builds. */
        if (!pc_rpc_battle_state) {
            fail(peer, id, -32000, "battle_state needs the battle build");
            return;
        }
        pc_rpc_battle_state(result, sizeof result);
        reply(peer, id, result);
    } else if (!strcmp(method, "quit")) {
        /* {} the clean quit; {to: "title" | "desktop"} (quit_options.h): the soft reset's path / the window's close
         * button, with the settings saved first; {ask: true} puts the "Unsaved progress will be lost" question
         * to whichever menu is up instead (the reply's "asked"; the menus answer it) and quits at once where
         * nothing can be lost (the title). */
        extern int pc_quit_ask(int) __attribute__((weak));
        extern int pc_quit_now(int) __attribute__((weak));
        extern int pc_quit_pending(void) __attribute__((weak));
        extern int pc_quit_needs_confirm(int) __attribute__((weak));
        extern int pc_quit_title_queued(void) __attribute__((weak));
        char to[16] = "";
        if (params && member(params, "to") && pc_quit_now) {
            int target, ask = 0, done;
            if (!string_value(member(params, "to"), to, sizeof to)
                || (strcmp(to, "title") && strcmp(to, "desktop"))) {
                fail(peer, id, -32602, "quit: to is \"title\" or \"desktop\"");
                return;
            }
            target = !strcmp(to, "title") ? 1 : 2;
            bool_value(member(params, "ask"), &ask);
            if (target == 2 && (!ask || !pc_quit_needs_confirm(2))) { /* answered before the process goes */
                reply(peer, id, "{\"to\":\"desktop\",\"done\":true}");
                pc_quit_now(target);
                return;
            }
            done = ask ? pc_quit_ask(target) : pc_quit_now(target);
            snprintf(result, sizeof result, "{\"to\":\"%s\",\"done\":%s,\"asked\":%d,\"queued\":%s}", to,
                done ? "true" : "false", pc_quit_pending(), pc_quit_title_queued() ? "true" : "false");
            reply(peer, id, result);
            return;
        }
        reply(peer, id, "{}");
        fprintf(stderr, "[rpc] quit requested\n");
        pc_quit();
    } else {
        snprintf(text, sizeof text, "method %s is marked cut in rpc_methods but the boundary has no handler for it", method);
        fail(peer, id, -32603, text);
    }
}

/* Methods that edit what the editor's undo covers: each request is one
 * transaction (editor_undo begin/end holds one open across requests). */
static int edits(const char* method, const char* request)
{
    if (!strcmp(method, "actors") || !strcmp(method, "glows") || !strcmp(method, "editor_place")
        || !strcmp(method, "room_groups") || !strcmp(method, "uv_effects") || !strcmp(method, "lights")
        || !strcmp(method, "environment") || !strcmp(method, "particles") || !strcmp(method, "editor_select")
        || !strcmp(method, "editor_schema") || !strcmp(method, "editor_transform")
        || !strcmp(method, "editor_handles") || !strcmp(method, "editor_library"))
        return 1;
    if (!strcmp(method, "emissive")) { /* edits of the user layer; the rest read, pick, save, reload or paint maps */
        const char* p = member(request, "params");
        char action[32] = "";
        if (p)
            string_value(member(p, "action"), action, sizeof action);
        return !strcmp(action, "set") || !strcmp(action, "new") || !strcmp(action, "remove")
            || !strcmp(action, "duplicate") || !strcmp(action, "scope_pick")
            || !strcmp(action, "paint") || !strcmp(action, "import_map")
            || (!strcmp(action, "ui") && p && member(p, "paint"));
    }
    if (!strcmp(method, "lighting")) { /* revert edits the room; the rest load or save it */
        const char* p = member(request, "params");
        char action[32] = "";
        if (p)
            string_value(member(p, "action"), action, sizeof action);
        return !strcmp(action, "revert");
    }
    /* editor_snap moves the selection only with apply. */
    const char* params = member(request, "params");
    int apply = 0;
    return !strcmp(method, "editor_snap") && params && bool_value(member(params, "apply"), &apply) && apply;
}
static void handle(int peer, const char* request)
{
    extern void pc_undo_prepare(void) __attribute__((weak));
    extern void pc_undo_flush(const char*) __attribute__((weak));
    char method[64] = "";
    string_value(member(request, "method"), method, sizeof method);
    int undoable = pc_undo_prepare && edits(method, request);
    if (undoable)
        pc_undo_prepare();
    handle_method(peer, request);
    if (undoable) {
        char name[96];
        snprintf(name, sizeof name, "%s (RPC)", method);
        pc_undo_flush(name);
    }
}

/* One request handled in-process, as a client's would be (the editor's undo included), for Lua's
 * rood.dev.rpc (pc/src/lua/lua_dev_tools.cpp): the reply line ({"result": ...} or {"error": ...}) in
 * out; 0, or -1 with a message in out when it was refused. No client is current, so methods that
 * answer later (wait, reload, restart, snapshot) refuse; nested calls refuse too (handle_method's
 * buffers are static). */
int pc_rpc_call(const char* method, const char* params_json, char* out, int size)
{
    static int depth;
    static char request[LINE_MAX_BYTES];
    if (!method || !*method || size < 2) {
        snprintf(out, (size_t)size, "no method");
        return -1;
    }
    for (const char* c = method; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) {
            snprintf(out, (size_t)size, "bad method name");
            return -1;
        }
    if (depth) {
        snprintf(out, (size_t)size, "an in-process RPC call is already running (no nesting)");
        return -1;
    }
    int n = snprintf(request, sizeof request, "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"%s\",\"params\":%s}",
        method, params_json && *params_json ? params_json : "{}");
    if (n < 0 || (size_t)n >= sizeof request) {
        snprintf(out, (size_t)size, "params larger than %d bytes", LINE_MAX_BYTES);
        return -1;
    }
    struct client* saved = current_client;
    current_client = NULL;
    capture_out = out, capture_size = (size_t)size, capture_used = 0;
    out[0] = 0;
    depth++;
    handle(CAPTURE_PEER, request);
    depth--;
    current_client = saved;
    capture_out = NULL;
    if (!capture_used) {
        snprintf(out, (size_t)size, "%s: no reply", method);
        return -1;
    }
    /* Remove the newline send_line got. */
    size_t len = strlen(out);
    while (len && (out[len - 1] == '\n' || out[len - 1] == '\r'))
        out[--len] = 0;
    return 0;
}

/* ---- across an engine reload (engine_reload.c): the pause and step budget, input holds, the sound counters, the presents
 * counted, what the game owes each connection, and the reload request itself, answered by the next library. The connections and
 * what they sent or are owed in bytes stay in rpc_transport.c (a host unit), which the reload keeps. ---- */
struct rpc_carry {
    int version, paused;
    pc_rpc_peer reload_client;
    long step_budget, stick_vsyncs, trigger_vsyncs;
    char reload_id[64];
    struct hold holds[16];
    float stick_hold[2], trigger_hold[2];
    unsigned sfx_menu[32], sfx_other, presents, window_presents;
    struct client clients[PC_RPC_PEERS];
};
extern unsigned pc_presents __attribute__((weak)), pc_window_presents __attribute__((weak));
void pc_rpc_unload(void)
{
    pc_rpc_transport_host(NULL); /* (this library's code goes: a host request being answered finishes first) */
    if (!pc_engine_carry_put)
        return;
    struct rpc_carry* c = calloc(1, sizeof *c);
    if (!c)
        return;
    c->version = 2;
    c->paused = paused, c->step_budget = step_budget;
    memcpy(c->holds, holds, sizeof holds);
    memcpy(c->stick_hold, stick_hold, sizeof stick_hold);
    memcpy(c->trigger_hold, trigger_hold, sizeof trigger_hold);
    c->stick_vsyncs = stick_vsyncs, c->trigger_vsyncs = trigger_vsyncs;
    memcpy(c->sfx_menu, sfx_menu, sizeof sfx_menu);
    c->sfx_other = sfx_other;
    c->presents = &pc_presents ? pc_presents : 0;
    c->window_presents = &pc_window_presents ? pc_window_presents : 0;
    c->reload_client = reload_client;
    snprintf(c->reload_id, sizeof c->reload_id, "%s", reload_id);
    memcpy(c->clients, clients, sizeof clients);
    pc_engine_carry_put("rpc", c, sizeof *c);
    free(c);
}
/* What the previous library carried, when this one follows it. */
static void adopt_carry(void)
{
    size_t size = 0;
    struct rpc_carry* c = pc_engine_carry_take ? pc_engine_carry_take("rpc", &size) : NULL;
    if (!c || size != sizeof *c || c->version != 2) {
        free(c);
        return;
    }
    paused = c->paused, step_budget = c->step_budget;
    memcpy(holds, c->holds, sizeof holds);
    memcpy(stick_hold, c->stick_hold, sizeof stick_hold);
    memcpy(trigger_hold, c->trigger_hold, sizeof trigger_hold);
    stick_vsyncs = c->stick_vsyncs, trigger_vsyncs = c->trigger_vsyncs;
    memcpy(sfx_menu, c->sfx_menu, sizeof sfx_menu);
    sfx_other = c->sfx_other;
    if (&pc_presents)
        pc_presents = c->presents;
    if (&pc_window_presents)
        pc_window_presents = c->window_presents;
    memcpy(clients, c->clients, sizeof clients);
    if (client_open(c->reload_client)) {
        reload_client = c->reload_client;
        snprintf(reload_id, sizeof reload_id, "%s", c->reload_id);
    }
    free(c);
}
static void open_listener(void)
{
    initialized = 1;
    const char* stall = getenv("ROOD_TEST_RPC_STALL");
    host_stall_ms = stall ? atoi(stall) : 0;
    adopt_carry();
    pc_rpc_transport_start();
    pc_rpc_transport_host(answer_on_rpc_thread);
}

/* The requests the RPC thread has read since and queued to the game (cut methods, and host methods whose connection had one
 * outstanding), in order, each handled here (on the game thread, at the field boundary): `most` of them at most. How many were served. */
static int service(int most)
{
    pc_rpc_peer peer;
    char* line;
    int served = 0;
    while (served < most && pc_rpc_transport_take(&peer, &line)) {
        ++served;
        struct client* c = &clients[pc_rpc_peer_slot(peer)];
        if (c->peer != peer) { /* a new connection in that slot: nothing is owed to it yet */
            memset(c, 0, sizeof *c);
            c->peer = peer;
        }
        current_client = c;
        handle((int)peer, line);
        current_client = NULL;
        pc_rpc_transport_done(peer); /* (its next host request may be answered on the RPC thread again) */
        handled_since_redraw = 1;
        free(line);
    }
    serve_waiters();
    return served;
}

extern void pc_vk_shutdown(void) __attribute__((weak)); /* vk_present.c, 64-bit only */
extern void pc_rt_finish(void) __attribute__((weak)); /* render_thread.c: the renderer thread drained and ended first */
/* Exit for a quit: the Vulkan device torn down first (it waits for the GPU),
 * so the driver's threads are not still at work while exit() runs the
 * destructors (a segfault in an NVIDIA thread after "[rpc] quit requested"). */
static void quit_exit(void)
{
    fprintf(stderr, "[exit] clean quit (pc_quit)\n");
    if (pc_rt_finish)
        pc_rt_finish(); /* (frames posted to the renderer thread are done before the device goes) */
    if (pc_vk_shutdown)
        pc_vk_shutdown();
    exit(0); /* (the replies queued so far are written first: rpc_transport.c's exit handler) */
}

/* The setup screen's QUIT: there is no game to keep a snapshot of. */
void pc_setup_quit(void) { quit_exit(); }

/* A pending RPC snapshot save, taken here on the game stack (between
 * frames, in pc_tick). A process that resumes the file starts at the
 * phase loop with no request pending, and stays paused (pc_rpc_restored). */
static void take_snapshot(void)
{
    if (!snapshot_pending)
        return;
    pc_rpc_peer c = snapshot_client;
    snapshot_client = 0;
    snapshot_pending = 0;
    char error[256] = "";
    int status = pc_snapshot_point(snapshot_path, error, (int)sizeof error);
    if (status == PC_SNAPSHOT_NOT_NOW && snapshot_waits) {
        if (!snapshot_wait_until)
            snapshot_wait_until = pc_vsync_count() + SNAPSHOT_WAIT_VSYNCS;
        if (pc_vsync_count() < snapshot_wait_until) { /* (taken at a later vsync: the request stays) */
            snapshot_pending = 1;
            snapshot_client = c;
            return;
        }
    }
    snapshot_wait_until = 0;
    if (status != 0)
        fprintf(stderr, "[snapshot] not saved: %s\n", error);
    if (client_open(c)) {
        if (status == 0) {
            char result[1200];
            snprintf(result, sizeof result, "{\"saved\":\"%s\",\"vsync\":%u}", json_str(snapshot_path),
                pc_vsync_count());
            reply((int)c, snapshot_id, result);
        } else
            fail((int)c, snapshot_id, -32000, error);
    }
    if (snapshot_then == THEN_EXIT)
        quit_exit();
    if (snapshot_then == THEN_RESTART && status == 0)
        restart_from(snapshot_path, restart_paused);
}
/* The graphics device was lost (boot_window.c): the session is saved to the auto-snapshot at the next vsync boundary,
 * then the game runs again resuming it (a new process, a new device) or exits. 0: a save is pending already. */
int pc_rpc_leave_saved(int restart)
{
    if (snapshot_pending || !pc_snapshot_available())
        return 0;
    snprintf(snapshot_path, sizeof snapshot_path, "%s", pc_snapshot_autosave_path());
    snapshot_client = 0;
    snapshot_pending = 1;
    snapshot_then = restart ? THEN_RESTART : THEN_EXIT;
    snapshot_waits = 1;
    restart_paused = 0;
    return 1;
}
/* rood.dev.bench (pc/src/lua/lua_bench.cpp): a save state written at the next vsync boundary
 * (as RPC snapshot save, nobody to answer): 0 when one is pending already. */
int pc_rpc_bench_save(const char* path)
{
    if (snapshot_pending || strlen(path) >= sizeof snapshot_path)
        return 0;
    snprintf(snapshot_path, sizeof snapshot_path, "%s", path);
    snapshot_client = 0;
    snapshot_pending = 1;
    snapshot_then = THEN_REPLY;
    snapshot_waits = 1;
    return 1;
}
/* ... and a restart resuming a saved one, at the next poll (paused as the RPC has it now). */
static char bench_restart[1024];
int pc_rpc_bench_restart(const char* path)
{
    if (snapshot_pending || strlen(path) >= sizeof bench_restart)
        return 0;
    snprintf(bench_restart, sizeof bench_restart, "%s", path);
    return 1;
}
static int bench_restart_pending(void) { return bench_restart[0] != 0; }
static void take_bench_restart(void)
{
    if (!bench_restart[0])
        return;
    restart_from(bench_restart, paused);
    bench_restart[0] = 0;
}
/* A clean quit (the window closed, RPC quit): with ROOD_AUTOSNAP set, the
 * auto-snapshot first, at the next vsync boundary (pc_rpc_poll); else now. */
void pc_quit(void)
{
    const char* autosnap = getenv("ROOD_AUTOSNAP");
    if (!autosnap || !*autosnap || !pc_snapshot_available())
        quit_exit();
    snprintf(snapshot_path, sizeof snapshot_path, "%s", autosnap);
    snapshot_client = 0; /* a pending request is answered by the exit */
    snapshot_pending = 1;
    snapshot_then = THEN_EXIT;
    snapshot_waits = 0;
}
/* A rewind re-enters the game at the mark's vsync boundary and runs that
 * vsync again (snapshot.c pc_snap_enter); only host statics identify the
 * request then. state_rewind.c calls this just before re-entering. */
static int rewind_landed;
void pc_rpc_rewound(void) { rewind_landed = 1; }
static void take_mark(void)
{
    char error[256] = "", result[96];
    if (rewind_landed) {
        pc_rpc_peer c = rewound_client;
        rewind_landed = 0;
        rewound_client = 0;
        paused = 1;
        step_budget = 0;
        memset(holds, 0, sizeof holds);
        stick_vsyncs = trigger_vsyncs = left_vsyncs = 0;
        if (client_open(c)) {
            snprintf(result, sizeof result, "{\"rewound\":true,\"vsync\":%u}", pc_vsync_count());
            reply((int)c, rewound_id, result);
        }
    }
    if (mark_client) {
        pc_rpc_peer c = mark_client;
        mark_client = 0;
        int status = pc_snapshot_mark_point(error, (int)sizeof error);
        if (!client_open(c))
            return;
        if (status == 0) {
            snprintf(result, sizeof result, "{\"marked\":true,\"vsync\":%u}", pc_vsync_count());
            reply((int)c, mark_id, result);
        } else
            fail((int)c, mark_id, -32000, error);
    }
    if (rewind_client) {
        rewound_client = rewind_client;
        strcpy(rewound_id, rewind_id);
        rewind_client = 0;
        pc_snapshot_rewind(error, (int)sizeof error);
        pc_rpc_peer c = rewound_client;
        rewound_client = 0;
        if (!client_open(c)) return;
        fail((int)c, rewound_id, -32000, error);
    }
}

/* snapshot.c: this process resumed a save state; serve RPC, stay paused. */
void pc_rpc_restored(void)
{
    if (!initialized)
        open_listener();
    paused = 1;
    step_budget = 0;
}

/* Pause control shared with the developer overlay (dev_overlay.cpp). */
void pc_rpc_set_paused(int value)
{
    paused = value;
    step_budget = 0;
}
void pc_rpc_request_step(long vsyncs)
{
    paused = 1;
    step_budget += vsyncs;
}
int pc_rpc_is_paused(void) { return paused && step_budget == 0; }
/* Steps asked for and not yet run: the game owes them frames. A request served meanwhile (the paused loop serves every queued one before
 * it lets the game run) sees the frame before them. */
int pc_rpc_steps_owed(void) { return paused && step_budget > 0; }

/* The photo pause shares this service loop with the RPC pause. */
extern void pc_photo_poll(void) __attribute__((weak));
extern int pc_photo_holding(void) __attribute__((weak));
static int photo_holding(void) { return pc_photo_holding && pc_photo_holding(); }
/* The window lost the focus (pause_unfocused, boot_window.c): the game is held like the photo mode holds it, and its
 * sound stopped (the audio thread's output is silence and its slices stop, so the SPU stands where it was; a game
 * whose sound the field clocks stops with its vsyncs). The photo mode keeps its own say over the sound while it holds. */
extern int pc_window_focus_hold(void) __attribute__((weak));
extern void pc_audio_pause(int on) __attribute__((weak));
static int focus_holding(void) { return pc_window_focus_hold && pc_window_focus_hold(); }
static int host_holding(void) { return photo_holding() || focus_holding(); }
static int focus_sound_stopped;
static void focus_sound(void)
{
    int stop = focus_holding() && !photo_holding();
    if (stop == focus_sound_stopped || !pc_audio_pause)
        return;
    focus_sound_stopped = stop;
    if (stop || !photo_holding())
        pc_audio_pause(stop);
}

/* Called once per vsync from pc_tick, before the frame is presented. While
 * paused it keeps the window (and overlay) live and serves requests. */
static void poll_requests(void);
extern void pc_take_vsync(void) __attribute__((weak)); /* cutscene.cpp */
extern void pc_take_idle(void) __attribute__((weak));
void pc_rpc_poll(void)
{
    if (!initialized)
        open_listener();
    for (int i = 0; i < 16; i++)
        if (holds[i].vsyncs > 0)
            --holds[i].vsyncs;
    if (stick_vsyncs > 0)
        --stick_vsyncs;
    if (trigger_vsyncs > 0)
        --trigger_vsyncs;
    if (left_vsyncs > 0)
        --left_vsyncs;
    poll_requests();
}
/* In the library that follows another (engine_reload.c): the socket, clients
 * and pause the previous one carried, before the host clears what nobody took. */
void pc_rpc_resume(void)
{
    if (!initialized)
        open_listener();
    pc_rpc_transport_host(answer_on_rpc_thread);
}
/* The host swapped the engine library at this vsync (RPC reload; called in
 * the new library, or in the same one when the swap was refused): the reply,
 * then the rest of the vsync's poll. */
void pc_rpc_reloaded(void)
{
    if (!initialized)
        open_listener();
    pc_rpc_transport_host(answer_on_rpc_thread); /* (a refused swap keeps this library) */
    pc_rpc_peer c = reload_client;
    reload_client = 0;
    if (client_open(c)) {
        char status[1024] = "{}";
        int (*get_status)(char*, int) = reload_zig ? pc_game_reload_status : pc_engine_reload_status;
        int ok = get_status && get_status(status, (int)sizeof status);
        if (ok)
            reply((int)c, reload_id, status);
        else
            fail((int)c, reload_id, -32000, status);
    }
    poll_requests();
}
static void poll_requests(void)
{
    if (pc_photo_poll)
        pc_photo_poll();
    int served = service(paused && step_budget == 0 ? 1 : INT_MAX); /* (held: one at a time, below) */
    take_snapshot();
    take_mark();
    take_bench_restart();
    if (reload_wanted())
        return; /* the host reloads the engine now; the next library carries on (pc_rpc_reloaded) */
    if (pc_savestate_poll)
        pc_savestate_poll();
    if (pc_take_vsync)
        pc_take_vsync(); /* the cutscene player's take: its log, its marks, a go-to (may rewind) */
    if (paused && step_budget > 0 && !host_holding()) {
        --step_budget;
        return;
    }
    /* Paused: the window (and overlay) redraws at about 60 Hz
     * (ROOD_PAUSED_REDRAW_HZ), and after
     * every request served, so each request still sees the frame its
     * predecessor's change produced (editor transactions, graphics
     * settings): one at a time, however many are queued (the next one
     * comes in while this one's reply is still being written, when the
     * machine is busy). A request is served as soon as it arrives instead
     * of after a fixed 16 ms sleep. */
    long long next_redraw = 0;
    /* `served`: more may be queued, their wake already taken: no wait before the next look. */
    while ((paused && step_budget == 0) || host_holding()) {
        extern int pc_present_burst __attribute__((weak));
        focus_sound();
        if (host_holding() && step_budget) {
            /* A plugin's photo mode pause (or a window without the focus) wins: steps asked for meanwhile do not run
             * (the game's vsync stays; a step's wait returns at once). */
            fprintf(stderr, "[rpc] step of %ld vsyncs dropped: a %s holds the game\n", step_budget,
                photo_holding() ? "photo mode pause" : "window without the focus");
            step_budget = 0;
            serve_waiters();
        }
        long long now = rpc_now_ms();
        if (now >= next_redraw || handled_since_redraw) {
            handled_since_redraw = 0;
            pc_window_tick();
            /* An armed present_dump burst takes stepped presents only: paused
             * redraws (as many as the wall clock allows between RPC calls)
             * would put repeated images into it. */
            if (!&pc_present_burst || pc_present_burst <= 0) {
                /* The Material review's highlight, Isolate and preview change
                 * the picture: drawn again (a paused game draws no frame). */
                extern int pc_material_review_redraw(void) __attribute__((weak));
                extern int pc_hw_redraw_present(void) __attribute__((weak));
                /* So does a shader hot reload (shader_reload.cpp). */
                extern int pc_shader_reload_redraw(void) __attribute__((weak));
                int review = pc_material_review_redraw && pc_material_review_redraw();
                int shaders = pc_shader_reload_redraw && pc_shader_reload_redraw();
                if ((review || shaders) && pc_hw_redraw_present)
                    pc_hw_redraw_present();
                pc_window_redraw();
            }
            now = rpc_now_ms();
            next_redraw = now + paused_redraw_ms();
            if (pc_photo_poll)
                pc_photo_poll();
        }
        pc_clock_wait(served ? 0 : (int)(next_redraw - now)); /* the game's clock (game_clock.h): a request queued wakes it */
        served = service(1);
        take_snapshot();
        take_mark();
        take_bench_restart();
        if (reload_wanted())
            return;
        if (pc_savestate_poll)
            pc_savestate_poll();
        if (pc_take_idle)
            pc_take_idle(); /* the cutscene player's requests (may step, or rewind) */
        if (pc_photo_poll)
            pc_photo_poll();
    }
    focus_sound();
    if (paused && step_budget > 0)
        --step_budget;
}
