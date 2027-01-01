"""WEPK v1 binary container specification, CP932 canonicalization, and auto-built native codecs."""

from __future__ import annotations

import ctypes
import enum
import glob
import hashlib
import os
import shutil
import struct
import subprocess
import tempfile
from dataclasses import dataclass
from pathlib import Path

WEPK_MAGIC = b"WEPK"
WEPK_VERSION = 1

HEADER_FMT = "<4sHHIIQQQQ16s"
HEADER_SIZE = struct.calcsize(HEADER_FMT)
assert HEADER_SIZE == 64

ENTRY_FMT = "<QQIIHBBHHHHHH"
ENTRY_SIZE = struct.calcsize(ENTRY_FMT)
assert ENTRY_SIZE == 40

FRAME_SLICE_FMT = "<II"
FRAME_SLICE_SIZE = struct.calcsize(FRAME_SLICE_FMT)
assert FRAME_SLICE_SIZE == 8

DATA_SECTION_ALIGN = 4096
ENTRY_PAYLOAD_ALIGN = 16


class WepkDomain(enum.IntEnum):
    GRAPH = 1
    BGM = 2
    VOICE = 3
    SE = 4
    PATCH = 5


class WepkCodec(enum.IntEnum):
    RAW = 0
    WEBP = 1
    WEBP_MULTIFRAME = 2
    ZSTD_R8 = 3
    OGG_OPUS = 4
    MP4 = 5


# Entry flags bitmask
FLAG_HAS_ALPHA = 1 << 0
FLAG_LOSSLESS = 1 << 1
FLAG_LOOP_DEFAULT = 1 << 2


def cp932_ascii_lower(raw: bytes) -> bytes:
    """Fold ASCII A-Z -> a-z and '\\' -> '/' while preserving CP932 2-byte lead+trail pairs."""
    out = bytearray(len(raw))
    i = 0
    n = len(raw)
    while i < n:
        b = raw[i]
        if (0x81 <= b <= 0x9F or 0xE0 <= b <= 0xFC) and i + 1 < n:
            out[i] = b
            out[i + 1] = raw[i + 1]
            i += 2
        else:
            if 0x41 <= b <= 0x5A:
                out[i] = b + 0x20
            elif b == 0x5C:  # '\\'
                out[i] = 0x2F  # '/'
            else:
                out[i] = b
            i += 1
    return bytes(out)


def cp932_canonical_key(domain_prefix: str, raw_name: bytes) -> bytes:
    """Build canonical raw-CP932 key: lowercase ASCII prefix + '/' + CP932-folded raw entry name."""
    prefix = domain_prefix.strip("/\\").lower().encode("ascii")
    return prefix + b"/" + cp932_ascii_lower(raw_name)


def _is_elf64(path: str) -> bool:
    try:
        with open(path, "rb") as f:
            hdr = f.read(5)
        return hdr[:4] == b"\x7fELF" and hdr[4] == 2
    except OSError:
        return False


def _ldd_lib_dir(binary_name: str, lib_substr: str) -> str | None:
    bin_path = shutil.which(binary_name)
    if not bin_path:
        return None
    out = subprocess.check_output(["ldd", bin_path], text=True)
    for line in out.splitlines():
        if lib_substr in line and "=>" in line:
            parts = line.split("=>", 1)[1].strip().split()
            if parts and os.path.exists(parts[0]):
                return os.path.dirname(parts[0])
    return None


def _find_nix_dir(pattern: str, check_elf64: bool = False) -> str | None:
    for match in sorted(glob.glob(pattern)):
        if check_elf64 and not _is_elf64(match):
            continue
        return os.path.dirname(match)
    return None


