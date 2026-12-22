#include "tests/harness/pc_test.h"
#include "runtime/nvn/vulkan/exec/internal.h"
#include "runtime/nvn/vulkan/exec_feedback.h"
#include "runtime/nvn/vulkan/shaders.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Minimal globals required by exec_feedback.c and spirv.c
VkG g_vk = {0};
ExecState st = {0};

void plat_log(const char *fmt, ...) { (void)fmt; }
void rt_fatal_trace(void) { abort(); }

static char g_cache_dir[256] = {0};

const char *vk_cache_dir_id(const char *id) {
    (void)id;
    return "test_spirv_id";
}

void vk_cache_path(char *out, size_t n, const char *name) {
    snprintf(out, n, "%s/%s", g_cache_dir, name);
}

static void mkdir_p(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

// ---- exec_feedback.c tests ----

PC_TEST_FORK(gfx_audio, feedback_same_image_modes) {
    // Default (non-Mali, PAPERCUT_VK_SNAP_BY_OBJECT unset -> by_obj = 1)
    unsetenv("PAPERCUT_VK_SNAP_BY_OBJECT");
    g_vk.is_mali = false;

    NvnTexture t1 = {.backend = (void *)(uintptr_t)0x1111};
    NvnTexture t2 = {.backend = (void *)(uintptr_t)0x1111};
    NvnTexture t3 = {.backend = (void *)(uintptr_t)0x2222};
    NvnTexture t_null = {.backend = NULL};

    PC_ASSERT(feedback_same_image(&t1, &t1), "same pointer is always true");
    PC_ASSERT(!feedback_same_image(&t1, &t2), "by_obj=1: different ptr with same backend is false");
    PC_ASSERT(!feedback_same_image(&t1, &t3), "different backend is false");
    PC_ASSERT(!feedback_same_image(&t1, NULL), "null b is false");
    PC_ASSERT(!feedback_same_image(NULL, &t1), "null a is false");
    PC_ASSERT(feedback_same_image(NULL, NULL), "NULL == NULL is true");
    PC_ASSERT(!feedback_same_image(&t_null, &t2), "null backend is false");
}

PC_TEST_FORK(gfx_audio, feedback_same_image_by_object_zero) {
    setenv("PAPERCUT_VK_SNAP_BY_OBJECT", "0", 1);
    g_vk.is_mali = false;

    NvnTexture t1 = {.backend = (void *)(uintptr_t)0x1111};
    NvnTexture t2 = {.backend = (void *)(uintptr_t)0x1111};
    NvnTexture t3 = {.backend = (void *)(uintptr_t)0x2222};

    PC_ASSERT(feedback_same_image(&t1, &t1), "same pointer is true");
    PC_ASSERT(feedback_same_image(&t1, &t2), "by_obj=0: different ptr same backend is true");
    PC_ASSERT(!feedback_same_image(&t1, &t3), "different backend is false");
}

PC_TEST(gfx_audio, feedback_is_attachment_and_draw_writes_color) {
    NvnTexture depth = {.backend = (void *)(uintptr_t)0xD000};
    NvnTexture c0 = {.backend = (void *)(uintptr_t)0xC000};
    NvnTexture c1 = {.backend = (void *)(uintptr_t)0xC001};
    NvnTexture other = {.backend = (void *)(uintptr_t)0x9999};

    st.rt.depth = &depth;
    st.rt.ncolor = 2;
    st.rt.color[0] = &c0;
    st.rt.color[1] = &c1;

    PC_ASSERT(!feedback_is_attachment(NULL, 0), "NULL texture is not attachment");
    PC_ASSERT(feedback_is_attachment(&depth, 0xFF), "depth is attachment regardless of det_draw");
    PC_ASSERT(feedback_is_attachment(&c0, 0x00), "c0 is attachment when det_draw bit 0 clear");
    PC_ASSERT(!feedback_is_attachment(&c0, 0x01), "c0 skipped when det_draw bit 0 set");
    PC_ASSERT(feedback_is_attachment(&c1, 0x01), "c1 still attachment when det_draw bit 0 set");
    PC_ASSERT(!feedback_is_attachment(&c1, 0x02), "c1 skipped when det_draw bit 1 set");
    PC_ASSERT(!feedback_is_attachment(&other, 0x00), "unrelated texture is not attachment");

    // feedback_draw_writes_color across all 8 MRT slots
    for (int i = 0; i < 8; i++) {
        uint32_t out_i = 0xFu << (i * 4);
        uint32_t ch_i = 0x5u << (i * 4);
        PC_ASSERT(feedback_draw_writes_color(out_i, ch_i, i), "both out and channel non-zero");
        PC_ASSERT(!feedback_draw_writes_color(0u, ch_i, i), "zero out_mask returns false");
        PC_ASSERT(!feedback_draw_writes_color(out_i, 0u, i), "zero channel_mask returns false");
        if (i > 0) {
            PC_ASSERT(!feedback_draw_writes_color(out_i, ch_i, i - 1), "adjacent slot is false");
        }
    }

    st.rt.depth = NULL;
    st.rt.ncolor = 0;
}

// ---- spirv.c tests ----

static bool spirv_has_nocontraction(const uint32_t *spv, size_t nwords) {
    // OpDecorate = 71, Decoration::NoContraction = 42
    for (size_t i = 5; i < nwords;) {
        uint32_t wc = spv[i] >> 16;
        uint32_t op = spv[i] & 0xFFFF;
        if (!wc || i + wc > nwords) break;
        if (op == 71 && wc >= 3 && spv[i + 2] == 42) return true;
        i += wc;
    }
    return false;
}

PC_TEST_FORK(gfx_audio, spirv_compile_nocontraction_and_cache) {
    char tmpl[] = "/tmp/pc_spirv_test_XXXXXX";
    char *dir = mkdtemp(tmpl);
    PC_ASSERT(dir != NULL, "mkdtemp");
    snprintf(g_cache_dir, sizeof(g_cache_dir), "%s", dir);
    char sub[512];
    snprintf(sub, sizeof(sub), "%s/spirv/test_spirv_id", g_cache_dir);
    mkdir_p(sub);

    PC_ASSERT(vk_spirv_id() != NULL && vk_spirv_id()[0] != '\0', "vk_spirv_id non-empty");
    vk_shaders_init();
    vk_spirv_optimize_fragments(false);

    const char *vs_src =
        "#version 450\n"
        "layout(location = 0) in vec3 pos;\n"
        "void main() {\n"
        "    vec4 p = vec4(pos, 1.0);\n"
        "    gl_Position = p * 2.0 + vec4(0.5);\n"
        "}\n";
    const char *fs_src =
        "#version 450\n"
        "layout(location = 0) out vec4 fragColor;\n"
        "void main() { fragColor = vec4(1.0, 0.0, 0.0, 1.0); }\n";
    const char *cs_src =
        "#version 450\n"
        "layout(local_size_x = 1) in;\n"
        "layout(std430, binding = 0) buffer Buf { float x[]; };\n"
        "void main() { x[gl_GlobalInvocationID.x] += 1.0; }\n";

    // Vertex: compile (cache miss -> 1), verify NoContraction decoration, then cache hit (0)
    PC_EQ_INT(vk_spirv_ensure(vs_src, STAGE_VERTEX), 1, "vertex cache miss compiles");
    PC_EQ_INT(vk_spirv_ensure(vs_src, STAGE_VERTEX), 0, "vertex cache hit");

    size_t nwords = 0;
    uint32_t *vs_spv = vk_glsl_to_spirv(vs_src, STAGE_VERTEX, "test_vs", &nwords);
    PC_ASSERT(vs_spv != NULL && nwords > 5, "vertex SPIR-V compiled");
    PC_EQ_HEX(vs_spv[0], 0x07230203u, "SPIR-V magic");
    PC_ASSERT(spirv_has_nocontraction(vs_spv, nwords), "vertex SPIR-V has NoContraction");
    free(vs_spv);

    // Fragment & compute
    uint32_t *fs_spv = vk_glsl_to_spirv(fs_src, STAGE_FRAGMENT, "test_fs", &nwords);
    PC_ASSERT(fs_spv != NULL && nwords > 5, "fragment SPIR-V compiled");
    PC_EQ_HEX(fs_spv[0], 0x07230203u, "fragment SPIR-V magic");
    free(fs_spv);

    uint32_t *cs_spv = vk_glsl_to_spirv(cs_src, STAGE_COMPUTE, "test_cs", &nwords);
    PC_ASSERT(cs_spv != NULL && nwords > 5, "compute SPIR-V compiled");
    PC_EQ_HEX(cs_spv[0], 0x07230203u, "compute SPIR-V magic");
    free(cs_spv);

    // Invalid GLSL returns NULL and -1 from vk_spirv_ensure
    const char *bad_src = "#version 450\nvoid main() { syntax_error_here }\n";
    PC_EQ_INT(vk_spirv_ensure(bad_src, STAGE_FRAGMENT), -1, "invalid GLSL ensure == -1");
    PC_ASSERT(vk_glsl_to_spirv(bad_src, STAGE_FRAGMENT, "bad_fs", &nwords) == NULL, "invalid GLSL returns NULL");

    // Corrupt .spz file recovery: overwrite cached .spz with garbage, vk_glsl_to_spirv must recompile
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "for f in %s/spirv/test_spirv_id/*.spz; do printf 'CORRUPT_SPZ_DATA' > \"$f\"; done",
             g_cache_dir);
    PC_EQ_INT(system(cmd), 0, "corrupt spz files");

    uint32_t *fs_recovered = vk_glsl_to_spirv(fs_src, STAGE_FRAGMENT, "test_fs_recover", &nwords);
    PC_ASSERT(fs_recovered != NULL && nwords > 5, "corrupt .spz recovered by recompiling");
    PC_EQ_HEX(fs_recovered[0], 0x07230203u, "recovered SPIR-V magic");
    free(fs_recovered);

    snprintf(cmd, sizeof(cmd), "rm -rf %s", g_cache_dir);
    (void)system(cmd);
}

PC_MAIN()
