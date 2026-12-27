/* Evaluates snippets and compares what the REPL would print.
 * An expected string starting with ! matches part of an error message. */
#include "../src/vm.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

static char out[1 << 16];
static size_t nout;
static int failures, checks;
static bool stress; /* run with the collector in stress mode */

static void capture(void *ctx, const char *s, size_t n)
{
    (void)ctx;
    if (n > sizeof out - 1 - nout) n = sizeof out - 1 - nout;
    memcpy(out + nout, s, n);
    nout += n;
    out[nout] = 0;
}

static VM *new_vm(uint32_t heap, uint32_t ot)
{
    VMConfig cfg = {.heap_bytes = heap, .ot_entries = ot, .gc_stress = stress, .write = capture};
    return vm_new(&cfg);
}

static void check(bool ok, const char *what)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL %s\n     got: %s\n", what, out);
}

static bool run(VM *vm, const char *src)
{
    nout = 0;
    out[0] = 0;
    /* An exact-size heap copy lets AddressSanitizer catch overreads. */
    size_t n = strlen(src);
    char *copy = malloc(n ? n : 1);
    memcpy(copy, src, n);
    bool ok = vm_repl_line(vm, copy, n);
    free(copy);
    if (!gc_check(vm)) { printf("heap is damaged after: %s\n", src); exit(1); }
    return ok;
}

static void expect(VM *vm, const char *src, const char *want)
{
    char what[400];
    snprintf(what, sizeof what, "%s\n     expected: %s", src, want);
    bool ok = run(vm, src);
    if (want[0] == '!') {
        check(!ok && strstr(out, want + 1), what);
    } else {
        size_t n = strlen(want);
        check(ok && strncmp(out, want, n) == 0 && strcmp(out + n, "\n") == 0, what);
    }
}

