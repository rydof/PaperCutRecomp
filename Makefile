PYTHON ?= python3
GEN ?= generated
CC ?= clang

.PHONY: test-layout test-imports test-lift test-gen test-runtime test-kernel test test runtime-objs papercut probe gen gen-objs

test-layout:
	$(PYTHON) -m unittest tools.test_nso tools.test_layout -v

test-imports:
	$(PYTHON) -m unittest tools.test_imports -v

test-lift:
	$(PYTHON) -m unittest tools.test_lift -v

test-gen:
	$(PYTHON) -m unittest tools.test_gen -v

gen:
	$(PYTHON) tools/gen.py extracted/exefs $(GEN)

gen-objs: gen

test-runtime:
	@mkdir -p build/test
	$(CC) -std=c11 -Wall -Wextra -I. -o build/test/test_dispatch tests/test_dispatch.c runtime/dispatch.c
	build/test/test_dispatch
	$(CC) -std=c11 -Wall -Wextra -I. -o build/test/test_loader tests/test_loader.c runtime/loader.c
	build/test/test_loader

runtime-objs:
	@mkdir -p build/obj
	$(CC) -std=c11 -Wall -Wextra -I. -c runtime/dispatch.c -o build/obj/dispatch.o
	$(CC) -std=c11 -Wall -Wextra -I. -c runtime/loader.c -o build/obj/loader.o
	$(CC) -std=c11 -Wall -Wextra -I. -c runtime/kernel.c -o build/obj/kernel.o
	$(CC) -std=c11 -Wall -Wextra -I. -c runtime/ipc.c -o build/obj/ipc.o

test-kernel:
	@mkdir -p build/test
	$(CC) -std=c11 -Wall -Wextra -I. -o build/test/test_kernel tests/test_kernel.c runtime/kernel.c
	build/test/test_kernel
	$(CC) -std=c11 -Wall -Wextra -I. -o build/test/test_ipc tests/test_ipc.c runtime/ipc.c
	build/test/test_ipc

test: test-layout test-imports test-lift test-gen test-runtime test-kernel

papercut: runtime/main.c runtime/kernel.c runtime/ipc.c runtime/dispatch.c runtime/loader.c
	@mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -I. -o build/papercut runtime/main.c runtime/kernel.c runtime/ipc.c runtime/dispatch.c runtime/loader.c

probe: papercut
	build/papercut --probe
