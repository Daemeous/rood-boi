#!/usr/bin/env python3
"""The game's PS1 ties, counted: the numbers may only go down.

    python3 pc/tools/ps1_address_lint.py            fail if a count rose above the baseline
    python3 pc/tools/ps1_address_lint.py --update   lower the baseline to today's counts
    python3 pc/tools/ps1_address_lint.py --raise    accept a rise too (say why in the commit)
    python3 pc/tools/ps1_address_lint.py --where RULE   each hit of a rule

Counts PS1 addresses, unnamed symbols and guest-pointer helpers in code (not
comments) under pc/src and game/, so the move off the PS1 is a number the
tools hold. The idea and the address patterns follow VS-NativePort's
tools/lint/native_boundary.py (origin/imp/01-ma04-gates, 6c8ac0b9, CC0); the
ratchet is ours, since this tree starts with thousands of hits.
Baseline: pc/tools/ps1_address_baseline.json.
"""
import argparse
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
BASELINE = ROOT / "pc/tools/ps1_address_baseline.json"
C_SUFFIXES = {".c", ".h", ".inc", ".cpp", ".hpp"}
TREES = [("pc/src", C_SUFFIXES), ("game", C_SUFFIXES | {".zig"})]
SKIP = ("pc/src/third_party/", "pc/src/lua/sha256.cpp")  # (sha256.cpp: the hash's round constants)
# Python tools and tests: only the rules of PY_RULES count there (and only they, not the C ones, count in C)
PY_TREES = [("pc/tools", {".py"}), ("pc/tests", {".py"})]
# The tools allowed to read by address (T17 S6): the layout table's test (the table against the linker's symbols) and the port
# arena's (raw memory by design: no symbol names it; it also tests RPC raw). Everything else names state.
RAW_API_TESTS = ("pc/tests/layout_smoke.py", "pc/tests/port_arena_smoke.py")
PY_RULES = {
    # host reads of game memory by address (memory lane S2, T17 S6): the symbol table (`symbols()`), reads and writes at an
    # address (RPC raw: `.raw_read(`, `.raw_write(`, `call("raw"`; `.read(0x...)`), `read_symbol`, the pc_*_offset_* helpers,
    # and address constants. The named form is Game.field/value/data/store/info (rood_rpc.py): the game resolves the path
    "tool_address_read": re.compile(
        r"\bsymbols\(\)|\bread_symbol\(|\.u32\(|\.(?:object_offset|actor_offset|room_u32|room_pointer|actor_stats|object_size)\("
        r"|\.raw_(?:read|write)\(|\bcall\(\s*[\"']raw[\"']|\.(?:read|write)\(\s*(?:0[xX][0-9a-fA-F]{5,}|[a-z_.]*addr(?:ess)?\b)"
        r"|\bpc_(?:actor|object|room)_offset_|\bROOD_NM\b|\b0[xX](?:80|[aA]0|1[fF]80)[0-9a-fA-F]{6}\b"),
}
RULES = {
    # (an integer suffix counts; the round words 0x80000000 and 0xA0000000 are bit masks of GPU words, not addresses)
    "ps1_address": re.compile(r"\b0[xX](?:80|[aA]0)(?!000000[uUlL]{0,3}\b)[0-9a-fA-F]{6}[uUlL]{0,3}\b"),
    # the scratchpad proper, 0x1F800000-0x1F8003FF (T14); the I/O page above it (0x1F801000..: SPU, DMA and root counter
    # registers) is the SDK layer's (T16, T18, T21), counted apart
    "scratchpad": re.compile(r"\b0[xX]1[fF]800[0-3][0-9a-fA-F]{2}\b|\bgetScratchAddr\b"),
    # the scratchpad's typed overlays reached by a PS1 offset (T14, memory lane S3): pad.addr(0xNNN) in Zig, PC_PAD(0xNNN) in C;
    # pad.at(T, off) and pad.many(T, off) are the checked form and not counted
    "pad_offset": re.compile(r"\bpad\.addr\(|\bPC_PAD\(|\bSCRATCH_AT\("),
    # the overlays that stay shared after S3b (the checked form of the above): each is a place where two owners really use the
    # same pad bytes at different times; a single-owner use is a named
    # native struct instead (vs_nav, vs_move) or a local, so the count falls as those are split out
    # a read or write of the pad's blocks (vs_pad, vs_xform, vs_collision) by byte offset from C, where the typed Zig views cannot be
    # followed: a host unit that reads by offset goes stale when the writers move (memory lane S3b, actor_native.c); counted so a
    # split cannot leave one behind unseen
    "pad_block_offset": re.compile(r"(?<!char )\bvs_(?:pad|xform|collision)\s*(?:\+|\[)"),
    "pad_overlay": re.compile(r"\bpad\.(?:at|many|ptr)\(|\bVS_PAD_AT\("),
    "io_register": re.compile(r"\b0[xX]1[fF]80(?!0[0-3])[0-9a-fA-F]{4}\b"),
    "unnamed_symbol": re.compile(r"\b(?:D|func)_80[0-9a-fA-F]{6}\b"),
    # memory lane (pc/docs/plans/2026-11-16-memory-lane.md): code that reaches a field by its PS1 byte offset (S1), and
    # references to the 2 MB RAM block, the game heap's address and the page that stands for PS1 address 0 (S9)
    "byte_offset_access": re.compile(r"\bpsx\.(?:fieldAt|byteAt)\(|\bPSX_OFFSET\("),
    "ram_reference": re.compile(r"\bROOD_GUEST_RAM_(?:BASE|SIZE)\b|\bROOD_PS1_RAM_SIZE\b|\bguest_ram_base\b|\bVS_MAIN_HEAP_ADDRESS\b|\brood_null_page\b|\bpc_null_object\b|\bpsx\.nullObject\b|\bmap_guest\s*\("),
    # a struct member still called by its offset (pc/tools/import_fields.py gives them names), used as .unkNN or ->unkNN
    "unnamed_field": re.compile(r"(?<![.])(?:\.|->)unk[0-9A-Fa-f]+\b"),
    "guest_pointer_field": re.compile(r"\bpsx_ptr\("),
    "guest_pointer_access": re.compile(r"\bpsx_(?:get|set|set_raw|copy|add|postinc|load|store)\("),
    "address_as_integer": re.compile(r"\bpsx_to_(?:int|ptr)\(|\bpsx\.(?:addr|rawOf)\("),
    "zig_raw_memory": re.compile(r"\bpsx\.(?:byteAt|fieldAt)\(|@ptrFromInt\((?!@returnAddress\(\)\))"),  # (a caller's address, not memory)
    # GPU packets written by hand (PS1_Ties.md T4): the libgpu macros and calls that build a packet or link it into an
    # ordering table, GP0 command words written as hex (the tag in the top byte, after | = ? or :, not read back
    # with == or case), and packets written field by field and linked by hand. DrawSync and the draw environment are not packets.
    "gpu_packet_writes": re.compile(
        r"\b(?:[sS]et(?:Poly|Line|Sprt|Tile|ShadeTex|DrawTPage|DrawMode|DrawArea|DrawOffset|DrawMove|DrawLoad|DrawStp)\w*"
        r"|setSemiTrans|setShadeTex|[aA]ddPrims?|termPrim|catPrim|setaddr|getaddr|DrawOTag|DrawPrim|ClearOTagR?"
        r"|_insertT[pP]age|insertT[pP]age|vs_battle_(?:addTile|insertTpage|addPrim)\w*)\s*\("
        r"|(?:[|?:(]|(?<![=!<>])=)\s*0[xX](?:[2-7][0-9a-fA-F]|[eE][1-6])000000\b"
        # packets built field by field (the EFFECT plugins: prim->poly.tag, prim->drawMode) and linked by hand
        # (the tag's length byte OR'd into a link)
        r"|->(?:poly\.)?tag\s*=(?!=)|\.tag\s*=(?!=)|\bdrawMode\s*=(?!=)|\|\s*0[xX]0[0-9a-fA-F]000000\b"
        # a command or link byte shifted into a packet's top byte as a constant (the Zig printers: (96 << 24), (0xE1 << 24))
        r"|\(\s*(?:0[xX](?:[2-7][0-9a-fA-F]|[eE][1-6])|(?:3[2-9]|[4-9][0-9]|1[01][0-9]|12[0-7]))\s*<<\s*24\s*\)"),
    # T16: named SDK/BIOS entry points in PC code, including declarations and
    # definitions. The VRAM transfers and packet macros have their own rules.
    "sdk_bios_entry": re.compile(
        r"\bpsx_long\s+erase\b|"
        r"\b(?:__main|VSync(?:Callback)?|ResetCallback|SetVideoMode|GetVideoMode"
        r"|Fnt(?:Load|Open|Flush|Print)|DrawPrim|GetTPage|GetClut|SetDrawArea"
        r"|TermPrim|Set(?:Poly|Sprt|Line|Tile|SemiTrans|Draw(?:Mode|Move|Stp|TPage))\w*"
        r"|DrawSync(?:Callback)?|ResetGraph|SetGraphDebug|SetDumpFnt|SetDispMask|PutDrawEnv|PutDispEnv"
        r"|EnterCriticalSection|ExitCriticalSection|PadInitDirect|PadGetState|PadSetAct"
        r"|InitGeom|(?:Init|Start)CARD|_bu_init|SystemError"
        r"|(?:Open|Close|Enable|Disable|Test|Deliver|UnDeliver)Event"
        r"|(?:Set|Get|Start|Stop|Reset)RCnt|_card_(?:clear|format|info|load)"
        r"|pc_psx_(?:open|read|write|close|rename)|firstfile|nextfile"
        r"|ApplyMatrixLV|CompMatrix(?:LV)?|NormalClip|OuterProduct0|RotMatrix(?:YXZ)?(?:_gte)?"
        r"|ScaleMatrix|SetFogNear|SetGeom(?:Offset|Screen)|SetRotMatrix"
        r"|SquareRoot12|TransMatrix|VectorNormal(?:SS)?|ratan2|rcos|rsin"
        r"|Cd[A-Z]\w*|Ds[A-Z]\w*|Spu(?:Get|Set|Start|Quit|Init|Read|Write|Malloc|Free|Transfer|Is)\w*|SsUt[A-Z]\w*|DecDCT\w*)\b"),
    # The deterministic game RNG was exposed under the SDK's libc names.
    "sdk_random": re.compile(r"\b(?:srand|rand)\s*\("),
    # Ordering tables (PS1_Ties.md T4): the frame is typed draw items ordered by their slot (pc/src/draw_items.c), not packets the host walks. The calls
    # that made, linked and drew a table by the SDK's names, and the libgpu macros that link a packet: nothing in the game or the engine uses them
    # (the frame's tables are pc_frame_table_clear and pc_frame_table_draw, boot_sdk.c). Baseline 0: it is not allowed to rise.
    "ordering_table": re.compile(r"\b(?:ClearOTagR?|DrawOTag\w*|AddPrims?|catPrim|termPrim|setaddr|getaddr|pc_frame_splice)\b"),
    # The retired GP0-to-item decoder. Game and classic claim drawing submit typed items.
    "lift_bridge": re.compile(r"\bpc_frame_add_packets\s*\("),
    # The PS1 pad's dead paths (C5 T20-3): the analog pad's sticks and mode as the game read them (the host's analog walking, camera
    # stick and map stick replace them; the snapshot's `analog` stays 0), the second port (nothing connects it), and the frame step
    # the second controller drove. Game code only; the two readers kept until D23 (the sphere's and MENU4's) are left out.
    "pad_dead": re.compile(r"\bvs_main_padInput\s*\[\s*[01]\s*\]\s*\.\s*(?:analog|[lr]Stick[XY])\b|\bvs_main_padInput\s*\[\s*1\s*\]"
                           r"|\b(?:vs_main_)?(?:readPad|padConnect)\s*\(\s*1\s*\)|\b(?:vs_render_)?isFrameStepPaused\b|\bstepPausePad\b"
                           r"|\bvs_main_stickPosBuf(?:\(\))?\.[lr]Stick[XY]\b"),
    # The pad's buttons by name (C5 T20-4): one table, pad_input.h PAD_* with button_prompt_ids.h's ids and names (and game/common/buttons.zig, checked
    # against it). Counted: the pad library's bit macros (PADLup, PADRdown, ...), a raw number masked against or compared with a button word (the
    # vs_main_buttons* words, the repeat word, the snapshot's buttons), and a second table: a button bit defined by number, a list of the buttons'
    # names spelled out. The table's own files are left out. Baseline 0: it is not allowed to rise.
    "pad_bits": re.compile(r"\bPAD(?:L(?:up|down|left|right|1|2)|R(?:up|down|left|right|1|2)|start|select|[h-o])\b"
                           r"|(?:\bvs_main_buttons\w*|\bvs_main_buttonRepeat|\bbuttonsPressed|\bpadInput)(?:\(\))?(?:\[\s*0\s*\])?(?:\.\*|\.all|\.buttons)?"
                           r"\s*(?:&|\||==|!=|&=|\|=)\s*~?\(*\s*(?:0x[0-9A-Fa-f]+|1u?\s*<<\s*\d+|[1-9]\d*)\b(?!\s*<<)"
                           r"|\b(?:(?:PAD|BTN|BUTTON)_?(?:TRI(?:ANGLE)?|CIRCLE|CROSS|SQUARE|DPAD|START|SELECT|[LR][123]|UP|DOWN|LEFT|RIGHT)|TRIANGLE|CIRCLE|CROSS|SQUARE)"
                           r"(?:\s*=|\s+(?=\(|0x|\d))\s*\(?\s*(?:0x[0-9A-Fa-f]+|1u?\s*<<\s*\d+|\d+)"
                           r"|\bpub const (?:l1|l2|r1|r2|triangle|circle|cross|square|select|start|up|down|left|right)\s*=\s*(?:0x|1\s*<<)"
                           r'|"(?:l2|triangle)"\s*,\s*"(?:r2|circle)"|\{\s*"(?:[lr][123]|triangle|circle|cross|square|start|select|up|down|left|right)"\s*,\s*(?:1u?\s*<<|0x)'
                           r'|\{\s*PAD_[A-Z0-9]+\s*,\s*"'),
    # The VRAM lane (pc/docs/plans/2026-11-17-vram.md, T5): the game's 1024 x 512 array and the calls that move pixels in and out of it.
    # vram_direct: a reader that indexes a VRAM image by hand (`vram[...]`, `vram + y * 1024`): the readers go through pc/src/vram_texels.h (T5-1);
    # vram_pointer: code that fetches the game's array (pc_native_vram) or names the renderer's copy outside the VRAM module; both leave out the
    # modules that own and move the arrays (boot_runtime.c, gpu_hw.c, hw_cmd.c, renderer_rq.c, boot_window.c) and the header.
    "vram_direct": re.compile(r"\bvram\s*\[|\bvram\s*\+[^;]*\b1024\b"),
    "vram_pointer": re.compile(r"\b(?:pc_native_vram|native_vram)\b"),
    # vram_sdk_calls: the SDK's transfers in game and engine code (the operations of the target design); vram_frame_readers: those that read a
    # frame back (StoreImage in TITLE, MENU5, MENU7: T5-4 makes them captures).
    "vram_sdk_calls": re.compile(r"\b(?:LoadImage2?|StoreImage|ClearImage|MoveImage2?)\s*\("),
    "vram_frame_readers": re.compile(r"\bStoreImage\s*\("),
    # cpu_raster: code lines of the CPU rasterizer's two includes (T5-6 deleted the rasterizer; the files that survive as the command parsers
    # are boot_gpu_polygons.inc and boot_gpu_lines.inc and are not counted); stale_area: the names of what retired with it (the raster skip, the
    # raster marks and posts); vram_readback: what survives of the stale-area model as the read-back of the renderer's frame into the game's VRAM
    # array (StoreImage of a drawn area, a sprite sampling the frame, screenshots and checkpoints), counted so that it only falls (T5-7).
    "cpu_raster": re.compile(r"^\s*\S"),
    "stale_area": re.compile(r"\b(?:pc_hw_raster_skip|pc_hw_mark_raster|pc_hwc_mark_raster|pc_hwc_raster_post|pc_hw_raster_apply|raster_refresh)\b"),
    # renderer_symbol (the native renderer plan, K0): game code (game/ and pc/src/game/) names nothing of the renderer. The renderer reads what the
    # game publishes and the game never reads the renderer; what is left are hints going one way (the widescreen anchors, the opacity setting)
    # that become fields of what the game publishes. Counted so that it only falls.
    "renderer_symbol": re.compile(r"\b(?:pc_hw_\w+|pc_hwc_\w+|pc_vk_\w+|pc_rq_\w+|pc_native_(?:vram|room|actors|objects|shadows|effects|blend)\w*|render_(?:list|mesh|instance|scene)\w*|pc_gpu_\w+)\b"),
    # vram_reader (native renderer plan, K6b): a reader that indexes a VRAM image through the raw-texel helpers (vram_texels.h) instead of the provider's
    # resources (tex_provider.h: pc_tex_layer, pc_tex_clut, pc_tex_colour_at, the box and palette readers). Only the provider, the renderer's own module
    # and the sync/diagnostic readers of the VRAM module itself are left out; counted so that it only falls.
    "vram_reader": re.compile(r"\b(?:pc_vram_(?:at|row|clut)|pc_tex_(?:index_at|index|colour))\s*\("),
    # The display's 4:3 assumptions (T6, pc/docs/plans/2026-12-05-t6-display.md): the widescreen flag read where a viewport record belongs (the flag,
    # the renderer's copies of it), the 3/4 squeeze and the 54-pixel culling margin written as numbers, the 1280-or-960 layout width and the
    # 427-or-320 / 16-or-4 picture shapes, and the anchoring hints that patch single pieces to an edge (PC_ANCHOR_*, PC_MENU_EDGE*,
    # PC_GTE_UNNARROWED, PC_UPLOAD_AS, the anchor calls). One viewport record (aspect, squeeze, margin, half width) carried with the frame replaces
    # them; counted so that it only falls.
    "display_4x3": re.compile(
        r"\bpc_gte_widescreen(?:\(\)\.\*)?|\bgte_widescreen\b|\bhw_wide\b|\bcamera\.widescreen\b|->widescreen\b|\bsky_now\.widescreen\b"
        r"|\bPC_WIDESCREEN_MARGIN\b|\belse 54\b|\?\s*54\s*:\s*0"
        r"|\?\s*0\.75f\s*:\s*1\.0f|centre\)\s*\*\s*0\.75f|edge\)\s*\*\s*0\.75f|centre\s*\+\s*\([^;]*\*\s*0\.75f|\*\s*\(4\.0f\s*/\s*3\.0f\)"
        r"|\bhh\s*\*\s*0\.75f|\bh\s*\*\s*0\.75f;"
        r"|1280\.0f\s*:\s*960\.0f|wide\s*\?\s*427\b|\?\s*16\s*:\s*4|\?\s*9\s*:\s*3"
        r"|\bPC_ANCHOR_[A-Z_]+|\bPC_MENU_EDGE(?:_NOW)?\s*\(|\bPC_MENU_EDGE_(?:LEFT|RIGHT|GAME)\b|\bPC_GTE_UNNARROWED\b|\bpc_gte_unnarrow_x\b"
        r"|\bPC_UPLOAD_AS\b|\bpc_hw_anchor_packets\b|\bpc_frame_anchor\b|\bpc_menu_edge_call\b"),
    "vram_readback": re.compile(r"\b(?:pc_hw_sync(?:_store|_texture|s)?|pc_hwc_fence_sync|pc_rq_readback_apply|pc_hw_capture_read|rvram_apply|pc_hw_stale\w*|pc_hwc_stale\w*)\b"),
    # The texture space (T5, pc/docs/plans/2026-12-22-t5-texture-space.md): no array is left, but textures and palettes are still placed and named by
    # positions in the PS1's 1024 x 512 16-bit space. texture_space_calls: the operations that take a rectangle of that space (uploads, reads of it or
    # of the drawn frame, copies inside it, the palette loader that writes its rows); texture_space_words: the texture page and palette (CLUT) words
    # that name a place in it (the libgpu macros that build them, the provider's page helper, and the fields and variables that carry them);
    # texture_window: the texture window, the PS1's wrap inside a page. The native model names textures and palettes as objects with their own
    # sizes; counted so that they only fall.
    "texture_space_calls": re.compile(r"\b(?:pc_texture_upload|pc_palette_upload|pc_picture_upload|pc_surface_upload|image\.upload|pc_vram_read(?:_area)?|pc_frame_read|pc_vram_transfer|pc_frame_move|vs_main_loadClut)\s*\("),
    "texture_space_words": re.compile(r"\b(?:getTPage|GetTPage|getTPageN|getClut|GetClut|setTPage|setClut|setDrawTPage|pc_tex_tpage4)\s*\("
                                      r"|\b(?:tpage|clut|tpageId|clutId|texPage|tpage_word|clut_word)\b"),
    "texture_window": re.compile(r"\b(?:SetTexWindow|setTexWindow|DR_TWIN|PC_ITEM_WINDOW)\b"),
    # Draw items turned into GP0 words (B9 S7, pc/docs/plans/2026-12-22-off-the-ps1-remaining.md): the one encoder left,
    # classic_parity.c classic_items_as_words, has three callers (rood.classic's claim, the classic capture's draw-run entries,
    # classic_parity's item_packets) until B12 deletes it; a new caller fails. Its definition and declarations do not count.
    "item_encoder": re.compile(r"(?<!int )\bclassic_items_as_words\s*\("),
    # ... and the item-to-words readers the census named, gone: the draw's lowering (lower, lower_item, the arena's pc_frame_packet),
    # its readers (pc_frame_lower, pc_frame_packet_words, a box's bubble_packet_words) and the command-word keys (immediate_of,
    # pc_frame_command and its siblings). 0, and it stays 0.
    "item_lowering": re.compile(r"\b(?:lower_item|pc_frame_lower|pc_frame_packet|pc_frame_packet_words|bubble_packet_words|immediate_of"
                                r"|pc_frame_command|pc_frame_command_item|pc_frame_command_any_item|pc_frame_command_text)\b|\blower\s*\("),
}
# These two consumers call the BIOS file functions through names shared by
# native I/O. build_boot.py maps their open/read/write/close/rename at compile time.
SDK_CARD_CLIENTS = {"pc/src/game/MENU/MENU7.PRG/260.c", "pc/src/game/TITLE/TITLE.PRG/22C.c"}
SDK_CARD_CALLS = re.compile(r"\b(?:open|read|write|close|rename|erase)\s*\(")

