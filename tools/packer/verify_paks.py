#!/usr/bin/env python3
"""Independent structural & round-trip decoder verifier for built WEPK .pak and .mp4 assets."""

from __future__ import annotations

import argparse
import ctypes
import io
import json
import os
import random
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path
from PIL import Image

from pack_assets import EDITION_DEFAULTS, read_fvp_bin_index
from wepk_format import (
    FRAME_SLICE_FMT,
    WepkCodec,
    WepkReader,
    cp932_canonical_key,
    load_native_lib,
)

MAX_COMPANION_APK_BYTES = int(1.88 * 1024 * 1024 * 1024)
MAX_GRAND_TOTAL_BYTES = int(3.90 * 1024 * 1024 * 1024)

EXPECTED_EDITION_ENTRIES: dict[str, int] = {
    "base": 40168,
    "fd": 12274,
}


def verify_audio_blob(blob: bytes, expected_ch: int, label: str) -> float:
    with tempfile.NamedTemporaryFile(suffix=".opus", delete=False) as tf:
        tf.write(blob)
        tpath = tf.name
    try:
        out = subprocess.check_output(
            [
                "ffprobe",
                "-v",
                "error",
                "-show_entries",
                "format=duration:stream=codec_name,sample_rate,channels",
                "-of",
                "json",
                tpath,
            ]
        )
        info = json.loads(out)
        st = info["streams"][0]
        dur = float(info["format"]["duration"])
        assert st["codec_name"] == "opus", f"{label}: bad codec {st['codec_name']}"
        assert int(st["sample_rate"]) == 48000, f"{label}: bad rate {st['sample_rate']}"
        assert int(st["channels"]) == expected_ch, f"{label}: bad channels {st['channels']} != {expected_ch}"
        assert dur > 0.05, f"{label}: bad duration {dur}"
        return dur
    finally:
        os.unlink(tpath)


