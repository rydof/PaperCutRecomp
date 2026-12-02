#!/usr/bin/env python3
"""Parse Unity 5.5.0p1 resources.assets and extract controller/button atlas metadata.

Generates runtime/nvn/controller_atlas_map.h containing only non-copyrighted
metadata (dimensions, NVN format, 64-bit FNV-1a hashes of level-0 pixel/block
data, top-left origin sprite rectangles, and semantic IconRole enums).
"""

import argparse
import os
import re
import struct
import sys
from typing import Dict, List, Optional, Tuple


TARGET_TEXTURE_PATTERNS = [
    r"^SPRITE TEXTURE BUTTONS FOR TEXT 2$",
    r"^SpriteAtlasTexture-Atlas_ui_ControlsSwitchPrefab-",
    r"^SpriteAtlasTexture-Atlas_ui_PlayerControllerDisplay-",
    r"^SpriteAtlasTexture-Atlas_ingameui_ControlsPrefab-",
    r"^SpriteAtlasTexture-Atlas_ui_ButtonsOverlayScreenPrefab-",
    r"^SpriteAtlasTexture-Atlas_ui_1-2Buttons-",
    r"^SpriteAtlasTexture-Atlas_ui_1-4Buttons-",
    r"^SpriteAtlasTexture-Atlas_shared \(Group 0\)-",
    r"^SpriteAtlasTexture-Atlas_ui_shared-",
    r"^button icon0030$",
    r"^button icon0031$",
    r"^button icon0032$",
    r"^button icon0034$",
    r"^hardw icon0008$",
    r"^stick icon0010$",
]


def fnv1a_64(data: bytes) -> int:
    h = 0xCBF29CE484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


class BinaryReader:
    def __init__(self, data: bytes, offset: int = 0):
        self.data = data
        self.pos = offset

    def align4(self) -> None:
        rem = self.pos & 3
        if rem:
            self.pos += 4 - rem

    def read_u8(self) -> int:
        v = self.data[self.pos]
        self.pos += 1
        return v

    def read_i16(self) -> int:
        v = struct.unpack_from("<h", self.data, self.pos)[0]
        self.pos += 2
        return v

    def read_i32(self) -> int:
        v = struct.unpack_from("<i", self.data, self.pos)[0]
        self.pos += 4
        return v

    def read_u32(self) -> int:
        v = struct.unpack_from("<I", self.data, self.pos)[0]
        self.pos += 4
        return v

    def read_i64(self) -> int:
        v = struct.unpack_from("<q", self.data, self.pos)[0]
        self.pos += 8
        return v

    def read_f32(self) -> float:
        v = struct.unpack_from("<f", self.data, self.pos)[0]
        self.pos += 4
        return v

    def read_bytes(self, n: int) -> bytes:
        b = self.data[self.pos : self.pos + n]
        self.pos += n
        return b

    def read_cstr(self) -> str:
        end = self.data.index(0, self.pos)
        s = self.data[self.pos : end].decode("utf-8", errors="replace")
        self.pos = end + 1
        return s

    def read_aligned_str(self) -> str:
        n = self.read_i32()
        if n < 0 or self.pos + n > len(self.data):
            raise ValueError(f"Invalid string length {n} at {self.pos - 4}")
        s = self.data[self.pos : self.pos + n].decode("utf-8", errors="replace")
        self.pos += n
        self.align4()
        return s


def skip_type_tree(r: BinaryReader) -> None:
    node_count = r.read_i32()
    string_buf_size = r.read_i32()
    # Unity 5.x TypeTreeNode: 24 bytes each
    r.pos += node_count * 24 + string_buf_size


def parse_assets(assets_path: str) -> Tuple[bytes, List[Tuple[int, int, int, int]]]:
    with open(assets_path, "rb") as f:
        data = f.read()

    meta_size, file_size, version, data_offset = struct.unpack_from(">IIII", data, 0)
    if version != 17:
        raise ValueError(f"Unsupported Unity assets version: {version} (expected 17)")
    endian = data[16]
    if endian != 0:
        raise ValueError(f"Unsupported endianness: {endian}")

    r = BinaryReader(data, 20)
    unity_ver = r.read_cstr()
    _target_platform = r.read_i32()
    enable_type_tree = r.read_u8() != 0
    type_count = r.read_i32()

    types: List[int] = []
    for _ in range(type_count):
        class_id = r.read_i32()
        _is_stripped = r.read_u8()
        _script_type_index = r.read_i16()
        if class_id == 114:
            r.pos += 16  # script_id
        r.pos += 16  # old_type_hash
        if enable_type_tree:
            skip_type_tree(r)
        types.append(class_id)

    obj_count = r.read_i32()
    objects: List[Tuple[int, int, int, int]] = []
    for _ in range(obj_count):
        r.align4()
        path_id = r.read_i64()
        byte_start = r.read_u32() + data_offset
        byte_size = r.read_u32()
        type_idx = r.read_i32()
        class_id = types[type_idx]
        objects.append((path_id, class_id, byte_start, byte_size))

    return data, objects


