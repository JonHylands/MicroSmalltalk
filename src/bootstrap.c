/* Making the kernel from nothing: the classes the VM itself relies on, and
 * the primitives. Everything else is written in Smalltalk, in lib/. */
#include "vm.h"

#include <string.h>

/* Superclasses must come before their subclasses. */
static const struct { const char *name; int super; uint8_t format; const char *instvars; } classes[C_COUNT] = {
    [C_ProtoObject] = {"ProtoObject", -1, FMT_FIXED, ""},
    [C_Object] = {"Object", C_ProtoObject, FMT_FIXED, ""},
    [C_UndefinedObject] = {"UndefinedObject", C_Object, FMT_NONE, ""},
    [C_Boolean] = {"Boolean", C_Object, FMT_NONE, ""},
    [C_True] = {"True", C_Boolean, FMT_NONE, ""},
    [C_False] = {"False", C_Boolean, FMT_NONE, ""},
    [C_Magnitude] = {"Magnitude", C_Object, FMT_FIXED, ""},
    [C_Number] = {"Number", C_Magnitude, FMT_FIXED, ""},
    [C_Integer] = {"Integer", C_Number, FMT_NONE, ""},
    [C_SmallInteger] = {"SmallInteger", C_Integer, FMT_NONE, ""},
    [C_Character] = {"Character", C_Magnitude, FMT_NONE, ""},
    [C_Association] = {"Association", C_Magnitude, FMT_FIXED, "key value"},
    [C_Collection] = {"Collection", C_Object, FMT_FIXED, ""},
    [C_ArrayedCollection] = {"ArrayedCollection", C_Collection, FMT_FIXED, ""},
    [C_Array] = {"Array", C_ArrayedCollection, FMT_POINTERS, ""},
    [C_ByteArray] = {"ByteArray", C_ArrayedCollection, FMT_BYTES, ""},
    [C_String] = {"String", C_ArrayedCollection, FMT_BYTES, ""},
    [C_Symbol] = {"Symbol", C_String, FMT_NONE, ""},
    [C_CompiledMethod] = {"CompiledMethod", C_Object, FMT_NONE, ""},
    [C_BlockClosure] = {"BlockClosure", C_Object, FMT_NONE,
                        "method receiver environment start shape homeIndex homeId"},
    [C_Behavior] = {"Behavior", C_Object, FMT_NONE, "superclass methodDictionary format"},
    [C_ClassDescription] = {"ClassDescription", C_Behavior, FMT_NONE, "instanceVariables"},
    [C_Class] = {"Class", C_ClassDescription, FMT_NONE, "name"},
    [C_Metaclass] = {"Metaclass", C_ClassDescription, FMT_NONE, "thisClass"},
    [C_TranscriptStream] = {"TranscriptStream", C_Object, FMT_NONE, ""},
    [C_SystemDictionary] = {"SystemDictionary", C_Object, FMT_NONE, ""},
    [C_Message] = {"Message", C_Object, FMT_FIXED, "selector arguments"},
    [C_Process] = {"Process", C_Object, FMT_NONE, "name priority state suspended semaphore wakeHigh wakeLow context error ending hold stops"},
    [C_Semaphore] = {"Semaphore", C_Object, FMT_FIXED, "signals"},
    [C_ProcessorScheduler] = {"ProcessorScheduler", C_Object, FMT_NONE, ""},
    [C_Exception] = {"Exception", C_Object, FMT_FIXED, "messageText context"},
    [C_Error] = {"Error", C_Exception, FMT_FIXED, ""},
    [C_ZeroDivide] = {"ZeroDivide", C_Error, FMT_FIXED, ""},
    [C_MessageNotUnderstood] = {"MessageNotUnderstood", C_Error, FMT_FIXED, "message receiver"},
    [C_DeviceError] = {"DeviceError", C_Error, FMT_FIXED, ""},
    [C_Float] = {"Float", C_Number, FMT_NONE, ""},
    [C_Dictionary] = {"Dictionary", C_Collection, FMT_FIXED, "keys values count slots"},
    [C_ExceptionSet] = {"ExceptionSet", C_Object, FMT_FIXED, "exceptions"},
};

/* ---- Bootstrap --------------------------------------------------------- */

static void bootstrap(VM *vm, void *ctx)
{
    (void)ctx;
    /* nil, true and false have fixed oops, so the allocator can fill new
     * objects with nil before nil itself exists. */
    for (uint32_t i = 1; i <= 3; i++) {
        vm->ot_used = i;
        om_alloc(vm, OOP_NONE, FMT_FIXED, 0);
    }
    /* Classes, metaclasses and symbols all need each other, so allocate
     * every class before filling any in. */
    oop metas[C_COUNT];
    for (int i = 0; i < C_COUNT; i++) {
        vm->cls[i] = om_alloc(vm, OOP_NONE, FMT_FIXED, CLASS_SIZE);
        metas[i] = om_alloc(vm, OOP_NONE, FMT_FIXED, CLASS_SIZE);
        push(vm, metas[i]); /* nothing refers to it until init_class */
    }
    om_set_class(vm, OOP_NIL, vm->cls[C_UndefinedObject]);
    om_set_class(vm, OOP_TRUE, vm->cls[C_True]);
    om_set_class(vm, OOP_FALSE, vm->cls[C_False]);

    vm->globals = idict_new(vm);
    for (int i = 0; i < C_COUNT; i++) {
        oop super = classes[i].super < 0 ? OOP_NIL : vm->cls[classes[i].super];
        oop name = intern_z(vm, classes[i].name);
        const char *vars = classes[i].instvars;
        oop instvars = parse_instvars(vm, super, vars, (uint32_t)strlen(vars));
        init_class(vm, vm->cls[i], metas[i], name, super, (Format)classes[i].format, instvars);
        define_global(vm, name, vm->cls[i]);
    }
    for (int i = 0; i < SP_COUNT; i++) vm->special[i] = intern_z(vm, special_names[i]);
    vm->dnu_selector = intern_z(vm, "doesNotUnderstand:");
    /* In two steps, because interning can collect an object nobody holds. */
    oop name = intern_z(vm, "Transcript");
    define_global(vm, name, om_alloc(vm, vm->cls[C_TranscriptStream], FMT_FIXED, 0));

    name = intern_z(vm, "Smalltalk");
    define_global(vm, name, om_alloc(vm, vm->cls[C_SystemDictionary], FMT_FIXED, 0));
    name = intern_z(vm, "Processor");
    define_global(vm, name, om_alloc(vm, vm->cls[C_ProcessorScheduler], FMT_FIXED, 0));
    vm->sp = 0;

    install_primitives(vm);
}

bool vm_bootstrap(VM *vm) { return vm_try(vm, bootstrap, NULL); }