# Rules that count only under a path (the others count in every tree).
ONLY_UNDER = {"sdk_random": ("game/", "pc/src/game/", "pc/src/boot_sdk.c"),
              "renderer_symbol": ("game/", "pc/src/game/"), "vram_frame_readers": ("pc/src/game/TITLE/", "pc/src/game/MENU/MENU5.PRG/", "pc/src/game/MENU/MENU7.PRG/"),
              "cpu_raster": ("pc/src/boot_polygons.inc", "pc/src/boot_lines.inc"), # (the files are gone: 0)
              "pad_dead": ("game/", "pc/src/game/")}
# Rules that leave out paths: the SDK's own libgpu and the walker that draws the packets (they are what the game's
# packets are for, T16), and the typed items' lowering to packets (it goes when a renderer takes items directly).
SKIP_FOR = {"pad_dead": ("game/battle/vs_battle_updateSphereTargetPosition.zig", "pc/src/game/MENU/MENU4.PRG/120.c"),
            # the buttons' table and its checks against the pad library's macros
            "pad_bits": ("pc/src/pad_input.h", "pc/src/button_prompt_ids.h", "game/common/buttons.zig", "pc/src/psx_sdk_layout.c"),
            # the PS1 build's own register map and SDK sources (the decompilation matches them; the PC build compiles none of them: the sound
            # driver reaches the chip through hw.h's SPU_REG and pc_spu_regs, and the root counters, pad and MDEC-DMA calls are replaced)
            "io_register": ("pc/src/game/include/hw.h", "pc/src/game/TITLE/TITLE.PRG/libpress/LIBPRESS.c"),
            "ordering_table": ("pc/src/game/SLUS_010.40/libgpu/",),
            "vram_direct": ("pc/src/boot_runtime.c", "pc/src/gpu_hw.c", "pc/src/hw_cmd.c", "pc/src/renderer_rq.c", "pc/src/boot_window.c", "pc/src/vk_hw.c", "pc/src/vram_texels.h"),
            "vram_pointer": ("pc/src/boot_runtime.c", "pc/src/gpu_hw.c"),
            # ROOD_TEX_CHECK's oracle: it decodes page and palette words on its own to check the provider's decode, and nothing draws from it
            "texture_space_words": ("pc/src/tex_oracle.h",),
            "vram_reader": ("pc/src/vram_texels.h", "pc/src/tex_provider.c", "pc/src/gpu_hw.c", "pc/src/boot_runtime.c", "pc/src/hw_cmd.c", "pc/src/renderer_rq.c",
                            "pc/src/boot_window.c", "pc/src/vk_hw.c"),
            "vram_sdk_calls": ("pc/src/game/SLUS_010.40/libgpu/", "pc/src/boot_sdk.c"),
            # (their own lower(): a string to lower case)
            "item_lowering": ("pc/src/studio.cpp", "pc/src/library_model.cpp", "pc/src/editor_commands.cpp", "pc/src/ui/ui_abilities_draw.cpp"),
            "gpu_packet_writes": ("pc/src/game/SLUS_010.40/libgpu/", "pc/src/boot_sdk.c", "pc/src/boot_runtime.c",
                                  "pc/src/boot_gpu_polygons.inc", "pc/src/boot_gpu_lines.inc", "pc/src/gpu_hw.c",
                                  "pc/src/draw_items.c",
                                  # not GPU packets: the SPU's registers and volume words, the movie library's data words,
                                  # and the classic layer's own records (a `.tag` field of its suppression list)
                                  "pc/src/game/SLUS_010.40/25AC.c",
                                  "pc/src/game/TITLE/TITLE.PRG/libpress/", "pc/src/classic/classic_parity.c")}
