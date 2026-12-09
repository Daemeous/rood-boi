rood-boi for Windows - builder (no WSL)
=======================================

rood-boi is a native PC version of Vagrant Story (by noprompt, built on the
rood-reverse decompilation by ser-pounce and its other contributors),
with modern graphics options. This folder builds it
on your own PC, from your own copy of the game. Optionally it also builds the
Callo Merlose companion mod ("Two's A Riot").

This builder needs no WSL, no administrator rights and no restart: it builds
with ordinary Windows programs (MSYS2, Python and Windows builds of the
PlayStation compilers), which it downloads into its own folder.

Nothing from the game is included or downloaded: the build reads your disc
image, and the result is for you only. Please don't share the built folder.


WHAT YOU NEED
-------------
* Windows 10 or 11, 64-bit, with about 20 GB free on this drive.
* Your own Vagrant Story (USA), SLUS-01040, as a .bin + .cue, UNMODIFIED
  (no Zenith, Randomizer or other patches). Other formats (.chd, .iso,
  .pbp) and other versions (Europe, Japan) don't work.
* A graphics card with Vulkan 1.3 (most cards from the last ~8 years), or
  OpenGL as a fallback.
* An internet connection for the first build (about 1.5 GB of tools).


HOW TO BUILD
------------
1. Extract this zip: right-click it, choose "Extract All...". Put the
   folder somewhere with space, e.g. C:\Games\rood-boi-builder.
   (If the folder's path has spaces or non-English letters, the build tools
   go in C:\rood-boi-build instead; the builder tells you.)
2. Copy your Vagrant Story .bin and .cue into the extracted folder.
3. Have a look at OPTIONS below: the builder starts by asking which ones
   you want.
4. Double-click "Build rood-boi.bat".
   If Windows says "Windows protected your PC", click "More info", then
   "Run anyway".
5. Wait. The first build takes about 30-60 minutes (most of it setting up
   the tools); later ones are quicker.

When it's done, open the new "rood-boi" folder and double-click:
* play.bat        - the game
* play-callo.bat  - the game with Merlose (if you chose her)
* play-extras.bat  - the game with your extras, without Merlose
                    (if you chose extras but not Merlose)
* Record bug report.bat - the game, recording a bug report (see below)

Escape or F1 in the game opens the editor and settings. Your saves and
settings are in rood-boi\pc\save and rood-boi\pc\user, and are kept when
you build again.


REPORTING A BUG
---------------
"Record bug report.bat" in the rood-boi folder starts the game while it
records what you press. Play until the bug happens, then close the game
window. You get ONE zip file in rood-boi\bug-reports (the folder opens by
itself): attach it to your GitHub issue and say what went wrong. With it
we can replay your session on our PC and watch the bug happen.
* You play on copies of your saves and settings: your own saves are not
  changed, and saves you make while recording are not kept.
* The zip holds the recording, copies of your saves and settings from
  when you started, the game's log (with timing lines, useful for
  slowdowns) and a short info file (which game file, your Windows version
  and graphics card). Your Windows user name is taken out of them.
* If you have more than one game (with Merlose, with extras), it asks
  which one.


HD TEXTURE PACKS
----------------
Not in this version. rood-boi's battle code was rewritten (in Zig) and its
renderer changed, and the texture pack support needs redoing for it. If you
installed a pack with an earlier builder, its folders (texture-replacements,
texture-replacements-pages) are kept when you rebuild; this version just
doesn't use them, and the game shows its original textures.


SAVES AND MEMORY CARDS
----------------------
rood-boi now keeps every save as its own file:
* Slot 1: rood-boi\pc\save\saves\slot1 (one .json file per save)
* Slot 2: rood-boi\pc\save\saves\slot2 (only if that folder exists)
The game's Load and Save screens look and work as they always did.
Saves of earlier versions (.rsav files) are converted when you start
this version, and the .rsav files are kept.

Your memory card is imported the first time you start this version: its
saves are copied in, and the card file (rood-boi\pc\save\card1.mcd, or
the card you chose in the settings) is never changed or deleted. The
Container's items and the bigger inventory's backup files come along.

Saves from another card, e.g. an emulator's: in the game press F1 (or
Escape), open the File menu, then "Memory cards...". Type or paste the
card file's path for a slot, click Use, then "Import the card above":
saves you don't have yet are added, the ones you have are kept.
"Export" writes a slot's saves to a new card file for an emulator (it
never replaces a file that exists). To use card files directly as
before, untick "Native saves" in that window and click "Save settings".

Card files it can import (or use with Native saves off):
* .mcd, .mcr, .srm - raw card images (DuckStation, ePSXe, PCSX,
  RetroArch Beetle PSX, MemcardRex).
* .gme (DexDrive) and .mem \ .vgs (Connectix VGS).
* .vmp (PSP \ PS Vita).
Any other file is left alone.

DuckStation's card is, for example,
  %LOCALAPPDATA%\DuckStation\memcards\Vagrant Story (USA)_1.mcd
(older DuckStation versions: Documents\DuckStation\memcards).

