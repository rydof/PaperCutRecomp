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
