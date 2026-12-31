/* Micro Smalltalk: shared definitions for the portable VM core.
 *
 * Nothing in the core touches the operating system. Output goes through
 * vm->write; memory is malloc'd once in vm_init and never again.
 */
#ifndef MST_VM_H
#define MST_VM_H

#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ---- Object references -------------------------------------------------
 *
 * An oop is 32 bits on every platform, including 64-bit Linux:
 *
 *   ...xxx1   SmallInteger, 31-bit signed
 *   ...xx10   Character, code point in the bits above, if the upper 9 bits are 0;
 *             else a Float, see float_oop
 *   ...xx00   object, upper 30 bits index the object table
 *
 * Index 0 is never used, so oop 0 (OOP_NONE) means "no object" inside the
 * VM. It is never visible to Smalltalk code.
 */
typedef uint32_t oop;

#define OOP_NONE  ((oop)0)
#define OOP_NIL   ((oop)(1u << 2))
#define OOP_TRUE  ((oop)(2u << 2))
#define OOP_FALSE ((oop)(3u << 2))

#define INT_MAX_ST ((int32_t)0x3FFFFFFF)
#define INT_MIN_ST (-INT_MAX_ST - 1)

static inline bool is_int(oop o) { return (o & 1u) != 0; }
static inline bool is_char(oop o) { return (o & 3u) == 2 && o >> 23 == 0; }
static inline bool is_float(oop o) { return (o & 3u) == 2 && o >> 23 != 0; }
static inline bool is_number(oop o) { return is_int(o) || is_float(o); }
static inline bool is_obj(oop o) { return (o & 3u) == 0; }
static inline bool int_fits(int64_t v) { return v >= INT_MIN_ST && v <= INT_MAX_ST; }
static inline oop int_oop(int32_t v) { return ((uint32_t)v << 1) | 1u; }
static inline int32_t oop_int(oop o) { return (int32_t)o >> 1; }
static inline oop char_oop(uint32_t c) { return (c << 2) | 2u; }
static inline uint32_t oop_char(oop o) { return o >> 2; }
/* Floats lose their last two bits to the tag. Adding 1 to the exponent leaves the
 * lowest numbers to the Characters: 0.0 has exponent 1 then, and what would wrap
 * around to there are infinities and NaNs, which do not exist here. */
#define FLOAT_BIAS (1u << 23)
static inline float float_value(oop o)
{
    uint32_t bits = (o & ~3u) - FLOAT_BIAS;
    float v;
    memcpy(&v, &bits, 4);
    return v;
}
static inline bool float_oop(float v, oop *result) /* false: it is infinite, or not a number */
{
    uint32_t bits;
    memcpy(&bits, &v, 4);
    if ((bits >> 23 & 0xFF) == 0xFF) return false;
    bits = (bits + 1 + (bits >> 2 & 1)) & ~3u; /* round, to even if in the middle */
    if ((bits >> 23 & 0xFF) == 0xFF) return false;
    if ((bits >> 23 & 0xFF) == 0) bits = 0; /* too small, or a negative zero */
    *result = (bits + FLOAT_BIAS) | 2u;
    return true;
}
static inline oop bool_oop(bool b) { return b ? OOP_TRUE : OOP_FALSE; }

/* ---- Objects ----------------------------------------------------------- */

typedef enum {
    FMT_FIXED,    /* named fields only */
    FMT_POINTERS, /* indexable oops (Array) */
    FMT_BYTES,    /* indexable bytes (String, Symbol, ByteArray) */
    FMT_METHOD,   /* CompiledMethod: oop fields, then bytecodes */
    FMT_NONE      /* class only: cannot be instantiated with new */
} Format;

#define MAX_OBJ_SIZE 0xFFFFFFu /* 24 bits */

typedef struct {
    oop cls;
    uint32_t info; /* size << 8 | mark bit | remembered bit | format. Size is oops for FIXED/POINTERS, else bytes. */
} ObjHeader;

/* Fields of classes and metaclasses. The last one is the name of a class (a
 * Symbol), or for a metaclass the class that is its only instance. */
enum { CLASS_SUPER, CLASS_METHODS, CLASS_FORMAT, CLASS_INSTVARS, CLASS_NAME, CLASS_SIZE };
#define META_THIS_CLASS CLASS_NAME
/* CLASS_METHODS is an identity dictionary, or nil while there are none.
 * CLASS_FORMAT is a SmallInteger: named fields including inherited << 4 | Format
 * CLASS_INSTVARS is an Array of the names this class adds, or nil. */

/* Dictionary fields, see lib/Dictionary.st */
enum { DICTIONARY_KEYS, DICTIONARY_VALUES, DICTIONARY_COUNT };

