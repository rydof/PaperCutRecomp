"""Small AArch64 instruction decoder for the first synthetic lift phase."""


class Unsupported(Exception):
    pass


def lift_instruction(word, address, cpu=None):
    """Decode a representative ADD (immediate) instruction or raise Unsupported."""
    del cpu
    if ((word >> 24) & 0x1F) == 0x11:
        sf = (word >> 31) & 1
        sh = (word >> 22) & 1
        imm12 = (word >> 10) & 0xFFF
        rn = (word >> 5) & 0x1F
        rd = word & 0x1F
        if not sf:
            raise Unsupported(f"unsupported 32-bit ADD at {address:#x}: {word:#010x}")
        return {
            "kind": "add_imm",
            "sf": sf,
            "rd": rd,
            "rn": rn,
            "imm": imm12 << (12 if sh else 0),
        }
    raise Unsupported(f"unsupported instruction at {address:#x}: {word:#010x}")