static const char *const snippets[][2] = {
    /* The milestone */
    {"3 + 4", "7"},
    /* Tokenizer: no reliance on spaces */
    {"3+4", "7"}, {"3-4", "-1"}, {"3 -4", "-1"}, {"3--4", "7"}, {"3 - -4", "7"},
    {"-5", "-5"}, {"(3)-4", "-1"}, {"x:=5", "5"}, {"x-1", "4"}, {"x := x+1. x", "6"},
    {"16rFF", "255"}, {"-16rFF", "-255"}, {"2r1010", "10"}, {"1e3", "1000"}, {"0e999999", "0"},
    {"\"a comment\" 3 \"another\"", "3"}, {"$a", "$a"}, {"$ ", "32 asCharacter"}, {"$'", "$'"},
    {"'it''s'", "'it''s'"}, {"''", "''"}, {"'it''s' size", "4"},
    {"#foo", "#foo"}, {"#at:put:", "#at:put:"}, {"#+", "#+"}, {"#'foo bar'", "#'foo bar'"},
    {"#'at:put:'", "#at:put:"}, {"#'3a'", "#'3a'"}, {"#->", "#->"}, {"#|", "#|"},
    {"#'a:b'", "#'a:b'"}, {"#''", "#''"},
    {"#(1 -2 $a 'b' c #d at:put: + (1 2) #(3) true nil #[1 2])",
     "(1 -2 $a 'b' #c #d #at:put: #+ (1 2) (3) true nil #[1 2])"},
    {"#(1-2)", "(1 -2)"}, {"#()", "()"}, {"#[]", "#[]"}, {"#(1) size-1", "0"},
    /* Precedence */
    {"3+4*2", "14"}, {"3+(4*2)", "11"}, {"2 + 3 squared", "11"}, {"3 negated abs", "3"},
    {"#(10 20 30) at: 1+1", "20"}, {"(3 > 2) | (1 > 2)", "true"},
    /* Statements, temps, globals */
    {"1. 2. 3", "3"}, {"1. 2. 3.", "3"}, {"^5", "5"}, {"| a b | a := b := 4. a + b", "8"},
    {"| a | a", "nil"}, {"|| 3", "3"}, {"| x | x := 100. x", "100"}, {"x", "6"},
    {"self", "nil"}, {"\"nothing\"", "nil"},
    {"undefinedThing", "!column 1: undeclared variable undefinedThing"},
    {"newName := newName + 1", "!undeclared variable newName"}, {"newName", "!undeclared variable newName"},
    {"Array := 3", "!cannot assign to class Array"}, {"nil := 3", "!cannot assign to nil"},
    {"c := Array. c := 3", "3"},
    /* Cascades */
    {"Transcript show: 'a'; show: 'b'; print: 3+4; yourself. 1", "ab71"},
    {"(Array new: 3) at: 1 put: 7; at: 2 put: 8; yourself", "(7 8 nil)"},
    {"3 + 4; * 10", "30"}, {"5 negated; + 1; - 1", "4"}, {"1 + 2; + (3 + 4; * 5)", "16"},
    {"2 squared squared; + 1", "5"}, {"3; foo", "!cascade"}, {"(3 + 4); + 1", "!cascade"},
    {"Transcript show: 'x'; cr. 2", "x\n2"},
    /* Arithmetic */
    {"7 // 2", "3"}, {"-7 // 2", "-4"}, {"7 // -2", "-4"}, {"-7 \\\\ 2", "1"}, {"7 \\\\ -2", "-1"},
    {"-7 quo: 2", "-3"}, {"-7 rem: 2", "-1"}, {"6 / 3", "2"}, {"7 / 2", "!no Fractions"},
    {"1 / 0", "!division by zero"}, {"1 // 0", "!division by zero"}, {"1 \\\\ 0", "!division by zero"},
    {"1073741823", "1073741823"}, {"-1073741824", "-1073741824"},
    {"1073741824", "!too large"}, {"99999999999999999999999", "!too large"}, {"9e99", "!too large"},
    {"1073741823 + 1", "!too large"}, {"-1073741824 - 1", "!too large"}, {"-1073741824 // -1", "!too large"},
    {"-1073741824 quo: -1", "!too large"}, {"-1073741824 / -1", "!too large"},
    {"100000 * 100000", "!too large"}, {"3 + 'a'", "!argument must be an integer"},
    {"1 bitShift: 29", "536870912"}, {"1 bitShift: 30", "!too large"}, {"-1 bitShift: 30", "-1073741824"},
    {"-8 bitShift: -1", "-4"}, {"1 bitShift: -1073741824", "0"}, {"1 bitShift: 1073741823", "!too large"},
    {"12 bitAnd: 10", "8"}, {"12 bitOr: 3", "15"}, {"-1 bitXor: 0", "-1"},
    /* Identity and equality */
    {"3 = 3", "true"}, {"3 = 'a'", "false"}, {"3 ~= 4", "true"}, {"3 ~= 'a'", "true"},
    {"'abc' = 'abc'", "true"}, {"'abc' == 'abc'", "false"}, {"#abc == #abc", "true"},
    {"'abc' hash = 'abc' hash", "true"}, {"'abc' asSymbol == #abc", "true"}, {"#abc asString", "'abc'"},
    {"#abc asString class", "String"}, {"nil isNil", "true"}, {"3 isNil", "false"}, {"3 ~~ 4", "true"},
    /* Objects */
    {"3 class", "SmallInteger"}, {"3 class class", "SmallInteger class"}, {"nil class", "UndefinedObject"},
    {"$a class", "Character"}, {"$a value", "97"}, {"97 asCharacter", "$a"}, {"$a < $b", "true"},
    {"Object new", "an Object"}, {"Object superclass", "ProtoObject"}, {"ProtoObject superclass", "nil"},
    {"String new: 0", "''"}, {"Array new: 2", "(nil nil)"}, {"Array name", "#Array"},
    {"SmallInteger new", "!cannot be instantiated"}, {"Symbol new: 3", "!cannot be instantiated"},
    {"Object new: 3", "!not indexable"}, {"Array new: -1", "!negative"},
    {"Array new: 1073741823", "!object too large"}, {"Array new: 1000000", "!heap is full"}, {"3 + 4", "7"},
    {"#(1 2) at: 3", "!out of bounds"}, {"#(1 2) at: 0", "!out of bounds"}, {"3 at: 1", "!not indexable"},
    {"Object new at: 1", "!not indexable"}, {"#abc at: 1 put: $x", "!cannot be modified"},
    {"'abc' at: 2", "$b"}, {"(String new: 1) at: 1 put: 3", "!must be a Character"},
    {"#[1 2] at: 1", "1"}, {"'abc' , 'def'", "'abcdef'"}, {"#(1) , #(2)", "(1 2)"}, {"'a' , #(1)", "!wrong kind"},
    {"3 printString", "'3'"}, {"'a' printString", "'''a'''"}, {"(1 -> 2) value", "2"},
    {"a := Array new: 2. a at: 1 put: a; at: 2 put: 5; yourself", "(((((...) 5) 5) 5) 5)"},
    {"3 foo: 4 bar: 5", "!SmallInteger doesNotUnderstand: #foo:bar:"}, {"nil foo", "!UndefinedObject doesNotUnderstand: #foo"},
    /* Syntax errors */
    {"(3", "!column 3: ) expected"}, {"3 +", "!code ends here"}, {"'abc", "!no closing quote"},
    {"\"abc", "!comment has no closing quote"}, {"#(1", "!no closing )"}, {"3 4", "!end of statement expected"},
    {"3.14", "!Floats"}, {"16r", "!digits expected"}, {"99r1", "!radix"},
    {"#", "!expected a symbol"}, {"$", "!character expected"}, {"^3. 4", "!can never run"}, {"| a a |", "!already declared"},
    {"| self |", "!reserved"}, {"#[256]", "!0 to 255"}, {"| a", "!variable name expected"}, {"}", "!expression expected"},
    {"super foo", "!only makes sense in a method"}, {"`", "!unexpected character"},
};

