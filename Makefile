PYTHON ?= $(if $(wildcard tools/venv/bin/python),tools/venv/bin/python,python3)
GEN ?= generated
CC = clang
CFLAGS ?= -O1 -g
# Unit tests link individual runtime files: compile probe hooks out so they need no runtime-wide stubs.
TRACE_OFF = -DPAPERCUT_TRACE=0
SDL3_CFLAGS := $(shell pkg-config --cflags sdl3 2>/dev/null)
SDL3_LIBS := $(shell pkg-config --libs sdl3 2>/dev/null)

RUNTIME_SOURCES = runtime/main.c runtime/loader.c runtime/dispatch.c runtime/gamelib.c \
	runtime/kernel.c runtime/ksync.c runtime/ipc.c runtime/prof_stub.c runtime/boot_stubs.c \
	runtime/hle/setjmp.c runtime/services/vi.c runtime/services/am.c runtime/services/fs.c \
	runtime/services/hid.c runtime/services/nvdrv.c runtime/services/audio.c runtime/services/set.c \
	runtime/frame.c runtime/real_frame.c runtime/ui_synthetic.c runtime/romfs_image.c runtime/platform/linux.c \
	runtime/hle/binder.c runtime/trace.c
RUNTIME_LIBS = -ldl -lpthread -lm $(SDL3_LIBS)
GAME_C_SOURCES := $(shell find $(GEN) -type f -name '*.c' 2>/dev/null | sort)
GAME_OBJECTS := $(patsubst $(GEN)/%.c,build/pcgame/%.o,$(GAME_C_SOURCES)) build/pcgame/gamelib_entry.o

.PHONY: test-layout test-imports test-lift test-gen test-runtime test-boot-stubs test-frame test-fs-service test-hid-service test-vi-service test-nvdrv-service test-audio-service test-set-service test-binder-hle test-kernel test-trace test-probe probe-scenarios test test runtime-objs papercut pcgame probe gen gen-objs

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
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -o build/test/test_fs_service tests/test_fs_service.c runtime/services/fs.c runtime/romfs_image.c
	build/test/test_fs_service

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
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_audio_service tests/test_audio_service.c runtime/services/audio.c
	build/test/test_audio_service

test-boot-stubs:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_boot_stubs tests/test_boot_stubs.c runtime/boot_stubs.c
	build/test/test_boot_stubs

test-frame:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_frame tests/test_frame.c runtime/frame.c runtime/real_frame.c
	build/test/test_frame

test-trace:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I. -Iruntime -o build/test/test_trace tests/test_trace.c runtime/trace.c
	for scenario in disabled ring counters fault; do build/test/test_trace $$scenario || exit 1; done

probe-scenarios:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I. -Iruntime -o build/test/probe_scenario tests/probe_scenario.c runtime/trace.c

test-probe:
	$(MAKE) probe-scenarios
	$(PYTHON) -m unittest tools.test_probe tools.test_probe_e2e -v

test-runtime:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -ffunction-sections -fdata-sections -Wl,--gc-sections -I. -Iruntime -o build/test/test_dispatch tests/test_dispatch.c runtime/dispatch.c
	build/test/test_dispatch
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -ffunction-sections -fdata-sections -Wl,--gc-sections -I. -Iruntime -o build/test/test_loader tests/test_loader.c runtime/loader.c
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
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c runtime/services/audio.c -o build/obj/audio.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c runtime/services/set.c -o build/obj/set.o
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -I. -Iruntime -c runtime/hle/binder.c -o build/obj/binder.o

papercut: $(RUNTIME_SOURCES)
	@mkdir -p build
	$(CC) -std=c11 -D_GNU_SOURCE $(CFLAGS) -rdynamic $(SDL3_CFLAGS) -I. -Iruntime -o build/papercut $(RUNTIME_SOURCES) $(RUNTIME_LIBS)

pcgame: build/pcgame.so

build/pcgame.so: $(GAME_OBJECTS)
	$(CC) -shared -o $@ $(GAME_OBJECTS) -lm

build/pcgame/%.o: $(GEN)/%.c runtime/gamelib.h runtime/cpu.h runtime/simd.h runtime/simd_fp.h runtime/simd_softfma.h
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -D_GNU_SOURCE -O0 -fPIC -Iruntime -I$(GEN) -c $< -o $@

build/pcgame/gamelib_entry.o: tools/gamelib_entry.c runtime/gamelib.h runtime/cpu.h
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -D_GNU_SOURCE -O0 -fPIC -Iruntime -I$(GEN) -c $< -o $@

# Bounded offscreen boot with one stable JSON report on stdout.
probe:
	$(PYTHON) probe.py

gen:
	$(PYTHON) tools/gen.py all extracted/exefs $(GEN) --no-sites --simd c

gen-objs: gen

test-binder-hle:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -I. -Iruntime -o build/test/test_binder_hle tests/test_binder_hle.c runtime/hle/binder.c runtime/dispatch.c runtime/real_frame.c
	build/test/test_binder_hle

test-kernel:
	@mkdir -p build/test
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -DSW_PROF_DISABLE -ffunction-sections -fdata-sections -Wl,--gc-sections -I. -Iruntime -o build/test/test_kernel tests/test_kernel.c runtime/kernel.c runtime/ksync.c
	build/test/test_kernel
	$(CC) -std=c11 -D_GNU_SOURCE $(TRACE_OFF) -ffunction-sections -fdata-sections -Wl,--gc-sections -I. -Iruntime -o build/test/test_ipc tests/test_ipc.c runtime/ipc.c
	build/test/test_ipc

test: test-layout test-imports test-lift test-gen test-runtime test-boot-stubs test-frame test-fs-service test-hid-service test-vi-service test-nvdrv-service test-audio-service test-set-service test-binder-hle test-kernel test-trace test-probe
