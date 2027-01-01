CC ?= cc
WARN = -std=gnu11 -Wall -Wextra -Wshadow -Wstrict-prototypes -Werror -pthread -DMST_NETWORK
# The VM itself, as it runs on a chip
CORE = src/objmem.c src/gc.c src/interp.c src/process.c src/exceptions.c src/prims.c src/compiler.c src/print.c src/classes.c src/floats.c src/image.c src/api.c src/link.c src/debug.c src/i2c.c src/table.c src/settings.c src/prims_net.c src/prims_draw.c src/third_party/tjpgd.c
# The pretend hardware used on Linux, and its real network
HAL = src/hal_linux.c src/radio_linux.c src/bluetooth_linux.c src/sockets.c
# Added on the host, to build images
HOST = src/bootstrap.c tools/build.c tools/device.c
HEADERS = src/net.h src/radio.h src/bluetooth.h src/prims.h src/vm.h src/link.h src/hal.h src/i2c.h src/table.h src/settings.h src/hal_linux.h tools/build.h tools/device.h
LIB = $(sort $(wildcard lib/*.st))
SANITIZE = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all

all: build/mst build/mstlink build/lamps.img build/blink.img build/imu.img build/bno085.img build/range.img build/display.img build/round.img build/amoled.img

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

build/mstlink: $(CORE) $(HAL) $(HOST) tools/mstlink.c tools/web.c tools/web.h tools/page.html tools/primitives.st build/lib.st build/base_image.c $(HEADERS) Makefile
	$(CC) $(WARN) -O2 -g $(CORE) $(HAL) $(HOST) tools/mstlink.c tools/web.c build/base_image.c -o $@ -lm

build/blink.img: build/mstc build/base.img $(wildcard examples/blink/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/blink/*.st))

build/imu.img: build/mstc build/base.img $(wildcard examples/imu/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/imu/*.st))

DISPLAY_TEST = examples/display/Display.st $(sort $(wildcard tests/display/*.st))
build/display_test.img: build/mstc build/base.img $(DISPLAY_TEST)
	@./build/mstc -b build/base.img -o $@ $(DISPLAY_TEST) > /dev/null
build/sound_test.img: build/mstc build/base.img $(wildcard sound/*.st) tests/sound/Main.st
	@./build/mstc -b build/base.img -o $@ $(sort $(wildcard sound/*.st)) tests/sound/Main.st > /dev/null
CANVAS = $(sort $(wildcard display/*.st tests/canvas/*.st))
build/canvas_test.img: build/mstc build/base.img $(CANVAS)
	@./build/mstc -b build/base.img -o $@ $(CANVAS) > /dev/null
build/amoled.img: build/mstc build/base.img boards/WaveshareAmoled18.txt $(wildcard display/*.st examples/round/*.st examples/amoled/*)
	./build/mstc -b build/base.img -o $@ examples/amoled
build/round.img: build/mstc build/base.img boards/WaveshareRound146.txt $(wildcard display/*.st sound/*.st examples/round/*)
	./build/mstc -b build/base.img -o $@ examples/round
build/display.img: build/mstc build/base.img $(wildcard examples/display/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/display/*.st))
RANGE = $(sort $(wildcard examples/range/*ange*.st examples/range/VL*.st tests/range/*.st))
NET = tests/net/device.txt $(wildcard tests/net/*.st net/*.st net/*/*.st)
build/net_test.img: build/mstc build/base.img $(NET)
	@./build/mstc -b build/base.img -o $@ tests/net > /dev/null

build/range_test.img: build/mstc build/base.img $(RANGE)
	@./build/mstc -b build/base.img -o $@ $(RANGE) > /dev/null

build/range.img: build/mstc build/base.img $(wildcard examples/range/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/range/*.st))

build/bno085.img: build/mstc build/base.img $(wildcard examples/bno085/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/bno085/*.st))

build/lamps.img: build/mstc build/base.img $(wildcard examples/lamps/*.st)
	./build/mstc -b build/base.img -o $@ $(sort $(wildcard examples/lamps/*.st))

build/test_vm: $(CORE) $(HAL) $(HOST) tests/test_vm.c build/base_image.c $(HEADERS) Makefile
	$(CC) $(WARN) $(SANITIZE) $(CORE) $(HAL) $(HOST) tests/test_vm.c build/base_image.c -o $@ -lm

# Independent sections, run side by side by "make test".
SECTIONS = settings gc-flat snippets-flat exhaustion-flat debugger debugger-stress processes processes-stress link link-stress mstlink devices range net display canvas sound table json page snippets snippets-copied changes-copied image image-stress gc changes changes-stress exhaustion snippets-stress gc-stress exhaustion-stress \
           fuzz-1 fuzz-2 fuzz-3 fuzz-4 fuzz-stress exceptions-1 exceptions-2 exceptions-stress
JOBS ?= $(shell n=$$(nproc 2>/dev/null || echo 2); [ $$n -gt 10 ] && echo 10 || echo $$n)

test: build/test_vm build/mst build/mstlink
	@$(MAKE) --no-print-directory -k -O -j$(JOBS) $(SECTIONS:%=run-%)
	@echo "all sections passed"

run-settings run-debugger run-processes run-link run-snippets run-gc run-changes run-exhaustion: run-%: build/test_vm
	@./build/test_vm $*
run-debugger-stress run-processes-stress run-link-stress run-snippets-stress run-gc-stress run-changes-stress run-exhaustion-stress: run-%-stress: build/test_vm
	@./build/test_vm $* stress
run-mstlink: build/mst build/mstlink build/mstc build/base.img
	@python3 tests/test_mstlink.py
run-devices: build/mst build/mstlink build/mstc build/base.img
	@python3 tests/test_devices.py
run-display: build/mst build/display_test.img
	@python3 tests/test_display.py
run-canvas: build/mst build/canvas_test.img
	@python3 tests/test_canvas.py
run-sound: build/mst build/sound_test.img
	@python3 tests/test_sound.py
run-range: build/mst build/range_test.img
	@python3 tests/test_range.py
run-net: build/mst build/net_test.img
	@python3 tests/test_net.py
run-json: build/mst
	@python3 tests/test_json.py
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
