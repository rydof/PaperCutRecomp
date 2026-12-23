UNAME := $(shell uname -s)
ifneq ($(filter MINGW% MSYS% CYGWIN% Windows_NT,$(UNAME) $(OS)),)
PLATFORM := windows
EXE := .exe
SHLIB_EXT := .dll
GC_LDFLAGS := -Wl,--gc-sections
VULKAN_LIB := -lvulkan-1 -lwinmm -ladvapi32 -lshell32 -lgdi32 -lole32
DL_LIB :=
RDYNAMIC_FLAG :=
SHA256 := sha256sum
else ifeq ($(UNAME),Linux)
PLATFORM := linux
EXE :=
SHLIB_EXT := .so
GC_LDFLAGS := -Wl,--gc-sections
VULKAN_LIB := -lvulkan
DL_LIB := -ldl
RDYNAMIC_FLAG := -rdynamic
SHA256 := sha256sum
else
PLATFORM := macos
EXE :=
SHLIB_EXT := .dylib
GC_LDFLAGS := -Wl,-dead_strip
BREW_PREFIX := $(shell brew --prefix 2>/dev/null)
ifneq ($(BREW_PREFIX),)
CFLAGS += -I$(BREW_PREFIX)/include
VULKAN_LIB := -L$(BREW_PREFIX)/lib -lvulkan
else
VULKAN_LIB := -lvulkan
endif
DL_LIB := -ldl
RDYNAMIC_FLAG :=
SHA256 := shasum -a 256
endif

PAPERCUT_BIN = build/papercut$(EXE)
PCGAME_LIB = build/pcgame$(SHLIB_EXT)

PYTHON ?= $(if $(wildcard tools/venv/bin/python),tools/venv/bin/python,python3)
GEN ?= generated
CC = clang
CFLAGS ?= -O2 -g
NATIVE ?= 0
UNAME_M := $(shell uname -m)
ifeq ($(NATIVE),1)
ARCH_FLAGS := -march=native
else ifeq ($(UNAME_M),x86_64)
ARCH_FLAGS := -march=x86-64-v2
else
ARCH_FLAGS :=
endif
GAME_CFLAGS ?= -O2 $(ARCH_FLAGS) -fPIC -fno-strict-aliasing -fwrapv
# Unit tests link individual runtime files: compile probe hooks out so they need no runtime-wide stubs.
TRACE_OFF = -DPAPERCUT_TRACE=0
SDL3_CFLAGS := $(shell pkg-config --cflags sdl3 2>/dev/null)
SDL3_LIBS := $(shell pkg-config --libs sdl3 2>/dev/null)

RUNTIME_SOURCES = runtime/main.c runtime/loader.c runtime/dispatch.c runtime/gamelib.c \
	runtime/kernel.c runtime/ksync.c runtime/ipc.c runtime/prof_stub.c runtime/boot_stubs.c \
	runtime/hle/setjmp.c runtime/services/vi.c runtime/services/am.c runtime/services/fs.c \
	runtime/services/hid.c runtime/hid_sdl.c runtime/services/nvdrv.c runtime/services/audio.c runtime/services/set.c \
	runtime/frame.c runtime/real_frame.c runtime/ui_synthetic.c runtime/ui_backend.c runtime/romfs_image.c runtime/platform/$(PLATFORM).c \
	runtime/hle/binder.c runtime/trace.c runtime/compat/stubs.c runtime/settings.c runtime/window_size.c \
	runtime/save_editor.c runtime/perfmon.c runtime/build_progress.c
