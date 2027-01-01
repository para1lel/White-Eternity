#!/usr/bin/env python3
"""Resumable parallel asset transcoder & WEPK v1 packer for White Eternity FHD Android port.

Source (READ-ONLY): /home/dwchen/下载/White-Eternity/本体
Output & cache:     /home/dwchen/文档/White-Eternity/build_assets/
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import struct
import subprocess
import sys
import time
import zlib
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

from wepk_format import (
    FLAG_HAS_ALPHA,
    FLAG_LOOP_DEFAULT,
    FLAG_LOSSLESS,
    FRAME_SLICE_FMT,
    WepkBuildItem,
    WepkCodec,
    WepkDomain,
    cp932_canonical_key,
    load_native_lib,
    write_wepk,
)

# Edition defaults (Base remains default for 100% backward compatibility)
EDITION_DEFAULTS: dict[str, dict[str, Path | str]] = {
    "base": {
        "src": Path("/home/dwchen/下载/White-Eternity/本体"),
        "out": Path("/home/dwchen/文档/White-Eternity/build_assets"),
        "hcb": "WhiteEternity.hcb",
    },
    "fd": {
        "src": Path("/home/dwchen/下载/White-Eternity/FD"),
        "out": Path("/home/dwchen/文档/White-Eternity/build_assets_fd"),
        "hcb": "AstralAirFinale.hcb",
    },
}

# Hard budget ceilings (strictly below BOTH 2.00 GB decimal AND 2.00 GiB binary)
MAX_COMPANION_APK_BYTES = int(1.88 * 1024 * 1024 * 1024)  # 2,018,634,629 B
AUDIO_FALLBACK_TRIGGER_BYTES = int(1.85 * 1024 * 1024 * 1024)  # 1,986,422,374 B
MAX_GRAND_TOTAL_BYTES = int(3.90 * 1024 * 1024 * 1024)  # Leaves room for ~30 MiB :app APK < 4.0 GiB

# Cache file header: magic(4) + codec(1) + nvsg_type(1) + w(2) + h(2) + ox(2) + oy(2) + fc(2) + flags(2) + payload_len(4) = 22 B
CACHE_MAGIC = b"WEC1"
CACHE_HDR_FMT = "<4sBBHHHHHHI"
CACHE_HDR_SIZE = struct.calcsize(CACHE_HDR_FMT)


def read_fvp_bin_index(bin_path: Path) -> list[tuple[bytes, int, int]]:
    """Return list of (raw_cp932_name, data_offset, data_size) from an FVP .bin archive."""
    with open(bin_path, "rb") as f:
        entry_count, name_table_size = struct.unpack("<II", f.read(8))
        raw_entries = f.read(entry_count * 12)
        names_blob = f.read(name_table_size)
    res: list[tuple[bytes, int, int]] = []
    for i in range(entry_count):
        noff, doff, dsz = struct.unpack_from("<III", raw_entries, i * 12)
        end = names_blob.find(b"\x00", noff)
        if end < 0:
            end = len(names_blob)
        res.append((names_blob[noff:end], doff, dsz))
    return res


def cache_path_for(cache_dir: Path, profile_tag: str, canonical_key: bytes) -> Path:
    digest = hashlib.blake2b(profile_tag.encode("ascii") + b"|" + canonical_key, digest_size=12).hexdigest()
    return cache_dir / digest[:2] / f"{digest}.wec"


def try_read_cache(cpath: Path) -> tuple[WepkCodec, int, int, int, int, int, int, int, int] | None:
    if not cpath.exists():
        return None
    try:
        st = cpath.stat()
        if st.st_size < CACHE_HDR_SIZE:
            return None
        with open(cpath, "rb") as f:
            hdr = f.read(CACHE_HDR_SIZE)
        magic, codec, nt, w, h, ox, oy, fc, flags, plen = struct.unpack(CACHE_HDR_FMT, hdr)
        if magic != CACHE_MAGIC or st.st_size != CACHE_HDR_SIZE + plen:
            return None
        return WepkCodec(codec), nt, w, h, ox, oy, fc, flags, plen
    except OSError:
        return None


def write_cache_atomic(
    cpath: Path,
    codec: WepkCodec,
    nvsg_type: int,
    w: int,
    h: int,
    ox: int,
    oy: int,
    fc: int,
    flags: int,
    payload: bytes,
) -> None:
    cpath.parent.mkdir(parents=True, exist_ok=True)
    tmp = cpath.with_suffix(f".tmp.{os.getpid()}")
    hdr = struct.pack(
        CACHE_HDR_FMT,
        CACHE_MAGIC,
        int(codec),
        nvsg_type,
        w,
        h,
        ox,
        oy,
        fc,
        flags,
        len(payload),
    )
    with open(tmp, "wb") as f:
        f.write(hdr)
        f.write(payload)
    os.replace(tmp, cpath)


def _encode_image_worker(task: tuple) -> tuple[bytes, str, int, int, int, int, int, int, int, int, int, bool]:
    (
        canonical_key,
        src_path_str,
        data_offset,
        data_size,
        cpath_str,
        lossless_mode,
        quality,
        method,
        sharp_yuv,
        alpha_q,
    ) = task
    cpath = Path(cpath_str)
    cached = try_read_cache(cpath)
    if cached is not None:
        codec, nt, w, h, ox, oy, fc, flags, plen = cached
        return canonical_key, cpath_str, int(codec), nt, w, h, ox, oy, fc, flags, plen, True

    with open(src_path_str, "rb") as f:
        if data_offset:
            f.seek(data_offset)
        blob = f.read(data_size)

    if blob[:4] != b"hzc1":
        raise ValueError(f"Expected hzc1 magic for {canonical_key!r}, got {blob[:4]!r}")
    orig_sz, hdr_len = struct.unpack_from("<II", blob, 4)
    nvsg = blob[12 : 12 + hdr_len]
    if nvsg[:4] != b"NVSG":
        raise ValueError(f"Expected NVSG magic for {canonical_key!r}")
    _, _ver, nvsg_type, w, h, ox, oy, _u1, _u2, entry_count, _u3, _u4 = struct.unpack_from(
        "<4sHHHHHHHHIII", nvsg, 0
    )
    raw = zlib.decompress(blob[12 + hdr_len :])
    if len(raw) != orig_sz:
        raise ValueError(f"Decompressed size mismatch for {canonical_key!r}: {len(raw)} != {orig_sz}")

    lib = load_native_lib()
    out_p = ctypes.c_void_p()
    out_l = ctypes.c_size_t()

    if nvsg_type in (3, 4):
        rc = lib.wepk_compress_zstd(raw, len(raw), 19, ctypes.byref(out_p), ctypes.byref(out_l))
        if rc != 0:
            raise RuntimeError(f"Zstd compress failed ({rc}) for {canonical_key!r}")
        payload = ctypes.string_at(out_p.value, out_l.value)
        lib.wepk_free(out_p)
        codec = WepkCodec.ZSTD_R8
        fc = 1
        flags = FLAG_LOSSLESS
    elif nvsg_type in (0, 1):
        is_rgba = 1 if nvsg_type == 1 else 0
        rc = lib.wepk_encode_webp_bgr(
            raw,
            w,
            h,
            is_rgba,
            1 if lossless_mode else 0,
            float(quality),
            int(method),
            1 if sharp_yuv else 0,
            int(alpha_q),
            ctypes.byref(out_p),
            ctypes.byref(out_l),
        )
        if rc != 0:
            raise RuntimeError(f"WebP encode failed ({rc}) for {canonical_key!r}")
        payload = ctypes.string_at(out_p.value, out_l.value)
        lib.wepk_free(out_p)
        codec = WepkCodec.WEBP
        fc = 1
        flags = (FLAG_HAS_ALPHA if is_rgba else 0) | (FLAG_LOSSLESS if lossless_mode else 0)
    elif nvsg_type == 2:
        fc = max(1, entry_count)
        frame_bytes = w * h * 4
        if len(raw) < frame_bytes * fc:
            raise ValueError(f"Short type=2 frame data for {canonical_key!r}")
        slices: list[bytes] = []
        for fi in range(fc):
            frame_raw = raw[fi * frame_bytes : (fi + 1) * frame_bytes]
            rc = lib.wepk_encode_webp_bgr(
                frame_raw,
                w,
                h,
                1,
                1 if lossless_mode else 0,
                float(quality),
                int(method),
                1 if sharp_yuv else 0,
                int(alpha_q),
                ctypes.byref(out_p),
                ctypes.byref(out_l),
            )
            if rc != 0:
                raise RuntimeError(f"WebP multi-frame encode failed ({rc}) frame {fi} for {canonical_key!r}")
            slices.append(ctypes.string_at(out_p.value, out_l.value))
            lib.wepk_free(out_p)
        table_size = fc * 8
        rel_off = table_size
        buf = bytearray()
        for sb in slices:
            buf.extend(struct.pack(FRAME_SLICE_FMT, rel_off, len(sb)))
            rel_off += len(sb)
        for sb in slices:
            buf.extend(sb)
        payload = bytes(buf)
        codec = WepkCodec.WEBP_MULTIFRAME
        flags = FLAG_HAS_ALPHA | (FLAG_LOSSLESS if lossless_mode else 0)
    else:
        raise ValueError(f"Unsupported NVSG type {nvsg_type} for {canonical_key!r}")

    write_cache_atomic(cpath, codec, nvsg_type, w, h, ox, oy, fc, flags, payload)
    return canonical_key, cpath_str, int(codec), nvsg_type, w, h, ox, oy, fc, flags, len(payload), False


def _encode_audio_worker(task: tuple) -> tuple[bytes, str, int, int, int, int, int, int, int, int, int, bool]:
    canonical_key, src_path_str, data_offset, data_size, cpath_str, kind, bitrate, loop_default = task
    cpath = Path(cpath_str)
    cached = try_read_cache(cpath)
    if cached is not None:
        codec, nt, w, h, ox, oy, fc, flags, plen = cached
        return canonical_key, cpath_str, int(codec), nt, w, h, ox, oy, fc, flags, plen, True

    with open(src_path_str, "rb") as f:
        f.seek(data_offset)
        blob = f.read(data_size)

    lib = load_native_lib()
    out_p = ctypes.c_void_p()
    out_l = ctypes.c_size_t()

    if kind == "ogg":
        rc = lib.wepk_transcode_ogg_vorbis_to_opus(
            blob, len(blob), int(bitrate), 10, ctypes.byref(out_p), ctypes.byref(out_l)
        )
        if rc != 0:
            raise RuntimeError(f"Vorbis->Opus failed ({rc}) for {canonical_key!r}")
    elif kind == "wav":
        if blob[:4] != b"RIFF" or blob[8:12] != b"WAVE":
            raise ValueError(f"Invalid WAV header for {canonical_key!r}")
        pos = 12
        sr = ch = bps = 0
        pcm = b""
        while pos + 8 <= len(blob):
            cid = blob[pos : pos + 4]
            csz = struct.unpack_from("<I", blob, pos + 4)[0]
            if cid == b"fmt ":
                fmt_tag, ch, sr, _br, _ba, bps = struct.unpack_from("<HHIIHH", blob, pos + 8)
                if fmt_tag != 1 or bps != 16:
                    raise ValueError(f"Unsupported WAV format {fmt_tag}/{bps} for {canonical_key!r}")
            elif cid == b"data":
                pcm = blob[pos + 8 : pos + 8 + csz]
                break
            pos += 8 + csz + (csz & 1)
        if not pcm or sr == 0 or ch == 0:
            raise ValueError(f"Missing WAV fmt/data chunk for {canonical_key!r}")
        nsamples = len(pcm) // (2 * ch)
        rc = lib.wepk_transcode_pcm16_to_opus(
            pcm, nsamples, sr, ch, int(bitrate), 10, ctypes.byref(out_p), ctypes.byref(out_l)
        )
        if rc != 0:
            raise RuntimeError(f"WAV->Opus failed ({rc}) for {canonical_key!r}")
    else:
        raise ValueError(f"Unknown audio kind: {kind}")

    payload = ctypes.string_at(out_p.value, out_l.value)
    lib.wepk_free(out_p)
    flags = FLAG_LOOP_DEFAULT if loop_default else 0
    write_cache_atomic(cpath, WepkCodec.OGG_OPUS, 0, 0, 0, 0, 0, 0, flags, payload)
    return canonical_key, cpath_str, int(WepkCodec.OGG_OPUS), 0, 0, 0, 0, 0, 0, flags, len(payload), False


def run_pool(label: str, worker_fn, tasks: list[tuple], workers: int) -> list[WepkBuildItem]:
    t0 = time.monotonic()
    total = len(tasks)
    items: list[WepkBuildItem] = []
    hits = 0
    done = 0

    with ProcessPoolExecutor(max_workers=workers) as ex:
        futs = [ex.submit(worker_fn, t) for t in tasks]
        for fut in as_completed(futs):
            (
                ckey,
                cpath_str,
                codec,
                nt,
                w,
                h,
                ox,
                oy,
                fc,
                flags,
                plen,
                was_cached,
            ) = fut.result()
            if was_cached:
                hits += 1
            items.append(
                WepkBuildItem(
                    canonical_key=ckey,
                    codec=WepkCodec(codec),
                    nvsg_type=nt,
                    width=w,
                    height=h,
                    offset_x=ox,
                    offset_y=oy,
                    frame_count=fc,
                    flags=flags,
                    payload_path=Path(cpath_str),
                    payload_offset=CACHE_HDR_SIZE,
                    payload_size=plen,
                )
            )
            done += 1
            if done == total or (total >= 200 and done % max(1, total // 10) == 0):
                dt = time.monotonic() - t0
                print(f"  [{label}] {done}/{total} ({hits} cached) in {dt:.1f}s", flush=True)

    return items


def build_graphics_packs(src_dir: Path, out_dir: Path, cache_root: Path, workers: int) -> list[dict]:
    g_out = out_dir / "graphics"
    g_out.mkdir(parents=True, exist_ok=True)
    results: list[dict] = []

    print("=== Building graphics_ui.pak (100% lossless UI + Zstd-19 masks) ===", flush=True)
    ui_tasks: list[tuple] = []
    loose_dir = src_dir / "graph"
    loose_overrides: dict[bytes, Path] = {}
    if loose_dir.is_dir():
        for p in sorted(loose_dir.iterdir()):
            if p.is_file():
                raw_name = os.fsencode(p.name)
                ckey = cp932_canonical_key("graph", raw_name)
                loose_overrides[ckey] = p

    graph_bin = src_dir / "graph.bin"
    ui_cache = cache_root / "graphics_ui"
    seen_ui: set[bytes] = set()
    for raw_name, doff, dsz in read_fvp_bin_index(graph_bin):
        ckey = cp932_canonical_key("graph", raw_name)
        seen_ui.add(ckey)
        if ckey in loose_overrides:
            lp = loose_overrides[ckey]
            cpath = cache_path_for(ui_cache, "ui_ll_loose_v1", ckey)
            ui_tasks.append((ckey, str(lp), 0, lp.stat().st_size, str(cpath), True, 100.0, 6, False, 100))
        else:
            cpath = cache_path_for(ui_cache, "ui_ll_v1", ckey)
            ui_tasks.append((ckey, str(graph_bin), doff, dsz, str(cpath), True, 100.0, 6, False, 100))
    for ckey, lp in loose_overrides.items():
        if ckey not in seen_ui:
            cpath = cache_path_for(ui_cache, "ui_ll_loose_v1", ckey)
            ui_tasks.append((ckey, str(lp), 0, lp.stat().st_size, str(cpath), True, 100.0, 6, False, 100))

    ui_items = run_pool("graphics_ui", _encode_image_worker, ui_tasks, workers)
    results.append(write_wepk(g_out / "graphics_ui.pak", WepkDomain.GRAPH, ui_items))

    print("=== Building graphics_bg.pak (full 2400x1350..3394 WebP q92 sharp_yuv) ===", flush=True)
    bg_bin = src_dir / "graph_bg.bin"
    bg_cache = cache_root / "graphics_bg"
    bg_tasks = [
        (
            cp932_canonical_key("graph_bg", raw_name),
            str(bg_bin),
            doff,
            dsz,
            str(cache_path_for(bg_cache, "bg_q92_v1", cp932_canonical_key("graph_bg", raw_name))),
            False,
            92.0,
            4,
            True,
            100,
        )
        for raw_name, doff, dsz in read_fvp_bin_index(bg_bin)
    ]
    bg_items = run_pool("graphics_bg", _encode_image_worker, bg_tasks, workers)
    results.append(write_wepk(g_out / "graphics_bg.pak", WepkDomain.GRAPH, bg_items))

    print("=== Building graphics_bs.pak (sprites WebP q92 sharp_yuv alpha_q=100) ===", flush=True)
    bs_bin = src_dir / "graph_bs.bin"
    bs_cache = cache_root / "graphics_bs"
    bs_tasks = [
        (
            cp932_canonical_key("graph_bs", raw_name),
            str(bs_bin),
            doff,
            dsz,
            str(cache_path_for(bs_cache, "bs_q92_aq100_v1", cp932_canonical_key("graph_bs", raw_name))),
            False,
            92.0,
            4,
            True,
            100,
        )
        for raw_name, doff, dsz in read_fvp_bin_index(bs_bin)
    ]
    bs_items = run_pool("graphics_bs", _encode_image_worker, bs_tasks, workers)
    results.append(write_wepk(g_out / "graphics_bs.pak", WepkDomain.GRAPH, bs_items))

    print("=== Building graphics_cg.pak (full 4K 3840x2160 CGs WebP q92 sharp_yuv) ===", flush=True)
    cg_cache = cache_root / "graphics_cg"
    cg_tasks: list[tuple] = []
    for prefix in ["graph_sd", "graph_vis", "graph_vis2", "graph_vis3", "graph_vis4"]:
        bpath = src_dir / f"{prefix}.bin"
        if not bpath.exists():
            continue
        for raw_name, doff, dsz in read_fvp_bin_index(bpath):
            ckey = cp932_canonical_key(prefix, raw_name)
            cpath = cache_path_for(cg_cache, "cg_q92_v1", ckey)
            cg_tasks.append((ckey, str(bpath), doff, dsz, str(cpath), False, 92.0, 4, True, 100))
    cg_items = run_pool("graphics_cg", _encode_image_worker, cg_tasks, workers)
    results.append(write_wepk(g_out / "graphics_cg.pak", WepkDomain.GRAPH, cg_items))

    return results


def _transcode_video_one(src: Path, dst: Path, has_audio: bool) -> dict:
    if dst.exists() and dst.stat().st_size > 1024 * 1024:
        rc = subprocess.run(
            ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=codec_name", "-of", "csv=p=0", str(dst)],
            capture_output=True,
            text=True,
        )
        if rc.returncode == 0 and rc.stdout.strip() == "h264":
            print(f"  [video] {dst.name} already valid ({dst.stat().st_size / 1048576:.1f} MiB, cached)", flush=True)
            return {"file": dst.name, "bytes": dst.stat().st_size, "mib": round(dst.stat().st_size / 1048576, 2)}

    tmp = dst.with_suffix(".tmp.mp4")
    cmd = [
        "ffmpeg",
        "-y",
        "-v",
        "error",
        "-i",
        str(src),
        "-c:v",
        "libx264",
        "-profile:v",
        "high",
        "-level:v",
        "4.1",
        "-preset",
        "slow",
        "-crf",
        "20",
        "-pix_fmt",
        "yuv420p",
    ]
    if has_audio:
        cmd += ["-c:a", "aac", "-b:a", "192k", "-ar", "48000", "-ac", "2"]
    else:
        cmd += ["-an"]
    cmd += ["-movflags", "+faststart", str(tmp)]
    t0 = time.monotonic()
    subprocess.run(cmd, check=True)
    os.replace(tmp, dst)
    sz = dst.stat().st_size
    print(f"  [video] {dst.name} done ({sz / 1048576:.1f} MiB) in {time.monotonic() - t0:.1f}s", flush=True)
    return {"file": dst.name, "bytes": sz, "mib": round(sz / 1048576, 2)}


def build_videos(src_dir: Path, out_dir: Path) -> list[dict]:
    print("=== Transcoding videos (H.264 High@L4.1 1080p MP4 +faststart) ===", flush=True)
    g_out = out_dir / "graphics"
    g_out.mkdir(parents=True, exist_ok=True)
    jobs: list[tuple[Path, Path, bool]] = []
    for sub, has_audio in (("movie", True), ("meffect", False)):
        sub_dir = src_dir / sub
        if not sub_dir.is_dir():
            continue
        for wmv in sorted(sub_dir.glob("*.wmv")):
            jobs.append((wmv, g_out / f"{sub}_{wmv.stem}.mp4", has_audio))
    return [_transcode_video_one(src, dst, has_audio) for src, dst, has_audio in jobs]


def build_audio_packs(src_dir: Path, out_dir: Path, cache_root: Path, workers: int) -> list[dict]:
    a_out = out_dir / "audio"
    a_out.mkdir(parents=True, exist_ok=True)

    voice_cache = cache_root / "audio_voice"
    voice_tasks: list[tuple] = []
    for prefix in ["voice", "voice_sv"]:
        bpath = src_dir / f"{prefix}.bin"
        if not bpath.exists():
            continue
        for raw_name, doff, dsz in read_fvp_bin_index(bpath):
            ckey = cp932_canonical_key(prefix, raw_name)
            cpath = cache_path_for(voice_cache, "voice_opus40k_v1", ckey)
            voice_tasks.append((ckey, str(bpath), doff, dsz, str(cpath), "ogg", 40000, False))
    print(f"=== Building audio_voice.pak ({len(voice_tasks):,} clips, Opus 40k mono audio) ===", flush=True)
    voice_items = run_pool("audio_voice", _encode_audio_worker, voice_tasks, workers)
    voice_info = write_wepk(a_out / "audio_voice.pak", WepkDomain.VOICE, voice_items)

    se_cache = cache_root / "audio_se"
    se_tasks: list[tuple] = []
    for prefix, loop_def in [("se", False), ("se_env", True), ("se_sys", False)]:
        bpath = src_dir / f"{prefix}.bin"
        if not bpath.exists():
            continue
        for raw_name, doff, dsz in read_fvp_bin_index(bpath):
            ckey = cp932_canonical_key(prefix, raw_name)
            cpath = cache_path_for(se_cache, "se_opus96k_v1", ckey)
            se_tasks.append((ckey, str(bpath), doff, dsz, str(cpath), "wav", 96000, loop_def))
    print(f"=== Building audio_se.pak ({len(se_tasks):,} WAVs -> Opus 96k stereo) ===", flush=True)
    se_items = run_pool("audio_se", _encode_audio_worker, se_tasks, workers)
    se_info = write_wepk(a_out / "audio_se.pak", WepkDomain.SE, se_items)

    def _build_bgm(bitrate: int) -> dict:
        bgm_cache = cache_root / f"audio_bgm_{bitrate // 1000}k"
        bgm_tasks: list[tuple] = []
        for prefix in ["bgm", "bgm2"]:
            bpath = src_dir / f"{prefix}.bin"
            if not bpath.exists():
                continue
            for raw_name, doff, dsz in read_fvp_bin_index(bpath):
                ckey = cp932_canonical_key(prefix, raw_name)
                cpath = cache_path_for(bgm_cache, f"bgm_opus{bitrate // 1000}k_v1", ckey)
                bgm_tasks.append((ckey, str(bpath), doff, dsz, str(cpath), "ogg", bitrate, True))
        print(f"=== Building audio_bgm.pak ({len(bgm_tasks):,} tracks, Opus {bitrate // 1000}k stereo) ===", flush=True)
        bgm_items = run_pool(f"audio_bgm_{bitrate // 1000}k", _encode_audio_worker, bgm_tasks, workers)
        info = write_wepk(a_out / "audio_bgm.pak", WepkDomain.BGM, bgm_items)
        info["bgm_bitrate_bps"] = bitrate
        return info

    bgm_info = _build_bgm(96000)
    audio_total = voice_info["bytes"] + se_info["bytes"] + bgm_info["bytes"]
    if audio_total > AUDIO_FALLBACK_TRIGGER_BYTES:
        print(
            f"  [budget guardrail] audio total {audio_total / (1024**3):.3f} GiB > 1.85 GiB; "
            f"activating automatic BGM 96k -> 88k fallback!",
            flush=True,
        )
        bgm_info = _build_bgm(88000)

    return [bgm_info, voice_info, se_info]


def main() -> int:
    ap = argparse.ArgumentParser(description="Transcode & pack White Eternity FHD assets into WEPK v1")
    ap.add_argument("--edition", choices=["base", "fd"], default="base")
    ap.add_argument("--src", "--source", dest="src", type=Path, default=None)
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--workers", type=int, default=os.cpu_count() or 8)
    ap.add_argument("--only", choices=["all", "graphics", "video", "audio"], default="all")
    args = ap.parse_args()

    defaults = EDITION_DEFAULTS[args.edition]
    src_dir = args.src if args.src is not None else Path(defaults["src"])
    out_dir = args.out if args.out is not None else Path(defaults["out"])

    t_start = time.monotonic()
    cache_root = out_dir / "cache"
    cache_root.mkdir(parents=True, exist_ok=True)
    load_native_lib()

    manifest: dict = {"edition": args.edition, "source": str(src_dir), "graphics": [], "videos": [], "audio": []}
    if args.only in ("all", "graphics"):
        manifest["graphics"] = build_graphics_packs(src_dir, out_dir, cache_root, args.workers)
    if args.only in ("all", "video"):
        manifest["videos"] = build_videos(src_dir, out_dir)
    if args.only in ("all", "audio"):
        manifest["audio"] = build_audio_packs(src_dir, out_dir, cache_root, args.workers)

    if args.only == "all":
        g_bytes = sum(x["bytes"] for x in manifest["graphics"]) + sum(x["bytes"] for x in manifest["videos"])
        a_bytes = sum(x["bytes"] for x in manifest["audio"])
        tot_bytes = g_bytes + a_bytes
        manifest["totals"] = {
            "graphics_bytes": g_bytes,
            "graphics_gib": round(g_bytes / (1024**3), 4),
            "audio_bytes": a_bytes,
            "audio_gib": round(a_bytes / (1024**3), 4),
            "combined_bytes": tot_bytes,
            "combined_gib": round(tot_bytes / (1024**3), 4),
            "elapsed_sec": round(time.monotonic() - t_start, 1),
        }
        mpath = out_dir / "manifest.json"
        mpath.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

        print("\n=== PACKING SUMMARY ===", flush=True)
        for grp in ("graphics", "videos", "audio"):
            for x in manifest[grp]:
                print(f"  {x['file']:22s} {x['bytes']:13,d} B ({x['mib']:7.2f} MiB)", flush=True)
        print(f"  {'GRAPHICS TOTAL':22s} {g_bytes:13,d} B ({g_bytes / 1024**3:.3f} GiB)", flush=True)
        print(f"  {'AUDIO TOTAL':22s} {a_bytes:13,d} B ({a_bytes / 1024**3:.3f} GiB)", flush=True)
        print(f"  {'COMBINED TOTAL':22s} {tot_bytes:13,d} B ({tot_bytes / 1024**3:.3f} GiB)", flush=True)
        print(f"  Elapsed: {manifest['totals']['elapsed_sec']}s", flush=True)

        assert g_bytes <= MAX_COMPANION_APK_BYTES, f"Graphics {g_bytes} > 1.88 GiB budget!"
        assert a_bytes <= MAX_COMPANION_APK_BYTES, f"Audio {a_bytes} > 1.88 GiB budget!"
        assert tot_bytes <= MAX_GRAND_TOTAL_BYTES, f"Total {tot_bytes} > 3.90 GiB budget!"
        print("ALL BUDGET ASSERTIONS PASSED!", flush=True)

    return 0


if __name__ == "__main__":
    sys.exit(main())