static const char *const block_snippets[][2] = {
    /* Real blocks */
    {"[3] value", "3"}, {"[] value", "nil"}, {"[3]", "a BlockClosure"}, {"[:x | x + 1] value: 4", "5"},
    {"[:x :y | x * y] value: 3 value: 4", "12"}, {"[:a :b :c :d | a + b + c + d] value: 1 value: 2 value: 3 value: 4", "10"},
    {"[:a :b | a - b] valueWithArguments: #(9 4)", "5"}, {"[:x] value: 3", "nil"}, {"[:x | ] value: 3", "nil"},
    {"[:x | | t | t := x. t + 1] value: 3", "4"}, {"[:x || t | t] value: 3", "nil"}, {"[:a :b | a] numArgs", "2"},
    {"[1. 2. 3] value", "3"}, {"[:x | x] value", "!block takes 1 argument, not 0"}, {"[3] value: 4", "!block takes 0 arguments, not 1"},
    {"[[[7] value] value] value", "7"}, {"[:x | [:y | x + y]] value: 3", "a BlockClosure"},
    {"([:x | [:y | x + y]] value: 3) value: 4", "7"}, {"(([:x | [:y | [:z | x * y + z]]] value: 2) value: 3) value: 4", "10"},
    /* Captured variables are shared, not copied */
    {"| n b | n := 1. b := [n := n + 1]. b value. b value. n", "3"},
    {"| n b | b := [n]. n := 5. b value", "5"},
    {"| a b | a := [:x | b := x]. a value: 9. b", "9"},
    {"| mk c d | mk := [| n | n := 0. [n := n + 1]]. c := mk value. d := mk value. c value. c value. d value. c value * 10 + d value", "32"},
    /* Each trip round an inlined loop has its own variables */
    {"| bs | bs := Array new: 3. 1 to: 3 do: [:i | bs at: i put: [i]]. bs collect: [:b | b value]", "(1 2 3)"},
    {"| bs | bs := Array new: 3. 1 to: 3 do: [:i | | t | t := i * 10. bs at: i put: [t := t + 1]]. "
     "(bs at: 1) value. bs collect: [:b | b value]", "(12 21 31)"},
    {"| r | r := Array new: 3. 1 to: 3 do: [:i | | t | r at: i put: t. t := i]. r", "(nil nil nil)"},
    {"| r | r := Array new: 2. 1 to: 2 do: [:i | | t | r at: i put: t. t := i. [t] value]. r", "(nil nil)"},
    {"| x bs | x := 0. bs := Array new: 2. 1 to: 2 do: [:i | bs at: i put: [x := x + i]]. bs do: [:b | b value]. x", "3"},
    {"| x | x := 1. true ifTrue: [| y | y := x. [y := y + 1. x := y] value]. x", "2"},
    /* Conditionals, inlined */
    {"3 > 2 ifTrue: ['yes'] ifFalse: ['no']", "'yes'"}, {"3 < 2 ifTrue: ['yes'] ifFalse: ['no']", "'no'"},
    {"3 < 2 ifFalse: ['a'] ifTrue: ['b']", "'a'"}, {"3 < 2 ifTrue: [1]", "nil"}, {"3 > 2 ifFalse: [1]", "nil"},
    {"true ifTrue: []", "nil"}, {"3 ifTrue: [1]", "!SmallInteger is not a Boolean"}, {"nil ifFalse: [1]", "!UndefinedObject is not a Boolean"},
    {"(true ifTrue: [^5]). 6", "5"}, {"true ifTrue: [:x | 1]", "!must take no arguments"},
    {"(3 > 2 and: [2 > 1]) & (false or: [true])", "true"}, {"false and: [1/0]", "false"}, {"true or: [1/0]", "true"},
    {"3 and: [true]", "!not a Boolean"}, {"1 + (true ifTrue: [2] ifFalse: [3])", "3"},
    {"nil ifNil: [4]", "4"}, {"3 ifNil: [4]", "3"}, {"3 ifNotNil: [:x | x + 1]", "4"}, {"nil ifNotNil: [:x | x + 1]", "nil"},
    {"3 ifNotNil: [7]", "7"}, {"3 ifNil: [0] ifNotNil: [:x | x * 2]", "6"}, {"nil ifNil: [0] ifNotNil: [:x | x * 2]", "0"},
    {"3 ifNotNil: [:x | x * 2] ifNil: [0]", "6"}, {"nil ifNotNil: [:x | x * 2] ifNil: [0]", "0"},
    {"(3 ifNotNil: [:x | [x]]) value", "3"},
    /* and the same as real messages */
    {"| b | b := ['yes']. true ifTrue: b", "'yes'"}, {"| b | b := ['no']. false ifTrue: ['yes'] ifFalse: b", "'no'"},
    {"| b | b := [1/0]. false and: b", "false"}, {"| b | b := [:x | x + 1]. 3 ifNotNil: b", "4"}, {"| b | b := [2]. nil ifNil: b", "2"},
    {"true ifTrue: [1]; ifFalse: [2]", "nil"}, {"true ifFalse: [2]; ifTrue: [1]; yourself", "true"}, {"3 ifTrue: 4", "!doesNotUnderstand: #ifTrue:"},
    /* Loops */
    {"| i | i := 0. [i < 10] whileTrue: [i := i + 3]. i", "12"}, {"| i | i := 0. [i >= 10] whileFalse: [i := i + 3]. i", "12"},
    {"| i | i := 0. [i := i + 1. i < 5] whileTrue. i", "5"}, {"| i | i := 0. [i := i + 1. i = 5] whileFalse. i", "5"},
    {"| i | i := 0. [i := i + 1. i = 7 ifTrue: [^i]] repeat", "7"}, {"[false] whileTrue: [1]", "nil"}, {"[3] whileTrue: [1]", "!not a Boolean"},
    {"| s | s := 0. 1 to: 10 do: [:i | s := s + i]. s", "55"}, {"| s | s := 0. 10 to: 1 by: -3 do: [:i | s := s * 10 + i]. s", "10741"},
    {"5 to: 1 do: [:i | 1/0]", "5"}, {"| s | s := 0. 5 timesRepeat: [s := s + 2]. s", "10"}, {"0 timesRepeat: [1/0]", "0"},
    {"1 to: 3 do: [4]", "!must take one argument"}, {"1 to: 3 do: [:i | i := 4]", "!cannot assign to argument i"},
    {"1 to: 3 by: 0 do: [:i | i]", "!step must not be zero"}, {"| b s | s := 0. b := [:i | s := s + i]. 1 to: 4 do: b. s", "10"},
    {"| b s | s := 0. b := [:i | s := s + i]. 9 to: 1 by: -4 do: b. s", "15"},
    {"| s | s := 0. 1 to: 3 do: [:i | 1 to: 3 do: [:j | s := s + (i * j)]]. s", "36"},
    {"| c b i | i := 0. c := [i < 3]. b := [i := i + 1]. c whileTrue: b. i", "3"},
    {"| s | s := 0. 1 to: 100000 do: [:i | s := i]. s", "100000"},
    {"1 to: 2 do: [:i | ]. 9", "9"}, {"[1. ] value", "1"}, {"3 + 4; yourself; * 2", "6"},
    {"[:x | x foo: [1] bar: 2; yourself] value: 3", "!doesNotUnderstand: #foo:bar:"},
    {"(true ifTrue: [3] ifFalse: [4]) + 1; * 2", "6"},
    /* Non-local return */
    {"#(1 2 3) do: [:x | x = 2 ifTrue: [^x * 100]]. 0", "200"}, {"#(1 2 3) detect: [:x | x > 1] ifNone: [0]", "2"},
    {"#(1 2 3) detect: [:x | x > 5] ifNone: [0]", "0"}, {"[^3] value. 4", "3"},
    {"stale := [^3]. 1", "1"}, {"stale value", "!has already returned"}, {"[stale value] value", "!has already returned"},
    /* Collections */
    {"#(1 2 3) collect: [:x | x squared]", "(1 4 9)"}, {"'abc' collect: [:c | (c value + 1) asCharacter]", "'bcd'"},
    {"#(1 2 3 4) select: [:x | x even]", "(2 4)"}, {"#(1 2 3 4) reject: [:x | x even]", "(1 3)"},
    {"#(1 2 3) inject: 0 into: [:a :b | a + b]", "6"}, {"#(1 2 3) reversed", "(3 2 1)"}, {"'hello' reversed", "'olleh'"},
    {"#(3 4) includes: 4", "true"}, {"#(3 4) indexOf: 5", "0"}, {"#(1 (2 'x')) = #(1 (2 'x'))", "true"}, {"#(1 2) = #(1 3)", "false"},
    {"#(1 (2 'x')) hash = #(1 (2 'x')) hash", "true"}, {"#abc reversed", "'cba'"}, {"'abc' copyFrom: 2 to: 3", "'bc'"},
    {"#(1 2) do: [:x | Transcript print: x] separatedBy: [Transcript show: ', ']. 0", "1, 20"},
    {"3 max: 4", "4"}, {"-3 abs", "3"}, {"3 between: 1 and: 5", "true"}, {"(1 -> 2) key", "1"},
    /* Syntax errors */
    {"[3", "!] expected"}, {"[:x x]", "!| expected after the block arguments"}, {"[: | 3]", "!variable name expected"},
    {"[:x :x | 3]", "!already declared"}, {"3]", "!end of statement expected"}, {"[3)", "!end of statement expected"},
    {"1 to: 3 do: [:i i]", "!followed by |"}, {"[^3. 4]", "!can never run"}, {"{3}", "!not supported yet"},
    /* Classes */
    {"3 class class class", "Metaclass"}, {"Metaclass class class == Metaclass", "true"},
    {"ProtoObject class superclass", "Class"}, {"Object class superclass", "ProtoObject class"},
    {"Array class superclass", "ArrayedCollection class"}, {"Class class", "Class class"}, {"Class superclass", "ClassDescription"},
    {"Metaclass superclass", "ClassDescription"}, {"Array class name", "'Array class'"}, {"Array class soleInstance == Array", "true"},
    {"Array class new", "!cannot be instantiated"}, {"Array class class class", "Metaclass class"},
    {"3 isKindOf: Integer", "true"}, {"3 isKindOf: Array", "false"}, {"Array isKindOf: Class", "true"}, {"Array inheritsFrom: Object", "true"},
    {"Object subclass: #Leg instanceVariableNames: 'angle speed'", "Leg"}, {"Leg new", "a Leg"}, {"Leg class class", "Metaclass"},
    {"Leg class superclass", "Object class"}, {"Leg compile: 'angle ^angle'", "#angle"}, {"Leg new angle", "nil"},
    {"Leg compile: 'angle: a angle := a'", "#angle:"}, {"(Leg new angle: 30; yourself) angle", "30"},
    {"Leg compile: 'speed ^speed'. Leg compile: 'speed: s speed := s'. (Leg new angle: 1; speed: 2; yourself) speed", "2"},
    {"Leg class compile: 'angle: a ^super new angle: a; yourself'", "#angle:"}, {"(Leg angle: 45) angle", "45"},
    {"Leg subclass: #Knee instanceVariableNames: 'lock'", "Knee"}, {"(Knee angle: 5) class", "Knee"},
    {"Knee compile: 'angle ^super angle + 1000'. (Knee angle: 5) angle", "1005"},
    {"Knee compile: 'lock: x lock := x. ^[:y | lock := lock + y. lock * angle]'. ((Knee angle: 5) lock: 1) value: 2", "15"},
    {"Knee compile: 'both ^super angle; speed'. (Knee angle: 5) both", "nil"},
    {"Knee compile: 'bad ^super'", "!super must be sent a message"}, {"Knee compile: 'bad ^3 + super'", "!super must be sent a message"},
    {"Knee compile: 'inBlock ^[super angle] value'. (Knee angle: 5) inBlock", "5"},
    {"Knee compile: 'bad ^('", "!expression expected"}, {"Knee compile: 3", "!must be a String"},
    {"Object subclass: #Leg instanceVariableNames: 'angle speed'", "Leg"}, {"(Leg angle: 45) angle", "45"},
    {"Object subclass: #Leg", "!already exists"}, {"Leg subclass: #Foot instanceVariableNames: 'angle'", "!already defined"},
    {"Object subclass: #foot", "!capitalized"}, {"Object subclass: #Foot instanceVariableNames: '3x'", "!bad instance variable"},
    {"String subclass: #Foot instanceVariableNames: 'x'", "!cannot have instance variables"}, {"Leg := 3", "!cannot assign to class"},
    {"(Array subclass: #Tagged instanceVariableNames: 'tag') new: 2", "a Tagged"},
    {"Tagged compile: 'tag: t tag := t'. Tagged compile: 'tag ^tag'. "
     "t := (Tagged new: 2) tag: 7; at: 1 put: 8; yourself. #(1 2) collect: [:i | i = 1 ifTrue: [t tag] ifFalse: [t at: 1]]", "(7 8)"},
    {"t size", "2"}, {"t at: 3", "!out of bounds"}, {"t tag", "7"},
    {"ByteArray subclass: #Packet", "Packet"}, {"(Packet new: 2) at: 1 put: 200; at: 1", "200"},
    {"3 error: 'custom'", "!custom"}, {"Collection new do: [:x | x]", "!should have overridden"},
};