# NVN HLE + Vulkan backend, ported from PaperCutsRecomp. BOTW-only features are stubbed in runtime/compat.
NVN_SOURCES = runtime/nvn/nvn_boot.c runtime/nvn/astc.c runtime/nvn/cmdbuf.c runtime/nvn/controller_icons.c runtime/nvn/formats.c \
	runtime/nvn/objects.c runtime/nvn/output_scale.c runtime/nvn/program_bind.c runtime/nvn/tegra.c runtime/nvn/maxwell/translate.c \
	runtime/nvn/vulkan/device.c runtime/nvn/vulkan/dlss.c runtime/nvn/vulkan/exec.c runtime/nvn/vulkan/exec_copy.c \
	runtime/nvn/vulkan/exec_feedback.c runtime/nvn/vulkan/record.c runtime/nvn/vulkan/shaders.c \
	runtime/nvn/vulkan/spirv.c runtime/nvn/vulkan/textures.c runtime/nvn/vulkan/tex_geometry.c runtime/nvn/vulkan/vram.c \
	runtime/nvn/vulkan/vma.cpp
NVN_INCLUDES = -Iruntime/compat -Iruntime/nvn/vulkan
TRANSLATOR_ID := $(shell $(SHA256) runtime/nvn/maxwell/translate.c | cut -c1-16)
SPIRV_ID := $(shell $(SHA256) runtime/nvn/vulkan/spirv.c | cut -c1-16)
NVN_CFLAGS = -std=gnu11 -DSW_PROF_DISABLE -Dui_run=nvn_vk_ui_run -DTRANSLATOR_ID=\"$(TRANSLATOR_ID)\" -DSPIRV_ID=\"$(SPIRV_ID)\" $(NVN_INCLUDES)
SHADERC_LIBS := $(shell pkg-config --libs shaderc 2>/dev/null)
ifeq ($(strip $(SHADERC_LIBS)),)
SHADERC_LIBS := -lshaderc_shared
endif
RUNTIME_LIBS = $(DL_LIB) -lpthread -lm $(SDL3_LIBS) $(VULKAN_LIB) $(SHADERC_LIBS) -lz -lstdc++
GAME_C_SOURCES := $(shell find $(GEN) -type f -name '*.c' 2>/dev/null | sort)
GAME_OBJECTS := $(patsubst $(GEN)/%.c,build/pcgame/%.o,$(GAME_C_SOURCES)) build/pcgame/gamelib_entry.o

.PHONY: test-layout test-imports test-lift test-gen test-runtime test-boot-stubs test-ui-backend test-frame test-rt-save-png test-settings test-fs-service test-fs-cmd22 test-fs-cmd51 test-hid-service test-vi-service test-nvdrv-service test-audio-service test-set-service test-binder-hle test-hle-binding test-nvn-program-bind test-tex-geometry test-kernel test-trace test-probe probe-scenarios test test runtime-objs papercut pcgame probe gen gen-objs run

test-layout:
	$(PYTHON) -m unittest tools.test_nso tools.test_layout -v

test-imports:
	$(PYTHON) -m unittest tools.test_imports -v

test-lift:
	$(PYTHON) -m unittest tools.test_lift -v

test-gen:
	$(PYTHON) -m unittest tools.test_gen -v

test-fs-service:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -Iruntime/compat -o build/test/test_fs_service tests/test_fs_service.c runtime/services/fs.c runtime/romfs_image.c runtime/settings.c -lm
	build/test/test_fs_service

test-fs-cmd22:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -Iruntime/compat -o build/test/test_fs_cmd22 tests/test_fs_cmd22.c runtime/services/fs.c runtime/romfs_image.c runtime/settings.c -lm
	build/test/test_fs_cmd22

test-fs-cmd51:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -Iruntime/compat -o build/test/test_fs_cmd51 tests/test_fs_cmd51.c runtime/services/fs.c runtime/romfs_image.c runtime/settings.c -lm
	PAPERCUT_EPHEMERAL_SAVE=1 build/test/test_fs_cmd51

test-hid-service:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -o build/test/test_hid_service tests/test_hid_service.c runtime/services/hid.c
	build/test/test_hid_service

test-vi-service:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_vi_service tests/test_vi_service.c runtime/services/vi.c
	build/test/test_vi_service

