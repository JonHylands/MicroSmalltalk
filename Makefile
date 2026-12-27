CC ?= cc
WARN = -std=gnu11 -Wall -Wextra -Wshadow -Wstrict-prototypes -Werror
CORE = src/objmem.c src/interp.c src/prims.c src/compiler.c src/print.c src/prelude.c src/bootstrap.c

all: build/mst

build/mst: $(CORE) src/main_linux.c src/vm.h Makefile
	@mkdir -p build
	$(CC) $(WARN) -O2 -g $(CORE) src/main_linux.c -o $@

build/test_vm: $(CORE) tests/test_vm.c src/vm.h Makefile
	@mkdir -p build
	$(CC) $(WARN) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $(CORE) tests/test_vm.c -o $@

test: build/test_vm
	./build/test_vm

clean:
	rm -rf build

.PHONY: all test clean
