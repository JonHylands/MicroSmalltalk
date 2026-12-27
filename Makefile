CC ?= cc
WARN = -std=gnu11 -Wall -Wextra -Wshadow -Wstrict-prototypes -Werror
CORE = src/objmem.c src/gc.c src/interp.c src/prims.c src/compiler.c src/print.c src/prelude.c src/classes.c src/bootstrap.c

all: build/mst

build/mst: $(CORE) src/main_linux.c src/vm.h Makefile
	@mkdir -p build
	$(CC) $(WARN) -O2 -g $(CORE) src/main_linux.c -o $@

build/test_vm: $(CORE) tests/test_vm.c src/vm.h Makefile
	@mkdir -p build
	$(CC) $(WARN) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $(CORE) tests/test_vm.c -o $@

# Independent sections, run side by side by "make test".
SECTIONS = snippets gc changes changes-stress exhaustion snippets-stress gc-stress exhaustion-stress \
           fuzz-1 fuzz-2 fuzz-3 fuzz-4 fuzz-stress
JOBS ?= $(shell n=$$(nproc 2>/dev/null || echo 2); [ $$n -gt 10 ] && echo 10 || echo $$n)

test: build/test_vm
	@$(MAKE) --no-print-directory -k -O -j$(JOBS) $(SECTIONS:%=run-%)
	@echo "all sections passed"

run-snippets run-gc run-changes run-exhaustion: run-%: build/test_vm
	@./build/test_vm $*
run-snippets-stress run-gc-stress run-changes-stress run-exhaustion-stress: run-%-stress: build/test_vm
	@./build/test_vm $* stress
run-fuzz-stress: build/test_vm
	@./build/test_vm fuzz stress 5000 99
run-fuzz-1 run-fuzz-2 run-fuzz-3 run-fuzz-4: run-fuzz-%: build/test_vm
	@./build/test_vm fuzz normal 50000 $*

clean:
	rm -rf build

.PHONY: all test clean
