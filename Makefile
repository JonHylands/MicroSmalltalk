CC ?= cc
WARN = -std=gnu11 -Wall -Wextra -Wshadow -Wstrict-prototypes -Werror -pthread
# The VM itself, as it runs on a chip
CORE = src/objmem.c src/gc.c src/interp.c src/process.c src/exceptions.c src/prims.c src/compiler.c src/print.c src/classes.c src/floats.c src/image.c src/api.c src/link.c src/debug.c src/i2c.c src/table.c
# The pretend hardware used on Linux
HAL = src/hal_linux.c
# Added on the host, to build images
HOST = src/bootstrap.c tools/build.c tools/device.c
HEADERS = src/vm.h src/link.h src/hal.h src/i2c.h src/table.h src/hal_linux.h tools/build.h tools/device.h
LIB = $(sort $(wildcard lib/*.st))
SANITIZE = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all

all: build/mst build/mstlink build/legs.img build/blink.img build/imu.img build/bno085.img build/bioloid.img build/range.img build/crawler.img

build/mstc: $(CORE) $(HAL) $(HOST) tools/mstc.c $(HEADERS) Makefile
	@mkdir -p build
	$(CC) $(WARN) -O2 -g $(CORE) $(HAL) $(HOST) tools/mstc.c -o $@ -lm

# The firmware image: the base classes, ready to run from flash
build/base.img: build/mstc $(LIB)
	./build/mstc -o $@ $(LIB)
build/base_image.c: build/mstc $(LIB)
	@./build/mstc -c -o $@ $(LIB) > /dev/null

build/mst: $(CORE) $(HAL) src/main_linux.c build/base_image.c $(HEADERS) Makefile
	$(CC) $(WARN) -O2 -g $(CORE) $(HAL) src/main_linux.c build/base_image.c -o $@ -lm

# The web page shows the base classes' categories, which are not in the image.
build/lib.st: $(LIB) Makefile
	@mkdir -p build
	@cat $(LIB) > $@

build/mstlink: $(CORE) $(HAL) $(HOST) tools/mstlink.c tools/web.c tools/web.h tools/page.html build/lib.st build/base_image.c $(HEADERS) Makefile
	$(CC) $(WARN) -O2 -g $(CORE) $(HAL) $(HOST) tools/mstlink.c tools/web.c build/base_image.c -o $@ -lm

build/blink.img: build/mstc build/base.img $(wildcard examples/blink/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/blink/*.st))

build/imu.img: build/mstc build/base.img $(wildcard examples/imu/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/imu/*.st))

build/bioloid.img: build/mstc build/base.img $(wildcard examples/bioloid/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/bioloid/*.st))

BIOLOID = $(sort $(wildcard examples/bioloid/Bioloid*.st tests/bioloid/*.st))
build/bioloid_test.img: build/mstc build/base.img $(BIOLOID)
	@./build/mstc -b build/base.img -o $@ $(BIOLOID) > /dev/null

RANGE = $(sort $(wildcard examples/range/*ange*.st examples/range/VL*.st tests/range/*.st))
build/range_test.img: build/mstc build/base.img $(RANGE)
	@./build/mstc -b build/base.img -o $@ $(RANGE) > /dev/null

build/range.img: build/mstc build/base.img $(wildcard examples/range/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/range/*.st))

CRAWLER = $(wildcard examples/crawler/*.st examples/bioloid/BioloidDevice.st examples/bioloid/BioloidPacket.st examples/bno085/BNO085.st examples/range/RangeSensor.st examples/range/VL*.st)
build/crawler.img: build/mstc build/base.img $(CRAWLER) examples/crawler/device.txt
	./build/mstc -b build/base.img -o $@ examples/crawler
CRAWLER_TEST = $(filter-out %/Main.st %/BNO085.st examples/range/%,$(CRAWLER)) tests/bioloid/Line.st $(wildcard tests/crawler/*.st)
build/crawler_test.img: build/mstc build/base.img $(CRAWLER_TEST)
	@./build/mstc -b build/base.img -o $@ $(CRAWLER_TEST) > /dev/null

build/bno085.img: build/mstc build/base.img $(wildcard examples/bno085/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/bno085/*.st))

build/legs.img: build/mstc build/base.img $(wildcard examples/legs/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/legs/*.st))

build/test_vm: $(CORE) $(HAL) $(HOST) tests/test_vm.c build/base_image.c $(HEADERS) Makefile
	$(CC) $(WARN) $(SANITIZE) $(CORE) $(HAL) $(HOST) tests/test_vm.c build/base_image.c -o $@ -lm

# Independent sections, run side by side by "make test".
SECTIONS = gc-flat snippets-flat exhaustion-flat debugger debugger-stress processes processes-stress link link-stress mstlink devices bioloid range crawler table page snippets snippets-copied changes-copied image image-stress gc changes changes-stress exhaustion snippets-stress gc-stress exhaustion-stress \
           fuzz-1 fuzz-2 fuzz-3 fuzz-4 fuzz-stress exceptions-1 exceptions-2 exceptions-stress
JOBS ?= $(shell n=$$(nproc 2>/dev/null || echo 2); [ $$n -gt 10 ] && echo 10 || echo $$n)

test: build/test_vm build/mst build/mstlink
	@$(MAKE) --no-print-directory -k -O -j$(JOBS) $(SECTIONS:%=run-%)
	@echo "all sections passed"

run-debugger run-processes run-link run-snippets run-gc run-changes run-exhaustion: run-%: build/test_vm
	@./build/test_vm $*
run-debugger-stress run-processes-stress run-link-stress run-snippets-stress run-gc-stress run-changes-stress run-exhaustion-stress: run-%-stress: build/test_vm
	@./build/test_vm $* stress
run-mstlink: build/mst build/mstlink build/mstc build/base.img
	@python3 tests/test_mstlink.py
run-devices: build/mst build/mstlink build/mstc build/base.img
	@python3 tests/test_devices.py
run-bioloid: build/mst build/bioloid_test.img
	@python3 tests/test_bioloid.py
run-range: build/mst build/range_test.img
	@python3 tests/test_range.py
run-crawler: build/mst build/crawler_test.img
	@python3 tests/test_crawler.py
run-table: build/mst build/mstc
	@python3 tests/test_table.py
run-page: build/mst build/mstlink build/base.img build/mstc
	@if command -v node > /dev/null; then node tests/test_page.mjs; else echo "page: skipped, it needs node"; fi
run-snippets-copied run-changes-copied: run-%-copied: build/test_vm
	@./build/test_vm $* copied
run-gc-flat run-snippets-flat run-exhaustion-flat: run-%-flat: build/test_vm
	@./build/test_vm $* flat
run-image: build/test_vm
	@./build/test_vm image normal $(LIB)
run-image-stress: build/test_vm
	@./build/test_vm image stress $(LIB)
run-fuzz-stress: build/test_vm
	@./build/test_vm fuzz stress 5000 99
run-exceptions-1 run-exceptions-2: run-exceptions-%: build/test_vm
	@./build/test_vm exceptions normal 20000 $*
run-exceptions-stress: build/test_vm
	@./build/test_vm exceptions stress 1500 7
run-fuzz-1 run-fuzz-2 run-fuzz-3 run-fuzz-4: run-fuzz-%: build/test_vm
	@./build/test_vm fuzz normal 50000 $*

clean:
	rm -rf build

.PHONY: all test clean