def _ensure_native_so() -> Path:
    src_path = Path(__file__).resolve().parent / "_packer_native.c"
    src_hash = hashlib.sha256(src_path.read_bytes()).hexdigest()[:12]
    out_dir = Path(tempfile.gettempdir()) / f"we_packer_native_{os.getuid()}"
    out_dir.mkdir(parents=True, exist_ok=True)
    so_path = out_dir / f"_packer_native_{src_hash}.so"
    if so_path.exists():
        return so_path

    cwebp_bin = shutil.which("cwebp")
    webp_root = Path(cwebp_bin).resolve().parent.parent if cwebp_bin else None

    inc_dirs: list[str] = []
    lib_dirs: list[str] = []

    def add_inc(d: str | None) -> None:
        if d and os.path.isdir(d) and d not in inc_dirs:
            inc_dirs.append(d)

    def add_lib(d: str | None) -> None:
        if d and os.path.isdir(d) and d not in lib_dirs:
            lib_dirs.append(d)

    if webp_root:
        add_inc(str(webp_root / "include"))
        add_lib(str(webp_root / "lib"))

    add_inc(_find_nix_dir("/nix/store/*xxhash*/include/xxhash.h"))
    add_lib(_find_nix_dir("/nix/store/*xxhash*/lib/libxxhash.so", check_elf64=True))

    add_inc(_find_nix_dir("/nix/store/*zstd*/include/zstd.h"))
    add_lib(_ldd_lib_dir("zstd", "libzstd") or _find_nix_dir("/nix/store/*zstd*/lib/libzstd.so", check_elf64=True))

    add_lib(_ldd_lib_dir("opusenc", "libopusenc") or _find_nix_dir("/nix/store/*libopusenc*/lib/libopusenc.so", check_elf64=True))
    add_lib(_find_nix_dir("/nix/store/*libvorbis*/lib/libvorbisfile.so.3", check_elf64=True))

    tmp_so = out_dir / f"_packer_native_{src_hash}.{os.getpid()}.so"
    cmd = ["cc", "-O3", "-Wall", "-Wextra", "-shared", "-fPIC", str(src_path)]
    for d in inc_dirs:
        cmd += [f"-I{d}"]
    for d in lib_dirs:
        cmd += [f"-L{d}"]
    if lib_dirs:
        cmd += [f"-Wl,-rpath,{':'.join(lib_dirs)}"]
    cmd += ["-lxxhash", "-lwebp", "-lzstd", "-lvorbisfile", "-lopusenc", "-o", str(tmp_so)]

    subprocess.run(cmd, check=True)
    os.replace(tmp_so, so_path)
    return so_path


_NATIVE_LIB = None


def load_native_lib() -> ctypes.CDLL:
    global _NATIVE_LIB
    if _NATIVE_LIB is not None:
        return _NATIVE_LIB
    so_path = _ensure_native_so()
    lib = ctypes.CDLL(str(so_path))
    lib.wepk_xxh3_64.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    lib.wepk_xxh3_64.restype = ctypes.c_uint64
    lib.wepk_free.argtypes = [ctypes.c_void_p]
    lib.wepk_free.restype = None

    lib.wepk_encode_webp_bgr.argtypes = [
        ctypes.c_char_p,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_float,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(ctypes.c_size_t),
    ]
    lib.wepk_encode_webp_bgr.restype = ctypes.c_int

    lib.wepk_compress_zstd.argtypes = [
        ctypes.c_char_p,
        ctypes.c_size_t,
        ctypes.c_int,
        ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(ctypes.c_size_t),
    ]
    lib.wepk_compress_zstd.restype = ctypes.c_int

    lib.wepk_decompress_zstd.argtypes = [
        ctypes.c_char_p,
        ctypes.c_size_t,
        ctypes.c_char_p,
        ctypes.c_size_t,
    ]
    lib.wepk_decompress_zstd.restype = ctypes.c_int

    lib.wepk_transcode_ogg_vorbis_to_opus.argtypes = [
        ctypes.c_char_p,
        ctypes.c_size_t,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(ctypes.c_size_t),
    ]
    lib.wepk_transcode_ogg_vorbis_to_opus.restype = ctypes.c_int

    lib.wepk_transcode_pcm16_to_opus.argtypes = [
        ctypes.c_char_p,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(ctypes.c_size_t),
    ]
    lib.wepk_transcode_pcm16_to_opus.restype = ctypes.c_int

    _NATIVE_LIB = lib
    return lib


