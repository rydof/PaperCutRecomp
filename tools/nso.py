"""Bounded NSO parsing: segment decompression, MOD0, symbols, and relocations."""

import struct
from pathlib import Path


DT_NULL = 0
DT_NEEDED = 1
DT_HASH = 4
DT_STRTAB = 5
DT_SYMTAB = 6
DT_RELA = 7
DT_RELASZ = 8
DT_STRSZ = 10
DT_PLTRELSZ = 2
DT_JMPREL = 23
DT_RELRSZ = 35
DT_RELR = 36
DT_GNU_HASH = 0x6FFFFEF5
R_AARCH64_ABS64 = 257
R_AARCH64_GLOB_DAT = 1025
R_AARCH64_JUMP_SLOT = 1026
R_AARCH64_RELATIVE = 1027
PAGE_SIZE = 0x1000
MAX_IMAGE_SIZE = 0x80000000
HEADER_SIZE = 0x100


class NsoError(Exception):
    """An invalid or unsupported NSO, including its source path and failing field."""


def _fail(path, field, message):
    raise NsoError(f"{path}: {field}: {message}")


def _unpack(fmt, data, offset, path, field):
    size = struct.calcsize(fmt)
    if offset < 0 or offset + size > len(data):
        _fail(path, field, "outside image")
    return struct.unpack_from(fmt, data, offset)


def _parse_header(raw, path):
    if len(raw) < HEADER_SIZE:
        _fail(path, "header", f"expected {HEADER_SIZE:#x} bytes, got {len(raw):#x}")
    if raw[:4] != b"NSO0":
        _fail(path, "magic", "expected NSO0")
    segments = []
    for i, name in enumerate(("text", "rodata", "data")):
        file_off, mem_off, dec_size, _align = _unpack("<IIII", raw, 0x10 + i * 0x10, path, name)
        segments.append((name, file_off, mem_off, dec_size))
    bss_size = _unpack("<I", raw, 0x3C, path, "bss_size")[0]
    build_id = raw[0x40:0x60].rstrip(b"\0").hex()
    return {
        "text": (segments[0][2], segments[0][3]),
        "rodata": (segments[1][2], segments[1][3]),
        "data": (segments[2][2], segments[2][3]),
        "bss": bss_size,
        "build_id": build_id,
    }


def header(path):
    """Read segment placement and build id from the fixed NSO header only."""
    path = Path(path)
    try:
        with path.open("rb") as stream:
            raw = stream.read(HEADER_SIZE)
    except OSError as exc:
        _fail(path, "open", str(exc))
    return _parse_header(raw, path)