/* Association fields */
enum { ASSOC_KEY, ASSOC_VALUE, ASSOC_SIZE };

/* CompiledMethod fields; literals follow, then bytecodes */
enum { METHOD_SHAPE, METHOD_LIMITS, METHOD_SELECTOR, METHOD_CLASS, METHOD_SOURCE, METHOD_FIXED };
/* METHOD_SOURCE: a String, or nil. For methods in an image it is nil, and the
 *                source is in the image's SourceSection.
 * METHOD_SHAPE:  METHOD_SIGNAL | METHOD_HANDLER | METHOD_UNWIND | 1 << 24 if typed at the prompt | literals << 12 | args << 8 | temps (temps include args)
 * METHOD_LIMITS: primitive << 8 | maximum evaluation stack depth */

/* BlockClosure fields. The code of a block is inside its method. */
enum {
    BLOCK_METHOD, BLOCK_RECEIVER,
    BLOCK_ENV,        /* captured variables, see OP_NEW_ENV */
    BLOCK_START,      /* offset of its code in the method's bytecodes */
    BLOCK_SHAPE,      /* args << 16 | temps << 8 | maximum stack depth */
    BLOCK_HOME_INDEX, /* the frame that ^ returns from, and its id, */
    BLOCK_HOME_ID,    /* which tells whether that frame still exists */
    BLOCK_SIZE
};

#define METHOD_TYPED (1u << 24)
#define METHOD_UNWIND (1u << 25) /* this is ensure: or ifCurtailed:, see unwind() */
#define METHOD_HANDLER (1u << 26) /* on:do:, */
#define METHOD_SIGNAL (1u << 27) /* and signal, see exceptions.c */
#define SHAPE_LITS(shape) ((shape) >> 12 & 0xFFF)

typedef struct {
    uint32_t nlits, nargs, ntemps, prim, maxstack;
} MethodInfo;

/* Message fields */
enum { MESSAGE_SELECTOR, MESSAGE_ARGUMENTS, MESSAGE_SIZE };

/* Exception fields; the last two are MessageNotUnderstood's. */
enum { EXCEPTION_TEXT, EXCEPTION_CONTEXT, EXCEPTION_MESSAGE, EXCEPTION_RECEIVER };
enum { EXCEPTIONSET_CLASSES }; /* an Array */

/* Process fields. Processes and Semaphores are always in RAM. */
enum {
    PROCESS_NAME, PROCESS_PRIORITY,
    PROCESS_STATE,     /* a ProcessState */
    PROCESS_SUSPENDED, /* true: does not run, whatever the state */
    PROCESS_SEMAPHORE, /* that it is waiting for */
    PROCESS_WAKE_HIGH, PROCESS_WAKE_LOW, /* when to stop sleeping: 30 bits each of hal_microseconds */
    PROCESS_CONTEXT,   /* activations while it does not run, see process.c */
    PROCESS_ERROR,     /* what stopped it */
    PROCESS_ENDING,    /* nil, or a ProcessEnding */
    PROCESS_HOLD,      /* nil, or a ProcessHold: the debugger keeps it suspended */
    PROCESS_STOPS,     /* how many times that has happened; nil is 0 */
    PROCESS_SIZE
};
typedef enum { P_NEW, P_READY, P_SLEEPING, P_WAITING, P_IDLE, P_FAILED, P_DONE } ProcessState; /* the active one is ready too */
typedef enum { END_TERMINATE = 1, END_UNDERWAY, END_FAIL, END_RESTART = 16 /* + frame */ } ProcessEnding; /* begins when it runs next */
typedef enum { HOLD_HALT = 1, HOLD_ERROR } ProcessHold;
#define USER_PRIORITY 40
#define PROMPT_PRIORITY 50
#define MAX_PRIORITY 100

enum { SEMAPHORE_SIGNALS, SEMAPHORE_SIZE }; /* that nobody has waited for yet; nil is 0 */

/* ---- Well-known classes ------------------------------------------------ */

typedef enum {
    C_ProtoObject, C_Object, C_UndefinedObject, C_Boolean, C_True, C_False,
    C_Magnitude, C_Number, C_Integer, C_SmallInteger, C_Character,
    C_Association, C_Collection, C_ArrayedCollection, C_Array, C_ByteArray,
    C_String, C_Symbol, C_CompiledMethod, C_BlockClosure, C_Behavior,
    C_ClassDescription, C_Class, C_Metaclass, C_TranscriptStream,
    C_SystemDictionary, C_Message, C_Process, C_Semaphore, C_ProcessorScheduler,
    C_Exception, C_Error, C_ZeroDivide, C_MessageNotUnderstood, C_DeviceError, C_ExceptionSet,
    C_Float, C_Dictionary,
    C_COUNT
} ClassIndex;