/* Walk every link between the built-in classes. */
static void test_hierarchy(VM *vm)
{
    oop meta = vm->cls[C_Metaclass];
    for (int i = 0; i < C_COUNT; i++) {
        oop c = vm->cls[i], m = class_of(vm, c), super = om_get(vm, c, CLASS_SUPER);
        check(class_of(vm, m) == meta, "a metaclass is an instance of Metaclass");
        check(om_get(vm, m, META_THIS_CLASS) == c, "a metaclass knows its class");
        check(om_get(vm, m, CLASS_SUPER) == (super == OOP_NIL ? vm->cls[C_Class] : class_of(vm, super)),
              "metaclass inheritance mirrors class inheritance");
        check(inherits_from(vm, c, vm->cls[C_ProtoObject]) && inherits_from(vm, m, vm->cls[C_Class]), "everything is rooted");
        check(om_size(vm, c) == CLASS_SIZE && om_size(vm, m) == CLASS_SIZE, "class sizes");
    }
    check(class_fields(vm, vm->cls[C_Class]) == CLASS_SIZE && class_fields(vm, meta) == CLASS_SIZE &&
              class_fields(vm, vm->cls[C_BlockClosure]) == BLOCK_SIZE, "declared fields match the VM's layout");
}

static void test_cache(VM *vm)
{
    run(vm, "3 even");
    uint32_t before = vm->cache_misses;
    run(vm, "1 to: 1000 do: [:i | i even]");
    check(vm->cache_misses - before < 5, "repeated sends hit the method cache");
    /* An override installed after the inherited method was cached */
    run(vm, "Object subclass: #Base");
    run(vm, "Base subclass: #Derived");
    run(vm, "Base compile: 'who ^1'. d := Derived new");
    expect(vm, "d who", "1");
    expect(vm, "Derived compile: 'who ^2'. d who", "2");
    expect(vm, "Base compile: 'who ^3'. d who * 10 + Base new who", "23");
}

