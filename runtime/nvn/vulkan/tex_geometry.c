#include "tex_geometry.h"

void tex_geometry_record(const NvnTexture *t, TexBackend *b) {
    b->src_width = t->width;
    b->src_height = t->height;
    b->src_depth = t->depth;
    b->src_levels = t->levels;
    b->src_samples = t->samples;
    b->src_target = t->target;
    b->src_format = t->format;
}

bool tex_geometry_changed(const NvnTexture *t, const TexBackend *b) {
    return b->src_width != t->width || b->src_height != t->height || b->src_depth != t->depth ||
           b->src_levels != t->levels || b->src_samples != t->samples || b->src_target != t->target ||
           b->src_format != t->format;
}

bool tex_format_is_block_compressed(const NvnTexture *t) {
    if (!t) return false;
    const FormatInfo *fi = t->layout.fmt ? t->layout.fmt : nvn_format_info(t->format);
    return fi && (fi->bw > 1 || fi->bh > 1);
}