Single-save files (.mcs, .psx, .mcb, .ps1 ...) aren't cards: put them on
a card file first, e.g. with MemcardRex.


SAVE STATES
-----------
Like an emulator, the game can save its whole state at any moment and go
back to it at once. It's off until you turn it on: in the game's menu
(Triangle) open Option, then Gameplay, "Save states" (with the modern menus:
the System tab, Gameplay). Then:
* F5 saves to the current slot, F9 loads it.
* F6 / F7 choose the slot (1 to 10); a line at the top of the screen shows
  the slot and when it was saved.
The keys (and gamepad buttons, none by default) can be changed in the same
place, Controls, Bindings: Save state, Load state, Previous slot, Next slot.
States are files in rood-boi\pc\save\states. They are separate from your memory card
saves: loading a state doesn't change your cards.
A state only loads in the build that made it: after you update (run the
builder again), older states can't be loaded (the game says so). Save on
a memory card before updating.


OPTIONS (the builder asks)
--------------------------
The builder starts by asking which of these you want:
* Merlose: also build the game with Callo Merlose as an AI companion,
  with its own play-callo file next to the normal one. Without her,
  the two extras below still work: they get their own play-extras file.
* Always +4: permanent stat-up items always give +4
  instead of a random +1 to +4.
* Choose the bonus wheel reward: after a boss the bonus
  wheel does NOT spin: you pick the reward yourself with Down/Up and
  Circle. If you're not sure, answer N.
* Bigger inventory: (Merlose builds, EXPERIMENTAL, may be unstable) twice
  as many weapons, shields, blades, grips, armour and gems in your bag.
  When you save, the extra items are kept at the end of the Container's
  save data, with a backup file next to the save, so the Container holds
  that many fewer (8 weapons, 8 shields, 16 blades, grips and armour, 48
  gems, out of 999 each). Your saves stay compatible: build again without
  it and the extra items are in your Container. The new-style PC menus
  aren't available with it yet.
Your answers are remembered (in "rood-boi options.ini"): the next build
shows them and asks whether to keep them. Answer N there to change them.

The QoL mod's weapon slots (L2 + R2 quick swap) are already part of
rood-boi: turn them on in the editor (Escape or F1 in the game). Zenith, the Randomizer and
the rest of the QoL mod are patches for the PlayStation version and don't
work with rood-boi.


UPDATING
--------
Run "Build rood-boi.bat" again: it downloads the latest code and rebuilds.


IF SOMETHING GOES WRONG
-----------------------
* Everything the build prints is also in build.log in this folder.
* Download errors: check your internet connection; a VPN or antivirus can
  block the downloads. Running the .bat again retries.
* Antivirus software can slow the build down a lot (it checks every file
  the compilers write). Excluding the builder folder in it helps.
* "files don't match": your .bin isn't a clean USA image.
* If the game doesn't start, look at rood-boi\rood.log.
* Problems: https://github.com/Daemeous/rood-boi/issues


CLEANING UP
-----------
The build tools are in files\native (or C:\rood-boi-build), about 10 GB.
To free the space, run "Remove build tools.bat"; the game folder stays.
Building again later sets them up again.


THE BUILD TOOLS
---------------
The builder downloads MSYS2 (https://www.msys2.org), a portable Python
(python.org's NuGet package) and rood-boi's native tools: Windows builds of
the PlayStation compilers (GCC 2.7.2 and 2.8.1, with decompals/old-gcc's
patches) and GNU binutils, from the rood-boi release page, where their
complete source code is published too.



ENEMY DIFFICULTY
----------------
Open F1 > Graphics > Gameplay > Enemy difficulty. Type a base percentage
and an additional percentage per completed game (0 leaves it unchanged).
The increases add together: 30% base + 30% per completion gives +90%
on a third playthrough. Save the settings and reload your save to apply.
Ashley and Merlose are excluded. HP, MP, STR, INT and AGL obey their caps;
limb HP preserves its starting proportion of maximum HP.

CREDITS
-------
* rood-boi, the native PC port: noprompt (https://github.com/noprompt/rood-boi).
  The Windows port and these builders: Daemeous.
* rood-reverse, the Vagrant Story decompilation rood-boi is built on:
  ser-pounce (https://github.com/ser-pounce), who started it and has done
  the overwhelming majority of the work, and every other contributor.
  https://github.com/ser-pounce/rood-reverse
* rood-boi's own thanks (the QoL mod's weapon slots by eremtsov, Kenney's
  button prompt icons, Andrew Kuhar's UI remaster that inspired the modern
  menus, and more) are on its page:
  https://github.com/noprompt/rood-boi#thank-you
* The native builder uses MSYS2 (https://www.msys2.org), Python
  (python.org) and Windows builds of decompals' old-gcc
  (https://github.com/decompals/old-gcc) and GNU binutils.
* The Merlose mod ("Two's A Riot"): Daemeous.
* Vagrant Story (c) Square Enix. This is a fan project, not affiliated
  with or endorsed by Square Enix.