static VM *interrupt_after_output;
static void capture_and_interrupt(void *ctx, const char *s, size_t n)
{
    capture(ctx, s, n);
    if (nout > 20) interrupt_after_output->interrupt = true;
}

static void test_interrupt(VM *vm)
{
    static const char *const loops[] = {
        "[Transcript show: 'x'] repeat", "[Transcript show: 'x'. true] whileTrue", "[true] whileTrue: [Transcript show: 'x']",
        "| b | b := [Transcript show: 'x'. true]. b whileTrue",
    };
    interrupt_after_output = vm;
    vm->write = capture_and_interrupt;
    for (size_t i = 0; i < sizeof loops / sizeof loops[0]; i++) expect(vm, loops[i], "!interrupted");
    vm->write = capture;
    expect(vm, "3 + 4", "7");
}

static void test_methods(VM *vm)
{
    check(vm_define(vm, "SmallInteger", "fib ^self < 2 ifTrue: [self] ifFalse: [(self - 1) fib + (self - 2) fib]"), "define fib");
    expect(vm, "20 fib", "6765");
    check(vm_define(vm, "SmallInteger", "find: b #(5 6 7) do: [:x | (b value: x) ifTrue: [^x]]. ^nil"), "define find:");
    expect(vm, "(3 find: [:x | x > 5]) + 1", "7");
    check(vm_define(vm, "SmallInteger", "adder ^[:x | self + x]"), "define adder");
    expect(vm, "3 adder value: 4", "7");
    check(vm_define(vm, "SmallInteger", "arg: a | t | t := a. ^[t := t + a]"), "define arg:");
    expect(vm, "| b | b := 0 arg: 5. b value. b value", "15");
    check(vm_define(vm, "SmallInteger", "escape ^[:x | ^x]"), "define escape");
    expect(vm, "3 escape value: 4", "!has already returned");
    expect(vm, "#(1) do: [:x | x zork]", "!doesNotUnderstand: #zork");
    check(strstr(out, "in ArrayedCollection>>#do:") != NULL, "traceback through a block");
    check(vm_define(vm, "SmallInteger", "oops ^[self zork] value"), "define oops");
    run(vm, "3 oops");
    check(strstr(out, "in [] in SmallInteger>>#oops") != NULL, "traceback names the block");
    check(vm_define(vm, "Array class", "pair ^self new: 2"), "define a class method");
    expect(vm, "Array pair", "(nil nil)");

    check(vm_define(vm, "SmallInteger", "double ^self + self"), "define double");
    expect(vm, "4 double double", "16");
    check(vm_define(vm, "SmallInteger", "plus: a times: b | t | t := self + a. ^t * b"), "define plus:times:");
    expect(vm, "1 plus: 2 times: 3 double", "18");
    check(vm_define(vm, "SmallInteger", "double ^self * 200"), "redefine double");
    expect(vm, "4 double", "800");
    check(vm_define(vm, "Object", "nothing"), "define an empty method");
    expect(vm, "7 nothing", "7");
    check(vm_define(vm, "Object", "forever ^self forever"), "define forever");
    expect(vm, "3 forever", "!recursion too deep");
    check(strstr(out, "in Object>>#forever") != NULL, "traceback names the method");
    check(!vm_define(vm, "Object", "bad: x x := 3"), "assigning to an argument is refused");
    check(!vm_define(vm, "Object", "bad typo := 3"), "a method cannot create a global");
    check(!vm_define(vm, "Nonsense", "foo ^1"), "an unknown class is refused");
    expect(vm, "3 + 4", "7");
}