def xxh3_64(data: bytes) -> int:
    lib = load_native_lib()
    return int(lib.wepk_xxh3_64(data, len(data)))


def align_up(val: int, alignment: int) -> int:
    return (val + alignment - 1) & ~(alignment - 1)


@dataclass
class WepkBuildItem:
    canonical_key: bytes
    codec: WepkCodec
    nvsg_type: int
    width: int
    height: int
    offset_x: int
    offset_y: int
    frame_count: int
    flags: int
    payload_path: Path
    payload_offset: int
    payload_size: int


def write_wepk(output_path: Path, domain: WepkDomain, items: list[WepkBuildItem]) -> dict:
    """Write a WEPK v1 .pak atomically with sorted XXH3_64bits index and 4 KiB data alignment."""
    hashed: list[tuple[int, bytes, WepkBuildItem]] = []
    seen_keys: set[bytes] = set()
    hash_map: dict[int, bytes] = {}
    collisions = 0

    for item in items:
        if item.canonical_key in seen_keys:
            raise ValueError(f"Duplicate canonical key in {output_path.name}: {item.canonical_key!r}")
        seen_keys.add(item.canonical_key)
        h = xxh3_64(item.canonical_key)
        if h in hash_map:
            collisions += 1
        else:
            hash_map[h] = item.canonical_key
        hashed.append((h, item.canonical_key, item))

    hashed.sort(key=lambda t: (t[0], t[1]))

    entry_count = len(hashed)
    index_offset = HEADER_SIZE
    names_offset = index_offset + entry_count * ENTRY_SIZE

    name_pool = bytearray()
    name_offsets: list[int] = []
    for _, key, _ in hashed:
        name_offsets.append(len(name_pool))
        name_pool.extend(key)
        name_pool.append(0)

    names_size = len(name_pool)
    data_offset = align_up(names_offset + names_size, DATA_SECTION_ALIGN)

    cur_off = data_offset
    entry_records = bytearray()
    hasher = hashlib.sha256()

    for idx, (h, key, item) in enumerate(hashed):
        cur_off = align_up(cur_off, ENTRY_PAYLOAD_ALIGN)
        rec = struct.pack(
            ENTRY_FMT,
            h,
            cur_off,
            item.payload_size,
            name_offsets[idx],
            len(key),
            int(item.codec),
            item.nvsg_type,
            item.width,
            item.height,
            item.offset_x,
            item.offset_y,
            item.frame_count,
            item.flags,
        )
        entry_records.extend(rec)
        hasher.update(rec)
        cur_off += item.payload_size

    hasher.update(name_pool)
    content_hash = hasher.digest()[:16]

    header = struct.pack(
        HEADER_FMT,
        WEPK_MAGIC,
        WEPK_VERSION,
        int(domain),
        entry_count,
        0,
        index_offset,
        names_offset,
        names_size,
        data_offset,
        content_hash,
    )

    output_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = output_path.with_suffix(output_path.suffix + ".tmp")

    with open(tmp_path, "wb") as out:
        out.write(header)
        out.write(entry_records)
        out.write(name_pool)
        pad = data_offset - out.tell()
        if pad > 0:
            out.write(b"\x00" * pad)
        assert out.tell() == data_offset

        for _, _, item in hashed:
            pos = out.tell()
            aligned = align_up(pos, ENTRY_PAYLOAD_ALIGN)
            if aligned > pos:
                out.write(b"\x00" * (aligned - pos))
            with open(item.payload_path, "rb") as pf:
                if item.payload_offset:
                    pf.seek(item.payload_offset)
                remaining = item.payload_size
                while remaining > 0:
                    chunk = pf.read(min(1048576, remaining))
                    if not chunk:
                        raise IOError(f"Short read from payload file {item.payload_path}")
                    out.write(chunk)
                    remaining -= len(chunk)

    os.replace(tmp_path, output_path)
    total_size = output_path.stat().st_size
    return {
        "file": output_path.name,
        "domain": domain.name,
        "entries": entry_count,
        "bytes": total_size,
        "mib": round(total_size / (1024 * 1024), 2),
        "data_offset": data_offset,
        "hash_collisions": collisions,
        "content_hash": content_hash.hex(),
    }