COMMENTS = re.compile(r'"(?:\\.|[^"\\\n])*"|/\*.*?\*/|//[^\n]*', re.S)


def strip_comments(text):
    """Comments blanked (their line breaks kept), strings left alone."""
    def blank(match):
        token = match.group(0)
        return token if token.startswith('"') else "\n" * token.count("\n")
    return COMMENTS.sub(blank, text)


def sources():
    for tree, suffixes in TREES:
        for path in sorted((ROOT / tree).rglob("*")):
            name = path.relative_to(ROOT).as_posix()
            if path.suffix in suffixes and path.is_file() and not name.startswith(SKIP):
                yield name, path


IMPORTS = re.compile(r"^\s*(?:from\s+(\w+)\s+import\b|import\s+(\w+(?:\s+as\s+\w+)?(?:\s*,\s*\w+(?:\s+as\s+\w+)?)*))", re.M)


def py_sources():
    for tree, suffixes in PY_TREES:
        for path in sorted((ROOT / tree).rglob("*")):
            if path.suffix in suffixes and path.is_file():
                yield path.relative_to(ROOT).as_posix(), path


def game_clients(texts):
    """The modules of `texts` ({module name: source}) that reach a running game: rood_rpc (the client) and every module
    that imports one of them, directly or through another (checkpoints, classic_parity, ...)."""
    imports = {}
    for module, text in texts.items():
        names = set()
        for first, rest in IMPORTS.findall(text):
            names |= {first} if first else {n.split()[0] for n in rest.split(",")}
        imports[module] = names & set(texts)
    clients, grown = {"rood_rpc", "game_lib"} & set(texts), True
    while grown:
        more = {m for m, names in imports.items() if m not in clients and names & clients}
        clients |= more
        grown = bool(more)
    return clients