static void test_limits(VM *vm)
{
    static char big[20000];
    size_t n = 0;
    for (int i = 0; i < 1000; i++) big[n++] = '(';
    big[n] = 0;
    expect(vm, big, "!nested too deeply");
    for (n = 0; n < 2000; n += 2) memcpy(big + n, "#(", 3);
    expect(vm, big, "!nested too deeply");
    for (n = 0; n < 5000; n += 5) memcpy(big + n, "1+1. ", 6);
    expect(vm, big, "!code is too long");
    n = 0;
    for (int i = 0; i < 300; i++) n += (size_t)sprintf(big + n, "%d. ", 1000 + i);
    expect(vm, big, "!too many literals");
    n = 0;
    for (int i = 0; i < 1000; i++) big[n++] = '[';
    big[n] = 0;
    expect(vm, big, "!nested too deeply");
    n = 0;
    for (int i = 0; i < 18; i++) n += (size_t)sprintf(big + n, "true ifTrue: [");
    n += (size_t)sprintf(big + n, "7");
    for (int i = 0; i < 18; i++) big[n++] = ']';
    big[n] = 0;
    expect(vm, big, "7");
    n = (size_t)sprintf(big, "| ");
    for (int i = 0; i < 70; i++) n += (size_t)sprintf(big + n, "a%d ", i);
    sprintf(big + n, "|");
    expect(vm, big, "!too many variables");
    n = (size_t)sprintf(big, "#(");
    for (int i = 0; i < 3000; i++) n += (size_t)sprintf(big + n, "1 ");
    expect(vm, big, "!stack overflow");
    /* A wide array of itself would print 500^4 elements without a cap. */
    check(run(vm, "w := Array new: 500. w at: 1 put: w; at: 2 put: w; at: 3 put: w") && nout < 5000, "print cap");
    expect(vm, "w printString size > 5000", "false");
    /* Grows the globals and the symbol table many times over. */
    for (int i = 0; i < 300; i++) {
        snprintf(big, sizeof big, "global%d := %d", i, i);
        run(vm, big);
    }
    expect(vm, "global0 + global150 + global299", "449");
}

static long number(VM *vm, const char *src) { return run(vm, src) ? atol(out) : -1; }