/* ---- Bytecodes ---------------------------------------------------------
 * One byte of opcode, operands of one byte each except jump distances and
 * block lengths, which are two bytes, low byte first. Jump distances are
 * signed and count from the end of the instruction.
 *
 * Variables that a block captures cannot live on the stack, because the
 * block may outlive the frame. They live in an environment: an Array whose
 * element 0 is the enclosing environment. A frame has a current one. */
typedef enum {
    OP_PUSH_LIT,     /* literal */
    OP_PUSH_INT8,    /* signed value */
    OP_PUSH_NIL, OP_PUSH_TRUE, OP_PUSH_FALSE, OP_PUSH_SELF,
    OP_PUSH_TEMP,    /* temp */
    OP_STORE_TEMP,   /* temp; leaves the value on the stack */
    OP_PUSH_GLOBAL,  /* literal holding an Association */
    OP_STORE_GLOBAL, /* same; leaves the value on the stack */
    OP_SEND,         /* selector literal, argument count */
    OP_SEND_SPECIAL, /* SpecialSelector; one argument, integer fast path */
    OP_SEND_SUPER,   /* selector literal, argument count */
    OP_DUP, OP_POP,
    OP_RETURN_TOP,   /* return from this frame */
    OP_RETURN_HOME,  /* ^ in a block: return from the method around it */
    OP_PUSH_FIELD,   /* instance variable */
    OP_STORE_FIELD,  /* same; leaves the value on the stack */
    OP_NEW_ENV,      /* size: enter a new environment */
    OP_POP_ENV,      /* back to the enclosing environment */
    OP_PUSH_ENV,     /* environments to go out, index */
    OP_STORE_ENV,    /* same; leaves the value on the stack */
    OP_PUSH_BLOCK,   /* args, temps, stack depth, code length (2); code follows */
    OP_JUMP,         /* distance (2) */
    OP_JUMP_TRUE, OP_JUMP_FALSE,  /* distance (2); pops, must be a Boolean */
    OP_JUMP_NIL, OP_JUMP_NOT_NIL, /* distance (2); pops */
    OP_MAKE_ARRAY,   /* size; pops the elements, pushes the Array */
    OP_COUNT
} Opcode;

typedef enum {
    SP_ADD, SP_SUB, SP_MUL, SP_LT, SP_GT, SP_LE, SP_GE, SP_EQ, SP_NE,
    SP_IDENT, SP_FLOORDIV, SP_FLOORMOD, SP_COUNT
} SpecialSelector;
extern const uint8_t operand_bytes[OP_COUNT];
extern const char *const special_names[SP_COUNT];

/* ---- Images -------------------------------------------------------------
 * See image.c. All integers are little-endian; offsets count bytes from the
 * start of the structure they are in. */

#define IMAGE_MAGIC 0x3154534Du /* MST1 */
#define IMAGE_VERSION 4
#define MAX_LAYERS 2

typedef struct { uint32_t index, offset; } ImageEntry;

typedef struct {
    uint32_t magic;
    uint32_t abi;      /* image_abi() of the VM it was built with */
    uint32_t checksum; /* of everything after this field */
    uint32_t parent;   /* checksum of the firmware image, or 0 */
    uint32_t size;
    uint32_t nobjects, ot_used;
    uint32_t sources;  /* offset of the SourceSection, or 0 */
    oop cls[C_COUNT], special[SP_COUNT], dnu_selector;
    oop symbols, globals, boot_list;
    uint32_t nsymbols;
} ImageHeader; /* followed by nobjects ImageEntry, then the objects */

typedef struct {
    uint32_t index;          /* of the method */
    uint32_t hash;           /* of its source */
    uint32_t offset, length; /* packed; unpacked */
} SourceEntry;

typedef struct {
    uint8_t pairs[128][2]; /* what bytes from 128 up stand for */
    uint32_t count;
    SourceEntry entries[]; /* by index */
} SourceSection;

/* ---- The VM ------------------------------------------------------------ */

#define STACK_OOPS 2048
#define MAX_FRAMES 256
#define CACHE_ENTRIES 256 /* power of two */

typedef struct {
    oop method;
    oop env;          /* current environment, or nil */
    uint32_t home_id; /* 0 until the frame creates a block */
    bool is_block;
    uint16_t home;    /* index of the method's frame; its own unless a block */
    uint16_t ip;      /* saved while the frame is not on top */
    uint16_t code;    /* where the bytecodes start in the body of the method */
    uint16_t base;    /* stack index of the receiver; args and temps follow */
} Frame;