def unity_tex_fmt_to_nvn(tex_fmt: int) -> Tuple[int, str]:
    # Unity TextureFormat enum -> (NVNformat, name)
    # 4 = RGBA32 -> 0x25 (RGBA8)
    # 12 = DXT5 (BC3) -> 0x44 (RGBA_DXT5)
    # 10 = DXT1 (BC1) -> 0x42 (RGBA_DXT1)
    # 3 = RGB24 -> 0x19 (RGB8)
    # 1 = Alpha8 -> 0x01 (R8)
    mapping = {
        4: (0x25, "NVN_FORMAT_RGBA8"),
        12: (0x44, "NVN_FORMAT_RGBA_DXT5"),
        10: (0x42, "NVN_FORMAT_RGBA_DXT1"),
        3: (0x19, "NVN_FORMAT_RGB8"),
        1: (0x01, "NVN_FORMAT_R8"),
    }
    return mapping.get(tex_fmt, (0, f"UNKNOWN_UNITY_{tex_fmt}"))


def level0_byte_size(width: int, height: int, tex_fmt: int) -> int:
    if tex_fmt == 4:  # RGBA32
        return width * height * 4
    if tex_fmt == 12:  # DXT5 / BC3
        return ((width + 3) // 4) * ((height + 3) // 4) * 16
    if tex_fmt == 10:  # DXT1 / BC1
        return ((width + 3) // 4) * ((height + 3) // 4) * 8
    if tex_fmt == 3:  # RGB24
        return width * height * 3
    if tex_fmt == 1:  # Alpha8
        return width * height
    return 0


def parse_texture2d(
    data: bytes, offset: int, size: int, resource_dir: str, compute_hash: bool = False
) -> dict:
    r = BinaryReader(data, offset)
    name = r.read_aligned_str()
    width = r.read_i32()
    height = r.read_i32()
    complete_image_size = r.read_i32()
    tex_fmt = r.read_i32()
    mip_count = r.read_i32()
    is_readable = r.read_u8() != 0
    _read_allowed = r.read_u8()
    r.align4()
    _image_count = r.read_i32()
    _tex_dim = r.read_i32()
    # GLTextureSettings (16 bytes)
    r.pos += 16
    _lightmap_fmt = r.read_i32()
    _color_space = r.read_i32()
    image_data_size = r.read_i32()

    l0_size = level0_byte_size(width, height, tex_fmt)
    nvn_fmt, nvn_name = unity_tex_fmt_to_nvn(tex_fmt)
    h = 0
    actual_l0_size = 0

    if compute_hash:
        raw_data = b""
        if image_data_size > 0:
            raw_data = r.read_bytes(image_data_size)
        else:
            r.align4()
            if r.pos + 8 <= offset + size:
                stream_offset = r.read_u32()
                stream_size = r.read_u32()
                stream_path = r.read_aligned_str()
                if stream_path and stream_size > 0:
                    res_file = os.path.join(resource_dir, os.path.basename(stream_path))
                    if os.path.exists(res_file):
                        with open(res_file, "rb") as rf:
                            rf.seek(stream_offset)
                            raw_data = rf.read(stream_size)
        l0_data = raw_data[:l0_size] if l0_size > 0 and len(raw_data) >= l0_size else raw_data
        actual_l0_size = len(l0_data)
        if l0_data:
            h = fnv1a_64(l0_data)

    return {
        "name": name,
        "width": width,
        "height": height,
        "tex_fmt": tex_fmt,
        "nvn_fmt": nvn_fmt,
        "nvn_name": nvn_name,
        "mip_count": mip_count,
        "l0_size": actual_l0_size,
        "fnv1a_64": h,
    }


def parse_sprite(data: bytes, offset: int) -> dict:
    r = BinaryReader(data, offset)
    name = r.read_aligned_str()
    rect_x = r.read_f32()
    rect_y = r.read_f32()
    rect_w = r.read_f32()
    rect_h = r.read_f32()
    _offset_x = r.read_f32()
    _offset_y = r.read_f32()
    _border_x = r.read_f32()
    _border_y = r.read_f32()
    _border_z = r.read_f32()
    _border_w = r.read_f32()
    _ppu = r.read_f32()
    _pivot_x = r.read_f32()
    _pivot_y = r.read_f32()
    _extrude = r.read_u32()
    _is_polygon = r.read_u8() != 0
    r.align4()
    # Unity 5.5.0p1: m_RD (SpriteRenderData) follows directly:
    # texture: PPtr<Texture2D> (fileID i32, pathID i64)
    tex_file_id = r.read_i32()
    tex_path_id = r.read_i64()
    # alphaTexture: PPtr<Texture2D> (fileID i32, pathID i64)
    _alpha_file_id = r.read_i32()
    _alpha_path_id = r.read_i64()
    # vertices: vector<SpriteVertex> (Vector3f pos = 12 bytes each in Unity 5.5)
    vc = r.read_i32()
    r.pos += vc * 12
    # indices: vector<UInt16>
    ic = r.read_i32()
    r.pos += ic * 2
    r.align4()
    # textureRect: Rectf (packed atlas coordinates)
    tex_rect_x = r.read_f32()
    tex_rect_y = r.read_f32()
    tex_rect_w = r.read_f32()
    tex_rect_h = r.read_f32()

    return {
        "name": name,
        "rect_x": tex_rect_x,
        "rect_y": tex_rect_y,
        "rect_w": tex_rect_w,
        "rect_h": tex_rect_h,
        "tex_file_id": tex_file_id,
        "tex_path_id": tex_path_id,
    }


def classify_sprite_role(name: str) -> str:
    n = name.lower()
    m = re.match(r"^sprite texture buttons for text 2_(\d+)$", n)
    if m:
        idx = int(m.group(1))
        cell_map = {
            0: "ROLE_DPAD_UP",
            1: "ROLE_DPAD_RIGHT",
            2: "ROLE_DPAD_DOWN",
            3: "ROLE_DPAD_LEFT",
            10: "ROLE_BTN_SL",
            11: "ROLE_BTN_SR",
            12: "ROLE_BTN_L",
            13: "ROLE_BTN_R",
            14: "ROLE_BTN_ZL",
            15: "ROLE_BTN_ZR",
            16: "ROLE_BTN_SL",
            17: "ROLE_BTN_SR",
            18: "ROLE_BTN_L",
            19: "ROLE_BTN_R",
            20: "ROLE_BTN_PLUS",
            21: "ROLE_BTN_MINUS",
            22: "ROLE_BTN_PLUS",
            23: "ROLE_BTN_MINUS",
            24: "ROLE_BTN_PLUS",
            25: "ROLE_BTN_MINUS",
            26: "ROLE_BTN_ZL",
            27: "ROLE_BTN_ZR",
            30: "ROLE_STICK_L",
            31: "ROLE_STICK_L",
            32: "ROLE_STICK_R",
            33: "ROLE_STICK_L",
            34: "ROLE_STICK_L",
            35: "ROLE_STICK_R",
            36: "ROLE_STICK_L",
            37: "ROLE_STICK_L",
            38: "ROLE_STICK_L",
            39: "ROLE_STICK_L",
            40: "ROLE_STICK_L_CLICK",
            41: "ROLE_STICK_L_CLICK",
            42: "ROLE_STICK_L_CLICK",
            43: "ROLE_STICK_L_CLICK",
            44: "ROLE_STICK_R_CLICK",
            45: "ROLE_STICK_R_CLICK",
            83: "ROLE_BTN_A",
            84: "ROLE_BTN_B",
            85: "ROLE_BTN_X",
            86: "ROLE_BTN_Y",
            93: "ROLE_BTN_A",
            94: "ROLE_BTN_B",
            95: "ROLE_BTN_X",
            96: "ROLE_BTN_Y",
        }
        return cell_map.get(idx, "ROLE_UNKNOWN")

    if n == "button icon0030":
        return "ROLE_BTN_SR"
    if n == "button icon0031":
        return "ROLE_BTN_SL"
    if n == "button icon0032":
        return "ROLE_BTN_ZR"
    if n == "button icon0034":
        return "ROLE_BTN_R"
    if n == "button icon0036":
        return "ROLE_BTN_Y"
    if n == "button icon0037":
        return "ROLE_BTN_X"
    if n == "button icon0035":
        return "ROLE_BTN_L"
    if n == "button icon0038":
        return "ROLE_BTN_B"
    if n == "button icon0039":
        return "ROLE_BTN_A"
    if n == "button iconsl":
        return "ROLE_BTN_SL"
    if n == "button icon0008":
        return "ROLE_BTN_A"
    if n == "button icon0008 - copy (2)":
        return "ROLE_BTN_B"

    if "pp_line_" in n:
        return "ROLE_UNKNOWN"
    if n.endswith("_back") or n.endswith("_mid"):
        return "ROLE_UNKNOWN"

    if "up" in n and "button" in n:
        return "ROLE_DPAD_UP"
    if "down" in n and "button" in n:
        return "ROLE_DPAD_DOWN"
    if "left" in n and "button" in n:
        return "ROLE_DPAD_LEFT"
    if "right" in n and "button" in n:
        return "ROLE_DPAD_RIGHT"
    if "stick" in n:
        return "ROLE_STICK_R" if "_r" in n or "right" in n else "ROLE_STICK_L"
    if "handheld" in n:
        return "ROLE_CTRL_BODY_HANDHELD"
    if "procon" in n:
        return "ROLE_CTRL_BODY_PRO"
    if "jc_pair" in n or "pair" in n:
        return "ROLE_CTRL_BODY_PAIR"
    if "single" in n or "jc_l" in n or "jc_r" in n or "joycon_l" in n or "joycon_r" in n:
        return "ROLE_CTRL_BODY_SINGLE"
    if "arrow_l" in n:
        return "ROLE_ARROW_L"
    if "arrow_r" in n:
        return "ROLE_ARROW_R"
    return "ROLE_UNKNOWN"


def write_header(
    out_path: str, textures: Dict[int, dict], matched_sprites: List[dict]
) -> None:
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    emitted_sprites = []
    for s in matched_sprites:
        role = classify_sprite_role(s["name"])
        if role != "ROLE_UNKNOWN":
            emitted_sprites.append((s, role))

    used_pids = {s["tex_path_id"] for s, _ in emitted_sprites}
    sorted_tex = sorted(
        (t for t in textures.values() if t["path_id"] in used_pids),
        key=lambda t: (t["name"], t["path_id"]),
    )
    tex_index = {t["path_id"]: i for i, t in enumerate(sorted_tex)}

    roles = [
        "ROLE_UNKNOWN = 0",
        "ROLE_BTN_A",
        "ROLE_BTN_B",
        "ROLE_BTN_X",
        "ROLE_BTN_Y",
        "ROLE_BTN_L",
        "ROLE_BTN_R",
        "ROLE_BTN_ZL",
        "ROLE_BTN_ZR",
        "ROLE_BTN_SL",
        "ROLE_BTN_SR",
        "ROLE_BTN_PLUS",
        "ROLE_BTN_MINUS",
        "ROLE_DPAD_UP",
        "ROLE_DPAD_DOWN",
        "ROLE_DPAD_LEFT",
        "ROLE_DPAD_RIGHT",
        "ROLE_STICK_L",
        "ROLE_STICK_R",
        "ROLE_STICK_L_CLICK",
        "ROLE_STICK_R_CLICK",
        "ROLE_CTRL_BODY_SINGLE",
        "ROLE_CTRL_BODY_PAIR",
        "ROLE_CTRL_BODY_PRO",
        "ROLE_CTRL_BODY_HANDHELD",
        "ROLE_ARROW_L",
        "ROLE_ARROW_R",
        "ROLE_BTN_GENERIC",
    ]

    lines = [
        "// Auto-generated by tools/inspect_unity_atlases.py — DO NOT EDIT.",
        "// Contains ONLY non-copyrighted metadata (dimensions, NVN format,",
        "// 64-bit FNV-1a hashes of level-0 data, bottom-left sprite rects, IconRole).",
        "#ifndef NVN_CONTROLLER_ATLAS_MAP_H",
        "#define NVN_CONTROLLER_ATLAS_MAP_H",
        "",
        "#include <stdint.h>",
        "",
        "typedef enum {",
    ]
    for r in roles:
        lines.append(f"    {r},")
    lines.extend([
        "} IconRole;",
        "",
        "typedef struct {",
        "    uint16_t width;",
        "    uint16_t height;",
        "    uint32_t nvn_format;",
        "    uint64_t level0_fnv1a_64;",
        "} ControllerAtlasMeta;",
        "",
        "typedef struct {",
        "    uint16_t atlas_index;",
        "    uint16_t x;",
        "    uint16_t y;",
        "    uint16_t w;",
        "    uint16_t h;",
        "    IconRole role;",
        "} ControllerSpriteRect;",
        "",
        f"#define CONTROLLER_ATLAS_COUNT {len(sorted_tex)}",
        "static const ControllerAtlasMeta kControllerAtlases[CONTROLLER_ATLAS_COUNT] = {",
    ])
    for t in sorted_tex:
        lines.append(
            f"    {{ {t['width']}u, {t['height']}u, 0x{t['nvn_fmt']:02X}u, "
            f"0x{t['fnv1a_64']:016X}ULL }},"
        )

    lines.extend([
        "};",
        "",
        f"#define CONTROLLER_SPRITE_RECT_COUNT {len(emitted_sprites)}",
        "static const ControllerSpriteRect kControllerSpriteRects[CONTROLLER_SPRITE_RECT_COUNT] = {",
    ])
    seen_rects = set()
    for s, role in sorted(emitted_sprites, key=lambda x: (tex_index[x[0]["tex_path_id"]], x[0]["name"])):
        idx = tex_index[s["tex_path_id"]]
        rx = int(round(s["rect_x"]))
        raw_y = max(0, int(round(s["rect_y"])))
        rw = int(round(s["rect_w"]))
        rh = int(round(s["rect_h"]))
        key = (idx, rx, raw_y, rw, rh)
        assert key not in seen_rects, f"Duplicate sprite rect: {key} ({s['name']})"
        seen_rects.add(key)
        lines.append(
            f"    {{ {idx}u, {rx}u, {raw_y}u, {rw}u, {rh}u, {role} }},"
        )
    lines.extend([
        "};",
        "",
        "#endif // NVN_CONTROLLER_ATLAS_MAP_H",
        "",
    ])

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument(
        "--assets",
        default="extracted/romfs/Data/resources.assets",
        help="Path to Unity resources.assets",
    )
    ap.add_argument(
        "--out",
        default="runtime/nvn/controller_atlas_map.h",
        help="Output C header path",
    )
    ap.add_argument("--list-only", action="store_true", help="Print matches only")
    args = ap.parse_args()

    resource_dir = os.path.dirname(args.assets)
    data, objects = parse_assets(args.assets)

    patterns = [re.compile(p) for p in TARGET_TEXTURE_PATTERNS]
    textures: Dict[int, dict] = {}
    all_textures: Dict[int, dict] = {}
    sprites: List[dict] = []

    for path_id, class_id, offset, size in objects:
        if class_id == 28:  # Texture2D
            tex = parse_texture2d(data, offset, size, resource_dir, compute_hash=False)
            tex["path_id"] = path_id
            all_textures[path_id] = tex
            if any(p.search(tex["name"]) for p in patterns):
                tex = parse_texture2d(data, offset, size, resource_dir, compute_hash=True)
                tex["path_id"] = path_id
                textures[path_id] = tex
        elif class_id == 213:  # Sprite
            sp = parse_sprite(data, offset)
            sp["path_id"] = path_id
            sprites.append(sp)

    print(f"Total Texture2D: {len(all_textures)}, Matched: {len(textures)}")
    for pid, tex in sorted(textures.items(), key=lambda kv: kv[1]["name"]):
        print(
            f"  [{pid}] {tex['name']} {tex['width']}x{tex['height']} "
            f"{tex['nvn_name']} (0x{tex['nvn_fmt']:02x}) "
            f"l0={tex['l0_size']} hash=0x{tex['fnv1a_64']:016x}"
        )

    matched_sprites = [s for s in sprites if s["tex_path_id"] in textures]
    print(f"Total Sprites: {len(sprites)}, Matched to target textures: {len(matched_sprites)}")

    if args.list_only:
        for s in sorted(matched_sprites, key=lambda x: (x["tex_path_id"], x["name"])):
            tex = textures[s["tex_path_id"]]
            tl_y = tex["height"] - s["rect_y"] - s["rect_h"]
            print(
                f"  Sprite '{s['name']}' -> {tex['name']} "
                f"rect=({s['rect_x']:.0f}, {tl_y:.0f}, {s['rect_w']:.0f}, {s['rect_h']:.0f})"
            )
    else:
        write_header(args.out, textures, matched_sprites)
        print(f"Wrote {args.out} ({len(textures)} atlases, {len(matched_sprites)} sprite rects)")

    return 0


if __name__ == "__main__":
    sys.exit(main())
