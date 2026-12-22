"""Binary patches applied during Snipperclips Plus v1.1.0 code generation."""

PATCHES = {}


def table(sites):
    return {}


_MODULE_PATCHES = {
    ('sdk', 'e8486fb9dff8295a'): {
        # nnmem_nlib_debug_break: ignore udf trap so boot continues.
        0x73db8: lambda _m, _a: '    return;\n',
    },
    ('subsdk3', '8afe48042b1ba5cf'): {
        # Force nested copy-query return to success.
        0x397c8: lambda _m, _a: '    c->x[20] = 0;\n',
        # Populate expected tag before vector scan.
        0x8fddc: lambda _m, _a: (
            '    *(uint32_t *)((uintptr_t)c->x[21] + 0x68) = 9;\n'
            '    { uint64_t ea = c->x[21] + 0x8ull; uint64_t v = LD32(ea); c->x[8] = (uint64_t)(v); }\n'
        ),
    },
}


def module_patches(name, build_id, base):
    """Return {guest_addr: patch_fn} for a known module (name, build_id)."""
    key = (name, (build_id or '')[:16])
    offs = _MODULE_PATCHES.get(key)
    if not offs:
        return {}
    return {base + off: fn for off, fn in offs.items()}