typedef struct {
    oop cls, selector, method;
    uint32_t shape, limits; /* of the method, see METHOD_SHAPE */
} CacheEntry;

#define RESERVE_BYTES 1024 /* kept back from running code, see om_alloc */
#define RESERVE_OBJECTS 32

#define REMEMBERED 0x40u /* in ObjHeader.info */
#define MAX_REMEMBERED 256
#define MARK_STACK 128
typedef struct { uint32_t index, next; } MarkEntry;

/* One per serial port, then one per I2C bus, two per socket, and those for the radio */
enum { EVENT_SOCKETS = 10, EVENT_WIFI = 42, EVENT_ESPNOW = 43, EVENT_BLUETOOTH = 45, EVENT_LAST = 45 };
#ifdef MST_NETWORK
#define MAX_EVENTS 48
#else
#define MAX_EVENTS 10
#endif

typedef struct VM {
    /* Object memory */
    uint8_t **ot; /* object table: index -> body */
    uint32_t ot_size;
    uint32_t ot_used; /* entries from here up have never been used */
    uint32_t ot_free; /* list of entries that are free again; 0 ends it */
    uint32_t ot_live;
    uint8_t *permanent; /* a bit per entry: is it part of an image? */
    const ImageHeader *layers[MAX_LAYERS];
    uint32_t nlayers;
    uint8_t *heap;
    uint32_t heap_size, heap_used;

    /* New objects start out here, see gc.c. Each has its index in front. */
    uint8_t *young;
    uint32_t young_size, young_used;
    uint32_t young_aged; /* those below this have survived a collection */
    uint32_t remembered[MAX_REMEMBERED]; /* old objects that refer to young ones */
    uint32_t nremembered;
    bool remembered_lost; /* there were more; only the bit in their header tells */
    uint32_t young_marked;
    bool minor; /* only the young ones are being marked */

    /* Collector */
    MarkEntry mark_stack[MARK_STACK];
    bool mark_overflow;
    bool gc_stress; /* collect at every allocation, and move everything */
    uint32_t gc_count;
    oop pinned; /* an object that must not move, or OOP_NONE */
    const oop *compiler_lits; /* literals of the method being compiled */
    const uint32_t *compiler_nlits;

    /* Roots */
    oop cls[C_COUNT];
    oop symbols; /* Array used as an open-addressed set */
    uint32_t nsymbols;
    oop boot_list; /* classes to send initialize, or nil */
    oop globals; /* identity dictionary: Symbol -> Association */
    oop special[SP_COUNT];
    oop dnu_selector; /* #doesNotUnderstand: */

    /* Processes, see process.c. OOP_NONE until something is evaluated. */
    oop processes; /* Array of those that have started and not ended */
    uint32_t nprocesses;
    oop active; /* the one below; it may be waiting, if nobody else can run */
    oop prompt;
    bool idle;        /* the prompt has nothing to do */
    bool aborted;     /* the prompt has unwound after an error */
    oop answer;       /* of the prompt's bottom frame, only for a moment */
    bool until_quiet; /* and wants to know when nobody else has either */
    uint32_t process_errors;

    /* Debugger, see debug.c */
    uint64_t debug_until;  /* somebody is there until then */
    oop stepper;           /* the process that is being stepped, or OOP_NONE */
    enum { STEP_OVER, STEP_INTO, STEP_OUT, STEP_NOW } step_mode;
    uint32_t step_frame;   /* what the mode refers to */
    bool step_fresh;       /* the first instruction is always done */
    uint8_t step_starts[2048 / 8]; /* bit per code byte: does a statement of that frame start here? */
    bool stepping, shift;  /* interpret() checks every instruction; is to change that */
    oop handles;           /* Array of what the debugger knows about, */
    uint32_t nhandles;
    int32_t eval_id;       /* what it had evaluated last: number, */
    oop eval_process, eval_env, eval_result, eval_target; /* activity, variables, result, whose variables */
    uint32_t eval_frame, eval_stops;
    bool eval_done;
    uint64_t alarm_at, interrupt_at;
    oop event_semaphores[MAX_EVENTS]; /* or OOP_NONE */
    uint32_t events[(MAX_EVENTS + 31) / 32]; /* a bit for each that has happened, by vm_event */

    /* The running process */
    oop stack[STACK_OOPS];
    uint32_t sp; /* next free slot */
    Frame frames[MAX_FRAMES];
    uint32_t nframes;
    uint32_t last_home_id;
    const char *prim_error;
    int prim_kind;    /* of error, see vm_raise */
    bool prim_done;   /* the primitive has dealt with the stack itself */
    oop resend;       /* selector the primitive wants sent instead, */
    uint32_t resend_argc; /* its receiver and arguments being on the stack */
    bool incomplete;  /* the compile error is that the source just stops, */
    int line_offset;  /* added to line numbers in compile errors */
    bool in_string;   /* and that was inside a string or comment */
    volatile bool attention; /* one of these is set, or a process may have to be switched */
    volatile bool interrupt; /* by vm_interrupt */
    volatile bool input;     /* by vm_input */
    volatile bool request;   /* by vm_request, to have serve called soon, */
    void (*serve)(void *ctx, struct VM *vm); /* between two bytecodes. It must */
    void *serve_ctx;                         /* not run Smalltalk code. */
    bool keep_source; /* of methods that are compiled; off when building images */
    bool from_link;   /* carrying out a request of mstlink */

    /* Global method cache; emptied whenever a method is installed */
    CacheEntry cache[CACHE_ENTRIES];
    uint32_t cache_misses;
    uint32_t prim_at, prim_at_put; /* numbers of the primitives that interpret() knows */

    /* Error recovery and output */
    jmp_buf *trap;
    char error[200];
    int error_kind;
    bool use_reserve; /* see om_alloc */
    void (*write)(void *ctx, const char *s, size_t n);
    void *write_ctx;
    void *(*alloc)(size_t bytes, bool fast);
    void (*dealloc)(void *p);
} VM;