@dataclass
class WepkIndexEntry:
    name_hash64: int
    data_offset: int
    data_size: int
    name_offset: int
    name_len: int
    codec: WepkCodec
    nvsg_type: int
    width: int
    height: int
    offset_x: int
    offset_y: int
    frame_count: int
    flags: int
    canonical_key: bytes


class WepkReader:
    """Reader and binary-search validator for WEPK v1 .pak files."""

    def __init__(self, path: Path):
        self.path = path
        self._fp = open(path, "rb")
        self.file_size = path.stat().st_size
        hdr = self._fp.read(HEADER_SIZE)
        if len(hdr) != HEADER_SIZE:
            raise ValueError(f"{path}: truncated header")
        (
            magic,
            self.version,
            self.domain_id,
            self.entry_count,
            self.flags,
            self.index_offset,
            self.names_offset,
            self.names_size,
            self.data_offset,
            self.content_hash,
        ) = struct.unpack(HEADER_FMT, hdr)
        if magic != WEPK_MAGIC or self.version != WEPK_VERSION:
            raise ValueError(f"{path}: invalid magic/version {magic!r} v{self.version}")
        if self.index_offset != HEADER_SIZE:
            raise ValueError(f"{path}: unexpected index_offset {self.index_offset}")
        if self.data_offset % DATA_SECTION_ALIGN != 0:
            raise ValueError(f"{path}: data_offset {self.data_offset} not 4 KiB aligned")

        self._fp.seek(self.index_offset)
        idx_blob = self._fp.read(self.entry_count * ENTRY_SIZE)
        self._fp.seek(self.names_offset)
        self._names_blob = self._fp.read(self.names_size)

        self.entries: list[WepkIndexEntry] = []
        self._hashes: list[int] = []
        prev_pair = None
        for i in range(self.entry_count):
            fields = struct.unpack_from(ENTRY_FMT, idx_blob, i * ENTRY_SIZE)
            h, doff, dsz, noff, nlen, codec, nt, w, ht, ox, oy, fc, fl = fields
            key = self._names_blob[noff : noff + nlen]
            if xxh3_64(key) != h:
                raise ValueError(f"{path}: hash mismatch on entry {i} ({key!r})")
            pair = (h, key)
            if prev_pair is not None and pair < prev_pair:
                raise ValueError(f"{path}: index not sorted at entry {i}")
            prev_pair = pair
            if doff < self.data_offset or doff + dsz > self.file_size:
                raise ValueError(f"{path}: out-of-bounds payload at entry {i}")
            if doff % ENTRY_PAYLOAD_ALIGN != 0:
                raise ValueError(f"{path}: payload offset {doff} not 16-byte aligned")
            self.entries.append(
                WepkIndexEntry(
                    h, doff, dsz, noff, nlen, WepkCodec(codec), nt, w, ht, ox, oy, fc, fl, key
                )
            )
            self._hashes.append(h)

    def lookup(self, canonical_key: bytes) -> WepkIndexEntry | None:
        import bisect

        target_h = xxh3_64(canonical_key)
        pos = bisect.bisect_left(self._hashes, target_h)
        while pos < self.entry_count and self._hashes[pos] == target_h:
            if self.entries[pos].canonical_key == canonical_key:
                return self.entries[pos]
            pos += 1
        return None

    def read_payload(self, entry: WepkIndexEntry) -> bytes:
        self._fp.seek(entry.data_offset)
        return self._fp.read(entry.data_size)

    def close(self) -> None:
        self._fp.close()

    def __enter__(self) -> "WepkReader":
        return self

    def __exit__(self, *args) -> None:
        self.close()