test-nvdrv-service:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_nvdrv_service tests/test_nvdrv_service.c runtime/services/nvdrv.c
	build/test/test_nvdrv_service

test-set-service:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_set_service tests/test_set_service.c runtime/services/set.c
	build/test/test_set_service

test-audio-service:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -DPAPERCUT_AUDIO_NO_SDL -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_audio_service tests/test_audio_service.c runtime/services/audio.c
	build/test/test_audio_service

test-boot-stubs:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_boot_stubs tests/test_boot_stubs.c runtime/boot_stubs.c
	build/test/test_boot_stubs

test-ui-backend:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_ui_backend tests/test_ui_backend.c runtime/ui_backend.c
	build/test/test_ui_backend

test-frame:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_frame tests/test_frame.c runtime/frame.c runtime/real_frame.c
	build/test/test_frame

test-rt-save-png:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -ffunction-sections -fdata-sections $(GC_LDFLAGS) -I. -Iruntime -o build/test/test_rt_save_png tests/test_rt_save_png.c runtime/compat/stubs.c runtime/real_frame.c
	build/test/test_rt_save_png

test-output-scale:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -ffunction-sections -fdata-sections $(GC_LDFLAGS) -I. -Iruntime -o build/test/test_output_scale tests/test_output_scale.c runtime/nvn/output_scale.c runtime/compat/stubs.c runtime/real_frame.c -lm
	build/test/test_output_scale

test-trace:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_trace tests/test_trace.c runtime/trace.c
	for scenario in disabled ring counters fault; do build/test/test_trace $$scenario || exit 1; done

probe-scenarios:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I. -Iruntime -o build/test/probe_scenario.$$$$ tests/probe_scenario.c runtime/trace.c && \
	mv -f build/test/probe_scenario.$$$$ build/test/probe_scenario  # (in one step: tests running at the same time launch it)

test-probe:
	$(MAKE) probe-scenarios
	$(PYTHON) -m unittest tools.test_probe tools.test_probe_e2e -v

test-runtime:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -ffunction-sections -fdata-sections $(GC_LDFLAGS) -I. -Iruntime -o build/test/test_dispatch tests/test_dispatch.c runtime/dispatch.c runtime/ui_backend.c
	build/test/test_dispatch
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -ffunction-sections -fdata-sections $(GC_LDFLAGS) -I. -Iruntime -o build/test/test_loader tests/test_loader.c runtime/loader.c
	build/test/test_loader
	$(MAKE) test-fs-service

runtime-objs:
	@mkdir -p build/obj
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -c runtime/dispatch.c -o build/obj/dispatch.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -c runtime/loader.c -o build/obj/loader.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -c runtime/kernel.c -o build/obj/kernel.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -c runtime/ipc.c -o build/obj/ipc.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -c runtime/services/fs.c -o build/obj/fs.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -c runtime/romfs_image.c -o build/obj/romfs_image.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -c runtime/services/hid.c -o build/obj/hid.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c runtime/services/vi.c -o build/obj/vi.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c runtime/services/nvdrv.c -o build/obj/nvdrv.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) $(SDL3_CFLAGS) -I. -Iruntime -c runtime/services/audio.c -o build/obj/audio.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c runtime/services/set.c -o build/obj/set.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c runtime/hle/binder.c -o build/obj/binder.o

build/nvn/%.o: runtime/nvn/%.c runtime/nvn/nvn.h
	@mkdir -p $(dir $@)
	$(CC) $(NVN_CFLAGS) -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c $< -o $@

build/nvn/controller_icons.o: runtime/nvn/controller_atlas_map.h runtime/nvn/controller_icons.h

build/nvn/vulkan/vma.o: runtime/nvn/vulkan/vma.cpp
	@mkdir -p $(dir $@)
	clang++ -std=c++17 -Wno-nullability-completeness $(NVN_INCLUDES) -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c $< -o $@