/* objmem.c */
bool om_init(VM *vm, uint32_t heap_bytes, uint32_t young_bytes, uint32_t ot_entries);
void om_free(VM *vm);
oop om_alloc(VM *vm, oop cls, Format fmt, uint32_t size);
void om_new_body(VM *vm, oop o, uint32_t size); /* for oops, all nil; the caller checked for room */
/* Objects of an image stay in flash until they change. Call this before
 * storing into an object that may not be new. It can collect. */
void om_unshare(VM *vm, oop o);
static inline bool om_in_young(const VM *vm, const void *p) { return (uintptr_t)p - (uintptr_t)vm->young < vm->young_size; }
static inline bool om_in_old(const VM *vm, const void *p) { return (uintptr_t)p - (uintptr_t)vm->heap < vm->heap_size; }
static inline bool om_in_ram(const VM *vm, uint32_t index) { return om_in_young(vm, vm->ot[index]) || om_in_old(vm, vm->ot[index]); }
void om_remember(VM *vm, oop o); /* it is old, and refers to a young object */
void om_swap(VM *vm, oop a, oop b); /* bodies. Can collect */
static inline uint32_t om_bytes_free(const VM *vm) { return vm->heap_size - vm->heap_used + vm->young_size - vm->young_used; }
static inline bool om_permanent(const VM *vm, uint32_t index) { return (vm->permanent[index / 8] >> index % 8 & 1) != 0; }
void om_set_class(VM *vm, oop obj, oop cls);
static inline ObjHeader *om_header(const VM *vm, oop o)
{
    assert(is_obj(o) && (o >> 2) > 0 && (o >> 2) < vm->ot_used);
    assert(((uintptr_t)vm->ot[o >> 2] & 1) == 0); /* a collected object */
    ObjHeader *h = (ObjHeader *)(void *)vm->ot[o >> 2];
    assert(h);
    return h;
}
static inline uint32_t om_size(const VM *vm, oop o) { return om_header(vm, o)->info >> 8; }
static inline Format om_format(const VM *vm, oop o) { return (Format)(om_header(vm, o)->info & 0xF); }
/* Body pointers are only good until the next allocation: the collector
 * moves bodies. Hold oops across allocations, never pointers. */
static inline const oop *om_fields(const VM *vm, oop o) { return (const oop *)(om_header(vm, o) + 1); }
static inline oop om_get(const VM *vm, oop o, uint32_t i) { return om_fields(vm, o)[i]; }
static inline uint8_t *om_bytes(const VM *vm, oop o) { return (uint8_t *)(om_header(vm, o) + 1); }

static inline void om_store(VM *vm, oop obj, uint32_t i, oop value)
{
    assert(om_format(vm, obj) == FMT_METHOD ? i * 4 + 4 <= om_size(vm, obj) : i < om_size(vm, obj));
    assert(om_in_ram(vm, obj >> 2)); /* else om_unshare was forgotten */
    ObjHeader *h = om_header(vm, obj);
    ((oop *)(h + 1))[i] = value;
    if (is_obj(value) && !om_in_young(vm, h) && om_in_young(vm, vm->ot[value >> 2])) om_remember(vm, obj);
}