class Nso:
    """One decompressed NSO image with checked dynamic metadata."""

    def __init__(self, path):
        self.path = Path(path)
        try:
            raw = self.path.read_bytes()
        except OSError as exc:
            _fail(self.path, "read", str(exc))
        h = _parse_header(raw[:HEADER_SIZE], self.path)
        flags = _unpack("<I", raw, 0x0C, self.path, "flags")[0]
        segments = []
        file_ranges = []
        for i, name in enumerate(("text", "rodata", "data")):
            file_off, mem_off, dec_size, _align = _unpack("<IIII", raw, 0x10 + i * 0x10, self.path, name)
            comp_size = _unpack("<I", raw, 0x60 + i * 4, self.path, f"{name}.compressed_size")[0]
            if file_off < HEADER_SIZE or file_off + comp_size > len(raw):
                _fail(self.path, name, "file range outside NSO")
            if dec_size and comp_size == 0:
                _fail(self.path, name, "non-empty segment has no file data")
            payload = raw[file_off:file_off + comp_size]
            if flags & (1 << i):
                try:
                    import lz4.block
                    payload = lz4.block.decompress(payload, uncompressed_size=dec_size)
                except Exception as exc:
                    _fail(self.path, name, f"LZ4 decompression failed: {exc}")
            elif len(payload) != dec_size:
                _fail(self.path, name, f"stored size {len(payload):#x} does not match image size {dec_size:#x}")
            if len(payload) != dec_size:
                _fail(self.path, name, f"decompressed size {len(payload):#x} does not match {dec_size:#x}")
            if comp_size:
                file_ranges.append((file_off, file_off + comp_size, name))
            segments.append((mem_off, payload, name))

        file_ranges.sort()
        for left, right in zip(file_ranges, file_ranges[1:]):
            if left[1] > right[0]:
                _fail(self.path, right[2], f"file range overlaps {left[2]}")
        memory_ranges = sorted(
            (off, off + len(data), name) for off, data, name in segments if data
        )
        for left, right in zip(memory_ranges, memory_ranges[1:]):
            if left[1] > right[0]:
                _fail(self.path, right[2], f"memory range overlaps {left[2]}")

        bss_size = _unpack("<I", raw, 0x3C, self.path, "bss_size")[0]
        ends = [off + len(data) for off, data, _name in segments]
        data_segment = next((seg for seg in segments if seg[2] == "data"), None)
        if data_segment is None:
            _fail(self.path, "data", "missing segment")
        image_end = max(max(ends), data_segment[0] + len(data_segment[1]) + bss_size)
        self.size = (image_end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1)
        if self.size > MAX_IMAGE_SIZE:
            _fail(self.path, "image_size", f"image {self.size:#x} exceeds supported limit {MAX_IMAGE_SIZE:#x}")
        for off, data, name in segments:
            if off + len(data) > self.size:
                _fail(self.path, name, "memory range overflows image")
        self.image = bytearray(self.size)
        for off, data, _name in segments:
            self.image[off:off + len(data)] = data
        self.build_id = h["build_id"]
        self.text, self.rodata, self.data = h["text"], h["rodata"], h["data"]
        self.bss_size = bss_size
        self.dynamic = self.bss_start = self.bss_end = self.eh_start = self.eh_end = self.module_obj = 0
        self.dyn = {}
        self.needed = []
        self.strtab = 0
        self.strsz = 0
        self.syms = []
        self.relocs = []
        self._parse_mod0()

    def u32(self, off):
        return _unpack("<I", self.image, off, self.path, "u32")[0]

    def u64(self, off):
        return _unpack("<Q", self.image, off, self.path, "u64")[0]

    def _range(self, off, size, field):
        if off < 0 or size < 0 or off > self.size or size > self.size - off:
            _fail(self.path, field, f"range {off:#x}+{size:#x} outside image {self.size:#x}")

    def _parse_mod0(self):
        mod0 = self.u32(4)
        self._range(mod0, 0x1C, "MOD0")
        if self.image[mod0:mod0 + 4] != b"MOD0":
            _fail(self.path, "MOD0", f"bad signature at {mod0:#x}")
        rels = _unpack("<6i", self.image, mod0 + 4, self.path, "MOD0 offsets")
        values = [mod0 + rel for rel in rels]
        (self.dynamic, self.bss_start, self.bss_end, self.eh_start, self.eh_end, self.module_obj) = values
        if self.bss_start > self.bss_end or self.bss_end > self.size:
            _fail(self.path, "MOD0 bss", "invalid BSS range")
        self._parse_dynamic()

    def _parse_dynamic(self):
        dyn = {}
        needed = []
        off = self.dynamic
        terminated = False
        while off <= self.size - 16:
            tag, value = _unpack("<QQ", self.image, off, self.path, "dynamic table")
            off += 16
            if tag == DT_NULL:
                terminated = True
                break
            if tag == DT_NEEDED:
                needed.append(value)
            dyn.setdefault(tag, value)
        if not terminated:
            _fail(self.path, "dynamic table", "missing DT_NULL terminator")
        self.dyn = dyn
        self.strtab = dyn.get(DT_STRTAB, 0)
        self.strsz = dyn.get(DT_STRSZ, 0)
        if DT_STRTAB in dyn:
            self._range(self.strtab, self.strsz, "string table")
        if needed and DT_STRTAB not in dyn:
            _fail(self.path, "dynamic table", "DT_NEEDED without DT_STRTAB")
        self.needed = [self._cstr(self.strtab + offset, self.strtab + self.strsz) for offset in needed]
        self._parse_symbols()
        self._parse_relocations()

    def _cstr(self, off, end=None):
        if end is None:
            end = self.size
        if off < 0 or off >= end or end > self.size:
            _fail(self.path, "string", f"offset {off:#x} outside string table")
        stop = self.image.find(0, off, end)
        if stop < 0:
            _fail(self.path, "string", f"unterminated string at {off:#x}")
        return bytes(self.image[off:stop]).decode("utf-8", "replace")

    def _symbol_count(self):
        if DT_HASH in self.dyn:
            off = self.dyn[DT_HASH]
            self._range(off, 8, "DT_HASH")
            return self.u32(off + 4)
        if DT_GNU_HASH not in self.dyn:
            return 0
        off = self.dyn[DT_GNU_HASH]
        self._range(off, 16, "DT_GNU_HASH")
        nbuckets, symoffset, bloom_size, _shift = _unpack("<4I", self.image, off, self.path, "DT_GNU_HASH")
        bucket_start = off + 16 + 8 * bloom_size
        self._range(bucket_start, 4 * nbuckets, "GNU hash buckets")
        chain_start = bucket_start + 4 * nbuckets
        buckets = [self.u32(bucket_start + 4 * i) for i in range(nbuckets)]
        last = max(buckets, default=0)
        if last < symoffset:
            return symoffset
        while True:
            chain_off = chain_start + 4 * (last - symoffset)
            self._range(chain_off, 4, "GNU hash chain")
            if self.u32(chain_off) & 1:
                return last + 1
            last += 1

    def _parse_symbols(self):
        if DT_SYMTAB not in self.dyn:
            return
        if DT_STRTAB not in self.dyn or DT_STRSZ not in self.dyn:
            _fail(self.path, "dynamic table", "DT_SYMTAB requires DT_STRTAB and DT_STRSZ")
        count = self._symbol_count()
        symtab = self.dyn[DT_SYMTAB]
        if count > self.size // 24:
            _fail(self.path, "symbol table", f"symbol count {count} is unreasonable")
        self._range(symtab, count * 24, "symbol table")
        for i in range(count):
            off = symtab + i * 24
            name_off, info, _other, shndx, value, size = _unpack("<IBBHQQ", self.image, off, self.path, "symbol")
            if name_off >= self.strsz:
                _fail(self.path, "symbol name", f"string offset {name_off:#x} outside DT_STRSZ")
            name = self._cstr(self.strtab + name_off, self.strtab + self.strsz)
            self.syms.append((name, info, shndx, value, size))

    def _parse_relocations(self):
        tables = []
        for base_tag, size_tag in ((DT_RELA, DT_RELASZ), (DT_JMPREL, DT_PLTRELSZ)):
            if base_tag not in self.dyn:
                continue
            size = self.dyn.get(size_tag, 0)
            base = self.dyn[base_tag]
            if size % 24:
                _fail(self.path, "relocation table", f"size {size:#x} is not a multiple of 24")
            self._range(base, size, "relocation table")
            tables.append((base, size))
        seen = set()
        for base, size in tables:
            for i in range(size // 24):
                off = base + i * 24
                r_off, r_info, addend = _unpack("<QQq", self.image, off, self.path, "relocation")
                entry = (r_off, r_info & 0xFFFFFFFF, r_info >> 32, addend)
                if (off, size) not in seen:
                    self.relocs.append(entry)
            seen.add((base, size))
        if DT_RELR in self.dyn:
            relr_size = self.dyn.get(DT_RELRSZ, 0)
            relr = self.dyn[DT_RELR]
            if relr_size % 8:
                _fail(self.path, "DT_RELR", "size is not a multiple of 8")
            self._range(relr, relr_size, "DT_RELR")
            where = None
            for i in range(relr_size // 8):
                entry = self.u64(relr + 8 * i)
                if not entry & 1:
                    self.relocs.append((entry, R_AARCH64_RELATIVE, 0, self.u64(entry)))
                    where = entry + 8
                    continue
                if where is None:
                    _fail(self.path, "DT_RELR", "bitmap appears before an address entry")
                for bit in range(63):
                    if (entry >> (bit + 1)) & 1:
                        target = where + 8 * bit
                        self._range(target, 8, "DT_RELR target")
                        self.relocs.append((target, R_AARCH64_RELATIVE, 0, self.u64(target)))
                where += 63 * 8

    def imports(self):
        return [symbol for symbol in self.syms if symbol[0] and symbol[2] == 0]

    def exports(self):
        return [symbol for symbol in self.syms if symbol[0] and symbol[2] != 0]