static void test_gc(VM *vm)
{
    /* Garbage is reclaimed, including cycles, and memory use is stable. */
    static const char *const garbage[] = {
        "1 to: 20000 do: [:i | i printString]",
        "1 to: 5000 do: [:i | | a | a := Array new: 2. a at: 1 put: a. a at: 2 put: [a]]",
        "1 to: 2000 do: [:i | #(3 1 2) collect: [:x | x -> [i]]]",
        "1 to: 500 do: [:i | SmallInteger compile: 'tmp ^''abc'' , ''def''']",
        "1 to: 300 do: [:i | (Array new: 5000) at: 1 put: i]",
    };
    run(vm, "SmallInteger compile: 'tmp ^''abc'' , ''def'''");
    for (size_t i = 0; i < sizeof garbage / sizeof garbage[0]; i++) {
        run(vm, garbage[i]); /* settle: symbols the snippet uses stay */
        long bytes = number(vm, "Smalltalk garbageCollect"), objects = number(vm, "Smalltalk objectCount");
        check(run(vm, garbage[i]), garbage[i]);
        check(number(vm, "Smalltalk garbageCollect") == bytes, "bytes are reclaimed");
        check(number(vm, "Smalltalk objectCount") == objects, "objects are reclaimed");
    }
    /* Deeper than the mark stack, linked by the first and the last field */
    for (int first = 0; first < 2; first++) {
        char src[200];
        snprintf(src, sizeof src, "k := nil. 1 to: 3000 do: [:i | k := %s]. Smalltalk garbageCollect. 1",
                 first ? "k -> i" : "i -> k");
        expect(vm, src, "1");
        snprintf(src, sizeof src, "| n p | n := 0. p := k. [p isNil] whileFalse: [n := n + p %s. p := p %s]. n",
                 first ? "value" : "key", first ? "key" : "value");
        expect(vm, src, "4501500");
    }
    /* A bushy tree, wide and deep */
    check(vm_define(vm, "SmallInteger", "tree | a | self = 0 ifTrue: [^7]. a := Array new: 3. "
                                        "1 to: 3 do: [:i | a at: i put: (self - 1) tree]. ^a"), "define tree");
    check(vm_define(vm, "Object", "leaves ^1"), "define leaves");
    check(vm_define(vm, "Array", "leaves ^self inject: 0 into: [:a :b | a + b leaves]"), "define Array leaves");
    expect(vm, "k := nil. t := 6 tree. Smalltalk garbageCollect. t leaves", "729");
    /* What must survive does, unchanged */
    run(vm, "t := nil. o := Object new. h := o identityHash. b := [:x | | n | n := x. [n := n + 1]] value: 5. s := 'text' , 'ual'");
    run(vm, "1 to: 20000 do: [:i | i printString]");
    expect(vm, "o identityHash = h", "true");
    expect(vm, "b value. b value", "7");
    expect(vm, "s", "'textual'");
    expect(vm, "s asSymbol == #textual", "true");
    /* Filling memory is an error that can be recovered from */
    expect(vm, "k := nil. [k := k -> (Array new: 50)] repeat", "!heap is full");
    expect(vm, "k := nil. 3 + 4", "7");
    expect(vm, "k := nil. [k := k -> 1] repeat", "!object table is full");
    expect(vm, "k := nil. 'still ' , 'alive'", "'still alive'");
}

/* Compile from a heap String while memory is so tight that collections
 * happen in the middle; the source must stay put. */
static void test_pinning(void)
{
    static const char src[] =
        "1 to: 300 do: [:i | junk at: (i bitAnd: 7) + 1 put: (String new: i * 3). "
        "SmallInteger compile: 'pinned ^#(1 2 (3 ''four'' five) $6) size + ' , i printString , ' + ''some text'' size'. "
        "bad := bad + (0 pinned - i - 13)]. bad";
    int tight = 0;
    for (uint32_t heap = 24000; heap < 40000; heap += stress ? 3996 : 396) {
        VM *vm = new_vm(heap, 8192);
        if (!vm) continue;
        run(vm, "junk := Array new: 8. bad := 0");
        if (run(vm, src)) {
            check(strcmp(out, "0\n") == 0, "methods compiled under memory pressure are right");
            tight += vm->gc_count > 10;
        } else {
            check(strstr(out, "out of memory") != NULL, "the only failure is running out of memory");
            /* About 26 KB is live at the peak, and 1 KB is held back. */
            check(heap < 32000, "memory is not reported full while there is room");
        }
        if (getenv("SHOW")) printf("heap %u: %u collections, %s", heap, vm->gc_count, out);
        vm_delete(vm);
    }
    check(tight > (stress ? 0 : 5), "several heaps were tight enough to keep collecting");
}

/* Running out of memory at any point must be an error, never a crash. */
static void test_exhaustion(void)
{
    int refused = 0, started = 0;
    for (uint32_t heap = 0; heap < 60000; heap += stress ? 4212 : 212) {
        VM *vm = new_vm(heap, 8192);
        if (!vm) { refused++; continue; }
        started++;
        for (int i = 0; i < 400; i++) {
            char line[64];
            snprintf(line, sizeof line, "v%d := 'abc' , 'def'", i);
            run(vm, line);
        }
        check(!run(vm, "Array new: 9000") && strstr(out, "heap is full"), "full heap reports an error");
        vm_delete(vm);
    }
    check(refused && started, "both too small and big enough heaps were tried");
    for (uint32_t ot = 1; ot < 1500; ot += stress ? 211 : 7) {
        VM *vm = new_vm(256 * 1024, ot);
        if (!vm) continue;
        for (int i = 0; i < 1500; i++) {
            char line[64];
            snprintf(line, sizeof line, "'key%d' asSymbol", i); /* symbols are kept */
            if (!run(vm, line)) break;
        }
        check(strstr(out, "object table is full") != NULL, "full object table reports an error");
        vm_delete(vm);
    }
}