static inline oop class_of(const VM *vm, oop o)
{
    if (is_int(o)) return vm->cls[C_SmallInteger];
    if ((o & 3u) == 2) return vm->cls[is_char(o) ? C_Character : C_Float];
    return om_header(vm, o)->cls;
}
bool is_class(const VM *vm, oop o); /* a class or a metaclass */
bool inherits_from(const VM *vm, oop cls, oop ancestor); /* or is the same */
static inline uint32_t class_fields(const VM *vm, oop cls) { return (uint32_t)oop_int(om_get(vm, cls, CLASS_FORMAT)) >> 4; }
oop new_string(VM *vm, ClassIndex cls, const char *s, uint32_t n);
oop intern(VM *vm, const char *s, uint32_t n); /* s must not point into the heap */
oop intern_z(VM *vm, const char *s);
uint32_t hash_bytes(const uint8_t *s, uint32_t n);
oop idict_new(VM *vm);
oop idict_get(const VM *vm, oop dict, oop key); /* OOP_NONE if absent */
oop idict_remove(VM *vm, oop dict, oop key); /* the same */
oop idict_put(VM *vm, oop dict, oop key, oop value); /* returns the dict, which may be new */

/* gc.c */
void gc_collect(VM *vm);  /* everything */
void gc_scavenge(VM *vm); /* the young objects. There must be room for them among the old ones */
void gc_stressed(VM *vm); /* one of the two, and move everything */
oop om_next(const VM *vm, oop o); /* walks all objects, from and to OOP_NONE */
uint32_t object_bytes(const ObjHeader *h);
bool gc_check(const VM *vm);

