#!/usr/bin/env python3
"""ps1_address_lint: comments do not count, code does, and a rise fails."""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
import ps1_address_lint as lint  # noqa: E402


class Ps1AddressLintTest(unittest.TestCase):
    def test_comments_are_blanked_and_strings_kept(self):
        code = lint.strip_comments('int a; /* 0x80010000\n0x1F800000 */ int b; // D_80100000\nchar* s = "// x";\n')
        self.assertNotIn("0x80010000", code)
        self.assertNotIn("D_80100000", code)
        self.assertIn('"// x"', code)
        self.assertEqual(code.count("\n"), 3)

    def test_rules_match_what_they_name(self):
        for rule, text in [("ps1_address", "p = 0x80010000;"), ("scratchpad", "p = 0x1F800004;"),
                           ("unnamed_symbol", "D_80ABCDEF = 1;"), ("guest_pointer_field", "psx_ptr(int) p;"),
                           ("guest_pointer_access", "psx_get(p->next)"), ("address_as_integer", "psx_to_int(u_int, p)"),
                           ("zig_raw_memory", "psx.byteAt(u32, p, 4)")]:
            self.assertTrue(lint.RULES[rule].search(text), rule)
        self.assertFalse(lint.RULES["ps1_address"].search("x = 0x8001;"))

    def test_vram_readback_names_the_reads_into_the_games_array(self):
        rule = lint.RULES["vram_readback"]
        for name in ("pc_hwc_fence_sync", "pc_rq_readback_apply", "pc_hw_capture_read", "pc_hw_sync_texture", "pc_hw_stale_copy", "rvram_apply"):
            self.assertTrue(rule.search(name + "(x);"), name)
        for name in ("pc_hw_sample_texture", "pc_hwc_texture_sample", "pc_frame_read"):  # (GPU-side, a caller of the read, or no write into the array)
            self.assertFalse(rule.search(name + "(x);"), name)

    def test_items_as_words_counts_callers_and_the_lowering_is_gone(self):
        encoder = lint.RULES["item_encoder"]
        self.assertTrue(encoder.search("int n = classic_items_as_words(i, words, lengths);"))  # (a caller: a fourth fails)
        self.assertTrue(encoder.search("x ? classic_items_as_words(i, w, l) : 0"))
        for text in ("int classic_items_as_words(int index, unsigned words[3][16], int lengths[3]);",
                     "extern int classic_items_as_words(int index, unsigned words[3][16], int lengths[3]) __attribute__((weak));"):
            self.assertFalse(encoder.search(text), text)  # (its definition and declarations)
        lowering = lint.RULES["item_lowering"]
        for text in ("n = lower(placed, at + 3, 1);", "lower_item(&list[k], w, lengths)", "pc_frame_lower(index, words, lengths)",
                     "pc_frame_packet_words(k, out, max)", "bubble_packet_words(host, out, max)", "pc_frame_command(item)",
                     "pc_frame_command_item(p)", "pc_frame_packet(index)", "immediate_of(first)"):
            self.assertTrue(lowering.search(text), text)
        self.assertFalse(lowering.search("pc_frame_item_key(index)"))
        self.assertIn("pc/src/studio.cpp", lint.SKIP_FOR["item_lowering"])  # (its lower(): a string to lower case)

    def test_game_code_names_no_renderer_symbol(self):
        rule = lint.RULES["renderer_symbol"]
        for text in ('psx.weak(Anchor, "pc_hw_anchor_packets")', "extern int pc_hw_opacity_on(void);", "render_mesh_posed(m);", "pc_vk_hw_capture(0, 1, 2, 3, 4);"):
            self.assertTrue(rule.search(text), text)
        for text in ("vs_render_drawGimTiles(p);", "render_text_immediate(x);", "pc_frame_sprite(1, 2);"):  # (the game's own names)
            self.assertFalse(rule.search(text), text)
        self.assertEqual(lint.ONLY_UNDER["renderer_symbol"], ("game/", "pc/src/game/"))  # (the renderer's own files name them freely)

    def test_texture_space_names_places_not_objects(self):
        calls, words, window = (lint.RULES[r] for r in ("texture_space_calls", "texture_space_words", "texture_window"))
        for text in ("pc_texture_upload(&rect, p);", "vs_main_loadClut(img, 3, 0, 16);", "pc_frame_move(pkt, rect, 0, 0);", "pc_frame_read(&r, p);"):
            self.assertTrue(calls.search(text), text)
        for text in ("p->tpage = getTPage(0, 1, 640, 0);", "setClut(p, 768, 224);", "it->clut = c;", "pc_tex_tpage4(x, y)"):
            self.assertTrue(words.search(text), text)
        for text in ("pc_texture_uploaded(x);", "pc_tex_clut(view, c, 0, out);", "CLUTs", "clutBase[i]", "tpages"):  # (the provider's own readers, prose, other names)
            self.assertFalse(calls.search(text) or words.search(text), text)
        self.assertTrue(window.search("it->flags |= PC_ITEM_WINDOW;"))

    def test_tools_read_by_name(self):
        rule = lint.PY_RULES["tool_address_read"]
        for text in ("g.raw_read(base, 4)", "game.raw_write(spot, b'\\0')", 'g.call("raw", address=a, length=4)',
                     "symbols()['main']", "g.read(0x100140000, 2)", "x = 0x800F45E0"):
            self.assertTrue(rule.search(text), text)
        for text in ('g.value("vs_field_gimmickInstances[4]->mode")', 'g.store("randIndex", 7)', "f.read(4)", "flags = 1 << 31 | 1"):
            self.assertFalse(rule.search(text), text)
        # a tool counts when it reaches the game through another module, not only by importing the client itself
        clients = lint.game_clients({"rood_rpc": "", "checkpoints": "from rood_rpc import Game\n",
                                     "a_smoke": "import os\nfrom checkpoints import launch_at\n",
                                     "disc_scan": "import struct, pathlib\n"})
        self.assertEqual(clients, {"rood_rpc", "checkpoints", "a_smoke"})
        self.assertEqual(set(lint.RAW_API_TESTS), {"pc/tests/layout_smoke.py", "pc/tests/port_arena_smoke.py"})

    def test_only_a_rise_fails(self):
        rose, fell = lint.compare({"a": 5, "b": 2, "c": 3}, {"a": 4, "b": 3, "c": 3})
        self.assertEqual(rose, {"a": (4, 5)})
        self.assertEqual(fell, {"b": (3, 2)})


if __name__ == "__main__":
    unittest.main()
