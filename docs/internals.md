# Internals

- [Source](#source)
- [Decisions](#decisions)
- [Rules for C code](#rules-for-c-code)

## Source

How each port works is on the page of its chip.

| File | Contents |
| --- | --- |
| `src/vm.h` | Object formats, bytecodes, VM structure, all interfaces |
| `src/objmem.c` | Object table, allocation, symbols, identity dictionaries |
| `src/gc.c` | Garbage collector |
| `src/interp.c` | Bytecode interpreter, sends, errors |
| `src/process.c` | Processes: scheduling, waiting, switching |
| `src/exceptions.c` | `on:do:` and `signal`; errors of the VM become exceptions |
| `src/prims.c`, `src/prims_net.c` | Methods written in C; those for the network do nothing without `MST_NETWORK` |
| `src/prims_draw.c` | Drawing on a canvas; `src/third_party/tjpgd.c` decodes JPEG for it |
| `src/compiler.c` | Tokenizer and compiler |
| `src/print.c` | `printString` |
| `src/classes.c` | Defining and changing classes |
| `src/image.c` | Loading images, reading source code |
| `src/api.c` | What a port uses: starting, evaluating, the REPL step |
| `src/hal.h`, `src/hal_linux.c` | What a port provides for pins and time; a fake for Linux |
| `src/net.h`, `src/sockets.c` | Sockets that never wait, for Linux and ESP-IDF |
| `src/radio.h`, `src/bluetooth.h` | What a port with a radio provides; `radio_linux.c` and `bluetooth_linux.c` are fakes |
| `net/` | Classes for the network, for devices that want them |
| `display/` | Classes for color displays, the same way |
| `src/i2c.c` | I2C, by switching pins |
| `src/table.c` | The table of the board |
| `src/link.c`, `src/link.h` | Requests from `mstlink`, and how they are packed |
| `src/debug.c` | Answers to the debugger |
| `src/bootstrap.c` | Making the kernel classes from nothing (host only) |
| `src/main_linux.c` | Linux front end |
| `tools/build.c`, `tools/mstc.c` | Turning class files into images (host only) |
| `tools/web.c`, `tools/page.html` | The web server in `mstlink`, and its page (host only) |
| `tools/mstlink.c` | Keeping a running board up to date, and its terminal (host only) |
| `lib/` | The base classes, in Smalltalk |
| `examples/lamps/` | A small application |
| `examples/blink/` | Blinks the light of a board with a table |
| `tools/device.c` | Devices: which classes and which table (host only) |
| `ports/port.c` | The prompt and starting up, the same for all boards |
| `ports/esp32/` | The ESP32-S3 port, an ESP-IDF project |
| `ports/usb_console.c`, `ports/c_library.c` | The prompt over USB, and what newlib needs, for the next two |
| `ports/stm32/` | The STM32F405 port. `third_party` has the parts of ST's and ARM's CMSIS headers that it needs, with their licenses |
| `ports/rp2040/` | The RP2040 port. `third_party` has the parts of Raspberry Pi's SDK 2.1.1 that it needs, with their licenses |
| `ports/third_party/` | The parts of TinyUSB 0.18 that both need |

## Decisions

- References are 32 bits on every platform. Low bits tag SmallIntegers (31-bit)
  and Characters; anything else is an object table index.
- Each object costs a table entry (4 bytes on a 32-bit chip) plus an 8-byte
  header.
- The bytecode set is our own, one byte per opcode and per operand. The
  comparison and arithmetic selectors have an integer fast path; `==` is
  inlined and never sent.
- Variables that a real block captures live in a heap environment (an Array
  linked to the enclosing one); all others stay on the stack. So a block can
  outlive its method without the method's frame moving to the heap.
- The compiler reads the source twice, first to find captured variables, then
  to generate code. There is no syntax tree.
- `^` in a block finds its method by frame index and id. If that method has
  already returned, it is an error.
- `ifTrue:`, `and:`, `ifNil:`, `whileTrue:`, `repeat`, `to:do:`, `timesRepeat:`
  and relatives compile to jumps when their blocks are literal. Otherwise they
  are ordinary messages, defined in `lib/`.
- `at:` and `at:put:` on Arrays skip the call to the primitive, but only once the
  method cache says that the primitive is what would run, so overriding them works.
  A comparison followed by a conditional jump is done in one step.
- The build for chips leaves the asserts out; the Linux build and the tests have them.
- The running process has the VM's one stack. When another takes over, the part in use
  is copied to an Array on the heap. So a waiting process takes about 100 bytes and 2
  table entries, and none needs a stack size. A switch takes 8 microseconds on an
  ESP32-S3. If nobody else can run, nothing is copied.
- Processes switch only after a send or at the end of a loop, when `vm->attention` is
  set: by a primitive that waits, the alarm for the next sleeper, a key, Ctrl-C or
  `mstlink`. That is one test, however many reasons there are.
- Unwinding for `ensure:` is not done in C. The VM drops the frames above the method
  `ensure:`, which then goes on as if its receiver had returned, evaluates its argument,
  and asks the VM to unwind further. So cleaning up can wait, switch or fail like any code.
- `on:do:` and `signal` are ordinary methods too. `signal` asks the VM which `on:do:`
  below it fits, and evaluates the handler on top of everything. Returning, resuming
  and retrying are all unwinding, to one frame or the other. An error in the VM only
  becomes an exception if something handles it; otherwise it costs nothing.
- An image is a heap written to a file. Objects refer to each other by table
  index, so it works at any address and is used in place, from flash. Booting
  fills in the object table and needs no heap. The first change to an object in
  flash copies that object to RAM (`om_unshare`).
- A bundle is linked on the host against one exact firmware image, and is refused
  by any other. After changing the firmware, build the bundle again.
- Changing a class keeps the class object. Instances get new bodies through the
  object table, and field numbers inside compiled methods are translated in
  place, so no source is needed. A method that used a removed variable reports
  an error until it is compiled again.
- The metaclass of the root inherits from `Class`. The root is `ProtoObject`,
  so `Object class superclass` is `ProtoObject class`.
- `new` does not send `initialize`.
- The collector marks, then slides the survivors together, so free memory is
  always one piece and allocation is a pointer bump. Small objects start out in a
  small memory of their own (`young_bytes`; on the ESP32-S3, 32 KB).
  When that is full only it is collected, and what survives twice becomes old.
  Everything is collected only when the old objects need room, or by `Smalltalk
  garbageCollect`; that still takes a long time if there are many objects. Marking
  uses a small fixed stack; if it overflows, the
  objects still to be scanned are flagged, and found in the object table.
- Running code cannot use the last 1 KB and 32 objects, so that the prompt can
  still compile `big := nil` after running out of memory.
- Symbols are never collected.
- `om_store` is the only way to put a reference into an existing object (and
  `om_set_class` its class). They notice old objects that refer to young ones, so that
  collecting the young does not have to look at all the others. The list of those can
  hold 256; if there are more, the whole object table is searched for them once.

## Rules for C code

- Never hold a pointer into an object across an allocation; hold the oop. The
  collector moves bodies.
- If a C variable holds the only reference to an object, `push` it on the stack
  across any call that can allocate, including `intern`. Beware of two such
  calls as arguments of one function: C does not define their order.
- Before storing into an object that may not be new, call `om_unshare`; it may be
  in flash. It can collect, like an allocation. `om_store` checks.
- `compile:` reads its source in place, so it pins that String (`vm->pinned`).
- Stress mode (`gc_stress`) collects at every allocation and moves all objects
  to new memory, so AddressSanitizer catches mistakes with these rules. New
  primitives need a test that runs in it.
- Adding a bytecode means adding its length to `operand_bytes`, because changing a
  class walks the code of methods.
- `vm_error` does not return. Allocate before changing shared structures, so
  running out of memory cannot leave them half updated.
