#!/usr/bin/env python3
"""Build Layer-1 incremental patch pack (`build_assets/patch/patch.pak`) & stage `WhiteEternity.hcb`.

Reads `build_assets/l10n_overrides/l10n_manifest.json` + localized PNGs, encodes each entry
as 100% lossless WebP with exact NVSG metadata & raw CP932 canonical keys matching `graph.bin`,
writes `build_assets/patch/patch.pak` (WEPK v1, domain=PATCH), copies `WhiteEternity.hcb`,
and runs full pixel-exact round-trip verification.
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import io
import json
import os
import shutil
import struct
import sys
import tempfile
from pathlib import Path
from PIL import Image

from pack_assets import EDITION_DEFAULTS
from wepk_format import (
    FLAG_HAS_ALPHA,
    FLAG_LOSSLESS,
    FRAME_SLICE_FMT,
    WepkBuildItem,
    WepkCodec,
    WepkDomain,
    WepkReader,
    cp932_canonical_key,
    load_native_lib,
    write_wepk,
)


def _encode_png_lossless_webp(lib: ctypes.CDLL, im: Image.Image, is_rgba: bool) -> bytes:
    if is_rgba:
        conv = im.convert("RGBA")
        raw = conv.tobytes("raw", "BGRA")
    else:
        conv = im.convert("RGB")
        raw = conv.tobytes("raw", "BGR")
    w, h = conv.size
    out_p = ctypes.c_void_p()
    out_l = ctypes.c_size_t()
    rc = lib.wepk_encode_webp_bgr(
        raw, w, h, 1 if is_rgba else 0, 1, 100.0, 6, 0, 100, ctypes.byref(out_p), ctypes.byref(out_l)
    )
    if rc != 0:
        raise RuntimeError(f"Lossless WebP encode failed (rc={rc})")
    data = ctypes.string_at(out_p.value, out_l.value)
    lib.wepk_free(out_p)
    return data


def build_patch(
    src_dir: Path, l10n_dir: Path, patch_out_dir: Path, graphics_ui_pak: Path | None, hcb_name: str = "WhiteEternity.hcb"
) -> dict:
    manifest_path = l10n_dir / "l10n_manifest.json"
    if not manifest_path.exists():
        raise FileNotFoundError(f"Missing l10n manifest: {manifest_path}")

    l10n_data = json.loads(manifest_path.read_text(encoding="utf-8"))
    entries = l10n_data["entries"]
    lib = load_native_lib()

    ui_reader = WepkReader(graphics_ui_pak) if graphics_ui_pak and graphics_ui_pak.exists() else None
    patch_out_dir.mkdir(parents=True, exist_ok=True)
    pak_path = patch_out_dir / "patch.pak"

    try:
        with tempfile.TemporaryDirectory(prefix="we_patch_") as td:
            td_path = Path(td)
            build_items: list[WepkBuildItem] = []

            for idx, ent in enumerate(entries):
                raw_cp932_name = ent["name"].encode("cp932")
                pak_key_str = ent.get("pak_key", f"graph/{ent['name']}")
                domain_prefix = pak_key_str.split("/", 1)[0]
                ckey = cp932_canonical_key(domain_prefix, raw_cp932_name)

                nvsg_type = int(ent["nvsg_type"])
                w = int(ent["width"])
                h = int(ent["height"])
                ox = int(ent["offset_x"])
                oy = int(ent["offset_y"])
                ec = int(ent.get("entry_count", 0))
                fc = max(1, ec) if nvsg_type == 2 else 1

                # Cross-check metadata parity against base graphics_ui.pak when present
                if ui_reader is not None:
                    base_e = ui_reader.lookup(ckey)
                    if base_e is None:
                        raise KeyError(f"Override key {ckey!r} ({ent['name']}) not found in {graphics_ui_pak}")
                    if (
                        base_e.nvsg_type != nvsg_type
                        or base_e.width != w
                        or base_e.height != h
                        or base_e.offset_x != ox
                        or base_e.offset_y != oy
                        or base_e.frame_count != fc
                    ):
                        raise ValueError(
                            f"Metadata mismatch for {ent['name']}: "
                            f"manifest={(nvsg_type, w, h, ox, oy, fc)} vs "
                            f"base={(base_e.nvsg_type, base_e.width, base_e.height, base_e.offset_x, base_e.offset_y, base_e.frame_count)}"
                        )

                png_path = l10n_dir / ent["file"]
                im = Image.open(png_path)
                im.load()

                if nvsg_type in (0, 1):
                    if im.size != (w, h):
                        raise ValueError(f"{ent['file']}: size {im.size} != {(w, h)}")
                    is_rgba = nvsg_type == 1
                    payload = _encode_png_lossless_webp(lib, im, is_rgba=is_rgba)
                    codec = WepkCodec.WEBP
                    flags = (FLAG_HAS_ALPHA if is_rgba else 0) | FLAG_LOSSLESS
                elif nvsg_type == 2:
                    if im.size != (w, h * fc):
                        raise ValueError(f"{ent['file']}: multi-frame size {im.size} != {(w, h * fc)}")
                    slices: list[bytes] = []
                    for fi in range(fc):
                        frame_im = im.crop((0, fi * h, w, (fi + 1) * h))
                        slices.append(_encode_png_lossless_webp(lib, frame_im, is_rgba=True))
                    rel_off = fc * 8
                    buf = bytearray()
                    for sb in slices:
                        buf.extend(struct.pack(FRAME_SLICE_FMT, rel_off, len(sb)))
                        rel_off += len(sb)
                    for sb in slices:
                        buf.extend(sb)
                    payload = bytes(buf)
                    codec = WepkCodec.WEBP_MULTIFRAME
                    flags = FLAG_HAS_ALPHA | FLAG_LOSSLESS
                else:
                    raise ValueError(f"Unsupported patch nvsg_type {nvsg_type} for {ent['name']}")

                tmp_blob = td_path / f"{idx:04d}.bin"
                tmp_blob.write_bytes(payload)
                build_items.append(
                    WepkBuildItem(
                        canonical_key=ckey,
                        codec=codec,
                        nvsg_type=nvsg_type,
                        width=w,
                        height=h,
                        offset_x=ox,
                        offset_y=oy,
                        frame_count=fc,
                        flags=flags,
                        payload_path=tmp_blob,
                        payload_offset=0,
                        payload_size=len(payload),
                    )
                )

            pak_info = write_wepk(pak_path, WepkDomain.PATCH, build_items)
    finally:
        if ui_reader is not None:
            ui_reader.close()

    # Copy .hcb atomically and verify SHA-256
    src_hcb = src_dir / hcb_name
    dst_hcb = patch_out_dir / hcb_name
    tmp_hcb = patch_out_dir / f"{hcb_name}.tmp"
    shutil.copyfile(src_hcb, tmp_hcb)
    os.replace(tmp_hcb, dst_hcb)

    src_sha = hashlib.sha256(src_hcb.read_bytes()).hexdigest()
    dst_sha = hashlib.sha256(dst_hcb.read_bytes()).hexdigest()
    assert src_sha == dst_sha, f"{hcb_name} copy SHA-256 mismatch!"

    # Full pixel-exact round-trip verification of ALL entries in patch.pak!
    with WepkReader(pak_path) as rdr:
        assert rdr.entry_count == len(entries), f"Count mismatch: {rdr.entry_count} != {len(entries)}"
        seen_hashes: set[int] = set()
        for ent in entries:
            ckey = cp932_canonical_key(ent.get("pak_key", f"graph/{ent['name']}").split("/", 1)[0], ent["name"].encode("cp932"))
            e = rdr.lookup(ckey)
            assert e is not None, f"Missing entry after write: {ckey!r}"
            assert e.name_hash64 not in seen_hashes, f"Hash collision in patch.pak: {ckey!r}"
            seen_hashes.add(e.name_hash64)
            payload = rdr.read_payload(e)
            src_im = Image.open(l10n_dir / ent["file"])
            mode = "RGBA" if e.nvsg_type in (1, 2) else "RGB"
            if e.codec == WepkCodec.WEBP:
                dec_im = Image.open(io.BytesIO(payload)).convert(mode)
                assert dec_im.size == (e.width, e.height)
                assert dec_im.tobytes() == src_im.convert(mode).tobytes(), f"Pixel mismatch on {ent['name']}!"
            elif e.codec == WepkCodec.WEBP_MULTIFRAME:
                src_rgba = src_im.convert("RGBA")
                for fi in range(e.frame_count):
                    rel_off, sz = struct.unpack_from(FRAME_SLICE_FMT, payload, fi * 8)
                    dec_im = Image.open(io.BytesIO(payload[rel_off : rel_off + sz])).convert("RGBA")
                    exp_im = src_rgba.crop((0, fi * e.height, e.width, (fi + 1) * e.height))
                    assert dec_im.tobytes() == exp_im.tobytes(), f"Pixel mismatch on {ent['name']} frame {fi}!"

    summary = {
        "patch_pak": pak_info,
        "hcb": {
            "file": dst_hcb.name,
            "bytes": dst_hcb.stat().st_size,
            "sha256": dst_sha,
        },
        "verified_pixel_exact_entries": len(entries),
    }
    print(f"=== PATCH PACK BUILT & VERIFIED ===")
    print(f"  patch.pak:       {pak_info['bytes']:,} B ({pak_info['mib']:.2f} MiB), {pak_info['entries']} entries, {pak_info['hash_collisions']} collisions")
    print(f"  {dst_hcb.name:16s} {dst_hcb.stat().st_size:,} B (SHA-256 {dst_sha[:16]}...)")
    print(f"  Pixel-exact verification: {len(entries)}/{len(entries)} PASSED")
    return summary


def main() -> int:
    ap = argparse.ArgumentParser(description="Build Layer-1 patch.pak + stage edition .hcb")
    ap.add_argument("--edition", choices=["base", "fd"], default="base")
    ap.add_argument("--src", "--source", dest="src", type=Path, default=None)
    ap.add_argument("--l10n", type=Path, default=None)
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--graphics-ui", type=Path, default=None)
    ap.add_argument("--hcb", type=str, default=None)
    args = ap.parse_args()

    defaults = EDITION_DEFAULTS[args.edition]
    src_dir = args.src if args.src is not None else Path(defaults["src"])
    base_out = Path(defaults["out"])
    l10n_dir = args.l10n if args.l10n is not None else base_out / "l10n_overrides"
    out_dir = args.out if args.out is not None else base_out / "patch"
    graphics_ui = args.graphics_ui if args.graphics_ui is not None else base_out / "graphics" / "graphics_ui.pak"
    hcb_name = args.hcb if args.hcb is not None else str(defaults["hcb"])

    build_patch(src_dir, l10n_dir, out_dir, graphics_ui, hcb_name=hcb_name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