def verify_video(path: Path, expect_audio: bool) -> dict:
    assert path.exists(), f"Missing video: {path}"
    head = path.read_bytes()[: 2 * 1024 * 1024]
    moov_pos = head.find(b"moov")
    mdat_pos = head.find(b"mdat")
    assert moov_pos != -1 and (mdat_pos == -1 or moov_pos < mdat_pos), (
        f"{path.name}: missing faststart (moov={moov_pos}, mdat={mdat_pos})"
    )
    out = subprocess.check_output(
        [
            "ffprobe",
            "-v",
            "error",
            "-show_entries",
            "format=duration,size:stream=codec_type,codec_name,profile,width,height,pix_fmt,sample_rate,channels",
            "-of",
            "json",
            str(path),
        ]
    )
    info = json.loads(out)
    vstreams = [s for s in info["streams"] if s["codec_type"] == "video"]
    astreams = [s for s in info["streams"] if s["codec_type"] == "audio"]
    assert len(vstreams) == 1
    vs = vstreams[0]
    assert vs["codec_name"] == "h264"
    assert vs["width"] == 1920 and vs["height"] == 1080
    assert vs["pix_fmt"] == "yuv420p"
    if expect_audio:
        assert len(astreams) == 1 and astreams[0]["codec_name"] == "aac"
        assert int(astreams[0]["sample_rate"]) == 48000 and int(astreams[0]["channels"]) == 2
    else:
        assert len(astreams) == 0
    return {
        "file": path.name,
        "bytes": path.stat().st_size,
        "duration": round(float(info["format"]["duration"]), 2),
        "faststart": True,
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--edition", choices=["base", "fd"], default="base")
    ap.add_argument("--src", "--source", dest="src", type=Path, default=None)
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--seed", type=int, default=42)
    args = ap.parse_args()

    defaults = EDITION_DEFAULTS[args.edition]
    src_dir = args.src if args.src is not None else Path(defaults["src"])
    out_dir = args.out if args.out is not None else Path(defaults["out"])

    rng = random.Random(args.seed)
    lib = load_native_lib()

    pak_paths = [
        out_dir / "graphics" / "graphics_ui.pak",
        out_dir / "graphics" / "graphics_bg.pak",
        out_dir / "graphics" / "graphics_bs.pak",
        out_dir / "graphics" / "graphics_cg.pak",
        out_dir / "audio" / "audio_bgm.pak",
        out_dir / "audio" / "audio_voice.pak",
        out_dir / "audio" / "audio_se.pak",
    ]

    # Compute expected total entry count dynamically from source .bin archives + loose graph/
    expected_entries = 0
    graph_bin_keys: set[bytes] = set()
    for bp in sorted(src_dir.glob("*.bin")):
        idx = read_fvp_bin_index(bp)
        expected_entries += len(idx)
        if bp.name == "graph.bin":
            graph_bin_keys = {cp932_canonical_key("graph", raw_name) for raw_name, _, _ in idx}
    loose_dir = src_dir / "graph"
    loose_files = sorted(p for p in loose_dir.iterdir() if p.is_file()) if loose_dir.is_dir() else []
    for lp in loose_files:
        ckey = cp932_canonical_key("graph", os.fsencode(lp.name))
        if ckey not in graph_bin_keys:
            expected_entries += 1
    if args.src is None and args.edition in EXPECTED_EDITION_ENTRIES:
        assert expected_entries == EXPECTED_EDITION_ENTRIES[args.edition], (
            f"Source {src_dir} entry count {expected_entries} != expected {EXPECTED_EDITION_ENTRIES[args.edition]}"
        )

    global_hashes: dict[int, tuple[str, bytes]] = {}
    global_collisions = 0
    total_entries = 0

    for p in pak_paths:
        assert p.exists(), f"Missing pak: {p}"
        with WepkReader(p) as rdr:
            total_entries += rdr.entry_count
            for e in rdr.entries:
                if e.name_hash64 in global_hashes:
                    _prev_pak, prev_key = global_hashes[e.name_hash64]
                    if prev_key != e.canonical_key:
                        global_collisions += 1
                else:
                    global_hashes[e.name_hash64] = (p.name, e.canonical_key)

            for e in rng.sample(rdr.entries, min(5, rdr.entry_count)):
                found = rdr.lookup(e.canonical_key)
                assert found is not None and found.data_offset == e.data_offset

            if p.name.startswith("graphics_"):
                by_type: dict[int, list] = {}
                for e in rdr.entries:
                    by_type.setdefault(e.nvsg_type, []).append(e)
                for nt, elist in sorted(by_type.items()):
                    for e in rng.sample(elist, min(3, len(elist))):
                        payload = rdr.read_payload(e)
                        if e.codec == WepkCodec.WEBP:
                            im = Image.open(io.BytesIO(payload))
                            im.load()
                            assert im.size == (e.width, e.height), f"{e.canonical_key!r}: {im.size} != {(e.width, e.height)}"
                            if nt == 0:
                                assert im.mode == "RGB", f"{e.canonical_key!r}: expected RGB, got {im.mode}"
                            elif nt == 1:
                                assert im.mode in ("RGB", "RGBA"), f"{e.canonical_key!r}: bad mode {im.mode}"
                        elif e.codec == WepkCodec.WEBP_MULTIFRAME:
                            assert e.frame_count >= 2
                            for fi in (0, e.frame_count - 1):
                                rel_off, sz = struct.unpack_from(FRAME_SLICE_FMT, payload, fi * 8)
                                im = Image.open(io.BytesIO(payload[rel_off : rel_off + sz]))
                                im.load()
                                assert im.size == (e.width, e.height)
                                assert im.mode in ("RGB", "RGBA")
                        elif e.codec == WepkCodec.ZSTD_R8:
                            raw_len = e.width * e.height
                            buf = ctypes.create_string_buffer(raw_len)
                            dec_n = lib.wepk_decompress_zstd(payload, len(payload), buf, raw_len)
                            assert dec_n == raw_len, f"{e.canonical_key!r}: zstd len {dec_n} != {raw_len}"
                            if nt == 4:
                                vals = set(buf.raw)
                                assert vals.issubset({0, 1}), f"{e.canonical_key!r}: type=4 non-binary {vals}"
                        else:
                            raise AssertionError(f"Unexpected graphic codec {e.codec}")

                if p.name == "graphics_ui.pak" and loose_files:
                    for lp in loose_files:
                        raw_name = os.fsencode(lp.name)
                        ckey = cp932_canonical_key("graph", raw_name)
                        e = rdr.lookup(ckey)
                        assert e is not None, f"Missing loose override {ckey!r}"
                        im = Image.open(io.BytesIO(rdr.read_payload(e))).convert("RGBA")
                        src_blob = lp.read_bytes()
                        raw_bgra = zlib.decompress(src_blob[44:])
                        expected_im = Image.frombytes("RGBA", (e.width, e.height), raw_bgra, "raw", "BGRA")
                        assert im.tobytes() == expected_im.tobytes(), f"{lp.name} NOT bit-exact!"
                    print(f"  [verify] graph/* ({len(loose_files)} loose overrides) verified 100% pixel-exact!", flush=True)

            elif p.name == "audio_bgm.pak":
                for pfx_str in ("bgm", "bgm2"):
                    if not (src_dir / f"{pfx_str}.bin").exists():
                        continue
                    prefix = f"{pfx_str}/".encode("ascii")
                    sub = [e for e in rdr.entries if e.canonical_key.startswith(prefix)]
                    assert len(sub) > 0
                    for e in rng.sample(sub, min(3, len(sub))):
                        verify_audio_blob(rdr.read_payload(e), 2, f"{p.name}:{e.canonical_key!r}")
            elif p.name == "audio_voice.pak":
                for pfx_str in ("voice", "voice_sv"):
                    if not (src_dir / f"{pfx_str}.bin").exists():
                        continue
                    prefix = f"{pfx_str}/".encode("ascii")
                    sub = [e for e in rdr.entries if e.canonical_key.startswith(prefix)]
                    assert len(sub) > 0
                    for e in rng.sample(sub, min(5, len(sub))):
                        verify_audio_blob(rdr.read_payload(e), 1, f"{p.name}:{e.canonical_key!r}")
            elif p.name == "audio_se.pak":
                for pfx_str in ("se", "se_env", "se_sys"):
                    if not (src_dir / f"{pfx_str}.bin").exists():
                        continue
                    prefix = f"{pfx_str}/".encode("ascii")
                    sub = [e for e in rdr.entries if e.canonical_key.startswith(prefix)]
                    assert len(sub) > 0
                    for e in rng.sample(sub, min(3, len(sub))):
                        verify_audio_blob(rdr.read_payload(e), 2, f"{p.name}:{e.canonical_key!r}")

            print(f"  [verify] {p.name:20s}: {rdr.entry_count:6d} entries, {rdr.file_size/1048576:7.2f} MiB OK", flush=True)

    assert total_entries == expected_entries, f"Expected {expected_entries:,} total entries, got {total_entries:,}"
    assert global_collisions == 0, f"Found {global_collisions} XXH3_64bits collisions!"

    v_res = []
    for sub, expect_audio in (("movie", True), ("meffect", False)):
        sub_dir = src_dir / sub
        if not sub_dir.is_dir():
            continue
        for wmv in sorted(sub_dir.glob("*.wmv")):
            v_res.append(verify_video(out_dir / "graphics" / f"{sub}_{wmv.stem}.mp4", expect_audio))
    for vr in v_res:
        print(f"  [verify] {vr['file']:20s}: {vr['bytes']/1048576:7.2f} MiB, dur={vr['duration']}s, faststart=OK", flush=True)

    patch_pak = out_dir / "patch" / "patch.pak"
    if patch_pak.exists():
        with WepkReader(patch_pak) as prdr:
            print(f"  [verify] {'patch.pak':20s}: {prdr.entry_count:6d} entries, {prdr.file_size/1048576:7.2f} MiB OK", flush=True)

    g_bytes = sum(p.stat().st_size for p in (out_dir / "graphics").iterdir() if p.is_file())
    a_bytes = sum(p.stat().st_size for p in (out_dir / "audio").iterdir() if p.is_file())
    tot = g_bytes + a_bytes
    print(f"\n=== VERIFICATION PASSED ({args.edition.upper()}) ===")
    print(f"  Total entries verified: {total_entries:,} (0 hash collisions)")
    print(f"  Graphics pack dir:      {g_bytes:,} B ({g_bytes / 1024**3:.3f} GiB <= 1.88 GiB)")
    print(f"  Audio pack dir:         {a_bytes:,} B ({a_bytes / 1024**3:.3f} GiB <= 1.88 GiB)")
    print(f"  Combined media total:   {tot:,} B ({tot / 1024**3:.3f} GiB <= 3.90 GiB)")
    assert g_bytes <= MAX_COMPANION_APK_BYTES
    assert a_bytes <= MAX_COMPANION_APK_BYTES
    assert tot <= MAX_GRAND_TOTAL_BYTES
    return 0


if __name__ == "__main__":
    sys.exit(main())
