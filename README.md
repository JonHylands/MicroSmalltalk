# Micro Smalltalk

A small, live Smalltalk for microcontrollers. The C core is portable and is
developed and tested on Linux first.

Design: https://claude.ai/artifact/25G3DkRfMS1RMekDxXEC1W

    make            # build/mst, the REPL
    make test       # test suite under AddressSanitizer and UBSan, sections in parallel
    ./build/mst     # -m heap size in KB (default 256), -o object table entries (default 8192)

## Status: milestone 4

Works: classes and metaclasses, instance variables, `super`, blocks with
captured variables and non-local return, inlined control structures, a method
cache, a compacting garbage collector, a small collection library, Ctrl-C, errors with a traceback.

    Object subclass: #Leg instanceVariableNames: 'angle'
    Leg compile: 'angle: a angle := a'

Unfinished code continues on the next line. An empty line gives up, except
inside a string; Ctrl-C always does. Defining a class again changes it, and its
instances keep the variables that remain; plain `subclass:` leaves the variables
of an existing class alone. `doesNotUnderstand:`, `perform:`,
`respondsTo:` and two-way `become:` work as usual.

`Smalltalk garbageCollect` answers the free bytes; `Smalltalk bytesFree` and
`Smalltalk objectCount` are there too.

Not yet: class-side instance variables, one-way `becomeForward:`,
`allInstances`, `thisContext`, floats, LargeIntegers, processes, exceptions,
`ensure:`, keeping the source of methods.

## Source

| File | Contents |
| --- | --- |
| `src/vm.h` | Object formats, bytecodes, VM structure, all interfaces |
| `src/objmem.c` | Object table, allocation, symbols, identity dictionaries |
| `src/gc.c` | Garbage collector |
| `src/interp.c` | Bytecode interpreter, sends, errors |
| `src/prims.c` | Methods written in C |
| `src/compiler.c` | Tokenizer and one-pass compiler |
| `src/print.c` | `printString` |
| `src/prelude.c` | The class library written in Smalltalk |
| `src/classes.c` | Defining and changing classes |
| `src/bootstrap.c` | Building the first classes, the API for ports, the REPL step |
| `src/main_linux.c` | Linux front end |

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
  are ordinary messages, defined in the prelude.
- Changing a class keeps the class object. Instances get new bodies through the
  object table, and field numbers inside compiled methods are translated in
  place, so no source is needed. A method that used a removed variable reports
  an error until it is compiled again.
- The metaclass of the root inherits from `Class`. The root is `ProtoObject`,
  so `Object class superclass` is `ProtoObject class`.
- `new` does not send `initialize`.
- The collector marks, then slides the survivors together, so free memory is
  always one piece and allocation is a pointer bump. It runs when memory or
  table entries run out. Marking uses a small fixed stack; if it overflows, the
  heap is rescanned.
- Running code cannot use the last 1 KB and 32 objects, so that the prompt can
  still compile `big := nil` after running out of memory.
- Symbols are never collected.
- `om_store` is the only way to put a reference into an existing object, so a
  write barrier has one home.

## Rules for C code

- Never hold a pointer into an object across an allocation; hold the oop. The
  collector moves bodies.
- If a C variable holds the only reference to an object, `push` it on the stack
  across any call that can allocate, including `intern`. Beware of two such
  calls as arguments of one function: C does not define their order.
- `compile:` reads its source in place, so it pins that String (`vm->pinned`).
- Stress mode (`gc_stress`) collects at every allocation and moves the whole heap
  to new memory, so AddressSanitizer catches mistakes with these rules. New
  primitives need a test that runs in it.
- Adding a bytecode means adding its length to `operand_bytes`, because changing a
  class walks the code of methods.
- `vm_error` does not return. Allocate before changing shared structures, so
  running out of memory cannot leave them half updated.