def scan():
    """{rule: count}, {rule: [(file, line, text)]}."""
    counts = dict.fromkeys([*RULES, *PY_RULES], 0)
    hits = {rule: [] for rule in counts}
    texts = {name: path.read_text(encoding="utf-8", errors="replace") for name, path in py_sources()}
    clients = game_clients({pathlib.PurePath(name).stem: text for name, text in texts.items()})
    for name, text in texts.items():
        if name in ("pc/tools/ps1_address_lint.py", "pc/tools/build_boot.py", "pc/tools/rood_rpc.py") or name in RAW_API_TESTS:
            continue  # (the build reads no running game; rood_rpc is the client)
        if pathlib.PurePath(name).stem not in clients:
            continue  # reads no running game (the build's own address tables, the importers, the disc scans, the Zig tools)
        for number, line in enumerate(text.splitlines(), 1):
            if line.lstrip().startswith("#"):
                continue
            for rule, pattern in PY_RULES.items():
                found = pattern.findall(line)
                if found:
                    counts[rule] += len(found)
                    hits[rule].append((name, number, line.strip()[:110]))
    for name, path in sources():
        code = strip_comments(path.read_text(encoding="utf-8", errors="replace"))
        for number, line in enumerate(code.splitlines(), 1):
            for rule, pattern in RULES.items():
                if not name.startswith(ONLY_UNDER.get(rule, "")) or name.startswith(SKIP_FOR.get(rule, ("\0",))):
                    continue
                found = pattern.findall(line)
                if rule == "sdk_bios_entry" and name in SDK_CARD_CLIENTS:
                    found += SDK_CARD_CALLS.findall(line)
                if found:
                    counts[rule] += len(found)
                    hits[rule].append((name, number, line.strip()[:110]))
    return counts, hits


