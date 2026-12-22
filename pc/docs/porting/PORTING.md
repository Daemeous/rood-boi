# Porting the decompiled C to Zig

How owned game code is written: the Zig under `game/` that implements the decompiled functions (battle's logic
is all Zig; its C originals are deleted). It is the rulebook for writing or changing that Zig, and for porting more
of the game: the C-to-Zig semantics (integers, pointers, statics, control flow), the views and names, and what
the build checks. Section numbers are cited from the Zig sources, so they stay.

Companions: `battle/STATE.tsv` (every global the battle code touches; the build reads it), `battle/MEANINGS.tsv`
(readable names for the views; the build reads it) and `game/ownership.toml` (the original functions the Zig
implements, keyed by their PS1 address).

A port is **faithful first**: a ported function does what the C object of the same target did, byte for byte in
game state. Restructuring and freeing the data from the PS1 layout come later; readable names come now, with the
original symbol kept as the key (§16). If a rule here makes the Zig uglier than it could be, follow the rule
anyway.

Contents:

1. What the reference is, and what to read
2. The modules a port uses
3. Types
4. Integers: promotions, conversions, overflow, shifts, division
5. Pointers and the memory model
6. Globals and statics
7. Structs, unions and bitfields
8. The GTE and fixed point
9. The RNG and evaluation order
10. Function pointers, dispatch tables, varargs
11. Control flow and decomp idioms
12. `ROOD_PC` code
13. Calling still-C code
14. What must be preserved, and what may differ
15. Errors and panics
16. Names
17. Comments
18. Never do this
19. Reviewer checklist
20. The build, the development library and the PC-assembly ports

---

## 1. What the reference is, and what to read