/* Random code can loop forever, so a timer keeps interrupting it. */
static VM *fuzz_vm;
static void on_timer(int sig) { (void)sig; if (fuzz_vm) fuzz_vm->interrupt = true; }

/* Random token soup: the sanitizers and asserts are the test. */
static void test_fuzz(int rounds, uint32_t seed)
{
    static const char *const words[] = {
        "3", "-4", "1073741823", "x", "y", ":=", "^", ".", ";", "(", ")", "#(", "#[", "]", "'s'", "#sym", "$a",
        "|", "| t |", "+", "-", "*", "//", "\\\\", "=", "==", ",", "->", "at:", "put:", "new:", "Array", "String", "Object", "new",
        "class", "size", "printString", "nil", "true", "self", "hash", "superclass", "name", "asSymbol", "value", "bitShift:",
        "\"c\"", "'", "\"", "16r", "[", "[", "]", "[:i |", "[:i |", "]", "ifTrue:", "ifFalse:", "whileTrue:", "whileTrue", "repeat", "to:", "do:", "timesRepeat:",
        "ifNil:", "ifNotNil:", "and:", "collect:", "i", "t", "value:", "subclass:", "super", "yourself", "asCharacter", "Transcript", "show:", "Symbol", "key", "asString", "\xc3\xa9",
    };
    signal(SIGALRM, on_timer);
    struct itimerval tick = {{0, 5000}, {0, 5000}};
    setitimer(ITIMER_REAL, &tick, NULL);
    VM *vm = NULL;
    int good = 0;
    for (int i = 0; i < rounds; i++) {
        if (i % 500 == 0) {
            fuzz_vm = NULL;
            vm_delete(vm);
            fuzz_vm = vm = new_vm(64 * 1024, 2048);
            run(vm, "x := 5. y := #(1 2 3)");
        }
        char line[256] = "";
        size_t n = 0;
        seed = seed * 1664525u + 1013904223u;
        uint32_t count = 1 + (seed >> 16) % 16;
        for (uint32_t k = 0; k < count; k++) {
            seed = seed * 1664525u + 1013904223u;
            n += (size_t)snprintf(line + n, sizeof line - n, "%s%s",
                                  words[(seed >> 8) % (sizeof words / sizeof words[0])], seed >> 30 ? " " : "");
        }
        good += run(vm, line);
    }
    fuzz_vm = NULL;
    vm_delete(vm);
    check(good > rounds / 100, "some of the fuzz input is valid");
    printf("fuzz: %d of %d lines evaluated without error\n", good, rounds);
}

static void test_snippets(void)
{
    VM *vm = new_vm(256 * 1024, 8192);
    if (!vm) { check(false, "vm_new"); return; }
    printf("after boot: %u heap bytes, %u objects\n", vm->heap_used, vm->ot_live);
    for (size_t i = 0; i < sizeof snippets / sizeof snippets[0]; i++) expect(vm, snippets[i][0], snippets[i][1]);
    test_hierarchy(vm);
    for (size_t i = 0; i < sizeof block_snippets / sizeof block_snippets[0]; i++)
        expect(vm, block_snippets[i][0], block_snippets[i][1]);
    test_hierarchy(vm);
    vm_delete(vm);
    vm = new_vm(256 * 1024, 8192);
    if (!stress) test_cache(vm); /* every collection empties the cache */
    test_interrupt(vm);
    test_methods(vm);
    test_limits(vm);
    vm_delete(vm);
}

/* test_vm section [normal|stress] [fuzz rounds] [fuzz seed]. Sections are
 * independent, so the Makefile runs them side by side. */
int main(int argc, char **argv)
{
    const char *section = argc > 1 ? argv[1] : "";
    stress = argc > 2 && strcmp(argv[2], "stress") == 0;
    if (strcmp(section, "snippets") == 0) {
        test_snippets();
    } else if (strcmp(section, "gc") == 0) {
        VM *vm = stress ? NULL : new_vm(256 * 1024, 8192);
        if (vm) test_gc(vm); /* makes too much garbage for stress mode */
        vm_delete(vm);
        test_pinning();
    } else if (strcmp(section, "exhaustion") == 0) {
        test_exhaustion();
    } else if (strcmp(section, "fuzz") == 0) {
        test_fuzz(argc > 3 ? atoi(argv[3]) : 100000, argc > 4 ? (uint32_t)atoi(argv[4]) : 12345);
    } else {
        fprintf(stderr, "usage: %s snippets|gc|exhaustion|fuzz [normal|stress] [rounds] [seed]\n", argv[0]);
        return 2;
    }
    printf("%s%s: %d checks, %d failures\n", section, stress ? " (stress)" : "", checks, failures);
    return failures != 0;
}
