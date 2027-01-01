---
name: fvp-engine
description: Byte-verified FVP engine internals for White Eternity FHD (HCB bytecode, syscalls, CP932/snow remap, NVSG types, audio toggles, save.bin).
---

# FVP Engine Reference (White Eternity FHD)

## 1. `WhiteEternity.hcb` Layout & VM Rules
- `u32 sys_off = 0x4fd1b1`; trailer: `entry_point (0x0403c5)`, `volatile_globals = 1867` (`G[0..1866]`), `nv_globals = 2060` (`G[1867..3926]`), `game_mode = 14` (`1920×1080`), CP932 title, `148` syscalls (`131` used).
- **32 cooperative threads** (`0..31`), ticked each frame until yield (`ThreadNext`, `ThreadWait`, `DissolveWait`).
- **8-byte tagged values:** `0=Null` (`push0` acts as false/default), `1=True` (`push1`), `2=Int32`, `3=Float32`, `4=ConstString` (HCB byte offset), `5=DynString`, `6=Array` (`GA[]`/`LA[]`).
- **Frame indexing:** arguments at negative indices (`L[-2]` = last arg, `L[-(argc+1)]` = first arg); locals at `L[0..locals-1]`. Syscalls & `retv` write to thread `temp` register (`0x14 pushtemp`).
- **Critical opcode trap:** `0x1f` is **`BITTEST(val, bit_idx)`** → `((val >> bit_idx) & 1) != 0`, **NOT** bitwise AND! Used everywhere with `InputGetDown/Up/State/Repeat` bitmasks (`bit 1`=Ctrl skip, `bit 4`=LMB tap, `bit 5`=RMB/menu, `bit 6`=Esc, `bit 8`=Space hide, `bit 9/10`=Up/Down, `bit 13..24`=F1..F12).
- HCB helper wrappers already scale SD coordinates to **native `1920×1080`** before calling engine syscalls.

## 2. Dual-Path CP932 Encoding & `snow_sjis_to_chs.json`
- 100% of HCB strings are CP932 Shift-JIS with 1,136 Simplified Chinese chars substituted via rare Shift-JIS carrier kanji in `snow.ttf`.
- **Asset paths (`GraphLoad`, `PartsLoad`, `AudioLoad`, `SoundLoad`, `Movie`, `GaijiLoad`):** NEVER remap via `snow_sjis_to_chs.json`. Always fold ASCII only via `Cp932CaseFold` (skipping CP932 trail bytes `0x40..0xFC` after lead bytes `0x81..0x9F`, `0xE0..0xFC`).
- **Display text (`TextPrint`, save captions):**
  1. Check runtime override table (`ui_strings_zh.json` — translates 47 JP location strings & 5 chapter labels, avoiding `駅→你` carrier collision).
  2. Decode CP932 → Unicode → apply `app/src/main/assets/tables/snow_sjis_to_chs.json` → UTF-32 for LXGW WenKai.
- Text markup: `'~'` = newline, `[ruby|base]` = centered furigana, `TextSuspendChr` = kinsoku, `GaijiLoad` (`type=4` 1-bit masks: `102×102` / `156×156` / `234×234`) substitutes `怒/汗/汁/ハ`.
- `TextPrint` on a `ConstString` (`tag=4`) tests/sets bit `hcb_offset` in the 1 MiB read-text bitset and returns `1` if unread, `0` if already read.

## 3. Graphics, Video & Audio Runtime Semantics
- **NVSG types:** `0`=BGR24 opaque (4K CGs `3840×2160`, BGs `2400×1350..3394`), `1`=BGRA32, `2`=BGRA32 multi-frame (`2..50` frames, stored as per-frame WebP sub-chunks in WEPK), `3`=8-bit grayscale dissolve mask (`1920×1080`), `4`=8-bit `0/1` gaiji mask. Always honor unsigned `(offset_x, offset_y)`.
- **Blend modes:** `PrimSetBlend` uses only `0` (normal alpha) and `1` (additive).
- **Video (`movie/01`, `02`, `meffect/001`):** `Movie(path, 0)` binds to reserved sprite slot `-2` (`prim #292`, `1920×1080`, **opaque `blend=0`**).
- **Runtime-switchable audio:**
  - `bgm` vs `bgm2`: `G[3919] == 1` uses `BGM2/<id>` (except `001, 059..063, 070` fallback to `BGM/<id>`). Zero `LOOPSTART` tags — loop EOF → sample 0.
  - `voice` vs `voice_sv`: `G[3539 + char_id*6]` (`0`=Off, `1`=`voice/`, `2`=`voice_sv/`; when `char_id==1` is `2`, BGM `060` swaps to `070`).

## 4. Byte-Exact `save.bin` (`1,065,347` Bytes)
- `0x000000` (`16,480 B`): `G[1867..3926]` (`2060 × 8B` `FvpVal`)
- `0x004060` (`20 B`): window flags/pos + `save_thumb_width=160` (`0x406c`), `save_thumb_height=90` (`0x4070`)
- `0x004074` (`1,048,576 B`): 1 MiB read-text bitset
- `0x104074` (`256 B`): `uint32[64]` system slots; `0x104174` (`4 B`): `40`; `0x104178` (`u16 len` + CP932 font name)
- Always save via write `.tmp` → `fsync()` → atomic `rename()`.