- **The reference is the C object of the same target** (64-bit), not the PS1 assembly. Where they differ (the
  `ROOD_PC` branches, the LP64 adaptations, GCC's `-fwrapv`), the PC object is what the Zig reproduces.
- **Port from the preprocessed unit**, `pc/build/<tree>/battle_<unit>.i`, not from the `.c`. The `.i` is what GCC
  compiled: `ROOD_PC` branches selected, macros expanded (`psx_get`, `PC_GTE_UNNARROWED`, the `gte_*` macros),
  `.inc` files inlined, and the string and character literals inside `#pragma vsstring` blocks already re-encoded to
  the game's text encoding. Keep the `.c` open beside it for names and comments.
- **Functions that were MIPS assembly on the PS1** (the `*.s` units, and the global `__asm__` blocks under
  `#ifndef ROOD_PC`) were implemented as port-written C in `pc/src` and are Zig now (§20, "The PC-assembly ports").
- The compiler flags that define the C semantics (`pc/tools/build_boot.py`): `-O2 -fwrapv -funsigned-char
  -fno-strict-aliasing -fno-builtin -std=gnu17 -fgnu89-inline`, `-m64 -fpie` with `ROOD_PC_LP64`. Every rule below
  follows from these:
  - `-fwrapv`: signed overflow wraps (two's complement), it is not UB.
  - `-funsigned-char`: plain `char` is **unsigned** (`u8`); `signed char` is `i8`.
  - `-fno-strict-aliasing`: type punning through pointer casts is fine.
  - gnu17: GNU C rules for `<<` of negative values (two's complement).
- When the C relies on undefined behaviour that GCC happens to compile one way (an uninitialised local, an
  out-of-range shift, a missing `return`), read the object (`objdump -d --no-show-raw-insn -r
  battle_<unit>.o`) and port what it does; say so in one comment line.
- The checks that remain are the game's own suites (`golden_frames`, `scene_smoke`, `damage_numbers_smoke`,
  `skip_charging_smoke`, the soaks) and `pc/tests/battle_statics_test.py`, `zig_views_test.py` and
  `ownership_test.py`.

## 2. The modules a port uses

Owned battle code lives in `game/battle/`, in modules named by meaning
(§16: `score.zig`, `actor_transform.zig`), each function with its `orig:`
line; the PC-assembly ports are in `game/battle/pc/` (§20). Subsystems in
`game/ownership.toml` are one per original unit (`battle_146C`, ...),
whatever module a function lives in. Each file imports:

| Module | What it gives | Source |
|---|---|---|
| `common` → `psx` | `get`, `put`, `conv`, `getBits`/`setBits`, `Global`/`GlobalMany`, `at`, `cptr`, `bitsAt`, `absent`, `weak` | `game/common/psx.zig` |
| `common` → `route` | `exportAll`: each owned function exported under its original name | `game/common/route.zig` |
| `c` | translate-c of the unit's own declarations: every prototype, typedef and enum constant **that unit** was compiled with, its block-scope `extern`s included; its data definitions become `extern` declarations (translate-c would export a second definition) | `pc/tools/zig_c.py`, one per unit (`c_146C`) |
| `views` | struct layouts, bitfield tables and global accessors `v.g.<name>()` (readable names, §16) from the unit object's DWARF, per target, for the types and globals listed in the subsystem's `views` manifest in `ownership.toml` | `pc/tools/zig_views.py`, one per unit (`views_146C`) |
| `gte` | one function per `gte_*` macro, exactly the PC macro's register sequence | `game/common/gte.zig` (§8) |

Rules:
- **Use the `c` and `views` of the unit you are porting**, never another
  unit's. Units declare the same function or type differently
  (`vs_field_findMovingPlatformById` returns `func_8008D2C0_t*` in `3A1A0.c` and `SVECTOR*` in
  `38C1C.c`; `D_800EB9B8_t` is 72 bytes in `573B8.c` and 19212 bytes in
  `58578.c`). Each unit's machine code used its own declaration; so does its
  port. (`pc/tools/decl_mismatch.py` reports the dangerous ones; fixing them
  is a separate change to the C, not something a port does silently.)
- No `@cImport`, no `extern var`, no hand-written struct layouts for guest
  data. If a type is missing from the views, add it to the views manifest.

## 3. Types

| C (as GCC compiled it) | Zig | Note |
|---|---|---|
| `char`, `u_char`, `unsigned char` | `u8` | `-funsigned-char`: `(char)x` is a **u8** truncation |
| `signed char` | `i8` | |
| `short` / `u_short` | `i16` / `u16` | |
| `int` / `u_int`, `unsigned` | `c_int` / `c_uint` (= `i32` / `u32`) | use `c_int` in signatures, `i32` is the same type |
| `long` / `unsigned long` **in game code** | `psx.Long` (8 bytes) | see the `long` note below |
| `u_long`, `long` **in SDK declarations** | `u32` / `i32` | the build reads SDK headers with `long` spelled `int` (`pc/include/psx_sdk_long_begin.h`); the `c` module already says so |
| `long long` | `i64` | only where the C has it (`_fixedPointMult`) |
| `size_t`, `sizeof` | `usize` | 8 bytes: see §4.6 |
| `T*` | the view's field type: `?*T` | §5 |
| `psx_ptr(T)` field | `?*T` (from DWARF); access through `psx.get`/`psx.put` | §5.2 |
| function pointer | `?*const fn (...) callconv(.c) R` | §10 |
| `float` | `f32` | only host code (`.inc` settings); the game logic is integer |
| `_Bool`, comparison results | `c_int` 0/1 in C; `bool` in Zig | §4.7 |
| bitfield | `psx.getBits`/`psx.setBits` through the view's `bitfields` table | §7.3 |
| `enum` type | `c_uint` (GCC's type when no enumerator is negative), else `c_int`; constants as that type | never a Zig `enum` for guest data: a value outside it is not representable. An enum bitfield takes the enum's signedness |

The `long` note: a plain `long` in battle code is 8 bytes on Linux, and 8 on
the Windows build too, whose units are compiled with `long` rewritten to
`long long`. Zig's `c_long` is 4 bytes on Windows, so `c_long` is wrong
there: spell it `psx.Long`. In battle `long` appears only in pointer casts
(`return (long)&arg0[k];` in the script opcodes), where the value is then
truncated to `int` anyway.

## 4. Integers

### 4.1 Promotions and the usual arithmetic conversions

C never computes in a type narrower than `int`. Before any arithmetic, `u8`,
`i8`, `u16`, `i16` **and bitfields narrower than 32 bits (even `u_int x : 3`)**
become `int`. Then, if one operand is `unsigned int` and the other `int`, both
become `unsigned int`. Zig does none of this: `u8 + u8` is a `u8` and traps at
256, and a comparison between `i32` and `u32` compiles and compares the
mathematical values.

So: **widen narrow operands to `c_int` before the operator, and convert to
`c_uint` explicitly where C would.**

```c
short a; u_char b;
int r = a * b - 300;          /* int arithmetic */
u_int u; int i;
if (i < u) ...                /* unsigned comparison: -1 < 1u is false */
```
```zig
const r: c_int = @as(c_int, a) *% b -% 300;                // b peer-widens to c_int; §4.4
if (psx.conv(c_uint, i) < u) ...                         // what C compares
```

Equality too: `i == u` in C is `(unsigned)i == u` (`-1 == 0xFFFFFFFF` is
true); in Zig it is false unless you convert. **A negative constant against
an unsigned operand** is the same trap and compiles silently: `u == -1` with
`u: c_uint` is always false in Zig (checked on 0.17), true in C for
`0xFFFFFFFF`. Write the unsigned value (`u == 0xFFFF_FFFF`) or
`psx.conv(c_uint, @as(c_int, -1))`; the same for `!=`, `<`, `>` and `case`
labels (§11.1).

**Unary `~` and `-` promote too.** `~m` with `m: u8` is a `u8` in Zig
(`0xF0`) but an `int` in C (`0xFFFFFFF0`): `f &= ~m` on a `u16` keeps `f`'s high
byte in C and clears it in Zig, with no error (checked). Widen first:
`f = psx.conv(u16, @as(c_int, f) & ~@as(c_int, m))`. Negation is `-%` on the
promoted value (`-%@as(c_int, s)`); on a `c_uint`, `-%u`.

`u16` and `int` mixed: the `u16` becomes `int`, the comparison is signed, and
Zig's mathematical comparison gives the same answer. Only a 32-bit
`unsigned` (or `size_t`) operand makes C's comparison unsigned.

### 4.2 Conversions: `psx.conv`

`psx.conv(T, x)` is C's integer conversion: narrowing keeps the low bits
(modulo 2^bits), widening sign- or zero-extends by **the source's**
signedness. Use it for every implicit or explicit C conversion between
integer types: assignment, initialisation, argument passing, `return`, and
casts.

```c
u_char  n = value;            /* truncation */
short   s = (short)(x >> 4);
u_int   w = (short)h;         /* sign-extends, then reinterprets */
```
```zig
var n: u8 = psx.conv(u8, value);
var s: i16 = psx.conv(i16, x >> 4);
var w: c_uint = psx.conv(c_uint, psx.conv(i16, h));     // whatever h's type
```

`psx.conv` takes integer types only: a literal goes through `@as` first
(`psx.conv(u8, @as(c_int, -1))`), a comparison through `@intFromBool`.

Never `@intCast` where C converts: `@intCast` traps when the value does not
fit, C does not. `@intCast` is right only for values the C itself guarantees
in range (an index just checked against the bound, a shift amount `% 32`).

`@as` is for widening that cannot change the value (`@as(c_int, some_u8)`).

### 4.3 Compound assignment and `++` on narrow storage

`x += y` with `x` narrow means `x = (T)(x + y)` computed in `int`: it wraps.

```c
u_char count; count++;          /* 255 -> 0 */
short hp; hp -= damage;         /* int subtraction, then truncation */
```
```zig
count +%= 1;                                        // same as conv(u8, count + 1)
hp = psx.conv(i16, @as(c_int, hp) -% damage);
```

A 32-bit target with an `int` right side (`u_int total; total += x;`):
convert the right side to the target's type, then wrap:
`total +%= psx.conv(c_uint, x);`.

### 4.4 Overflow

The C wraps everywhere: the PS1 code is `addu`/`subu`/`mult`, and the PC
objects are built with `-fwrapv`. The Zig keeps that behaviour, so:

1. **Integer `+`, `-`, `*` (and unary `-`) wrap by default**: `+%`, `-%`,
   `*%`, `-%x`, and `+%=`/`-%=`/`*%=`, on the C's promoted type (§4.1),
   signed or unsigned.
2. A plain (trapping) operator is allowed only where the C provably cannot
   overflow **and** a one-line comment says why (`// i < 17: the slot count`).
   When in doubt, wrap.
3. Narrowing stores never trap: they go through `psx.conv` (§4.2).
4. ReleaseSafe's other checks stay on: bounds, `.?` on null, `unreachable`,
   `@intCast`, alignment, division by zero (§4.8, §15).

Widen first, then wrap: `@as(c_int, a) +% b` with `a: i16`, never `a +% b`
(that wraps at 16 bits, which C never does).

### 4.5 Shifts

- `x << n`, `x >> n`: the result has the type of **the promoted left
  operand**; the right operand's type does not matter. Widen `x` first
  (`(u_char)0x80 << 1` is `0x100` in C, `0` in Zig on a `u8`).
- GNU C defines `<<` on negative `int` as the two's-complement shift; Zig's
  `<<` on `i32` discards the shifted-out bits without a safety check (checked
  on 0.17: `1 << 31` is `minInt(i32)`, `0x40000000 << 2` is 0). Do not use
  `@shlExact` (it traps).
- `>>` on signed is arithmetic in both (`-3 >> 1` is `-2`); on unsigned,
  logical. **A signed `x / 4096` is not `x >> 12`** (they differ for negative
  `x`): keep what the C wrote.
- The amount must be a `u5` for 32-bit operands (`u6` for 64-bit). For a
  runtime amount use `@intCast` when the C guarantees `0..31` (C makes
  anything else UB), else `@truncate` (both x86 and MIPS shift by `n & 31`)
  and say so in a comment.
- `1 << n` into an `int` array (`flags[n / 32] |= 1 << (n % 32)`): shift a
  `c_uint` and bitcast, so bit 31 is no question. With `n: c_uint`:
  `flags[n / 32] |= @bitCast(@as(c_uint, 1) << @intCast(n % 32));` (checked).
  With `n: c_int`, Zig rejects `%` and `/` on signed operands: use
  `@rem(n, 32)` and `@divTrunc(n, 32)` (§4.8); a negative remainder makes the
  C shift undefined, so `@intCast` to `u5` (trap) is right.

### 4.6 `sizeof`, `size_t`

`sizeof` is unsigned and pointer-sized: an `int` mixed with it becomes
unsigned and 64-bit. `randArr[randIndex] * (sizeof randArr / sizeof
randArr[0])` is an `unsigned long` product, truncated to `int` on
assignment; compute it as `c_uint` with `*%` and `psx.conv` the result when
it goes **straight** into a 32-bit store. If it is shifted, divided or
compared first, compute in `usize` (exactly C's type). A comparison
`i < sizeof x` with a negative `i` is false in C: `psx.conv(usize, i) <
@sizeOf(T)`.

### 4.7 Booleans, `!`, `&&`, `||`, `?:`

C's relational and logical operators yield an `int` 0 or 1:

```c
count += (a < b);        flag = !value;        r = x ? y : z;
```
```zig
count += @intFromBool(a < b);
flag = @intFromBool(value == 0);
r = if (x != 0) y else z;          // y and z converted to C's common type
```

`&&`/`||` short-circuit in both: keep every call on the same side of the
operator (§9). A ternary's result has C's common type of both arms (an
`int` and a `u_int` arm give `u_int`).

### 4.8 Division and remainder

| C | Zig |
|---|---|
| signed `a / b` | `@divTrunc(a, b)` |
| signed `a % b` | `@rem(a, b)` (sign of `a`, like C) |
| unsigned `a / b`, `a % b` | `a / b`, `a % b` |

Never `@divFloor`/`@mod` (they round differently for negatives). Division by
zero and `INT_MIN / -1` trap in Zig and raise SIGFPE in the x86 C: both stop
the game, and a corpus run that reaches them is a bug report, not a
difference.

### 4.9 Floats

The game logic is integer. `float` appears only in host code compiled into
units (the charge-skip settings in `charge_skip.inc`, widescreen math). Port
those with `f32` and the same operation order; float to int is
`@intFromFloat` (truncates toward zero like C; out of range it traps where the
x86 C gives `0x80000000`: clamp first where the C value can be out of range).

## 5. Pointers and the memory model

### 5.1 The memory model

- There is no guest RAM image, scratchpad or I/O page. Game data is host
  memory: the games' statics in their objects (BATTLE's in sections restored
  on each `BATTLE.PRG` load, §6.4), the game heap (a 256 MB reservation) and
  the port arena, each its own mapping at a default address
  (`pc/src/psx_types.h`: `ROOD_HEAP_DEFAULT`, `ROOD_PORT_DEFAULT`,
  `ROOD_STACK_BASE`; where the system chooses when one is taken), and
  the scratchpad's former uses as typed workspaces
  (`game/common/pad.zig`, `scratch.zig`, `view.zig`).
- Pointer fields are native pointers: `?*T` in the views, 8 bytes. Data the
  decompilation only *declares* (`extern` with no C definition) is defined
  natively by the build (`lp64_native_imports` in `pc/tools/build_boot.py`).
- A guest address held as an integer (a script cursor, a 4-byte word in a
  disc record) is an offset or an index into something the code names, not
  a pointer; the game code that reads it does so by that name.

### 5.2 Pointer fields: `psx.get`, `psx.put`

Read every pointer field with `psx.get`, write with `psx.put`:

```c
vs_battle_actor2* a = psx_get(enemy->unk3C);
psx_set(vs_effects_secondaryPackage.curveBlock, NULL);
```
```zig
const a = psx.get(enemy.unk3C);                                  // ?*v.vs_battle_actor2
psx.put(&v.g.vs_effects_secondaryPackage().curveBlock, null);
```

`psx.get` returns the field as it is. `psx.put` `@alignCast`s the pointer to
the field's type: a misaligned pointer (from integer arithmetic) stored into
a `T*` field traps in ReleaseSafe where the C just stores it. Store such a
pointer as the C does, by its bits
(`@as(*usize, @ptrCast(field)).* = @intFromPtr(p)`), with a comment.
`psx.copy(&dst, src)` copies one pointer field into another as stored.

### 5.3 Null reads

A C dereference of `NULL` crashes the PC build; in Zig, unwrap with `.?`
(ReleaseSafe reports it). Where the C's own `ROOD_PC` branch deliberately
reads through `NULL` (empty actor slots, an unopened ability menu, a missing
platform: the PS1 read address 0 and got zeroes), the Zig uses
`psx.absent(T, @src())`, a zeroed constant object per site:

```zig
const ability: *v.D_800F18EC_t = v.g.vs_battle_actionSelection().* orelse psx.absent(v.D_800F18EC_t, @src());
```

Port these guards **exactly where the C has them, and nowhere else**. Do not
add a guard the C lacks (that hides a crash), and do not drop one. A site that
*writes* through `NULL` uses a local of its own (the writes are dropped).

### 5.4 Pointer arithmetic

| C | Zig |
|---|---|
| `p + k`, `p[k]` with `k >= 0` known | `@as([*]T, @ptrCast(p)) + @as(usize, @intCast(k))` (keep `p`'s alignment: `[*]align(1) T` from an `align(1)` pointer) |
| `p[k]` with a signed `k` (may be negative) | `psx.at(p, k).*` |
| `(char*)p + off` | a named field of the struct; a word of a bitfield group: `psx.bitsAt(T, group, off)` → `*align(1) T`; a view at an offset from a header: a typed pointer through `[*]u8` |
| `p - q` (elements) | `@divExact(@as(isize, @bitCast(@intFromPtr(p) -% @intFromPtr(q))), @sizeOf(T))` (traps on a non-multiple, which is UB in C: intended) |
| `p++` on a pointer field | `psx.put(&f, psx.at(psx.get(f).?, 1))` |

Arrays in views are Zig arrays: `a[i]` is bounds-checked. The C is not. When
the C indexes past an array's end on purpose, or when the index type can
exceed the array even if the data never does (`enemyKills[6]` indexed by
`u_int enemyClass : 3`, 0..7), use `psx.at` and keep a comment that the
original does it. Use a plain index only where the C's own checks bound it,
with the one-line reason.

`psx.at`'s result is aligned to `min(base alignment, the largest power of two
dividing @sizeOf(E))`: `&score.enemyKills` is `*align(4) [6]u16`, and its odd
entries sit at 2 mod 4, so `psx.at` returns `*align(2) u16`. Any helper of
your own that forms `&base[k]` must do the same; never give an element
pointer its base's alignment, and never `@alignCast` one up to it.

`psx.at` on a `[*c]T` base drops `allowzero`: `psx.at(null_cptr, k)` panics
where C computes `NULL + k`. Where the C takes the address of an element of a
possibly-null base without dereferencing it, test the base first and keep the
C's result.

Alignment: a pointer built from a byte offset or an integer is `*align(1) T`
unless the C type's alignment provably divides it. `align(1)` never traps on
x86. `@alignCast` is only for pointers the C already had as `T*`.

### 5.5 Pointers and integers

A pointer-to-integer conversion is `@intFromPtr`; integer-to-pointer is
`@ptrFromInt` on a `usize` (the C's own integer arithmetic first, then the
conversion; an `int` base is widened by C's rules, §4.2). A script opcode's
`return (long)&script[off];` is the pointer's value as a `c_int` (the low 32
bits): `psx.conv(c_int, @intFromPtr(psx.at(script, off)))`.

### 5.6 Casts between struct types

`-fno-strict-aliasing` makes them plain reinterpretations:

```c
((SVECTOR*)&arg0->unk8.unk4C[29].armorDp)->vx = x;
```
```zig
@as(*align(1) v.SVECTOR, @ptrCast(&arg0.unk8.unk4C[29].armorDp)).vx = x;
```

To pass a view pointer to a `c` function that takes the C type, use
`psx.cptr(c.T, p)`: it checks at comptime that the names and sizes match.

### 5.7 Fixed addresses and workspaces

The scratchpad no longer exists as an address range. Its uses are typed
workspaces with their own storage (`vs_nav`, `vs_move`, `vs_xform`, the
collision workspace, the view record): reach them through the typed Zig views
(`game/common/pad.zig`, `view.zig`) or the views' globals, never by a number.

### 5.8 Pointers to locals that escape

The C sometimes returns or stores the address of a stack array
(`vs_field_findMovingPlatformById` returns `sp10`; the PC branch made it
`static`). A Zig function cannot return a pointer into its own frame, and
owned code has no statics (§6.3): such a buffer stays a C definition (the
existing `static` in the unit, made global by the build, or a definition in
`pc/src`) and the port uses it through `psx.Global`. `STATE.tsv` lists all of
them ("function-local static").

## 6. Globals and statics

### 6.1 Access

Every global is reached through the views accessor
`v.g.<name>()` (a `*T`) or `psx.Global(T, "name").ptr()` /
`psx.GlobalMany(T, "name").ptr()` for unsized arrays. A global pointer to integers (`u_short*
vs_battle_roomNavigationWaypoints`, `int* vs_menu_sceneNotificationBuffer`) is many-item (`*?[*]u16`): the C indexes it,
so `v.g.vs_battle_roomNavigationWaypoints().*.?[i]`, and `[0]` for `*p`. No `extern var`: on Windows it goes through a
`.refptr` stub the overlay renames cannot follow, and the build rejects it.

```c
extern u_int _cameraMode;          _cameraMode = 5;
extern D_800F4538_t* vs_actors_actorRecords[17];   vs_actors_actorRecords[i]->instance.position
```
```zig
v.g._cameraMode().* = 5;
v.g.vs_actors_actorRecords()[@intCast(i)].?.instance.position
```

Overlay-local names (`_fontTable` is TITLE's and BATTLE's, different data):
write the plain name. The build renames the battle Zig object's reference to
`name__battle` because the object is named `battle_zig.o`.

### 6.2 Names that alias

splat names any address code takes, so one byte range can have two names:
`vs_effects_actionRequestPointer` is `vs_effects_actionPackage.unkD0`,
`vs_field_auxiliaryActor` is `vs_battle_actors[1]`. The C uses whichever name
its author used; so does the port. `STATE.tsv` marks aliases ("inside
X+0xNN" in `ps1_specific`).

### 6.3 Owned code has no statics

The build rejects any nonzero `.data`/`.bss` in an overlay's Zig object. All
state stays where the C keeps it, so save states, rewinds, overlay reloads
and the development library's reload see one state. Consequences:

- A C `static` variable (file or function scope) is **not** ported as a Zig
  `var`. It stays a C definition, made reachable by name (§6.5), and the port
  reads and writes it with `psx.Global`.
- Zig `const` tables (`.rodata`) are allowed, but reading the C table
  through `psx.Global` keeps one source of truth, and the address never
  points into a library the reload unloads (§10.3).
- A `const` static the C keeps in `.rodata` is not restarted per load and is
  not compared state: it may stay C (globalised) or become a Zig `const` with
  the same value. Three `static const` locals have no storage at all (GCC
  folded them: `vs_render_worldUp`, `vs_core_negativeYAxis`, `initialUp`): port them as Zig
  `const` values.

### 6.4 Lifetimes (overlay loads)

| Where the data is | Restarted when |
|---|---|
| BATTLE's C definitions (`.data`/`.bss`, including `-fdata-sections`' `.data.name`, renamed to `rood_ovl_battle_battle_prg_*`) | every load of `BATTLE.PRG` (`pc/src/overlay_statics.c`) |
| BATTLE's C `const` data (`.rodata`) | never |
| SLUS data, `main.c` definitions (`rood_state_*`) | never (whole session) |
| host settings (`pc_qol_*`) | never; owned code only reads them |

BATTLE is the gameplay overlay (field and battle), loaded on entering the
game and after ENDING; "per overlay load" is roughly "per session". What
resets per battle, room or action is decided by code that writes the value,
not by its storage: `STATE.tsv` "lifetime" says which where it is known.

### 6.5 Statics the Zig object cannot see

A file `static` is a local symbol: `psx.Global` cannot link to it. The build
globalises the battle statics `STATE.tsv` lists (`pc/tools/battle_statics.py`):
after compiling a battle unit (and after the overlay section renames), it
renames each listed static to a prefixed global with
`objcopy --redefine-sym`/`--globalize-symbol`, keeping its section, so the
overlay restart still covers it and the C and the Zig use one storage:

| C | object symbol | globalised as | views name (`ownership.toml`) | accessor |
|---|---|---|---|---|
| file static `_pcFadeOt` of `5BF94.c` | `_pcFadeOt` | `battle_5BF94___pcFadeOt` | `_pcFadeOt` | `g._pcFadeOt()` |
| `static int reported;` in `vs_actors_restartActorAnimationEvents` | `reported.2` | `battle_44F14__func_800AE47C__reported` | `vs_actors_restartActorAnimationEvents::reported` | `g.func_800AE47C__reported()` |
| file static `clip_left` of `pc/src/room_render.c` | `clip_left` | `room_render__clip_left` | `clip_left` | `g.clip_left()` |

The `pc/src` units that have a `d2_*` subsystem (§20) are globalised whole
(`battle_statics.globalise_unit`: every file-scope static data symbol,
listed in `STATE.tsv` or not).

List the static in its unit's `views` globals as `STATE.tsv` names it and
reach it through the accessor, like any global. The listed rows are
`STATE.tsv`'s whose storage says "file static (local symbol)" or
"function-local static in F (object symbol name.N ...)". A static that is
not listed is not globalised: a views entry for one fails the build, naming
it; add its row to `STATE.tsv` first.

The `.N` suffix of a block-scope static is GCC's choice and changes with the
compiler or the source, so the build finds the symbol by pattern: `name` (a
file static) or `name.[0-9]+` among the object's local data symbols, exactly
one. Where the object holds several, the DWARF scope decides. A static the
configuration does not declare is skipped; a listed static that has
disappeared or cannot be distinguished from another fails the build. Inlined
copies of one function in two units are two statics: the unit prefix keeps
them apart.

**The C was compiled believing the static private.** GCC may keep a static
in a register across a call, or drop a store nothing in the unit reads, when
no code outside the unit can see it. A `const` static the C never writes may
be folded into the code too; port that as a Zig `const` (the three folded
ones in §6.3).

Never reach a static through `c`: translate-c would give the Zig object its
own copy (a second `charge_skip_held`, a `.rodata` copy of a table at another
address). `zig_c.py` therefore emits every file-scope static of the unit
(variables, tables, static functions, header `static inline`s) as a
`@compileError` that names it: using one fails the build. A static function
stays C: the port writes its own Zig copy of a small one (reaching its state
through the views), or the C keeps its callers. Owned objects keep no
`.data`/`.bss` of their own either: the build rejects them in an overlay's
object, ELF and COFF twin alike (`check_zig_object`).

## 7. Structs, unions and bitfields

### 7.1 Layouts come from DWARF

`views` emits each struct as an `extern struct` with explicit `_pad_N` and
`_bits_N` byte arrays, `align(1)` on misaligned fields, and comptime asserts
of every offset and the size against DWARF, per target. Never write a guest
layout by hand, never use a non-`extern` Zig struct for guest data, and never
`packed struct` (its bit order is not GCC's).

### 7.2 Copies and comparisons

A struct assignment in C copies every byte (GCC uses `memcpy` or wide
moves). The views name every byte (padding included), so a Zig assignment of
a view copies the same bytes. For a struct the views do not have (a C-local
typedef), copy with `@memcpy` on the byte slices. Never compare structs
field by field where the C uses `memcmp`/`vs_main_memcmp`: call the same
function.

### 7.3 Bitfields

```c
if (actor->unk0.unkA_3 != 0) return;
flags->mode = 2;
total += actor->enemyClass * 3;      /* u_int enemyClass : 3 promotes to int */
```
```zig
if (psx.getBits(&actor.unk0, "unkA_3") != 0) return;
psx.setBits(flags, "mode", 2);
total +%= @as(c_int, psx.getBits(actor, "enemyClass")) *% 3;
psx.setBits(b, "f", psx.conv(u5, @as(c_int, psx.getBits(b, "f")) +% 1));   // b->f++ (u_int f : 5)
```

- `getBits` returns the field's exact width (`u3`, `i5`); widen to `c_int`
  for arithmetic (§4.1). A bitfield of 32 bits declared `u_int` promotes to
  `unsigned`, narrower ones to `int`.
- `setBits` takes the exact type `getBits` returns (`u5` for an unsigned
  field, `i5` for a signed one): the C truncates the stored value, so
  `psx.setBits(p, "f", psx.conv(u5, value))` or `psx.conv(i5, value)`.
- Pass the pointer to the struct that declares the bitfield (the view type
  whose `bitfields` table names it): for `actor->unk0.unkA_3` that is
  `&actor.unk0`, not `actor`. A bitfield inside an anonymous member is reached
  through that member's view type.
- Signed bitfields sign-extend on read (`getBits` does).
- A read-modify-write of one bitfield writes the bytes the field spans, as
  GCC does; adjacent fields in the same bytes keep their values.

### 7.4 Unions

`extern union` in views; write the member the C writes, read the member the
C reads. Reading another member than the one last written is a
reinterpretation and is correct here (it is what the C does).

### 7.5 Zero-length and unsized arrays

`T x[]` / `T x[0]` at a struct's end, and unsized `extern` arrays: index
through `psx.at` (no bounds) or `psx.GlobalMany`.

## 8. The GTE and fixed point

### 8.1 What the C really runs

On the PC every `gte_*` macro is PsyCross's (`pc/include/inline_c.h` →
`pc/third_party/psycross/include/psx/inline_c.h`, plus `src/include/vs_inline_c.h`
for the `*2` variants): a sequence of calls to the software GTE, `MTC2`,
`CTC2`, `MFC2`, `CFC2` and `doCOP2(op)`. The GTE registers are host state
(`gteRegs`, saved with the game state), and they carry values **between
functions**: a function that loads a matrix and returns leaves it for the
next one.

### 8.2 `game/common/gte.zig`

One Zig function per macro the battle code uses, named after it, doing the
PsyCross macro's calls in the same order with the same register numbers and
the same 32-bit loads and stores:

```zig
/// gte_ldv0: VXY0, VZ0 from a SVECTOR.
pub inline fn ldv0(r0: *const anyopaque) void {
    MTC2(load32(r0, 0), 0);
    MTC2(load32(r0, 4), 1);
}
/// gte_rtv0tr2 (vs_inline_c.h): gte_rtv0tr on the PC.
pub inline fn rtv0tr2() void {
    _ = doCOP2(0x0480012);
}
```

Note the PC differences: PsyCross's `gte_ldsxy3` loads through pointers (the PS1 macro takes values; see `58578.c`), and `gte_zrtr` is `CTC2(0, 5..7)`.

Rules:
- Call the `gte` function where the C has the macro, in the same order
  relative to every other call (a `c.*` call may itself use the GTE).
- Do not replace a register sequence with a libgte call that "does the same"
  (`RotTrans` for `ldv0; rtv0tr; stlvnl`): flags, `IR` registers and the
  leftover register state differ.
- libgte functions the C calls (`RotTransPers`, `rsin`, `rcos`, `ratan2`,
  `VectorNormal`, `SetRotMatrix`...) are C: call them through `c.*`.

### 8.3 `PC_GTE_UNNARROWED`

The widescreen hook brackets a projection with `++pc_gte_anchored; ...;
--pc_gte_anchored;` (host state in the GTE unit). Port it literally:

```zig
v.g.pc_gte_anchored().* +%= 1;
gte.rtps2();
v.g.pc_gte_anchored().* -%= 1;
```

### 8.4 Fixed point

PS1 fixed point is 4.12 (`ONE` = 4096) for vectors and matrices and 12-bit
angles (`0x1000` = a turn). Rules:

- Keep the C's operation and order: `(a * b) >> 12` multiplies in 32 bits
  (wraps in the original: `*%`, §4.4), `_fixedPointMult` multiplies in 64
  bits because its PC branch does (`@truncate((@as(i64, a) * b) >> 12)`).
- `x / 4096` stays `@divTrunc(x, 4096)`; `x >> 12` stays `>> 12`.
- Angle sums wrap and are masked (`& 0xFFF`): wrapping operators.
- `rsin`/`rcos` are table lookups in C (libgte): call them.

## 9. The RNG and evaluation order

The battle RNG is `vs_main_getRand` / `vs_main_getRandSmoothed`
(`main.c`, `randArr[97]` and `randIndex`, refilled by the SDK's `rand()`),
and `vs_battle_randUniformInt` (BATTLE `5BF94.c`). They stay C or are ported
with the same state; the port calls them **the same number of times, in the
same order**, with the same arguments.

C leaves the evaluation order of function arguments and of most operands
unspecified; GCC picks one. When one expression contains two
calls with side effects (two RNG draws, a draw and a state change) the order
GCC emitted is the original behaviour. Read it from the object and write the
calls as separate statements in that order, with a comment. 
Short-circuit and conditional evaluation must be kept: a call on the right
of `&&` happens only when the left is true.

## 10. Function pointers, dispatch tables, varargs

### 10.1 Calling through a table

Tables of functions are either C definitions (`_opcodeFunctionTable[256]` in
`4A0A8.c`) or tables the build rehomes into native ones
(`function_tables.c`, `event_callbacks.inc`, `effect_callbacks.inc`). Call
through the same table:

```c
ret = _opcodeFunctionTable[*script](script, arg1);
```
```zig
const Op = *const fn ([*c]u8, c_short) callconv(.c) c_int;
const table = psx.GlobalMany(?Op, "_opcodeFunctionTable").ptr();
ret = table[script[0]].?(script, arg1);
```

A `NULL` entry the C calls crashes in C: `.?` traps in Zig. Keep the C's own
checks (`pc_require_native_callback`) where it has them.

### 10.2 Unprototyped and mis-typed calls

The decompilation calls some functions without a prototype (`vs_field_roomFallDestination()`
in `146C.c`) or through a cast that adds arguments
(`((void (*)())vs_effects_drawEffectParticleList)(arg0->unk18, ...)`). Port the call the object
makes: the argument count and types the caller passes. Cast the `c` function
to the pointer type the C cast to:

```zig
const F = *const fn (?*anyopaque, ?*anyopaque) callconv(.c) void;
@as(F, @ptrCast(&c.vs_effects_drawEffectParticleList))(psx.get(arg0.unk18), @ptrFromInt(0x1F80015C));
```

### 10.3 Never store an owned function's address

Owned functions are reached through their original name only. Never write
the address of a Zig function, or of Zig `.rodata`, into game memory or a C
table: the development library's reload unloads it (§20). Store the C
symbol's address (`&c.F`), which stays valid.

### 10.4 Varargs

Battle defines no variadic functions; it calls `sprintf`, `vs_battle_printf`
and friends (11 functions). Zig calls C variadics directly; pass every
integer argument as `c_int`/`c_uint` (C's default promotions) and pointers as
pointers:

```zig
_ = c.sprintf(&buf, "unknown code detected:%d,$%08x,$%02x", @as(c_int, arg1), @as(c_uint, @truncate(@intFromPtr(arg0))), @as(c_uint, arg0[0]));
```

Game text is never a Zig string literal: literals inside `#pragma vsstring`
blocks are re-encoded by the build. Use the encoded bytes from the `.i`, or
reference the game's string tables (`vs_battle_menuStrings`). Host-only debug
text (`pc_log`, `sprintf` diagnostics) may be a literal.

## 11. Control flow and decomp idioms

### 11.1 `switch`

Zig has no fall-through. A C `case` that falls into the next becomes a
labeled `switch` with `continue :sw next_case`, which is exactly a jump:

```c
switch (state) {
case 0: init(); /* fallthrough */
case 1: step(); break;
default: return;
}
```
```zig
sw: switch (state) {
    0 => {
        init();
        continue :sw 1;
    },
    1 => step(),
    else => return,
}
```

The C's `default:` placement and its gaps (no `case 2`) must be explicit
(`else`). C converts every `case` constant to the **promoted type of the
controlling expression**: switch on that type (`c_int` for a `short` or
`char` operand, `c_uint` for a `u_int`) and write each label as C converts it
(`case -1` on a `u_int` is the `0xFFFF_FFFF` prong; on a `u8` promoted to
`c_int` a `case -1` can never match and the prong is dropped, with a comment).

A C `break` inside a `case` leaves the switch, which a Zig prong does by
ending: drop the `break`, or `break :sw` out of a labeled switch when it
leaves early. **A literal `break` in a Zig prong leaves the enclosing loop**,
which changes the behaviour silently.

### 11.2 `goto`

Many battle functions use `goto` (decompiled branch spaghetti, mostly
"skip to the common tail" or a retry loop). Map each to:
- a labeled block and `break :label` for forward jumps to a common tail;
- `while (true)` + `continue` for backward jumps;
- a labeled `switch` state machine (`continue :sw .label`) when the jumps
  cross, one enum value per C label.

Keep the C's label names as the block or enum names.

### 11.3 Loops

- `do { body } while (c);` →
  `while (true) { body: { ... } if (!(c)) break; }`, with each C `continue` in
  the body written `break :body` (in C it jumps to the test; a Zig `continue`
  there would skip the test).
- `for (init; cond; inc) { ... }` → `init; while (cond) : (inc) { ... }`; a C
  `continue` runs `inc`, and so does Zig's. An increment with a comma or a
  call keeps its order: `while (cond) : ({ a +%= 1; b -%= 1; }) { }`.
- Inside a `switch` inside a loop: C's `continue` refers to the loop (label
  it: `continue :loop`); C's `break` leaves the switch only (§11.1).

### 11.4 Decomp idioms

| In the C | In the Zig |
|---|---|
| `func_800xxxxx`, `D_800xxxxx`, `unkXX`, `temp_v0`, `var_s1`, `sp10`, `new_var` | readable names where the meaning is known, with `orig:` comments; the original where it is not (§16) |
| `static inline` "inlined copy" of another unit's function (`40564.c` `vs_field_findMovingPlatformById`) | its own private Zig function in that unit's file, with its own statics; do not call the original instead |
| gnu89 `inline` without `static` (`3A1A0.c`) | a normal function (it has an external definition) |
| a replacement for PS1 assembly (`ROOD_PC` C, `.inc`) | port the replacement (§12) |
| block-scope `extern` declarations (the `ROOD_PC` hooks declare their host functions inside the body) | nothing: `ownership.strip_bodies` hoists them, so `c` declares them (a weak one is still called through `psx.weak`) |
| a missing `return` in a non-void function (`vs_field_updateMovingPlatforms`) | return what the object returns (read `%eax`); comment it |
| uninitialised locals read | what GCC's object did when it is deterministic; else initialise to 0 and comment "uninitialised in the original" |
| `do { } while (0)` from macros | plain statements |

## 12. `ROOD_PC` code

The PC build's C differs from the PS1 source in four ways:

| Kind | Examples | In the Zig |
|---|---|---|
| **Replacement of PS1 assembly** (`INCLUDE_ASM` or `__asm__` under `#ifndef ROOD_PC`, `.inc` replacements) | `vs_battle_applyActionTargetEffects`, `vs_battle_memcpy`, `_fixedPointMult`, `vs_battle_aiResolveDirectionalMovement`, `actor_commands.inc`, `scene_submit.inc`, `room_shadows.inc` | port the PC C: it is the original on the PC |
| **Safety guards** (reads of PS1 address 0, empty actor slots, stack arrays made `static`, uninitialised registers) | the `ROOD_PC` blocks in `146C.c`, `30DB0.c`, `38C1C.c`, `3A1A0.c`, `40564.c`, `44F14.c`, `5BF94.c` | port exactly |
| **LP64 adaptations** (`psx_get`/`psx_set`, `psx_load`, `#ifdef ROOD_PC_LP64`, pointer globals that were aliases) | `6F014.c`, `146C.c`, `30DB0.c`, `44F14.c`, `4A0A8.c`, `74088.c` | they come out naturally from §5 and the views |
| **PC features**: calls into `pc/src` (charging skip, right-stick camera, widescreen, modern menus, weapon slots, fast travel, room warp, scene capture, text glyph capture, talk bubbles, diagnostics) | `pc_charge_skip*`, `pc_camera_stick_*`, `PC_GTE_UNNARROWED`, `PC_ANCHOR_PACKETS`, `pc_ui_menu_*`, `pc_weapon_slots_*`, `pc_fast_travel_*`, `pc_room_warp_*`, `pc_scene_*`, `pc_text_*`, `pc_bubble_*` | the owned function calls the same host function at the same point, with the same guard |

The feature hooks in the Zig are the old C hooks carried over: a Zig function calls the host function where the
C did. The C declares many of them `__attribute__((weak))` and tests the address; keep the test:

```c
extern void pc_hw_anchor_packets(const void*, const void*, int) __attribute__((weak));
if (pc_hw_anchor_packets) pc_hw_anchor_packets(start, end, 2);
```
```zig
const Anchor = *const fn (?*const anyopaque, ?*const anyopaque, c_int) callconv(.c) void;
if (psx.weak(Anchor, "pc_hw_anchor_packets")) |f| f(start, end, 2);
```

Do **not** write `@extern(?F, .{ .linkage = .weak })` and test it directly: Zig folds that test to "present" and
calls unconditionally, so an absent hook crashes. `psx.weak` launders the address through a register the optimiser
cannot see into. On COFF, LLVM reaches a weak external only through a `.refptr` stub, which the build rejects, so
there `psx.weak` is a strong PC-relative reference, never null: every Windows build links the whole game, so the
hooks are defined, and a missing one is a link error rather than a skipped hook.

The charging skip's game side is `pc/src/charge_skip.inc`, compiled into `146C.c`, with its state
(`charge_skip_held` and the others) as file statics there; the Zig calls `pc_charge_skip`/`pc_charge_skip_name`
through `c.*`, and a feature's own setting (a `pc_qol_*` host value, which owned code only reads) turns it off.

## 13. Calling still-C code

- Call any C function through `c.<name>`.
- **A `static` C function cannot be exported or called from another object.** When a ported function calls one,
  the static is ported too, as a private Zig function in the same file (§6.5).
- Functions in a `pc/src/*.inc` compiled into a unit (charge skip, scene submit, actor commands, room shadows, room
  callbacks) and the generated `event_callbacks.inc` / `effect_callbacks.inc` wrappers are exportable: the build
  (`ownership.py`) renames on the unit's `.i`, where the `.inc` text already is, and a `static` definition that
  comes from an `.inc` is made global. These host functions have no address in the reference ELFs: list one in
  `ownership.toml` as `{ name = "pc_cb_80092540", host = true, zig = "..." }` (no `addr`). A wrapper is a thin
  cast-and-call: port it with its callee's signature, or leave it and port the callee.
- Pass view pointers where `c` wants C pointers with `psx.cptr(c.T, p)`.
- Struct arguments and returns by value: on x86-64 SysV, `callconv(.c)` with `extern struct` types matches GCC.

## 14. What must be preserved, and what may differ

Preserved, because it is game state (saved by a snapshot, and what the rewind and digest in `pc/docs/Oracle.md`
cover): every byte of the games' statics (`rood_state_*`: the SDK layer, the software GTE registers, XA, libspu,
`main.c`'s data), the overlays' C statics (`rood_ovl_*`, which include BATTLE's), and the SPU state. That means:

- every write to that state, including GTE registers left behind and bytes the C writes that nobody reads later;
- every call into C that changes state, in the same order and with the same arguments;
- the return value;
- the charging skip's file statics and the log-once latches (`reported` in
  `vs_actors_restartActorAnimationEvents`/`vs_actors_updateAndDrawRoomModels`): the Zig sets them exactly when the C
  did.

May differ:
- dead stack bytes and values derived from uninitialised stack;
- host side effects outside that state: log lines, renderer uploads, host counters in units not saved with the game
  state (`charge_skip.c`'s presentation counters), timing;
- the host stack layout, register use, inlining, code size.

Hazards a state digest does not see, so the port must get them right by construction:
- writes through a pointer into the **caller's stack** (out-parameters:
  `vs_actors_actorPlacement(index, &sp10)`);
- host state read by the C that is not in the saved state (settings, input state).

## 15. Errors and panics

- Owned code is built ReleaseSafe everywhere. Bounds, `.?` on null,
  `unreachable`, a bad `@intCast`, misalignment, division by zero and the
  rare documented non-wrapping operator (§4.4) trap and go to
  `pc_zig_panic` (`game/common/panic.zig` → `pc/src/ownership.c`), which
  prints `[zig] panic: <msg>` with the return address and takes the
  `pc_unimplemented` crash path.
- A trap is right where the C would crash or is undefined (null dereference,
  division by zero, an out-of-range shift). A trap where the C quietly goes on
  (an overflow it wraps, an index past an array that stays inside the
  struct) is a porting bug.
- `unreachable` only for cases the C cannot reach by construction (a
  `switch` over a value the code just masked). Never to silence a path.
- No Zig errors (`!T`, `try`) cross the C ABI; owned functions have the C
  signature. No allocation, no I/O, no `std.debug.print`: call the C
  (`pc_log`, `pc_unimplemented`) where the C does.
- Keep the C's `pc_unimplemented("...")` calls with the same message.

## 16. Names

**Readable names from day one; the original symbol stays the key.**

- **Functions** get a readable Zig name when they are ported, in lower
  camel case: from the decompilation's own name when it has one
  (`_updateEnemyKills` → `updateEnemyKills`, `vs_battle_displaySceneMessage`
  → `displaySceneMessage`: drop the `vs_battle_`/`vs_main_` prefix and a
  leading `_`), else from `battle/MEANINGS.tsv`, else from what the port
  reveals (`vs_actors_transformRootOffset` rotates the scratchpad offset by the actor's
  rotation and adds its position: `offsetToWorld`). Name what the function
  does, not how; no address in the name.
- **Every ported function carries the line** `/// orig: <original symbol>
  (<unit>)` as the first line of its doc comment, with the unit as
  `ownership.toml` spells it (`/// orig: vs_actors_transformRootOffset
  (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)`). A `static` C function ported as a
  private Zig function carries it too.
- **The ownership table maps the original symbol to the Zig function**:
  `{ addr = 0x800B07DC, name = "vs_actors_transformRootOffset", zig =
  "actor_transform.offsetToWorld" }`. `zig` is the declaration's path from
  the overlay's `root.zig` (which `pub const`-imports the module). Without
  `zig` the Zig function has the original name.
  `route.exportAll(..., ownership.routesOf(.<subsystem>), @This())` exports
  each function from its Zig function under the **original** name, so C
  reaches the Zig directly (`game/common/route.zig`). The build checks that
  each `zig` path is a `pub fn` whose doc comment has the matching `orig:`
  line (`ownership.orig_comment_problems`).
- **Globals** are reached through the views by a readable accessor when
  `battle/MEANINGS.tsv` gives one (its `zig_name` column):
  `v.g.nameWindowText()` for `vs_menu_sceneNotificationBuffer`. The accessor's doc comment is
  `/// orig: vs_menu_sceneNotificationBuffer`; the symbol it links to is the original. Without a
  `zig_name` the accessor has the original name. Add the name to MEANINGS.tsv
  when the port reveals what a global is, not in the Zig.
- **Fields** likewise: a `MEANINGS.tsv` row `Type.field` (`vs_battle_actor.unk3C`)
  with a `zig_name` renames that field in the view of `Type` (with its
  `/// orig:` comment); the offset asserts still pin it to DWARF. Bitfields
  are renamed in the view's `bitfields` table the same way. Rename a field
  only when its meaning is established (read from its users, not guessed).
- **Parameters and locals** get readable names (`enemy`, `actor`, `message`,
  `action`), not `arg0`/`temp_v0`, except where the C's own name is already
  the best one. Keep a C local's name when it is a decompiler artefact whose
  meaning is unknown, rather than invent one.
- **Files**: one Zig module per routing subsystem's topic in `game/<overlay>/`
  (`score.zig`, `actor_transform.zig`, `scene_message.zig`), named by meaning;
  each file's top comment names the units its functions come from. The
  per-unit `c`/`views` modules are `@import("c_146C")`/`@import("views_146C")`
  (§2).
- A name Zig cannot take (a keyword, a leading digit) uses `@"name"`.

Reviewers diff the Zig against the C side by side through the `orig:` lines
and the views' `orig:` comments: the readable names must not change what is
compared (one Zig function per C function, the C's statements in the C's
order).

## 17. Comments

- Each function: the `/// orig: <symbol> (<unit>)` line (§16), then one short
  `///` line with its meaning. Nothing else by default.
- Inline comments only where the Zig is not an obvious reading of the C:
  a kept original bug, a `ROOD_PC` guard and why it exists (one line,
  pointing at the C comment), an evaluation order taken from the object, an
  uninitialised value, a wrapping operation that matters.
- Never narrate the port ("ported from", "TODO: check"), never explain Zig.
  If a construct needs a paragraph, the construct is wrong (§18).

## 18. Never do this

- **Stubs.** No `F__owned` that calls the original, returns a constant,
  `@panic("TODO")`, or leaves a branch out "for later". A function is either
  ported entirely or not routed.
- **Silent behaviour changes.** No fixed original bugs, no reordered calls,
  no dropped or added guards, no "equivalent" library call for a register
  sequence, no reordered fields, no changed table, no float for fixed point.
  A deliberate change is separate work behind a setting whose original
  value reproduces the original behaviour.
- **A paragraph to justify a workaround.** If the code needs a long comment
  to argue it is still equivalent, rewrite it until it is plainly equivalent,
  or stop and ask.
- `@intCast` where C converts; plain comparisons of mixed signedness;
  arithmetic on unpromoted `u8`/`u16`.
- `extern var`, Zig `var` globals, Zig-allocated memory, addresses of Zig
  functions or constants stored in game memory.
- Anything that puts writable data in the object: a module-level constant
  holding a function's address (`const f: Fn = @extern(Fn, ...)`: a
  relocated slot in `.data` of the engine library, `build_boot.py
  --engine-library` rejects it; take the pointer where it is called, or
  call `c.f` through `@as(Fn, @ptrCast(&c.f))` locally), and a labelled
  `switch` with `continue :label` over many cases (its jump table lands in
  `.data` there too: write a loop over a plain `switch`, or the fallthrough
  as two tests).
- "Fixing" a prototype or a struct layout in one unit to match another.
- `orelse` defaults or `if (p) |q|` guards where the C dereferences
  unconditionally (they hide crashes the original had).
- Renames, reformatting into "idiomatic" Zig, helper abstractions across
  units in the same change as a port.

## 19. Reviewer checklist

For every ported function, against the `.i` and the object:

1. Same calls, same order, same arguments (including GTE macros, RNG draws,
   hook calls and their guards)?
2. Every narrow operand widened before arithmetic? Every implicit conversion
   a `psx.conv`? Every mixed-signedness comparison converted?
3. Every shift: left operand promoted, amount cast correctly, signed `/`
   not turned into `>>`?
4. Wrapping operators on every `+ - *` and unary `-` (§4.4), each plain one
   with its one-line reason? `~` and `-` on widened operands? Negative
   constants against unsigned operands written as C converts them?
5. Pointer fields through `psx.get`/`psx.put`; byte offsets through
   `psx.bitsAt` with `align(1)`; no new or missing null guard?
6. Globals through `v.g`/`psx.Global`; no statics; statics of the C still in
   C?
7. Bitfields through `getBits`/`setBits`, widths and signedness right?
8. `switch` fall-throughs, `break`s in prongs, `continue` in `do`/`while`, and
   `goto`s mapped without changing which code runs?
9. `ROOD_PC` blocks: the PC branch ported, feature hooks kept with their
   weak-symbol tests?
10. Readable names per §16, each function with its `/// orig:` line and its
    `zig` entry in `ownership.toml`; comments only where §17 allows?

## 20. The build, the development library and the PC-assembly ports

**What the build checks** (`pc/tools/build_boot.py`, `pc/tools/ownership.py`): every route's address and original
name against the reference ELFs, so an upstream rename fails the build; that each `zig` path is a `pub fn` whose doc
comment has the matching `/// orig:` line (`ownership.orig_comment_problems`); that an overlay's Zig object keeps no
mutable `.data`/`.bss` (§6.3, `check_zig_object`) and, on COFF, no `.refptr` stubs (reach globals with
`psx.Global(T, name).ptr()`); that every views entry names a global or static that exists (§6.5); and that every
offset and size in a view equals the DWARF.

**The development library.** `build_boot.py --engine-library` builds the game as a host plus a reloadable library
(`game/common/route.zig`: `reload_mode` 0 is the static build, 1 the development host, 2 the library; `psx.host`
and `psx.library` in `psx.zig`). In the library, globals are reached through the GOT, and the build rejects a
module-level constant holding a function's address and a labelled `switch` with `continue :label` over many cases
(each puts writable data in the object): take the pointer where it is called, or write a loop over a plain
`switch`. A route marked `resident` stays in the host (it sits at the vsync, where snapshots, rewind and the reload
cut the stack).

**The PC-assembly ports.** BATTLE's functions that were MIPS assembly on the PS1 were port-written C in `pc/src`
(`battle_movement.c`, `battle_helpers.c`, `battle_motion.c`, `battle_gte.c`, `actor_*.c`, `room_*.c`, ...) and are
Zig in `game/battle/pc/`, one file per function named by what it does (§16). `ownership.toml` has one `d2_<file
stem>` subsystem per `pc/src` file that held the C (its `functions` list may be empty), and the route's `zig` path is
`pc.<file>.<function>` (`"pc.tick_state_timers.tickStateTimers"`): `pc` is `game/battle/root.zig`'s `pub const pc =
@import("pc/root.zig")`. Rules that differ from a port of a decompiled function:

- The unit is the `pc/src` file: `/// orig: vs_battle_aiIsEngagementReady (pc/src/battle_helpers.c)`, and
  `c_<stem>`/`views_<stem>` are the modules to import (§2: that file's own declarations, not those of the battle
  unit that calls the function).
- Keep the original C's behaviour, including what it left unchecked (a null slot it dereferenced, an unbounded
  index) and the order of its stores. It addressed records by byte offset (`state[0x12a]`); the Zig does the
  same, with a comment saying what the field is when known. Do not introduce the callers' types: the views are the
  file's own.
- A `static` function in the file stays whole in the Zig as a private function with its own `/// orig:` line.
- `pc/src` files with file-scope `static` data (`room_render.c`, `room_geometry.c`, `map_view.c`: §6.5)
  are globalised whole by `battle_statics.globalise_unit` as `<unit>__<name>` (`room_render__clip_left`).
  Function-local statics (`name.N`), string literals and static functions are not touched.
- The `unit` of a subsystem must be a source the build compiles (`sources` in `build_boot.py`); `pc/src/boot_sdk.c`
  (`d2_boot_sdk`) is one. The subsystem is `overlay = "battle"` like the others, so the plain boot build, which has
  no BATTLE.PRG, ignores it.
