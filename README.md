# Micro Smalltalk

A small, live Smalltalk for microcontrollers. The C core is portable and is
developed and tested on Linux first.

Design: https://claude.ai/artifact/25G3DkRfMS1RMekDxXEC1W

    make            # build/mst, the REPL
    make test       # test suite under AddressSanitizer and UBSan
    ./build/mst     # -m heap size in KB (default 256), -o object table entries (default 8192)

## Status: milestone 2

Works: classes and metaclasses, instance variables, `super`, blocks with
captured variables and non-local return, inlined control structures, a method
cache, a small collection library, Ctrl-C, errors with a traceback.

    Object subclass: #Leg instanceVariableNames: 'angle'
    Leg compile: 'angle: a angle := a'

Not yet: garbage collection (a long session fills the heap and has to be
restarted), changing the definition of an existing class, class-side instance
variables, `doesNotUnderstand:` as a message, `perform:`, `thisContext`,
floats, LargeIntegers, processes, exceptions, `ensure:`.

## Source

| File | Contents |
| --- | --- |
| `src/vm.h` | Object formats, bytecodes, VM structure, all interfaces |
| `src/objmem.c` | Object table, allocation, symbols, identity dictionaries |
| `src/interp.c` | Bytecode interpreter, sends, errors |
| `src/prims.c` | Methods written in C |
| `src/compiler.c` | Tokenizer and one-pass compiler |
| `src/print.c` | `printString` |
| `src/prelude.c` | The class library written in Smalltalk |
| `src/bootstrap.c` | Building the classes, the API for ports, the REPL step |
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
- The metaclass of the root inherits from `Class`. The root is `ProtoObject`,
  so `Object class superclass` is `ProtoObject class`.
- `new` does not send `initialize`.
- `om_store` is the only way to put a reference into an existing object, so a
  write barrier has one home.

## Rules for C code

- Never hold a pointer into an object across an allocation; hold the oop. The
  collector will move bodies.
- The compiler reads source in place, which may be a String in the heap, so
  the collector must not compact during a compilation.
- `vm_error` does not return. Allocate before changing shared structures, so
  running out of memory cannot leave them half updated.