/* interp.c */
_Noreturn void vm_error(VM *vm, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* The same for an error of another class than Error: a ClassIndex, or one of
 * these. ERROR_FINAL cannot be handled by on:do:. After ERROR_ROOM there is no
 * room to run a handler before what went wrong has been unwound. */
enum { ERROR_FINAL = -1, ERROR_ROOM = -2 };
_Noreturn void vm_raise(VM *vm, int kind, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void serve_request(VM *vm);
MethodInfo method_info(const VM *vm, oop method);
oop vm_run(VM *vm, oop method, oop receiver);
oop vm_continue(VM *vm); /* whichever process should run, until the prompt has an answer; OOP_NONE when idle ends */
void push(VM *vm, oop o);
oop lookup(VM *vm, oop cls, oop selector); /* OOP_NONE if not understood */
void activate_method(VM *vm, oop method); /* the same */
uint32_t frame_id(VM *vm, Frame *f); /* gives it one if it has none */
void activate_block(VM *vm, uint32_t argc); /* block and arguments are on the stack */
void flush_cache(VM *vm);
bool int_op(SpecialSelector op, int32_t a, int32_t b, oop *result);

/* floats.c */
bool float_op(SpecialSelector op, oop a, oop b, oop *result); /* for two numbers, one at least a Float */
bool float_to_int(float v, oop *result);
#define FLOAT_TEXT 40
void float_print(oop o, char *to);
bool float_print_places(double v, uint32_t places, char *to);
size_t float_read(const char *s, size_t n, bool negative, oop *result);

/* process.c. Those that answer a string answer what is wrong, or NULL. */
bool attend(VM *vm);
/* Leave frames, but not without running what ensure: is there for. That
 * happens in the interpreter, so this only prepares it. */
typedef enum { UNWIND_TERMINATE = 0, UNWIND_FAIL = -1, UNWIND_ABORT = -2, UNWIND_RESTART = -3, UNWIND_HANDLE = -4 } UnwindGoal; /* or a home id, for ^ */
void unwind(VM *vm, uint32_t home, int32_t goal, oop value);
bool unwinds(const VM *vm, oop method);
enum { UNWIND_BLOCK, UNWIND_RESULT, UNWIND_DONE, UNWIND_HOME, UNWIND_GOAL, UNWIND_TEMPS }; /* their variables */
bool selector_is(const VM *vm, oop selector, const char *text);
void process_ready(VM *vm); /* the active one, which may have been about to wait */
void prompt_ready(VM *vm);
void process_ended(VM *vm);
void process_failed(VM *vm);
const char *process_state(const VM *vm, oop p);
oop process_for_block(VM *vm, const oop *block); /* block is on the stack */
const char *process_resume(VM *vm, oop p);
const char *process_suspend(VM *vm, oop p);
const char *process_terminate(VM *vm, oop p);
const char *process_set_priority(VM *vm, oop p, oop priority);
void process_yield(VM *vm);
void process_sleep(VM *vm, uint32_t milliseconds);
void process_sleep_until(VM *vm, uint64_t at);
void semaphore_wait(VM *vm, oop semaphore);
void semaphore_signal(VM *vm, oop semaphore);
oop process_list(VM *vm);
bool process_halt(VM *vm); /* false: there is no debugger */
bool debugger_there(const VM *vm);
void debugger_gone(VM *vm);
bool step_here(VM *vm); /* before every instruction of the stepper. True: it stops here */
const char *process_action(VM *vm, oop p, char action, uint32_t frame); /* see link.h */
oop process_for_code(VM *vm, oop method, oop receiver, oop env); /* these must be reachable */
/* Looking at a process, whether it is the active one or not. Frame 0 is the oldest. */
typedef struct {
    oop method, env;
    uint32_t ip;   /* of the instruction it is in or, on top, will do next */
    uint32_t base; /* slot of the receiver */
    bool is_block;
} FrameView;
uint32_t process_frames(const VM *vm, oop p);
FrameView process_frame(const VM *vm, oop p, uint32_t i);
oop process_slot(const VM *vm, oop p, uint32_t slot);
void process_set_slot(VM *vm, oop p, uint32_t slot, oop value);
void processes_delete(VM *vm);

/* exceptions.c */
bool handles(const VM *vm, uint32_t frame); /* is it an on:do:? */
bool error_handled(VM *vm); /* after vm_error: false if no on:do: wants it, else go on */
void handle_here(VM *vm, uint32_t frame, oop exception); /* everything above has been unwound */
bool find_handler(VM *vm, oop exception, oop *context); /* for signal, the top frame */
enum { HANDLER_BLOCK, HANDLER_CLASS, HANDLER_ACTION, HANDLER_DONE, HANDLER_TEMPS }; /* the variables of on:do:, after self */

/* image.c */
uint32_t image_abi(void);
uint32_t image_checksum(const ImageHeader *h);
bool image_load(VM *vm, const void *data, size_t size); /* false: see vm->error */
oop method_source(VM *vm, oop method);
uint32_t method_hash(const VM *vm, oop method); /* of its source; 0 if there is none */
bool in_firmware(const VM *vm, oop o); /* not in the application bundle or made since */
bool method_typed(const VM *vm, oop method); /* at the prompt, not known to the PC */

/* prims.c
 * A primitive may push a frame instead of setting its result (set
 * prim_done), or ask for another message to be sent (set resend too). */
uint32_t selector_args(const uint8_t *s, uint32_t n);
typedef bool (*PrimFn)(VM *vm, const oop *args, oop *result); /* args[0] is the receiver */
PrimFn prim_lookup(uint32_t n);
void prim_init(VM *vm);
uint32_t prim_table_hash(uint32_t h);
void install_primitives(VM *vm);
void install_method(VM *vm, oop cls, oop selector, oop method);
void remove_method(VM *vm, oop cls, oop selector); /* brings back the one in the firmware, if any */

/* compiler.c */
oop compile_doit(VM *vm, const char *src, size_t n);
oop compile_method(VM *vm, oop cls, const char *src, size_t n); /* also installs it */
/* What the debugger wants to know about a method. It is not stored anywhere:
 * compiling the source again tells. Offsets are in the bytecodes and the source. */
#define TRACE_STATEMENTS 128
#define TRACE_SCOPES 48
#define TRACE_VARS 80
typedef struct {
    uint32_t ncode, nstatements, nscopes, nvars;
    struct { uint16_t from, to; uint32_t src_from, src_to; } statements[TRACE_STATEMENTS];
    /* What declares variables; level is the nesting of real blocks. env_from: from there its environment exists. */
    struct { uint16_t from, to, env_from; uint8_t level; bool env; } scopes[TRACE_SCOPES];
    struct { uint32_t src; uint8_t len, slot, env_index, scope; bool is_arg; } vars[TRACE_VARS];
} Trace;
void compile_trace(VM *vm, oop method, oop source, Trace *trace); /* source is on the stack. Or vm_error */
/* A do-it that sees extra variables, which are in the environment it starts with. */
typedef struct { uint32_t n; struct { const char *s; uint32_t n; bool is_arg; } vars[TRACE_VARS]; } ExtraVars;
oop compile_in_frame(VM *vm, oop cls, const char *src, size_t n, const ExtraVars *extra);

/* print.c */
typedef void (*Sink)(void *ctx, const char *s, size_t n);
void print_oop(const VM *vm, oop o, Sink sink, void *ctx);
oop print_string(VM *vm, oop o);
void print_brief(const VM *vm, oop o, char *buf, uint32_t size); /* cut off if necessary */
void class_name(const VM *vm, oop cls, char *buf, size_t size);

/* classes.c */
oop find_class(VM *vm, const char *name); /* "Foo" or "Foo class" */
void define_global(VM *vm, oop name, oop value);
oop parse_instvars(VM *vm, oop super, const char *s, uint32_t n);
void init_class(VM *vm, oop cls, oop meta, oop name, oop super, Format fmt, oop instvars);
/* Defines the class, or changes it if there is one of that name. If instvars
 * is NULL, an existing class keeps the variables it has. */
#define MAX_NAMES 512 /* length of a list of instance variable names */
oop new_class(VM *vm, oop name, oop super, const char *instvars, uint32_t n);

/* bootstrap.c, only needed on the host */
bool vm_bootstrap(VM *vm); /* make the kernel classes from nothing */

/* api.c: what a port uses */
typedef struct {
    uint32_t heap_bytes, ot_entries;
    size_t young_bytes; /* for new objects, in fast memory; more, but shorter collections. 0: none */
    bool gc_stress;   /* for testing; very slow */
    void (*write)(void *ctx, const char *s, size_t n);
    void *write_ctx;
    /* Optional: where memory comes from. `fast` memory is small and used all
     * the time; the heap itself is not fast. Must be zeroed. */
    void *(*alloc)(size_t bytes, bool fast);
    void (*dealloc)(void *p);
    /* Optional: called in the middle of running code after vm_request.
     * See link.h. */
    void (*serve)(void *ctx, VM *vm);
    void *serve_ctx;
} VMConfig;
extern const char *vm_machine; /* what this runs on, such as "STM32F405" */
#define MST_VERSION "0.8" /* 0.milestone */

VM *vm_new(const VMConfig *cfg); /* NULL if there is not enough memory */
void vm_delete(VM *vm);
/* Load the firmware image, then perhaps an application bundle. They must
 * stay in memory. False if refused, with the reason in vm->error. */
bool vm_load(VM *vm, const void *image, size_t size);
/* Optional: copy all classes and method dictionaries to RAM, for speed. */
bool vm_copy_classes(VM *vm);
/* Send initialize to the bundle's classes, then have a new process send start
 * to Main; it runs in vm_idle. Errors are written out. Leave this out for a
 * safe boot. */
bool vm_start(VM *vm);
/* These return false on error, with a message in vm->error. A result is
 * only safe until the next allocation. */
bool vm_eval(VM *vm, const char *src, size_t n, oop *result);
bool vm_try(VM *vm, void (*fn)(VM *vm, void *ctx), void *ctx); /* catch vm_error */
bool vm_inside(VM *vm, void (*fn)(VM *vm, void *ctx), void *ctx); /* the same, from serve */
/* Run the other processes until vm_input is called, or, if until_quiet, until
 * none of them can run. A port calls this whenever it has to wait for keys. */
void vm_idle(VM *vm, bool until_quiet);
/* These may be called from other threads, interrupts and signal handlers. */
void vm_interrupt(VM *vm); /* Ctrl-C: stop what the prompt is evaluating */
void vm_input(VM *vm);     /* there is something to read */
void vm_request(VM *vm);   /* call serve soon */
/* Which method is running, for a report about a crash: nothing in memory is
 * taken for granted. Writes "" if it cannot be found out. */
void vm_where(const VM *vm, char *text, size_t size, bool (*readable)(const void *p, size_t n));
void vm_event(void *vm, uint32_t n); /* signal event_semaphores[n], unless it has a signal left */
void traceback(VM *vm);
bool vm_define(VM *vm, const char *cls, const char *src); /* cls: "Foo" or "Foo class" */
/* One REPL step: evaluate the text, write the result or the error. If the
 * text is unfinished, does nothing and answers REPL_MORE, unless `last`: the
 * port should add a line and try again, or give up and pass last. */
typedef enum { REPL_OK, REPL_ERROR, REPL_MORE } ReplStatus;
ReplStatus vm_repl(VM *vm, const char *text, size_t n, bool last);

/* A prompt, for ports: collects lines until they make complete code. An
 * empty line gives up, except inside a string, where it may belong. */
typedef struct { char *text; size_t len; } Prompt;
const char *prompt_string(const Prompt *p);
ReplStatus prompt_line(VM *vm, Prompt *p, const char *line, size_t n); /* line includes the newline */
ReplStatus prompt_end(VM *vm, Prompt *p); /* no more input */
void prompt_cancel(Prompt *p); /* after Ctrl-C */

#endif