def compare(counts, baseline):
    """The rules that rose, and those that fell, as {rule: (baseline, now)}."""
    rose = {r: (baseline.get(r, 0), n) for r, n in counts.items() if n > baseline.get(r, 0)}
    fell = {r: (baseline.get(r, 0), n) for r, n in counts.items() if n < baseline.get(r, 0)}
    return rose, fell


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--update", action="store_true")
    parser.add_argument("--raise", dest="accept_rise", action="store_true")
    parser.add_argument("--where", choices=sorted([*RULES, *PY_RULES]))
    args = parser.parse_args()
    counts, hits = scan()
    if args.where:
        for name, number, text in hits[args.where]:
            print(f"{name}:{number}: {text}")
        return 0
    baseline = json.loads(BASELINE.read_text()) if BASELINE.exists() else {}
    rose, fell = compare(counts, baseline)
    if args.accept_rise or (args.update and not rose):
        BASELINE.write_text(json.dumps(counts, indent=1) + "\n")
    for rule, count in counts.items():
        mark = " (rose)" if rule in rose else " (fell)" if rule in fell else ""
        print(f"{rule:22} {count:6}{mark}")
    if rose and not args.accept_rise:
        for rule, (before, now) in rose.items():
            print(f"FAIL: {rule} rose from {before} to {now}; --where {rule} lists them")
        return 1
    if fell and not args.update:
        print("fell: lower the baseline with --update")
    return 0


if __name__ == "__main__":
    sys.exit(main())