FFX := third_party/FidelityFX
FFX_SRC := $(FFX)/sdk/src/components/fsr3upscaler/ffx_fsr3upscaler.cpp $(FFX)/sdk/src/backends/vk/ffx_vk.cpp \
	$(wildcard $(FFX)/sdk/src/shared/*.cpp)
FFX_OBJ := $(patsubst $(FFX)/sdk/src/%.cpp,build/ffx/%.o,$(FFX_SRC))
FFX_INC := -I$(FFX)/sdk/include -I$(FFX)/sdk/src/components -I$(FFX)/sdk/src/shared -I$(FFX)/sdk/src/backends/shared

build/ffx/%.o: $(FFX)/sdk/src/%.cpp $(FFX)/ffx_compat.h
	@mkdir -p $(dir $@)
	clang++ -O2 -g -std=c++17 -w -include $(FFX)/ffx_compat.h $(FFX_INC) -I$(FFX)/sdk/include/FidelityFX/gpu -c $< -o $@

ifneq ($(PLATFORM),macos)
PAPERCUT_FSR3 := 1
build/nvn/vulkan/fsr3.o: runtime/nvn/vulkan/fsr3.cpp $(FFX)/ffx_compat.h
	@mkdir -p $(dir $@)
	clang++ -std=c++17 -DPAPERCUT_FSR3=1 -include $(FFX)/ffx_compat.h $(FFX_INC) -I$(FFX)/spirv $(NVN_INCLUDES) -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c $< -o $@
NVN_OBJECTS := $(patsubst runtime/nvn/%.c,build/nvn/%.o,$(filter %.c,$(NVN_SOURCES))) build/nvn/vulkan/vma.o build/nvn/vulkan/fsr3.o $(FFX_OBJ)
else
build/nvn/vulkan/fsr3.o: runtime/nvn/vulkan/fsr3.cpp
	@mkdir -p $(dir $@)
	clang++ -std=c++17 $(NVN_INCLUDES) -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c $< -o $@
NVN_OBJECTS := $(patsubst runtime/nvn/%.c,build/nvn/%.o,$(filter %.c,$(NVN_SOURCES))) build/nvn/vulkan/vma.o build/nvn/vulkan/fsr3.o
endif

UI_CXX_SOURCES = third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp \
	third_party/imgui/imgui_tables.cpp third_party/imgui/imgui_widgets.cpp \
	third_party/imgui/backends/imgui_impl_vulkan.cpp \
	runtime/nvn/vulkan/imgui_glue.cpp runtime/ui/paper_theme.cpp runtime/ui/ui_menu.cpp \
	runtime/ui/launcher.cpp
UI_CXX_OBJECTS = $(patsubst %.cpp,build/ui/%.o,$(UI_CXX_SOURCES))

build/ui/%.o: %.cpp
	@mkdir -p $(dir $@)
	clang++ -std=c++17 $(CFLAGS) $(SDL3_CFLAGS) $(NVN_INCLUDES) -I. -Iruntime -Ithird_party/imgui -Ithird_party/imgui/backends -c $< -o $@

papercut: $(PAPERCUT_BIN)

$(PAPERCUT_BIN): $(RUNTIME_SOURCES) $(NVN_OBJECTS) $(UI_CXX_OBJECTS)
	@mkdir -p build
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) $(RDYNAMIC_FLAG) $(SDL3_CFLAGS) -I. -Iruntime -o $(PAPERCUT_BIN) $(RUNTIME_SOURCES) $(NVN_OBJECTS) $(UI_CXX_OBJECTS) $(RUNTIME_LIBS)

run: papercut pcgame
	PAPERCUT_NVN_UI=1 $(PAPERCUT_BIN)

launcher: papercut
	PAPERCUT_NVN_UI=1 $(PAPERCUT_BIN) --launcher

pcgame: $(PCGAME_LIB)

$(PCGAME_LIB): $(GAME_OBJECTS)
	$(CC) -shared -o $@ $(GAME_OBJECTS) -lm
	@awk '/#define PCGAME_ABI/{print $$3}' runtime/gamelib.h > $(dir $@)pcgame.abi

build/pcgame/%.o: $(GEN)/%.c runtime/gamelib.h runtime/cpu.h runtime/simd.h runtime/simd_fp.h runtime/simd_softfma.h
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -D_GNU_SOURCE $(GAME_CFLAGS) -Iruntime -I$(GEN) -c $< -o $@

build/pcgame/gamelib_entry.o: tools/gamelib_entry.c runtime/gamelib.h runtime/cpu.h
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -D_GNU_SOURCE $(GAME_CFLAGS) -Iruntime -I$(GEN) -c $< -o $@

# Bounded offscreen boot with one stable JSON report on stdout.
probe:
	$(PYTHON) probe.py

gen:
	$(PYTHON) tools/gen.py all extracted/exefs $(GEN) --no-sites --simd c

gen-objs: gen

test-binder-hle:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -ffunction-sections -fdata-sections $(GC_LDFLAGS) -I. -Iruntime -o build/test/test_binder_hle tests/test_binder_hle.c runtime/hle/binder.c runtime/dispatch.c runtime/ui_backend.c runtime/real_frame.c runtime/trace.c
	build/test/test_binder_hle

test-hle-binding:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_hle_binding tests/test_hle_binding.c runtime/dispatch.c runtime/ui_backend.c
	build/test/test_hle_binding

test-nvn-program-bind:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_nvn_program_bind tests/test_nvn_program_bind.c runtime/nvn/program_bind.c
	build/test/test_nvn_program_bind

test-tex-geometry:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -Iruntime/compat -Iruntime/nvn/vulkan $(shell pkg-config --cflags sdl3 2>/dev/null) -o build/test/test_tex_geometry tests/test_tex_geometry.c runtime/nvn/vulkan/tex_geometry.c runtime/nvn/formats.c
	build/test/test_tex_geometry

test-kernel:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -DSW_PROF_DISABLE -ffunction-sections -fdata-sections $(GC_LDFLAGS) -I. -Iruntime -o build/test/test_kernel tests/test_kernel.c runtime/kernel.c runtime/ksync.c
	build/test/test_kernel
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -ffunction-sections -fdata-sections $(GC_LDFLAGS) -I. -Iruntime -o build/test/test_ipc tests/test_ipc.c runtime/ipc.c
	build/test/test_ipc

test-settings:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -Iruntime/compat -o build/test/test_settings tests/test_settings.c runtime/settings.c -lm
	build/test/test_settings

test-hid-remap:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) $(SDL3_CFLAGS) -I. -Iruntime -Iruntime/compat -o build/test/test_hid_remap tests/test_hid_remap.c runtime/hid_sdl.c runtime/settings.c $(SDL3_LIBS) -lm
	build/test/test_hid_remap

test-controller-icons:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -Iruntime/compat -o build/test/test_controller_icons tests/test_controller_icons.c runtime/nvn/controller_icons.c runtime/settings.c -lm
	build/test/test_controller_icons

test-launcher-cli: papercut
	$(PYTHON) -m unittest tests.test_launcher_cli -v

test-save-editor:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -Iruntime/compat -o build/test/test_save_editor tests/test_save_editor.c runtime/save_editor.c
	build/test/test_save_editor

test-perfmon:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -Iruntime/compat -o build/test/test_perfmon tests/test_perfmon.c runtime/perfmon.c -lpthread -lm
	build/test/test_perfmon

test: test-layout test-imports test-lift test-gen test-runtime test-boot-stubs test-ui-backend test-frame test-rt-save-png test-output-scale test-settings test-hid-remap test-controller-icons test-fs-service test-fs-cmd22 test-fs-cmd51 test-hid-service test-vi-service test-nvdrv-service test-audio-service test-set-service test-binder-hle test-hle-binding test-nvn-program-bind test-tex-geometry test-kernel test-trace test-probe test-launcher-cli test-save-editor test-perfmon
