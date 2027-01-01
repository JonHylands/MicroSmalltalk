#define _GNU_SOURCE
/* Evaluates snippets and compares what the REPL would print.
 * An expected string starting with ! matches part of an error message. */
#include "../src/settings.h"
#include "../src/hal.h"
#include "../src/hal_linux.h"
#include "../src/link.h"
#include "../tools/build.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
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

extern const uint32_t mst_base_image[];
extern const size_t mst_base_image_size;
#define BASE_OBJECTS (((const ImageHeader *)mst_base_image)->ot_used) /* the least there can be */
static bool copied; /* run with classes copied to RAM */
static bool flat;   /* run without a memory for young objects */

/* A VM with the firmware image, or NULL if it does not fit. */
static VM *new_vm(uint32_t heap, uint32_t ot)
{
    /* An eighth is for young objects, or, if that is very little, none. */
    uint32_t young = flat ? 0 : heap / 8 < 16384 ? heap / 8 : 16384;
    VMConfig cfg = {.heap_bytes = heap - young, .young_bytes = young, .ot_entries = ot, .gc_stress = stress, .write = capture};
    VM *vm = vm_new(&cfg);
    if (vm && vm_load(vm, mst_base_image, mst_base_image_size) && (!copied || vm_copy_classes(vm))) return vm;
    vm_delete(vm);
    return NULL;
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
    bool ok = vm_repl(vm, copy, n, true) == REPL_OK;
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
    /* Copying and adding up */
    {"#[1 2 3 4 5] sumFrom: 2 to: 4", "9"},
    {"{#[5 6 5] indexOf: 5 from: 1. #[5 6 5] indexOf: 5 from: 2. #[5 6 5] indexOf: 5 from: 4. #[] indexOf: 5 from: 1. #[5] indexOf: 261 from: 1}", "(1 3 0 0 0)"},
    {"#[1] indexOf: 1 from: 0", "!out of bounds"},
    {"{Smalltalk millisecondsSince: Smalltalk milliseconds - 5. Smalltalk millisecondsSince: (Smalltalk milliseconds - 1073741000 bitAnd: 1073741823)}", "(5 1073741000)"},
    {"#[1 2] sumFrom: 1 to: 0", "0"},
    {"#[1 2] sumFrom: 1 to: 3", "!out of bounds"},
    {"(ByteArray new: 5) replaceFrom: 2 to: 4 with: #[7 8 9 10] startingAt: 2", "#[0 8 9 10 0]"},
    {"(Array new: 3) replaceFrom: 1 to: 2 with: #(a $b 3) startingAt: 2", "($b 3 nil)"},
    {"| a | a := #(1 2 3 4 5) copyFrom: 1 to: 5. a replaceFrom: 2 to: 5 with: a startingAt: 1. a", "(1 1 2 3 4)"},
    {"| a | a := #(1 2 3 4 5) copyFrom: 1 to: 5. a replaceFrom: 1 to: 4 with: a startingAt: 2. a", "(2 3 4 5 5)"},
    {"(String new: 3) replaceFrom: 1 to: 3 with: 'xyz' startingAt: 1", "'xyz'"},
    {"(ByteArray new: 2) replaceFrom: 1 to: 3 with: #[1 2 3] startingAt: 1", "!out of bounds"},
    {"(ByteArray new: 2) replaceFrom: 1 to: 2 with: #[1 2 3] startingAt: 3", "!out of bounds"},
    {"(ByteArray new: 2) replaceFrom: 1 to: 2 with: #(1 2) startingAt: 1", "!cannot copy between"},
    {"#abc replaceFrom: 1 to: 1 with: 'x' startingAt: 1", "!cannot be modified"},
    {"(ByteArray new: 2) replaceFrom: 1 to: 0 with: #[] startingAt: 1", "#[0 0]"},
    {"(ByteArray new: 4) shortAt: 1 put: -2 bigEndian: false; shortAt: 3 put: 258 bigEndian: true; yourself", "#[254 255 1 2]"},
    {"'hello' copyFrom: 2 to: 4", "'ell'"},
    {"#(1 2 3) copyFrom: 3 to: 2", "()"},
    {"#(1 2 3) copyFrom: 2 to: 4", "!out of bounds"},
    /* Floats */
    {"3.14", "3.14"},
    {"{0.1. 1.0e10. 1.5e-7. 123456.7. 0.0001. 0.00001. -2.5. 1e-3. 100.0. 3.4e38. 1.0e9. -0.0}", "(0.1 1.0e10 1.5e-7 123456.7 0.0001 1.0e-5 -2.5 0.001 100.0 3.4e38 1000000000.0 0.0)"},
    {"#(1.5 -2.0 3)", "(1.5 -2.0 3)"},
    {"#[1.5]", "!0 to 255"},
    {"1.0e99", "!too large for a Float"},
    {"3-1.5", "1.5"},
    {"3. 4.5", "4.5"},
    {"0.1 + 0.2", "0.3"},
    {"{1.5 + 1. 1 + 1.5. 1.5 - 1. 2 * 1.5. 1 / 4. 6 / 3. 1.5 / 0.5}", "(2.5 2.5 0.5 3.0 0.25 2 3.0)"},
    {"{7.5 // 2. 7.5 \\\\ 2. -7.5 // 2. -7.5 \\\\ 2. 7 // 0.5. 7.5 \\\\ -2}", "(3 1.5 -4 0.5 14 -0.5)"},
    {"{1 = 1.0. 1.0 = 1. 1.0 == 1.0. 1 ~= 1.0. 1.0 = nil. 1 = nil. 1.5 ~= 'a'}", "(true true true false false false true)"},
    {"{1 < 1.5. 1.5 < 1. 1.5 <= 1.5. 1 > 1.5. 1.5 > 1. 1073741823 = 1073741824.0}", "(true false true false true false)"},
    {"1 < 1.5 ifTrue: ['less'] ifFalse: ['more']", "'less'"},
    {"1.5 < nil", "!argument must be a number"},
    {"1 perform: #+ with: 1.5", "2.5"},
    {"1.0 hash = 1 hash", "true"},
    {"{$a class. 1.5 class. 1.5 isNumber. 1 isInteger. nil isNumber. 1.5 isFloat. 1 isFloat}", "(Character Float true true false true false)"},
    {"{2 raisedTo: 10. 2.0 raisedTo: 0.5. 2 raisedTo: -1. 2 sqrt. 1 exp ln}", "(1024 1.4142137 0.5 1.4142137 1.0)"},
    {"{0.5 arcSin. -1 arcTan: -1. 1 sin} collect: [:x | x printShowingDecimalPlaces: 5]", "('0.52360' '-2.35619' '0.84147')"},
    {"(Delay forSeconds: 0.001) wait. 3", "3"},
    {"-1 sqrt", "!no such real number"},
    {"0 ln", "!no such real number"},
    {"2 arcSin", "!no such real number"},
    {"1.0e30 * 1.0e30", "!too large"},
    {"1.0e30 rounded", "!too large for an integer"},
    {"1.0e30 // 1", "!too large"},
    {"1.5 / 0", "!division by zero"},
    {"1 / 0.0", "!division by zero"},
    {"1.5 // 0", "!division by zero"},
    {"1 \\\\ 0.0", "!division by zero"},
    {"0 raisedTo: -1", "!division by zero"},
    {"1.5 + nil", "!argument must be a number"},
    {"1.5 foo", "!doesNotUnderstand: #foo"},
    {"Float new", "!"},
    {"['x'. 1 / 0.0] on: ZeroDivide do: [:e | 'caught']", "'caught'"},
    {"{2.5 rounded. -2.5 rounded. 2.7 truncated. -2.7 truncated. -2.1 floor. 2.1 ceiling. 2.75 fractionPart. 3 rounded}", "(3 -3 2 -2 -3 3 0.75 3)"},
    {"{3.14159 roundTo: 0.01. 17 roundTo: 5. 5 roundTo: 2.5}", "(3.14 15 5.0)"},
    {"{3.14159 printShowingDecimalPlaces: 2. -0.001 printShowingDecimalPlaces: 2. 5 printShowingDecimalPlaces: 1. -1.5 printShowingDecimalPlaces: 0}", "('3.14' '0.00' '5.0' '-2')"},
    {"1.5 printShowingDecimalPlaces: 10", "!0 to 9"},
    {"{'3.25' asNumber. ' -12 ' asNumber. 'x' asNumber. '1.' asNumber. '-0.5e2' asNumber. '' asNumber. '-' asNumber. '99999999999' asNumber. '1e99' asNumber}", "(3.25 -12 nil nil -50.0 nil nil 1.0e11 nil)"},
    {"| n | n := 0. 1 to: 2 by: 0.25 do: [:i | n := n + i]. n", "7.5"},
    {"| n | n := 0. 1.5 to: 4 do: [:i | n := n + i]. n", "7.5"},
    {"| f | f := 1.5. [f := f + 0.5. f < 3] whileTrue. f", "3.0"},
    {"2.0 squared + 1.5 negated abs", "5.5"},
    {"180 degreesToRadians cos", "-1.0"},
    /* Arithmetic */
    {"7 // 2", "3"}, {"-7 // 2", "-4"}, {"7 // -2", "-4"}, {"-7 \\\\ 2", "1"}, {"7 \\\\ -2", "-1"},
    {"-7 quo: 2", "-3"}, {"-7 rem: 2", "-1"}, {"6 / 3", "2"}, {"7 / 2", "3.5"},
    {"1 / 0", "!division by zero"}, {"1 // 0", "!division by zero"}, {"1 \\\\ 0", "!division by zero"},
    {"1073741823", "1073741823"}, {"-1073741824", "-1073741824"},
    {"1073741824", "!too large"}, {"99999999999999999999999", "!too large"}, {"9e99", "!too large"},
    {"1073741823 + 1", "!too large"}, {"-1073741824 - 1", "!too large"}, {"-1073741824 // -1", "!too large"},
    {"-1073741824 quo: -1", "!too large"}, {"-1073741824 / -1", "!too large"},
    {"100000 * 100000", "!too large"}, {"3 + 'a'", "!argument must be a number"},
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
    {"Array new: 1073741823", "!object too large"}, {"Array new: 4100000", "!heap is full"}, {"3 + 4", "7"},
    {"#(1 2) at: 3", "!out of bounds"}, {"#(1 2) at: 0", "!out of bounds"}, {"3 at: 1", "!not indexable"},
    {"Object new at: 1", "!not indexable"}, {"#abc at: 1 put: $x", "!cannot be modified"},
    {"'abc' at: 2", "$b"}, {"(String new: 1) at: 1 put: 3", "!must be a Character"},
    {"#[1 2] at: 1", "1"}, {"'abc' , 'def'", "'abcdef'"}, {"#(1) , #(2)", "(1 2)"}, {"'a' , #(1)", "!wrong kind"},
    {"3 printString", "'3'"}, {"'a' printString", "'''a'''"}, {"(1 -> 2) value", "2"},
    {"a := Array new: 2. a at: 1 put: a; at: 2 put: 5; yourself", "(((((...) 5) 5) 5) 5)"},
    {"3 foo: 4 bar: 5", "!SmallInteger doesNotUnderstand: #foo:bar:"}, {"nil foo", "!UndefinedObject doesNotUnderstand: #foo"},
    /* Syntax errors */
    {"(3", "!) expected"}, {"3 +", "!code ends here"}, {"'abc", "!no closing quote"},
    {"\"abc", "!comment has no closing quote"}, {"#(1", "!no closing )"}, {"3 4", "!end of statement expected"},
    {"16r", "!digits expected"}, {"99r1", "!radix"},
    {"#", "!expected a symbol"}, {"$", "!character expected"}, {"^3. 4", "!can never run"}, {"| a a |", "!already declared"},
    {"| self |", "!reserved"}, {"#[256]", "!0 to 255"}, {"| a", "!variable name expected"}, {"}", "!expression expected"},
    {"super foo", "!only makes sense in a method"}, {"`", "!unexpected character"},
};

static const char *const block_snippets[][2] = {
    /* The interpreter's shortcuts */
    {"{1073741823 + 0. 1073741822 + 1. -1073741824 - 0. -1073741823 - 1. -1073741824 + 1073741823}", "(1073741823 1073741823 -1073741824 -1073741824 -1)"},
    {"1073741823 + 1", "!result too large"},
    {"-1073741824 - 1", "!result too large"},
    {"0 - -1073741824", "!result too large"},
    {"-1073741824 + -1073741824", "!result too large"},
    {"{-1 < 0. 0 > -1. -5 <= -5. -5 >= -4. -1 = 1. -1 ~= 1. 3 == 3}", "(true true true false false true true)"},
    {"{1 < 2 ifTrue: [#a] ifFalse: [#b]. 2 < 1 ifTrue: [#a] ifFalse: [#b]. (2 < 1 or: [nil == nil]) ifTrue: [#c]}", "(#a #b #c)"},
    {"| i | i := 0. [i < 5] whileTrue: [i := i + 1]. [i >= 3] whileTrue: [i := i - 1]. i", "2"},
    {"| b | b := 3 > 2. b printString", "'true'"},
    {"| a | a := Array new: 2. a at: 1 put: (a at: 2 put: 7). {a at: 1. a at: 2}", "(7 7)"},
    {"(Array new: 2) at: 0", "!out of bounds"},
    {"(Array new: 2) at: 3 put: 1", "!out of bounds"},
    {"(Array new: 2) at: -1073741824", "!out of bounds"},
    {"(Array new: 2) at: nil", "!must be an integer"},
    {"3 at: 1", "!not indexable"},
    {"| a | a := #(1 2 3). a at: 2 put: a size. a", "(1 3 3)"},
    {"Array subclass: #Shy instanceVariableNames: 'hidden'. #ok", "#ok"},
    {"| s | Shy compile: 'hide: x hidden := x'. s := (Shy new: 2) hide: 9; at: 1 put: 5; yourself. {s at: 1. s at: 2. s size}", "(5 nil 2)"},
    {"Array subclass: #Odd. #ok", "#ok"},
    {"Odd compile: 'at: i ^i * 100'. (Odd new: 1) at: 7", "700"},
    {"Shy compile: 'at: i put: x ^#no'. (Shy new: 1) at: 1 put: 3", "#no"},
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
    {"1 to: 3 do: [:i i]", "!followed by |"}, {"[^3. 4]", "!can never run"}, {"{3", "!} expected"},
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
    {"Leg subclass: #Foot instanceVariableNames: 'angle'", "!already defined"},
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
    /* Whichever two they are */
    oop cls = vm->cls[C_SmallInteger], dict = om_get(vm, cls, CLASS_METHODS);
    uint32_t worst = 0;
    for (uint32_t i = 1; i < om_size(vm, dict); i += 2)
        for (uint32_t k = 1; k < i; k += 2) {
            oop a = om_get(vm, dict, i), b = om_get(vm, dict, k);
            if (a == OOP_NIL || b == OOP_NIL) continue;
            flush_cache(vm);
            before = vm->cache_misses;
            for (int n = 0; n < 10; n++) { lookup(vm, cls, a); lookup(vm, cls, b); }
            if (vm->cache_misses - before > worst) worst = vm->cache_misses - before;
        }
    check(worst == 2, "two methods do not push each other out");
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
    if (nout > 20) vm_interrupt(interrupt_after_output);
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
    for (uint32_t heap = 7000; heap < 23000; heap += stress ? 3996 : 396) {
        VM *vm = new_vm(heap, 8192);
        if (!vm) continue;
        run(vm, "junk := Array new: 8. bad := 0");
        if (run(vm, src)) {
            check(strcmp(out, "0\n") == 0, "methods compiled under memory pressure are right");
            tight += vm->gc_count > 10;
        } else {
            check(strstr(out, "out of memory") != NULL, "the only failure is running out of memory");
            /* About 11 KB is live at the peak, 4 of them the table of symbols, and 1 KB is held back. An eighth is only for small objects. */
            check(heap < (flat ? 16000 : 18000), "memory is not reported full while there is room");
        }
        if (getenv("SHOW")) printf("heap %u: %u collections, %s", heap, vm->gc_count, out);
        vm_delete(vm);
    }
    check(tight > (stress ? 0 : 5), "several heaps were tight enough to keep collecting");
}

/* Old objects that refer to young ones, in every way there is. run() checks
 * after each line that the collector knows of all of them. */
static void test_generations(void)
{
    VM *vm = new_vm(256 * 1024, 8192);
    run(vm, "junk := nil. old := Array new: 600. 1 to: 600 do: [:i | old at: i put: (Array new: 1)]. Smalltalk garbageCollect");
    if (!flat && !stress) check(vm->young_used < 1000 && vm->heap_used > 600 * 12, "a collection of everything makes all objects old");
    /* More than the list of these can hold */
    run(vm, "1 to: 600 do: [:i | (old at: i) at: 1 put: i printString]");
    check(flat || vm->remembered_lost || vm->nremembered == 0 || stress, "many old objects were changed");
    run(vm, "1 to: 3000 do: [:i | junk := Array new: 10]");
    expect(vm, "| bad | bad := 0. 1 to: 600 do: [:i | ((old at: i) at: 1) = i printString ifFalse: [bad := bad + 1]]. bad", "0");
    check(!vm->remembered_lost, "the list is whole again");
    /* become: with one of them old, both ways round, and into a cycle */
    run(vm, "a := old at: 1. b := {'yo' , 'ung'}. c := {b}. a become: b. junk := nil");
    run(vm, "a := b := nil. 1 to: 3000 do: [:i | junk := i printString]");
    expect(vm, "{old at: 1. c}", "(('young') (('1')))");
    run(vm, "a := {nil}. a at: 1 put: a. a become: (old at: 2). a := nil. 1 to: 3000 do: [:i | junk := i printString]");
    expect(vm, "((old at: 2) at: 1) at: 1", "'2'");
    /* A class made just now, whose first instance is large and so old at once */
    run(vm, "1 to: 3000 do: [:i | junk := i printString]. ArrayedCollection variableSubclass: #Wide. w := (Smalltalk at: #Wide) new: 3000. w at: 3000 put: 'end' , '!'");
    if (strstr(out, "Error")) run(vm, "w := Array new: 3000. w at: 3000 put: 'end' , '!'");
    run(vm, "1 to: 3000 do: [:i | junk := i printString]");
    expect(vm, "w at: 3000", "'end!'");
    /* Long chains, young when they are marked */
    run(vm, "k := nil. 1 to: 400 do: [:i | k := i -> k]. 1 to: 3000 do: [:i | junk := i printString]");
    expect(vm, "| n p | n := 0. p := k. [p isNil] whileFalse: [n := n + p key. p := p value]. n", "80200");
    run(vm, "k := nil. 1 to: 400 do: [:i | k := k -> i]. 1 to: 3000 do: [:i | junk := i printString]");
    expect(vm, "| n p | n := 0. p := k. [p isNil] whileFalse: [n := n + p value. p := p key]. n", "80200");
    /* The same when everything is marked, and one with branches deeper than the mark stack */
    run(vm, "k := nil. 1 to: 1500 do: [:i | k := {k. i. {i}}]. Smalltalk garbageCollect; garbageCollect");
    expect(vm, "| n p | n := 0. p := k. [p isNil] whileFalse: [n := n + (p at: 2) + ((p at: 3) at: 1). p := p at: 1]. n", "2251500");
    /* Short-lived objects never get old. */
    run(vm, "k := old := w := junk := nil. Smalltalk garbageCollect");
    if (!stress && !flat) {
        uint32_t before = vm->heap_used, count = vm->gc_count;
        run(vm, "1 to: 100000 do: [:i | i -> i]");
        check(vm->gc_count > count + 50 && vm->heap_used < before + 2000, "garbage is collected young");
    }
    vm_delete(vm);

    /* Random changes in a graph of old and young, compared with a copy in integers */
    vm = new_vm(60 * 1024, 4096);
    run(vm, "g := Array new: 50. m := Array new: 50. 1 to: 50 do: [:i | m at: i put: 0]. seed := 7");
    run(vm, "SmallInteger compile: 'rnd seed := seed * 1103 + 12345 \\\\ 65536. ^seed // 7 \\\\ self + 1'");
    run(vm, "SmallInteger compile: 'step | i j | i := 50 rnd. j := 50 rnd. "
            "self \\\\ 4 = 0 ifTrue: [g at: i put: {self. g at: j}. m at: i put: self. ^self]. "
            "self \\\\ 4 = 1 ifTrue: [(g at: i) isNil ifFalse: [(g at: i) at: 2 put: (g at: j)]. ^self]. "
            "self \\\\ 4 = 2 ifTrue: [((g at: i) isNil or: [(g at: j) isNil]) ifFalse: [| t | (g at: i) become: (g at: j). t := m at: i. m at: i put: (m at: j). m at: j put: t]. ^self]. "
            "(g at: i) isNil ifFalse: [(g at: i) at: 1 put: self. m at: i put: self]'");
    if (strstr(out, "Error")) check(false, "step compiles");
    for (int i = 0; i < (stress ? 4 : 150); i++) {
        char line[200];
        snprintf(line, sizeof line, "%d to: %d do: [:q | q step. q printString]. 0", i * 40 + 1, i * 40 + 40);
        expect(vm, line, "0");
        expect(vm, "| bad | bad := 0. 1 to: 50 do: [:i | ((g at: i) isNil or: [((g at: i) at: 1) = (m at: i)]) ifFalse: [bad := bad + 1]]. bad", "0");
    }
    vm_delete(vm);
}

/* Running out of memory at any point must be an error, never a crash. */
static void test_exhaustion(void)
{
    int refused = 0;
    for (uint32_t heap = 0; heap < 40000; heap += stress ? 4212 : 212) {
        VM *vm = new_vm(heap, 8192);
        check(vm != NULL, "starting needs no heap");
        for (int i = 0; i < 400; i++) {
            char line[64];
            snprintf(line, sizeof line, "v%d := 'abc' , 'def'", i);
            run(vm, line);
        }
        check(!run(vm, "Array new: 9000") && strstr(out, "heap is full"), "full heap reports an error");
        vm_delete(vm);
    }
    for (uint32_t ot = 1; ot < 1500; ot += stress ? 211 : 7) {
        VM *vm = new_vm(256 * 1024, ot);
        if (!vm) { refused++; continue; }
        for (int i = 0; i < 1500; i++) {
            char line[64];
            snprintf(line, sizeof line, "'key%d' asSymbol", i); /* symbols are kept */
            if (!run(vm, line)) break;
        }
        check(strstr(out, "object table is full") != NULL, "full object table reports an error");
        vm_delete(vm);
    }
    check(refused > 1, "too small object tables were tried");
}

/* Random code can loop forever, so a timer keeps interrupting it. */
static VM *fuzz_vm;
static void on_timer(int sig) { (void)sig; if (fuzz_vm) { vm_interrupt(fuzz_vm); vm_input(fuzz_vm); } } /* as consoles do */

static void interrupt_soon(VM *vm)
{
    fuzz_vm = vm;
    signal(SIGALRM, on_timer);
    struct itimerval once = {{0, 0}, {0, 100000}};
    setitimer(ITIMER_REAL, &once, NULL);
}

/* Random code that signals, handles, returns, cleans up and switches in every
 * combination. Again the sanitizers and asserts are the test. */
static uint32_t random_below(uint32_t *seed, uint32_t n) { return (*seed = *seed * 1664525u + 1013904223u) >> 8 & 0xFFFF ? (*seed >> 8 & 0xFFFF) % n : 0; }
static void random_code(char *to, size_t size, int depth, bool handler, uint32_t *seed)
{
    static const char *const leaves[] = {"3", "(1 / 0)", "nil foo", "(Notification signal: 'a')", "Error signal", "Processor yield", "(Array new: 90)", "7 deep", "(x := 'a' , 'b')", "(Smalltalk garbageCollect. 1)"};
    static const char *const shapes[] = {
        "([%s. 2] on: Error do: [:e | %s])", "([%s] on: Notification, ZeroDivide do: [:e | %s])", "([%s] on: Exception do: [:e | %s])", "([%s] on: Error do: [:e | %s])",
        "([%s. 5] ensure: [%s])", "([%s] ifCurtailed: [%s])", "(5 try: [%s. %s])", "[^%s + %s] value", "{%s. %s}", "([%s. %s] fork)", "(m critical: [%s. %s])",
    };
    static const char *const handlers[] = {"(e return: %s)", "(e retryUsing: [%s])", "(e resume: %s)", "{e pass. %s}", "{e outer. %s}", "{e signal. %s}", "(n := n + 1. n < 4 ifTrue: [e retry]. %s)", "(y := e. %s)"};
    char a[1500], b[1500];
    if (depth == 0) { snprintf(to, size, "%s", leaves[random_below(seed, sizeof leaves / sizeof *leaves)]); return; }
    if (handler && random_below(seed, 3)) {
        random_code(a, sizeof a, depth - 1, true, seed);
        snprintf(to, size, handlers[random_below(seed, sizeof handlers / sizeof *handlers)], a);
        return;
    }
    uint32_t shape = random_below(seed, sizeof shapes / sizeof *shapes);
    random_code(a, sizeof a, (int)random_below(seed, (uint32_t)depth), handler, seed);
    random_code(b, sizeof b, depth - 1, handler || shape < 4, seed);
    snprintf(to, size, shapes[shape], a, b);
}
static void test_random_exceptions(int rounds, uint32_t seed)
{
    signal(SIGALRM, on_timer);
    setitimer(ITIMER_REAL, &(struct itimerval){{0, 5000}, {0, 5000}}, NULL);
    VM *vm = NULL;
    int good = 0;
    for (int i = 0; i < rounds; i++) {
        if (i % 200 == 0) {
            fuzz_vm = NULL;
            vm_delete(vm);
            /* Sometimes there is hardly any memory. */
            vm = i % 600 == 0 ? new_vm(64 * 1024, 4096) : i % 600 == 200 ? new_vm(3000 + random_below(&seed, 4000), 4096) : new_vm(32 * 1024, BASE_OBJECTS + 60 + random_below(&seed, 150));
            run(vm, "n := x := y := 0. m := Semaphore forMutualExclusion");
            run(vm, "SmallInteger compile: 'deep ^self deep'");
            run(vm, "SmallInteger compile: 'try: aBlock [aBlock value. ^1] on: Error do: [:e | ^e signal]. ^3'");
            fuzz_vm = vm;
        }
        char code[1500], line[1600];
        random_code(code, sizeof code, 1 + (int)random_below(&seed, 6), false, &seed);
        snprintf(line, sizeof line, "n := 0. m := Semaphore forMutualExclusion. Processor terminateOthers. %s", code);
        good += run(vm, line);
        checks++;
    }
    setitimer(ITIMER_REAL, &(struct itimerval){{0, 0}, {0, 0}}, NULL);
    fuzz_vm = NULL;
    vm_delete(vm);
    printf("random exceptions: %d of %d evaluated without error\n", good, rounds);
    check(good > rounds / 20 && good < rounds, "both kinds happened");
}

/* Random token soup: the sanitizers and asserts are the test. */
static void test_fuzz(int rounds, uint32_t seed)
{
    static const char *const words[] = {
        "3", "-4", "1073741823", "x", "y", ":=", "^", ".", ";", "(", ")", "#(", "#[", "]", "'s'", "#sym", "$a",
        "|", "| t |", "+", "-", "*", "//", "\\\\", "=", "==", ",", "->", "at:", "put:", "new:", "Array", "String", "Object", "new",
        "class", "size", "printString", "nil", "true", "self", "hash", "superclass", "name", "asSymbol", "value", "bitShift:",
        "\"c\"", "'", "\"", "16r", "[", "[", "]", "[:i |", "[:i |", "]", "ifTrue:", "ifFalse:", "whileTrue:", "whileTrue", "repeat", "to:", "do:", "timesRepeat:",
        "ifNil:", "ifNotNil:", "and:", "collect:", "i", "t", "value:", "subclass:", "super", "{", "}", "perform:", "with:", "#size", "#at:", "become:", "doesNotUnderstand:", "withArguments:", "yourself", "asCharacter", "Transcript", "show:", "Symbol", "key", "asString", "\xc3\xa9",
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
    check(good > rounds / 200, "some of the fuzz input is valid");
    printf("fuzz: %d of %d lines evaluated without error\n", good, rounds);
}

/* These build on each other. */
static const char *const dictionary_snippets[][2] = {
    {"d := Dictionary new. {d size. d isEmpty. d}", "(0 true a Dictionary())"},
    {"d at: 'speed' put: 40", "40"},
    {"d at: #speed put: nil; at: 3 put: #(1 2). d", "a Dictionary('speed'->40 #speed->nil 3->(1 2))"},
    {"{d at: 'speed'. d at: #speed. d at: 3.0. d size. d notEmpty}", "(40 nil (1 2) 3 true)"},
    {"{d includesKey: #speed. d includesKey: 'x'. d includes: 40. d includes: 41}", "(true false true false)"},
    {"d at: 'x'", "!there is no key 'x'"},
    {"{d at: 'x' ifAbsent: [7]. d at: #speed ifAbsent: [7]. d size}", "(7 nil 3)"},
    {"{d at: 'x' ifAbsentPut: [8]. d at: 'x' ifAbsentPut: [9]}", "(8 8)"},
    {"d at: 'speed' put: 41. {d keys. d values}", "(('speed' #speed 3 'x') (41 nil (1 2) 8))"},
    {"{d removeKey: #speed. d removeKey: 'zork' ifAbsent: [0]. d}", "(nil 0 a Dictionary('speed'->41 3->(1 2) 'x'->8))"},
    {"d removeKey: 'zork'", "!there is no key 'zork'"},
    {"e := d copy. e at: 'x' put: 0; at: 'y' put: 1. {d at: 'x'. d includesKey: 'y'}", "(8 false)"},
    {"(d select: [:v | v isInteger]) collect: [:v | v + 1]", "a Dictionary('speed'->42 'x'->9)"},
    {"d reject: [:v | v isInteger]", "a Dictionary(3->(1 2))"},
    {"a := Dictionary new at: 1 put: 2; at: 'k' put: #(3); yourself. b := (Dictionary new: 50) at: 'k' put: #(3); at: 1 put: 2; yourself. {a = b. a hash = b hash. a = d. a = 3}", "(true true false false)"},
    {"b at: 1 put: 3. a = b", "false"},
    {"b removeKey: 1; at: 2 put: 2. a = b", "false"},
    {"(Dictionary new at: a put: 5; yourself) at: a copy", "5"},
    {"a at: 'me' put: a. (a printString size) < 400", "true"},
    {"n := 0. d keysAndValuesDo: [:k :v | n := n + 1. d at: k put: n]. d values", "(1 2 3)"},
    {"x := 0. d keysDo: [:k | x := x + k printString size]. {x. d inject: 0 into: [:p :q | p + q]}", "(11 6)"},
    /* At random, against a list */
    {"ks := Array new: 60. vs := Array new: 60. r := 1. d := Dictionary new. bad := 0. "
     "random := [:m | r := r * 171 \\\\ 30269. r \\\\ m]. "
     "key := [:i | i \\\\ 3 = 0 ifTrue: [i] ifFalse: [i \\\\ 3 = 1 ifTrue: [i printString] ifFalse: [0 - i * 61]]]. "
     "1500 timesRepeat: [| i | i := (random value: 60) + 1. "
     "(random value: 5) < 2 ifTrue: [ks at: i put: nil. d removeKey: (key value: i) ifAbsent: [nil]] "
     "ifFalse: [ks at: i put: i. vs at: i put: r. d at: (key value: i) put: r]. "
     "i := (random value: 60) + 1. (d at: (key value: i) ifAbsent: [nil]) = ((ks at: i) isNil ifTrue: [nil] ifFalse: [vs at: i]) ifFalse: [bad := bad + 1]. "
     "d size = (ks reject: [:k | k isNil]) size ifFalse: [bad := bad + 1]]. {bad. d size > 20}", "(0 true)"},
    {"(1 to: 60 do: [:i | (d at: (key value: i) ifAbsent: [nil]) = ((ks at: i) isNil ifTrue: [nil] ifFalse: [vs at: i]) ifFalse: [bad := bad + 1]]). bad", "0"},
};

static const char *const json_snippets[][2] = {
    {"Json read: ' {\"speed\": 40, \"on\": [true, false, null], \"x\": {\"y\": -2.5e1}} '", "a Dictionary('speed'->40 'on'->(true false nil) 'x'->a Dictionary('y'->-25.0))"},
    {"Json write: (Dictionary new at: 'a' put: 1; at: #b put: #(1 2.5 #c nil); yourself)", "'{\n    \"a\": 1,\n    \"b\": [1, 2.5, \"c\", null]\n}\n'"},
    {"Json write: {1. #(2 3). Dictionary new. #()}", "'[\n    1,\n    [2, 3],\n    {},\n    []\n]\n'"},
    {"Json write: 'q\"\\/', (String with: 10 asCharacter) , (String with: 1 asCharacter)", "'\"q\\\"\\\\/\\n\\u0001\"\n'"},
    {"(Json read: '\"\\u0041\\u00e9\\u20ac\\ud83d\\ude00\"') = 'A\303\251\342\202\254\360\237\230\200'", "true"},
    {"Json read: '{\"a\": 1,' , (String with: 10 asCharacter) , '  \"b\" 2}'", "!line 2, column 7: expected :"},
    {"Json read: '{\"a\": 1' , (String with: 10 asCharacter) , ' \"b\": 2}'", "!line 2, column 2: expected , or }"},
    {"Json read: '[1, 2'", "!line 1, column 6: expected , or ]"},
    {"Json read: '{\"a\": 1, \"b\": 2, \"a\": 3}'", "!line 1, column 18: the key 'a' is there already"},
    {"Json read: '[1, 1073741824]'", "!line 1, column 5: this number is too large"},
    {"Json read: '[1] 2'", "!line 1, column 5: expected the end"},
    {"Json read: ''", "!line 1, column 1: expected a value"},
    {"Json write: (Dictionary new at: 1 put: 2; yourself)", "!the key 1 is not a String"},
    {"Json write: {3. Object new}", "!an Object cannot be written as JSON"},
    {"d := Dictionary new. d at: 'me' put: d. Json write: d", "!nested too deeply"},
    {"a := #(). 19 timesRepeat: [a := {a. 'x'}]. (Json read: (Json write: a)) = a", "true"},
    {"[Json read: (Json write: {a})] on: Error do: [:e | e description]", "'nested too deeply for JSON'"},
};

static const char *const change_snippets[][2] = {
    /* { } arrays */
    {"{}", "()"}, {"{1+1. #a. 'x'}", "(2 #a 'x')"}, {"{1. 2. }", "(1 2)"}, {"{{1}. {}}", "((1) ())"}, {"{[:x | x] value: 3} size", "1"},
    {"{1. 2} , {3}", "(1 2 3)"}, {"3 > 2 ifTrue: [{1}] ifFalse: [{2}]", "(1)"}, {"{1 2}", "!} expected"}, {"{1. 2) ", "!} expected"},
    {"| b | b := [:x | {x. x * 2}]. (b value: 3) , (b value: 4)", "(3 6 4 8)"},
    /* perform: */
    {"3 perform: #squared", "9"}, {"3 perform: #+ with: 4", "7"}, {"3 perform: #between:and: with: 1 with: 5", "true"},
    {"3 perform: #between:and: withArguments: #(1 5)", "true"}, {"3 perform: #foo", "!SmallInteger doesNotUnderstand: #foo"},
    {"3 perform: #+", "!#+ takes 1 argument, not 0"}, {"3 perform: #squared with: 1", "!#squared takes 0 arguments, not 1"},
    {"3 perform: 'squared'", "!must be a Symbol"}, {"3 perform: #perform:with: with: #+ with: 4", "7"}, {"3 perform: #'' ", "!doesNotUnderstand"},
    {"[:x | x + 1] perform: #value: with: 4", "5"}, {"(3 perform: #max: with: 9) + 1", "10"},
    {"3 respondsTo: #squared", "true"}, {"3 respondsTo: #zork", "false"}, {"Array respondsTo: #new:", "true"},
    /* doesNotUnderstand: */
    {"Object subclass: #Proxy instanceVariableNames: 'target log'", "Proxy"},
    {"Proxy compile: 'target: t target := t. log := 0'. Proxy compile: 'log ^log'. "
     "Proxy compile: 'doesNotUnderstand: m log := log + 1. ^m sendTo: target'", "#doesNotUnderstand:"},
    {"p := Proxy new target: 10; yourself. p + 5", "15"}, {"p between: 1 and: 20", "true"}, {"p squared", "100"}, {"p log", "3"},
    {"p zork: 1", "!SmallInteger doesNotUnderstand: #zork:"},
    {"Proxy compile: 'doesNotUnderstand: m ^{m selector. m arguments. m class}'. p foo: 1 bar: #x", "(#foo:bar: (1 #x) Message)"},
    {"p foo", "(#foo () Message)"}, {"Proxy compile: 'doesNotUnderstand: m ^super doesNotUnderstand: m'. p foo", "!Proxy doesNotUnderstand: #foo"},
    {"Proxy compile: 'up ^super nothingLikeThis'. p up", "!Proxy doesNotUnderstand: #nothingLikeThis"},
    {"3 doesNotUnderstand: 4", "!must be a Message"}, {"3 doesNotUnderstand: Message new", "!no selector"},
    /* become: */
    {"a := 'one'. b := Array new: 2. c := {a. b}. a become: b. {a. b. c}", "((nil nil) 'one' ((nil nil) 'one'))"},
    {"a become: a. a", "(nil nil)"}, {"3 become: 'x'", "!cannot become"}, {"'x' become: nil", "!cannot become"}, {"'x' become: #x", "!cannot become"},
    {"Array become: String", "!cannot become"}, {"a := Object new. h := a identityHash. b := 'x' , 'y'. a become: b. a identityHash = h", "true"},
    {"Proxy compile: 'vanish self become: Object new. ^target'. (Proxy new target: 3; yourself) vanish", "!instance variable that was removed"},
    {"Proxy compile: 'vanish self become: ''abcdefghijkl'' copy. ^log'. Proxy new vanish", "!doesNotUnderstand: #copy"},
    {"Proxy compile: 'vanish self become: (String new: 40). log := 3'. Proxy new vanish", "!instance variable that was removed"},
    /* Looking inside objects */
    {"a := 3 -> 4. {a instVarAt: 1. a instVarNamed: 'value'. a instVarNamed: #key}", "(3 4 3)"},
    {"{a instVarAt: 1 put: 'x' , 'y'. a instVarNamed: #value put: 5. a key. a value}", "('xy' 5 'xy' 5)"},
    {"a instVarAt: 3", "!no instance variable with this index"}, {"a instVarAt: 0", "!no instance variable"}, {"a instVarAt: 3 put: 1", "!no instance variable"},
    {"a instVarAt: 'x'", "!must be an integer"}, {"a instVarNamed: 'zork'", "!Association has no instance variable zork"},
    {"3 instVarAt: 1", "!no instance variable"}, {"2.5 instVarAt: 1", "!no instance variable"}, {"'abc' instVarAt: 1", "!no instance variable"},
    {"nil instVarAt: 1", "!no instance variable"}, {"(Object >> #isNil) instVarAt: 1", "!no instance variable"},
    {"#(7 8) instVarAt: 2", "8"}, {"[3] class instVarNames size", "7"},
    {"Array instVarAt: 1 put: 3", "!relies on"}, {"Array class instVarAt: 1 put: 3", "!relies on"}, {"Semaphore new instVarAt: 1 put: 'x'", "!relies on"},
    {"[3] instVarAt: 4 put: 99", "!relies on"}, {"Processor activeProcess instVarAt: 8 put: 1", "!relies on"}, {"Semaphore new become: 'x'", "!cannot become"},
    {"e := Error new. e instVarAt: 1 put: 77. [e signal] on: Error do: [:x | 5]", "5"}, {"e signal", "!"}, {"e instVarNamed: 'context' put: 3", "!relies on"},
    {"s := ZeroDivide , DeviceError. s instVarAt: 1 put: 7. [e signal] on: s do: [:x | 5]", "!"}, {"s instVarAt: 1 put: {3. nil. s}. [e signal] on: s do: [:x | 5]", "!"},
    {"d := Dictionary new. d at: 1 put: 2. d instVarAt: 3 put: 9999. d printString size > 0", "true"},
    {"d instVarAt: 3 put: 'x'; instVarAt: 1 put: 5. d printString size > 0", "true"}, {"d instVarAt: 2 put: 'abc'. d printString size > 0", "true"},
    {"m := MessageNotUnderstood new. #(1 3 4) do: [:i | m instVarAt: i put: 77]. [m signal] on: Error do: [:x | x return: 6]", "6"},
    {"m := Message new. m instVarAt: 1 put: 3; instVarAt: 2 put: 4. m sendTo: 5", "!"},
    {"n := 0. Smalltalk allClasses do: [:c | c allInstances do: [:o | 1 to: c instSize do: [:i | (o instVarAt: i) class == nil ifTrue: [n := 1]]]]. n", "0"},
    {"{#(4 5) basicSize. #(4 5) basicAt: 2. (Array new: 1) basicAt: 1 put: 9. Dictionary new size. (Array basicNew: 2) size}", "(2 5 9 0 2)"},
    {"Dictionary basicNew instVarAt: 1", "nil"}, {"SmallInteger basicNew", "!"},
    /* and at classes */
    {"{Dictionary instVarNames. Dictionary instSize. Object instVarNames. MessageNotUnderstood allInstVarNames}", "((#keys #values #count #slots) 4 () (#messageText #context #message #receiver))"},
    {"{Array isVariable. String isVariable. String isBytes. Object isVariable. Array isBytes}", "(true true true false false)"},
    {"{3 isMemberOf: SmallInteger. 3 isMemberOf: Number}", "(true false)"},
    {"{(Object compiledMethodAt: #isNil) == (Object >> #isNil). Object compiledMethodAt: #zork ifAbsent: [5]. ProtoObject class compiledMethodAt: #x ifAbsent: [6]}", "(true 5 6)"},
    {"Object compiledMethodAt: #zork", "!does not define"},
    {"{Object includesSelector: #isNil. Array includesSelector: #isNil. Array whichClassIncludesSelector: #isNil. Array whichClassIncludesSelector: #zork}", "(true false Object nil)"},
    {"{(Array lookupSelector: #isNil) selector. (Array lookupSelector: #isNil) methodClass. Array lookupSelector: #zork}", "(#isNil Object nil)"},
    {"Object subclass: #Odd instanceVariableNames: 'one'", "Odd"}, {"Odd compile: 'one ^one'. Odd sourceCodeAt: #one", "'one ^one'"},
    {"{Odd superclass. Odd allSuperclasses. Odd withAllSuperclasses size. Odd subclasses. Odd class allSuperclasses first}", "(Object (Object ProtoObject) 3 () Object class)"},
    {"Odd subclass: #Odder instanceVariableNames: 'two'", "Odder"}, {"Odder subclass: #Oddest", "Oddest"},
    {"{Odd subclasses. Odd allSubclasses size. Odd withAllSubclasses size. Oddest allInstVarNames}", "((Odder) 2 3 (#one #two))"},
    {"{Odd class subclasses. Odd class allSubclasses size. Odder allSelectors includes: #one. Odder allSelectors includes: #isNil}", "((Odder class) 2 true true)"},
    {"o := Odd new. p := {Odder new. Odder new}. {Odd allInstances size. Odd allInstances first == o. Odder instanceCount. Odd allSubInstances size}", "(1 true 2 3)"},
    {"o := p := nil. Odd allSubInstances", "()"}, {"{SmallInteger allInstances. Float allInstances. True allInstances}", "(() () (true))"},
    {"(Smalltalk allClasses includes: Odd) and: [(Smalltalk allClasses includes: Odd class) not]", "true"},
    {"other := Odd. (Smalltalk allClasses select: [:c | c == Odd]) size", "1"},
    /* Changing a class */
    {"Object subclass: #Leg instanceVariableNames: 'angle'", "Leg"},
    {"Leg compile: 'angle ^angle'. Leg compile: 'angle: a angle := a'. l := Leg new. l angle: 30. l angle", "30"},
    {"Leg subclass: #Knee instanceVariableNames: 'lock'", "Knee"},
    {"Knee compile: 'lock ^lock'. Knee compile: 'lock: x lock := x'. k := Knee new. k angle: 5; lock: 7. {k angle. k lock}", "(5 7)"},
    {"g := [k lock + k angle]. was := Leg. Object subclass: #Leg instanceVariableNames: 'speed angle'", "Leg"},
    {"was == Leg", "true"}, {"{l angle. k angle. k lock. g value}", "(30 5 7 12)"},
    {"Leg compile: 'speed ^speed'. Leg compile: 'speed: s speed := s'. l speed", "nil"}, {"l speed: 9. k speed: 8. {l speed. l angle. k speed. k lock}", "(9 30 8 7)"},
    {"Object subclass: #Leg instanceVariableNames: 'speed'. {l speed. k speed. k lock}", "(9 8 7)"}, {"l angle", "!instance variable that was removed"},
    {"l angle: 3", "!instance variable that was removed"}, {"Object subclass: #Leg instanceVariableNames: 'speed angle'. l speed", "9"},
    {"l angle", "!instance variable that was removed"}, {"Leg compile: 'angle ^angle'. l angle", "nil"},
    /* Changing the superclass */
    {"Object subclass: #Part instanceVariableNames: 'id'. #ok", "#ok"}, {"Part compile: 'id ^id'. Part compile: 'id: i id := i'. Part class compile: 'make ^self new id: 1; yourself'", "#make"},
    {"Part subclass: #Leg instanceVariableNames: 'speed angle'. k id: 77. {k id. k speed. k lock}", "(77 8 7)"}, {"Knee make id", "1"}, {"Leg superclass", "Part"},
    {"Leg class superclass", "Part class"}, {"Object subclass: #Leg instanceVariableNames: 'speed angle'. {k speed. k lock}", "(8 7)"}, {"k id", "!doesNotUnderstand: #id"},
    {"k speed: 8; lock: 7. Object subclass: #Leg. {k speed. k lock}", "(8 7)"}, {"Part subclass: #Leg. {k id. k speed. k lock}", "(nil 8 7)"},
    {"Object subclass: #Leg. {k speed. k lock}", "(8 7)"}, {"Object subclass: #Fresh. Smalltalk class", "SystemDictionary"},
    /* What is refused, leaving everything as it was */
    {"Object subclass: #Leg instanceVariableNames: 'speed lock'", "!already defined in subclass Knee"}, {"Knee subclass: #Leg", "!cannot inherit from itself"},
    {"Leg subclass: #Leg", "!cannot inherit from itself"}, {"Object subclass: #Array", "!part of the system"}, {"Array subclass: #Leg", "!has instances"},
    {"Object subclass: #Leg instanceVariableNames: 'a a'", "!already defined"}, {"{k speed. k lock}", "(8 7)"},
    /* The class of a running method and an indexed class */
    {"Leg compile: 'grow | t | t := speed. Object subclass: #Leg instanceVariableNames: ''x y speed angle''. ^{t. speed}'. k grow", "(8 8)"},
    {"Array subclass: #Row instanceVariableNames: 'tag'. #ok", "#ok"}, {"Row compile: 'tag: t tag := t'. r := (Row new: 3) tag: 5; at: 1 put: 6; at: 3 put: 8; yourself. #ok", "#ok"},
    {"Array subclass: #Row instanceVariableNames: 'a b tag'. {r size. r at: 1. r at: 2. r at: 3}", "(3 6 nil 8)"}, {"Row compile: 'tag ^tag'. r tag", "5"},
    {"Array subclass: #Row. r tag", "5"}, {"Array subclass: #Row instanceVariableNames: ''. {r size. r at: 1. r at: 3}", "(3 6 8)"},
    {"l := k := r := g := nil. Smalltalk garbageCollect. Array subclass: #Leg. (Leg new: 2) size", "2"},
};

/* Change two related classes at random, and compare objects and methods
 * with a model after every step. */
#define NAMES 6
static uint32_t next_random(uint32_t *seed) { return (*seed = *seed * 1664525u + 1013904223u) >> 12; }
static void test_changes(int steps, uint32_t seed)
{
    VM *vm = new_vm(96 * 1024, 4096);
    bool present[2][NAMES] = {{0}}, method_ok[2][NAMES] = {{0}}, compiled[2][NAMES] = {{0}};
    int value[2][NAMES] = {{0}}; /* of one object; 0 stands for nil */
    char src[400], want[40];
    run(vm, "Object subclass: #A");
    run(vm, "A subclass: #B");
    run(vm, "o := B new");
    for (int step = 1; step <= steps; step++) {
        int c = (int)(next_random(&seed) & 1), order[NAMES];
        bool now[NAMES];
        for (int i = 0; i < NAMES; i++) order[i] = i;
        for (int i = NAMES - 1; i > 0; i--) {
            int k = (int)(next_random(&seed) % (uint32_t)(i + 1)), t = order[i];
            order[i] = order[k];
            order[k] = t;
        }
        int n = sprintf(src, "%s subclass: #%c instanceVariableNames: '", c ? "A" : "Object", c ? 'B' : 'A');
        for (int i = 0; i < NAMES; i++) {
            int v = order[i];
            now[v] = next_random(&seed) % 3 != 0;
            if (now[v]) n += sprintf(src + n, "%c%d ", c ? 'b' : 'a', v);
        }
        sprintf(src + n, "'");
        expect(vm, src, c ? "B" : "A");
        for (int v = 0; v < NAMES; v++) {
            if (!now[v]) { value[c][v] = 0; method_ok[c][v] = false; }
            present[c][v] = now[v];
        }
        for (int k = 0; k < 2; k++) for (int v = 0; v < NAMES; v++) {
            char name[4] = {k ? 'b' : 'a', (char)('0' + v), 0};
            if (present[k][v] && next_random(&seed) % 4 == 0) {
                snprintf(src, sizeof src, "%c compile: '%s ^[%s] value'. %c compile: '%s: x %s := x'. o %s: %d. 0",
                         k ? 'B' : 'A', name, name, k ? 'B' : 'A', name, name, name, step);
                expect(vm, src, "0");
                value[k][v] = step;
                method_ok[k][v] = compiled[k][v] = true;
            }
            if (!compiled[k][v]) continue;
            snprintf(src, sizeof src, "o %s", name);
            if (!method_ok[k][v]) snprintf(want, sizeof want, "!was removed");
            else if (value[k][v]) snprintf(want, sizeof want, "%d", value[k][v]);
            else snprintf(want, sizeof want, "nil");
            expect(vm, src, want);
        }
    }
    vm_delete(vm);
}

/* Too little memory to convert the instances: refused, nothing changed. */
static void test_change_without_room(void)
{
    VM *vm = new_vm((copied ? 56 : 46) * 1024, 8192);
    run(vm, "Object subclass: #Big instanceVariableNames: 'a b c d e f'");
    run(vm, "Big compile: 'a: x a := x'. Big compile: 'a ^a'");
    run(vm, "all := Array new: 900. 1 to: 900 do: [:i | all at: i put: (Big new a: i; yourself)]");
    expect(vm, "Object subclass: #Big instanceVariableNames: 'z a b c d e f'", "!no room to convert");
    expect(vm, "all inject: 0 into: [:s :each | s + each a]", "405450");
    run(vm, "all := all copyFrom: 1 to: 300");
    expect(vm, "Object subclass: #Big instanceVariableNames: 'z a b c d e f'", "Big");
    expect(vm, "all inject: 0 into: [:s :each | s + each a]", "45150");
    vm_delete(vm);
}

static void test_unfinished(VM *vm)
{
    static const struct { const char *src; ReplStatus status; bool in_string; } cases[] = {
        {"3 +", REPL_MORE, false}, {"(3", REPL_MORE, false}, {"[:x |", REPL_MORE, false}, {"[:x | x", REPL_MORE, false},
        {"#(1 2", REPL_MORE, false}, {"#[1", REPL_MORE, false}, {"{1.", REPL_MORE, false}, {"{1", REPL_MORE, false}, {"x :=", REPL_MORE, false},
        {"3 max:", REPL_MORE, false}, {"| a", REPL_MORE, false}, {"'abc", REPL_MORE, true}, {"\"abc", REPL_MORE, true},
        {"true ifTrue: [", REPL_MORE, false}, {"3 ifTrue: [1] ifFalse:", REPL_MORE, false}, {"#(1 'a", REPL_MORE, true},
        {"3 4", REPL_ERROR, false}, {"3 )", REPL_ERROR, false}, {"zork", REPL_ERROR, false}, {"3 foo", REPL_ERROR, false},
        {"Object compile: 'x ^('", REPL_ERROR, false}, {"Object compile: 'x ^''abc'", REPL_ERROR, false}, {"3", REPL_OK, false}, {" \n", REPL_OK, false},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        nout = 0;
        out[0] = 0;
        ReplStatus status = vm_repl(vm, cases[i].src, strlen(cases[i].src), false);
        check(status == cases[i].status && (status != REPL_MORE || (vm->in_string == cases[i].in_string && nout == 0)), cases[i].src);
        check(vm_repl(vm, cases[i].src, strlen(cases[i].src), true) != REPL_MORE, "the last call always decides");
    }
    expect(vm, "#(1 2)\n  collect: [:x |\n    x zork: ]", "!line 3, column 13: expression expected");
    expect(vm, "3\n+\n4", "7");
}

/* ---- Images ------------------------------------------------------------- */

typedef struct { const char *name, *text; } Source;

/* Build a bundle for the firmware; NULL and a message in `out` if refused.
 * The result is in read-only memory, like flash. */
static const uint8_t *build(const Source *files, size_t n, bool with_source, size_t *size)
{
    Builder b = {.vm = new_vm(1 << 20, 65536)};
    uint8_t *image = NULL, *flash = NULL;
    bool ok = true;
    for (size_t i = 0; ok && i < n; i++) ok = build_add(&b, files[i].name, files[i].text, strlen(files[i].text));
    if (ok && build_compile(&b) && build_image(&b, with_source, &image, size)) {
        flash = mmap(NULL, *size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        memcpy(flash, image, *size);
        mprotect(flash, *size, PROT_READ);
    } else {
        snprintf(out, sizeof out, "%s", b.error);
    }
    free(image);
    vm_delete(b.vm);
    build_free(&b);
    return flash;
}

static const Source app[] = {
    {"Knee.st", "Leg subclass: #Knee instanceVariableNames: 'lock'!\n\n!Knee class methodsFor: 'x'!\ninitialize\n    Log := Log , 'knee '! !\n\n"
                "!Knee methodsFor: 'x'!\nlock: x\n    lock := x!\n\nlock\n    ^lock! !\n"},
    {"Main.st", "Object subclass: #Main\n  instanceVariableNames: ''\n  classVariableNames: ' '\n  category: 'Tests'!\n"
                "Smalltalk at: #Log put: nil!Smalltalk at: #Shared put: nil!\n\n\"A comment!!\n\nof its own\"!\n\nMain comment: 'It''s the start'!\n"
                "!Main class methodsFor: 'x' stamp: 'jh 1/1/2027'!\nstart\n    Log := Log , 'start'.\n    Shared at: 1 put: 'changed'!\n\nwords\n    ^#('one' 'two')!\n"
                "shout\n^'stop!!\nnow!!!!' size! !"},
    {"SmallInteger.st", "!SmallInteger methodsFor: 'x'!\r\ntripled ^self * 3! !\r\n"},
    {"Leg.st", "Object subclass: #Leg instanceVariableNames: 'angle'!\n!Leg class methodsFor: 'x'!\ninitialize\n    Log := 'leg '.\n    Shared := #(1 2 3) , #()! !\n\n"
               "!Leg methodsFor: 'x'!\nangle\n    ^angle!\n\nangle: a\n    \"it's \xc3\xa9t\xc3\xa9, \\\\ | ~\"\n    angle := a!\n\n+ other\n    ^angle + other angle! !\n"},
};

static void test_app(bool copy)
{
    static const char *const checks_[][2] = {
        {"Log", "'leg knee start'"}, {"Shared", "('changed' 2 3)"}, {"3 tripled", "9"},
        {"k := Knee new. k angle: 4; lock: 5. {k angle. k lock}", "(4 5)"}, {"(k + k)", "8"},
        /* Source */
        {"(Leg >> #angle) source", "'angle\n    ^angle'"}, {"(Leg >> #+) source", "'+ other\n    ^angle + other angle'"},
        {"(Leg >> #angle:) source size", "48"}, {"(Leg >> #angle:) source copyFrom: 10 to: 22", "'    \"it''s \xc3\xa9t'"},
        {"(Main class >> #start) source size > 50", "true"}, {"(SmallInteger >> #tripled) source", "'tripled ^self * 3'"},
        {"(Object >> #isNil) source", "'isNil\n    ^false'"}, {"(SmallInteger >> #+) source", "nil"}, {"Knee >> #angle", "!does not define this method"},
        {"Leg >> #angle", "Leg>>#angle"}, {"Knee selectors size", "2"},
        /* Changing things that are in flash */
        {"Leg compile: 'angle ^angle * 10'. k angle", "40"}, {"(Leg >> #angle) source", "'angle ^angle * 10'"}, {"3 tripled", "9"},
        {"SmallInteger compile: 'tripled ^0'. 3 tripled", "0"}, {"Object compile: 'isNil ^7'. 3 isNil", "7"},
        {"Object compile: 'isNil ^false'. 3 isNil", "false"},
        {"Main words at: 1 put: 'uno'. Main words", "('uno' 'two')"}, {"(Main words at: 2) at: 1 put: $T. Main words", "('uno' 'Two')"},
        {"Smalltalk garbageCollect. Main words", "('uno' 'Two')"},
        {"w := Main words. o := Object new. w become: o. {Main words class. o}", "(Object ('uno' 'Two'))"},
        {"w := o := nil. Smalltalk garbageCollect. Main words", "an Object"},
        /* Changing a class in flash that has instances */
        {"Object subclass: #Leg instanceVariableNames: 'speed angle'. {k angle. k lock}", "(40 5)"}, {"k + k", "44"},
        {"Object subclass: #Leg instanceVariableNames: ''. k lock", "5"}, {"k angle", "!instance variable that was removed"},
        {"Object subclass: #Array", "!part of the system"}, {"#brandNew size + 'x' size", "9"},
        {"1 to: 3000 do: [:i | i printString asSymbol]", "1"},
    };
    size_t size;
    const uint8_t *image = build(app, sizeof app / sizeof app[0], true, &size);
    check(image != NULL, "the application builds");
    if (!image) return;
    VM *vm = new_vm(256 * 1024, 8192);
    check(vm_load(vm, image, size), vm->error);
    check(gc_check(vm) && vm->heap_used + vm->young_used == 0, "loading takes no heap");
    if (copy) check(vm_copy_classes(vm) && vm->heap_used > 2 * C_COUNT * CLASS_SIZE * sizeof(oop), "classes copied to RAM");
    expect(vm, "Log", "nil"); /* a safe boot runs nothing */
    nout = 0;
    check(vm_start(vm) && nout == 0, "the application starts");
    expect(vm, "{Log. Processor processes first}", "('leg knee ' a Process (Main, 40, ready))");
    vm_idle(vm, true);
    for (size_t i = 0; i < sizeof checks_ / sizeof checks_[0]; i++) expect(vm, checks_[i][0], checks_[i][1]);
    vm_delete(vm);

    /* The next boot knows nothing of all that. */
    vm = new_vm(20 * 1024, 2048);
    check(vm_load(vm, image, size) && vm_start(vm), "start again");
    expect(vm, "Main words", "('one' 'two')");
    expect(vm, "Main shout", "11"); /* text at the margin, and doubled ! */
    expect(vm, "(Main class >> #shout) source", "'shout\n^''stop!\nnow!!'' size'");
    expect(vm, "Knee new angle: 3; angle", "3");
    expect(vm, "k", "!undeclared");
    vm_delete(vm);
    munmap((void *)(uintptr_t)image, size);

    image = build(app, sizeof app / sizeof app[0], false, &size);
    vm = new_vm(256 * 1024, 8192);
    check(image && vm_load(vm, image, size) && vm_start(vm), "without source");
    expect(vm, "(Leg >> #angle) source", "nil");
    vm_delete(vm);
    munmap((void *)(uintptr_t)image, size);
}

static void test_startup_errors(void)
{
    static const Source broken_init[] = {{"A.st", "Object subclass: #A!\n!A class methodsFor: 'x'!\ninitialize\n    self zork! !\n"},
                                         {"Main.st", "Object subclass: #Main!\n!Main class methodsFor: 'x'!\nstart\n    Transcript show: 'never'! !\n"}};
    static const Source endless[] = {{"Main.st", "Object subclass: #Main!\n!Main class methodsFor: 'x'!\nstart\n    [Transcript show: 'x'] repeat! !\n"}};
    size_t size;
    const uint8_t *image = build(broken_init, 2, true, &size);
    VM *vm = new_vm(64 * 1024, 4096);
    nout = 0;
    check(image && vm_load(vm, image, size) && !vm_start(vm), "an error in initialize stops the start");
    check(strstr(out, "A class doesNotUnderstand: #zork\n  in A class>>#initialize") && !strstr(out, "never"), "and is reported");
    expect(vm, "3 + 4", "7");
    vm_delete(vm);
    munmap((void *)(uintptr_t)image, size);
    image = build(endless, 1, true, &size);
    vm = new_vm(64 * 1024, 4096);
    nout = 0;
    check(image && vm_load(vm, image, size) && vm_start(vm) && nout == 0, "an endless start");
    vm_input(vm);
    vm_idle(vm, false);
    expect(vm, "Processor processes first", "a Process (Main, 40, ready)");
    expect(vm, "Processor processes first terminate; state", "#terminated");
    vm_delete(vm);
    munmap((void *)(uintptr_t)image, size);
}

static void expect_refused(const void *image, size_t size, const char *why)
{
    VM *vm = new_vm(64 * 1024, 4096);
    bool ok = vm_load(vm, image, size);
    snprintf(out, sizeof out, "%s", ok ? "accepted" : vm->error);
    check(!ok && strstr(vm->error, why), why);
    expect(vm, "3 + 4", "7"); /* and the firmware still works */
    vm_delete(vm);
}

static void test_refusals(void)
{
    static const Source a[] = {{"A.st", "Object subclass: #A!\n!A methodsFor: 'x'!\nx ^1! !\n"}};
    size_t size, base_size = mst_base_image_size;
    const uint8_t *image = build(a, 1, true, &size);
    uint32_t *copy = malloc(size), *base = malloc(base_size);
    ImageHeader *h = (ImageHeader *)copy, *bh = (ImageHeader *)base;
#define RESET() memcpy(copy, image, size)
    RESET(); h->magic++; expect_refused(copy, size, "not a Micro Smalltalk image");
    RESET(); h->abi++; expect_refused(copy, size, "another version of the VM");
    RESET(); h->parent++; h->checksum = image_checksum(h); expect_refused(copy, size, "built for other firmware");
    RESET(); expect_refused(copy, size - 4, "cut short");
    expect_refused(copy, 10, "not a Micro Smalltalk image");
    expect_refused(mst_base_image, base_size, "a firmware image, not");
    uint32_t seed = 7;
    for (int i = 0; i < 300; i++) { /* any flipped bit */
        RESET();
        uint32_t bit = next_random(&seed) % (uint32_t)(size * 8);
        ((uint8_t *)copy)[bit / 8] ^= (uint8_t)(1u << bit % 8);
        expect_refused(copy, size, "");
    }
    VMConfig cfg = {.heap_bytes = 65536, .ot_entries = 8192, .write = capture};
    VM *vm = vm_new(&cfg);
    check(!vm_load(vm, image, size) && strstr(vm->error, "needs the firmware"), "a bundle alone is refused");
    vm_delete(vm);
    /* Firmware built from slightly different source is other firmware. */
    memcpy(base, mst_base_image, base_size);
    base[base_size / 4 - 1] ^= 1;
    bh->checksum = image_checksum(bh);
    vm = vm_new(&cfg);
    check(vm_load(vm, base, base_size) && !vm_load(vm, image, size) && strstr(vm->error, "other firmware"), "other firmware");
    vm_delete(vm);
    free(copy);
    free(base);
    munmap((void *)(uintptr_t)image, size);
}

static void test_build_errors(void)
{
    static const char *const cases[][2] = {
        {"Zork subclass: #A!", "Zork is not a class"},
        {"hello!", "line 1: class files are read, not executed"},
        {"3 + 4!", "read, not executed"},
        {"\n\nTranscript show: 'x'!", "line 3: class files are read"},
        {"Object subclass: #A", "line 1: there is no ! at the end"},
        {"Object subclass: A!", "needs a #Name"},
        {"Object subclass: #A colour: 'red'!", "colour: is not part of"},
        {"Object subclass: #A instanceVariableNames: x!", "needs a 'string'"},
        {"Object subclass: #A instanceVariableNames: 'x!", "needs a 'string'"},
        {"Object subclass: #A classVariableNames: 'X'!", "classVariableNames: is not supported"},
        {"Object subclass: #A; yourself!", "not understood"},
        {"!Zork methodsFor: 'x'!\nx ^1! !", "line 2: Zork is not a class"},
        {"A subclass: #A!", "inherits from itself"},
        {"Object subclass: #a!", "capitalized"},
        {"Object subclass: #A instanceVariableNames: 'x x'!", "already defined"},
        {"Object subclass: #Array!", "part of the system"},
        {"Smalltalk at: #X put: 3!", "a global is declared with"},
        {"Object methodsFor: 'x'!\nx ^1! !", "needs a ! in front"},
        {"!Object methodsFor: 'x'!\nx ^1!\n\n!Object methodsFor: 'y'!\ny ^1! !", "line 4: methodsFor: needs a ! in front"},
        {"!Object methods!\nx ^1! !", "expected something like"},
        {"!Object", "there is no ! at the end"},
        {"!Object methodsFor: 'x'!\nx ^1!\n\nx ^2! !", "line 4: this method is defined twice"},
        {"!Object methodsFor: 'x'!\n\nx\n    ^1!\n\ny\n    ^self\n        foo: zork! !", "T.st: line 8, column 14: undeclared variable zork"},
        {"\"never closed!", "read, not executed"},
        {"!Object methodsFor: 'x'!\nx\n    ^(! !", "T.st: line 3, column 7: expression expected"},
        {"!Object methodsFor: 'x'!\nx ^1!\ny ^2", "line 3: there is no ! at the end"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        size_t size;
        const uint8_t *image = build(&(Source){"T.st", cases[i][0]}, 1, true, &size);
        check(!image && strncmp(out, "T.st: ", 6) == 0 && strstr(out, cases[i][1]), cases[i][1]);
    }
    static const Source loop[] = {{"A.st", "B subclass: #A!"}, {"B.st", "A subclass: #B!"}};
    static const Source twice[] = {{"A.st", "Object subclass: #A!"}, {"B.st", "Object subclass: #A!"}};
    size_t size;
    check(!build(loop, 2, true, &size) && strstr(out, "inherits from itself"), "a loop of classes");
    check(!build(twice, 2, true, &size) && strstr(out, "already defined in A.st"), "a class in two files");
}

static char *read_all(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *s = malloc(1 << 20);
    *n = fread(s, 1, 1 << 20, f);
    fclose(f);
    return s;
}

/* Build the firmware from lib/ in this process, so the sanitizers see it. */
static void test_firmware(int nfiles, char **files)
{
    VMConfig cfg = {.heap_bytes = 1 << 20, .ot_entries = 65536, .gc_stress = stress, .write = capture};
    Builder b = {.vm = vm_new(&cfg)};
    check(vm_bootstrap(b.vm), "bootstrap");
    for (int i = 0; i < nfiles; i++) {
        size_t n;
        char *text = read_all(files[i], &n);
        check(text && build_add(&b, files[i], text, n), files[i]);
        free(text);
    }
    uint8_t *image = NULL;
    size_t size = 0;
    check(build_compile(&b), b.error);
    check(gc_check(b.vm) && build_image(&b, true, &image, &size), "firmware image");
    if (!stress) check(size == mst_base_image_size && memcmp(image, mst_base_image, size) == 0, "building is repeatable");
    VM *vm = vm_new(&cfg);
    check(vm_load(vm, image, size), vm->error);
    expect(vm, "(#(3 1 2) collect: [:x | x squared]) , {'ok' reversed}", "(9 1 4 'ko')");
    test_hierarchy(vm);
    for (size_t i = 0; i < b.nmethods; i++) {
        oop s = method_source(vm, b.methods[i].method);
        check(s != OOP_NIL && om_size(vm, s) == b.methods[i].length && memcmp(om_bytes(vm, s), b.methods[i].source, b.methods[i].length) == 0,
              "source survives packing");
    }
    check(b.nmethods > 90, "the library has methods");
    vm_delete(vm);
    vm_delete(b.vm);
    build_free(&b);
    free(image);
    for (uint32_t heap = 0; heap < 30000; heap += stress ? 7001 : 503) { /* too small, at every stage */
        cfg.heap_bytes = heap;
        vm = vm_new(&cfg);
        bool ok = vm_bootstrap(vm);
        check(ok || strstr(vm->error, "out of memory"), "bootstrap runs out of memory cleanly");
        vm_delete(vm);
    }
}

static char hw[2000];
static void log_hw(const char *line)
{
    size_t n = strlen(hw);
    snprintf(hw + n, sizeof hw - n, "%s;", line);
}
static void expect_hw(VM *vm, const char *src, const char *want, const char *log)
{
    hw[0] = 0;
    expect(vm, src, want);
    check(strcmp(hw, log) == 0, log);
    if (strcmp(hw, log) != 0) printf("     hardware: %s\n", hw);
}

static void test_hardware(void)
{
    VM *vm = new_vm(64 * 1024, 4096);
    hal_log = log_hw;
    expect_hw(vm, "led := Pin output: 5. led high; toggle; toggle. led isHigh", "true", "pin 5 mode 3;pin 5 = 1;pin 5 = 0;pin 5 = 1;");
    expect_hw(vm, "b := Pin inputPullUp: 0. b isLow", "false", "pin 0 mode 1;");
    hal_linux_drive(0, false);
    expect(vm, "b isLow", "true");
    expect(vm, "b high", "!not an output");
    expect(vm, "Pin output: 99", "!no such pin");
    expect(vm, "Pin output: nil", "!pin must be a number");
    expect_hw(vm, "(Pin output: #B2) low", "a Pin", "pin 18 mode 3;pin 18 = 0;");
    expect(vm, "Pin output: 'C15'. Pin output: #D0", "!no pin of that name");
    expect(vm, "Pin output: #B16", "!no pin of that name");
    expect(vm, "Pin output: ''", "!no pin of that name");
    expect(vm, "Smalltalk pin: 5 mode: 9", "!no such mode");
    expect_hw(vm, "n := NeoPixel pin: 18. n red: 1 green: 2 blue: 3. n off", "a NeoPixel", "neopixel on 18: grb 020103;neopixel on 18: grb 000000;");
    expect_hw(vm, "n := NeoPixel pin: 18 count: 2. n at: 2 red: 255 green: 0 blue: 0; show", "a NeoPixel", "neopixel on 18: grb 000000;neopixel on 18: grb 00ff00;");
    expect(vm, "n at: 3 red: 1 green: 1 blue: 1", "!out of bounds");
    expect(vm, "Smalltalk neoPixels: 18 put: 'abc'", "!must be a ByteArray");
    expect(vm, "| t | t := Smalltalk milliseconds. Smalltalk wait: 50. (Smalltalk milliseconds - t) between: 49 and: 500", "true");
    expect(vm, "Smalltalk wait: -1", "!must be a positive integer");
    interrupt_soon(vm);
    expect(vm, "Smalltalk wait: 60000", "!interrupted");

    /* I2C: the real code against a pretend device; [ start, + accepted, - not, ] stop */
    run(vm, "i := I2C scl: 8 sda: 9");
    expect_hw(vm, "i hasDeviceAt: 104", "true", "[d0+ ];");
    expect_hw(vm, "i hasDeviceAt: 105", "false", "[d2- ];");
    expect_hw(vm, "i write: #[1 2 255] to: 104 register: 16. 0", "0", "[d0+ 10+ 01+ 02+ ff+ ];");
    expect_hw(vm, "i read: 3 from: 104 register: 16", "#[1 2 255]", "[d0+ 10+ [d1+ 01+ 02+ ff- ];");
    expect_hw(vm, "i byte: 200 to: 104 register: 5. i byteFrom: 104 register: 5", "200", "[d0+ 05+ c8+ ];[d0+ 05+ [d1+ c8- ];");
    expect_hw(vm, "i write: #[16] to: 104. i read: 1 from: 104", "#[1]", "[d0+ 10+ ];[d1+ 01- ];");
    expect(vm, "i read: 0 from: 104", "#[]");
    expect(vm, "i scan", "(104)");
    expect_hw(vm, "i read: 2 from: 50 register: 1", "!no I2C device answers", "[64- ];");
    expect(vm, "i write: #[1] to: 50", "!no I2C device answers");
    expect(vm, "[i read: 2 from: 50] on: DeviceError do: [:e | e class]", "DeviceError");
    expect(vm, "[i read: 2 from: 500] on: DeviceError do: [:e | e class]", "!address is 0 to 127");
    expect(vm, "i read: 2 from: 128", "!0 to 127");
    expect(vm, "i read: -1 from: 104", "!count must be");
    expect(vm, "i read: 1 from: 104 register: 256", "!a register number");
    expect(vm, "i write: 7 to: 104", "!expected a ByteArray");
    expect(vm, "(I2C scl: 8 sda: 9 frequency: 10) scan", "!frequency must be");
    expect(vm, "(I2C scl: 12 sda: 13) scan", "!pull-up resistors");
    expect(vm, "(I2C scl: 8 sda: 8) scan", "!two pins");
    expect(vm, "(I2C scl: 8 sda: 99) scan", "!two pins");
    expect(vm, "(I2C scl: 8 sda: nil) scan", "!pin must be");
    expect(vm, "Smalltalk i2c: #(1) hasDeviceAt: 3", "!does not describe a connection");
    hal_linux_i2c_stuck = true;
    expect(vm, "i hasDeviceAt: 104", "!pull-up resistors");
    hal_linux_i2c_stuck = false;
    expect(vm, "i hasDeviceAt: 104", "true");
    expect(vm, "1 to: 200 do: [:k | i read: 20 from: 104 register: 16]. (i read: 1 from: 104 register: 18) at: 1", "255");

    /* The same when the hardware does it: at once, or while others run */
    for (hal_linux_i2c_hardware = 1; hal_linux_i2c_hardware <= 4; hal_linux_i2c_hardware += 3) {
        expect_hw(vm, "i write: #[1 2 255] to: 104 register: 16. 0", "0", "[d0+ 10+ 01+ 02+ ff+ ];");
        expect_hw(vm, "i read: 3 from: 104 register: 16", "#[1 2 255]", "[d0+ 10+ [d1+ 01+ 02+ ff- ];");
        expect_hw(vm, "i write: #[16] to: 104. i read: 1 from: 104", "#[1]", "[d0+ 10+ ];[d1+ 01- ];");
        expect(vm, "i scan", "(104)");
        expect(vm, "i read: 0 from: 104", "#[]");
        expect(vm, "i write: #[1] to: 50", "!no I2C device answers");
        expect(vm, "[i read: 2 from: 50] on: DeviceError do: [:e | e class]", "DeviceError");
        expect(vm, "i read: 2 from: 128", "!0 to 127");
        expect(vm, "i read: -1 from: 104", "!count must be");
        expect(vm, "i read: 1 from: 104 register: 256", "!a register number");
        expect(vm, "i write: 7 to: 104", "!expected a ByteArray");
        expect(vm, "(i read: 300 from: 104 register: 0) size", "300"); /* too much for it */
        expect(vm, "(I2C scl: 12 sda: 13) read: 1 from: 104", "!pull-up resistors");
        /* Several processes, with one I2C or two for the same bus */
        expect(vm, "j := I2C scl: 8 sda: 9. n := bad := 0. 1 to: 5 do: [:k | [20 timesRepeat: [((k \\\\ 2 = 0 ifTrue: [i] ifFalse: [j]) read: 3 from: 104 register: 16) = #[1 2 255] ifFalse: [bad := bad + 1]. n := n + 1]] fork]. Smalltalk wait: 300. {n. bad}", "(100 0)");
        /* One that is terminated in the middle */
        expect(vm, "10 timesRepeat: [p := [[i read: 3 from: 104 register: 16] repeat] fork. Smalltalk wait: 1. p terminate]. i read: 3 from: 104 register: 16", "#[1 2 255]");
    }
    hal_linux_i2c_hardware = 0;

    expect_hw(vm, "s := SPI sck: 1 mosi: 2 miso: 3 selectPin: 4", "a SPI", "pin 4 mode 3;pin 4 = 1;");
    expect_hw(vm, "s transfer: #[1 2 3]", "#[1 2 3]", "pin 4 = 0;spi 1 at 1000000 Hz, mode 0: 01 02 03;pin 4 = 1;");
    expect_hw(vm, "s read: 2 after: #[159]", "#[0 0]", "pin 4 = 0;spi 1 at 1000000 Hz, mode 0: 9f;spi 1 at 1000000 Hz, mode 0: 00 00;pin 4 = 1;");
    expect_hw(vm, "s during: [nil foo]", "!doesNotUnderstand", "pin 4 = 0;pin 4 = 1;");
    expect_hw(vm, "s write: 'A'. 0", "0", "pin 4 = 0;spi 1 at 1000000 Hz, mode 0: 41;pin 4 = 1;");
    expect_hw(vm, "(SPI sck: 1 mosi: 2 miso: nil selectPin: nil frequency: 8000000 mode: 3) write: 'B'. 0", "0", "spi 1 at 8000000 Hz, mode 3: 42;");
    expect(vm, "(SPI sck: 1 mosi: 2 miso: nil selectPin: nil frequency: 8000000 mode: 4) write: 'B'", "!mode must be");
    expect(vm, "(SPI sck: 60 mosi: 2 miso: nil selectPin: nil) write: 'B'", "!cannot do SPI");
    expect(vm, "s write: nil", "!expected a ByteArray");

    expect_hw(vm, "u := UART tx: 0 rx: 1 baud: 9600", "an UART", "uart on 0 at 9600 baud;");
    expect(vm, "u write: 'hello'. {u available. u read. u available. u read}", "(5 #[104 101 108 108 111] 0 #[])");
    expect(vm, "r := nil. [r := u nextLine] fork. Smalltalk wait: 2. u write: 'GPS'. Smalltalk wait: 2. x := r. u write: #[13 10 65]. Smalltalk wait: 2. {x. r. u next. u available}", "(nil 'GPS' 65 0)");
    expect(vm, "[r := u next: 300] fork. u write: (ByteArray new: 300). Smalltalk wait: 5. {r size. u available}", "(300 0)");
    expect(vm, "[r := u nextLine] fork. u write: (String new: 200) , (String with: 10 asCharacter). Smalltalk wait: 5. r size", "200");
    expect(vm, "u write: 'ab'. {u waitFor: 2 upTo: 5. u waitFor: 3 upTo: 5. u read size}", "(true false 2)");
    expect(vm, "u write: #[10]. u nextLine", "''");
    interrupt_soon(vm);
    expect(vm, "u next", "!interrupted");
    /* A semaphore that nothing else refers to survives, and several arrivals are one signal. */
    expect(vm, "t := Semaphore new. p := Smalltalk uartOpen: #(2 3 9600 nil) signal: t. Smalltalk uart: p write: 'a' from: 1. Smalltalk uart: p write: 'b' from: 1. Smalltalk wait: 1. t wait. "
               "[t wait. r := #twice] fork. Smalltalk wait: 2. r == #twice", "false");
    expect(vm, "Processor terminateOthers. t := nil. Smalltalk garbageCollect. Smalltalk uart: p write: 'c' from: 1. Smalltalk wait: 1. Smalltalk uartClose: p. 0", "0");
    /* next: takes what is there, and waits for the rest */
    expect(vm, "u := UART tx: 0 rx: 1 baud: 9600. u write: 'abcdef'. Smalltalk wait: 1. {u next: 2. u next: 4. u available. (u next: 0) size}", "(#[97 98] #[99 100 101 102] 0 0)");
    expect(vm, "u write: 'gh'. Smalltalk wait: 1. [Smalltalk wait: 5. u write: 'i'. Smalltalk wait: 5. u write: 'jkl'] fork. {u next: 5. u waitFor: 1 upTo: 20. u waitFor: 2 upTo: 3. u waitFor: 0 upTo: 0}", "(#[103 104 105 106 107] true false true)");
    expect(vm, "Smalltalk uart: 0 write: 'abc' from: 5", "!out of bounds");
    expect(vm, "Smalltalk uartNext: 8", "!not open");
    expect(vm, "u close. u next", "!not open");
    expect(vm, "UART tx: 1 rx: 0", "!cannot be a serial port");
    expect_hw(vm, "UART wire: 2 baud: 1000000", "an UART", "uart on 2 at 1000000 baud;on one wire;");
    expect_hw(vm, "UART tx: 2 rx: 3 baud: 1000000 direction: 5", "an UART", "uart on 2 at 1000000 baud;direction on 5;");
    expect(vm, "UART tx: 2 rx: 3 baud: 9600 direction: #zork", "!no pin of that name");
    expect(vm, "Smalltalk uartOpen: #(2 3 9600) signal: Semaphore new", "!does not describe");
    expect(vm, "UART tx: 0 rx: 1 baud: 1", "!baud must be");

    /* The primitives for the network. Their classes are not here: see tests/test_net.py. */
    expect(vm, "r := Semaphore new. w := Semaphore new. l := Smalltalk socketOpen: {0. nil. 0} readable: r writable: w. p := (Smalltalk socketEnds: l) at: 1. (Smalltalk socketAccept: l readable: r writable: w) isNil", "true");
    expect(vm, "c := Smalltalk socketOpen: {0. '127.0.0.1'. p} readable: Semaphore new writable: w. [(Smalltalk socketState: c) isNil] whileTrue: [w wait]. [(a := Smalltalk socketAccept: l readable: r writable: Semaphore new) isNil] whileTrue: [r wait]. "
               "t := Semaphore new. {Smalltalk socketState: c. (Smalltalk socketEnds: a) at: 2. ((Smalltalk socketEnds: c) at: 3) = p. Smalltalk socket: a read: 5}", "(true '127.0.0.1' true nil)");
    expect(vm, "Smalltalk socket: c write: 'hello' from: 2. [(x := Smalltalk socket: a read: 9) isNil] whileTrue: [r wait]. x", "#[101 108 108 111]");
    expect(vm, "Smalltalk socketClose: c. [(x := Smalltalk socket: a read: 9) isNil] whileTrue: [r wait]. Smalltalk socketClose: a. Smalltalk socketClose: l. x", "#[]");
    expect(vm, "u := Smalltalk socketOpen: {2. nil. 0} readable: r writable: w. p := (Smalltalk socketEnds: u) at: 1. {Smalltalk socketReceive: u. Smalltalk socket: u send: #[7] to: '127.0.0.1' port: p}", "(nil true)");
    expect(vm, "[(x := Smalltalk socketReceive: u) isNil] whileTrue: [r wait]. Smalltalk socketClose: u. {x at: 1. x at: 2. (x at: 3) = p}", "(#[7] '127.0.0.1' true)");
    expect(vm, "Smalltalk socketClose: 77", "!not open");
    expect(vm, "Smalltalk socketOpen: #(0 1 2) readable: r writable: w", "!must be a String");
    expect(vm, "Smalltalk socketOpen: #(0 nil) readable: r writable: w", "!does not describe");
    expect(vm, "Smalltalk socketOpen: #(9 nil 80) readable: r writable: w", "!no such kind");
    expect(vm, "Smalltalk socketOpen: #(0 nil 80) readable: nil writable: w", "!expected a Semaphore");
    expect(vm, "Smalltalk wifiMode: 3 signal: r. Smalltalk wifiScan. {Smalltalk wifiFound. Smalltalk wifiFound size. Smalltalk wifiFound first first. Smalltalk wifiState. Smalltalk wifiProblem}", "(nil 2 'home' #idle nil)");
    expect(vm, "Smalltalk wifiJoin: 'home' password: 'nonsense'. {Smalltalk wifiState. Smalltalk wifiProblem. (Smalltalk wifiAddresses: true) at: 1. (Smalltalk wifiAddresses: false) at: 5}", "(#connecting 'the password is wrong' '127.0.0.1' #[2 0 0 0 0 1])");
    expect(vm, "Smalltalk wifiJoin: '' password: nil", "!1 to 32");
    expect(vm, "Smalltalk wifiFixAddress: #('1.2.3.4' nil nil nil)", "!expected an address");
    expect(vm, "Smalltalk espNowArrived: r sent: w. Smalltalk espNowPeer: #[255 255 255 255 255 255] key: nil add: true. Smalltalk espNowSend: 'abc' to: #[255 255 255 255 255 255]. {Smalltalk espNowSent. Smalltalk espNowReceive. Smalltalk espNowReceive}", "(true (#[97 98 99] #[2 0 0 0 0 1] -40 true 0) nil)");
    expect(vm, "Smalltalk espNowPeer: #[1 2] key: nil add: true", "!6 bytes");
    expect(vm, "Smalltalk espNowPeer: #[1 2 3 4 5 6] key: 'short' add: true", "!16 bytes");
    expect(vm, "Smalltalk espNowArrived: nil sent: nil. Smalltalk wifiMode: 0 signal: r. Smalltalk wifiState", "#off");
    expect(vm, "Smalltalk bluetoothStart: 'x' services: {{#[15 24]. {{#[25 42]. 18}}}} signal: r. Smalltalk bluetoothSet: 0 to: 'q'. Smalltalk bluetoothAdvertise: {#[2 1 6]. #[]. true. 100}. Smalltalk bluetoothScan: 5 active: true. "
               "{Smalltalk bluetoothNext. Smalltalk bluetoothNext. Smalltalk bluetoothNext first. Smalltalk bluetoothNext}", "((#ready 0 0 0 #[] 0) (#found 0 1 -45 #[2 0 0 0 0 1 0 2 1 6] 0) #scanned nil)");
    expect(vm, "Smalltalk bluetoothConnectTo: Smalltalk bluetoothAddress within: 5. Smalltalk bluetoothNext. Smalltalk bluetoothNext. Smalltalk bluetoothAsk: {3. 1. 101. 0. #[]}. {Smalltalk bluetoothNext. Smalltalk bluetoothRoom: 1}", "((#answered 1 0 0 #[113] 0) 20)");
    expect(vm, "Smalltalk bluetoothNotify: 2 at: 0 with: 'new'. x := Smalltalk bluetoothNext. Smalltalk bluetoothDisconnect: 1. Smalltalk bluetoothStop. x", "(#notified 1 101 0 #[110 101 119] 0)");
    expect(vm, "Smalltalk bluetoothStart: 'x' services: #((1 2)) signal: r", "!does not describe services");
    expect(vm, "Smalltalk bluetoothStart: 'x' services: {{#[1]. #()}} signal: r", "!2 or 16 bytes");
    expect(vm, "Smalltalk bluetoothAsk: #(0 1)", "!no question");

    expect_hw(vm, "p := PWM servo: 5. p pulse: 1500; duty: 500; duty: 1000; stop", "a PWM",
              "pin 5: 0 ns at 50 Hz;pin 5: 1500000 ns at 50 Hz;pin 5: 10000500 ns at 50 Hz;pin 5: 20001000 ns at 50 Hz;pin 5: 0 ns at 0 Hz;");
    expect(vm, "p pulse: -1", "!shorter than 0");
    expect(vm, "PWM pin: 5 frequency: 0", "!must be 1 or more");
    expect(vm, "PWM pin: 77 frequency: 50", "!cannot do PWM");
    expect(vm, "p := PulseInput servo: 5. {p width. p period. p frequency. p duty. p hasSignal}", "(nil nil nil nil false)");
    hal_linux_pulse(5, 1500, 20000);
    expect(vm, "p timeout: 60 seconds. {p width. p period. p frequency. p duty. p hasSignal}", "(1500 20000 50 75 true)");
    hal_linux_pulse(5, 3000, 20000);
    expect(vm, "p width", "1500"); /* that one was too long */
    expect(vm, "p timeout: 1 ms. Smalltalk wait: 5. {p width. p hasSignal}", "(nil false)");
    hal_linux_pulse(5, 900, 0);
    expect(vm, "p timeout: 60 seconds. {p width. p period. p duty}", "(900 nil nil)"); /* only one so far */
    expect(vm, "[PulseInput pin: 77] on: DeviceError do: [:e | e messageText]", "'SystemDictionary>>#pulsesOn:from:to:: this pin cannot measure pulses'");
    expect(vm, "PulseInput pin: 5 from: 10 to: 5", "!widths of pulses");
    expect(vm, "Smalltalk pulseAt: 6 within: 100", "!something else now");
    expect(vm, "e := Encoder a: 6 b: 7. x := e value. e value: -5. {x. e value. e value: 1073741823. e value}", "(0 -5 an Encoder 1073741823)");
    expect(vm, "e reset. e value", "0");
    expect(vm, "Encoder a: 6 b: 6", "!cannot read an encoder");
    expect(vm, "Smalltalk encoderAt: 9", "!something else now");
    expect(vm, "e value: nil", "!must be an integer");
    hal_linux_analog(3, 1650);
    expect(vm, "a := AnalogInput pin: 3. {a value. a millivolts. a millivoltsOf: 10}", "(2047 1650 1650)");
    expect(vm, "AnalogInput pin: 88", "!not an analog pin");
    expect(vm, "Watchdog timeout: 2 seconds; feed; stop. Watchdog timeout: 0", "!at least a millisecond");
    expect(vm, "Smalltalk watchdog: -1", "!must be from 0");
    expect(vm, "{CrashLog size. CrashLog last}", "(0 nil)");
    hal_linux_crash = "the firmware crashed";
    expect(vm, "{CrashLog size. CrashLog last}", "(1 'the firmware crashed')");
    expect(vm, "CrashLog show. 3", "1: the firmware crashed\n3");
    hal_linux_crash = NULL;
    expect(vm, "Settings at: #id ifAbsent: [140]", "140");
    expect(vm, "Settings at: #id put: -7. Settings at: 'id'", "-7");
    expect(vm, "#(1.5 'x y' #sym #[0 1 255] true false) collect: [:e | Settings at: #v put: e. (Settings at: #v) = e and: [(Settings at: #v) class == e class]]", "(true true true true true true)");
    expect(vm, "Settings show. 0", "id = -7\nv = false\n0");
    expect(vm, "Settings remove: #v; remove: #v. {Settings includes: #v. Settings includes: #id}", "(false true)");
    expect(vm, "Settings at: #v", "!there is no setting v");
    expect(vm, "Settings at: #v put: #(1)", "!can be saved");
    expect(vm, "Settings at: #v put: nil", "!nil cannot be saved");
    expect(vm, "Settings at: '' put: 1", "!1 to 63");
    expect(vm, "Settings at: #v put: (ByteArray new: 513)", "!at most 512");
    expect(vm, "Settings at: 3 put: 3", "!expected a name");
    expect(vm, "Settings remove: #id. Settings show. 0", "0");

    expect(vm, "f := File named: 'config.json'. {f exists. f contentsIfAbsent: ['none']. File names}", "(false 'none' ())");
    expect(vm, "f contents", "!there is no file config.json");
    expect(vm, "f size", "!there is no file config.json");
    expect(vm, "f contents: 'speed'. {f exists. f size. f contents. (File named: #'config.json') contents}", "(true 5 'speed' 'speed')");
    expect(vm, "f contents: ''. {f exists. f size. f contents}", "(true 0 '')");
    expect(vm, "s := String new: 3000. 1 to: 3000 do: [:i | s at: i put: (i \\\\ 90 + 33) asCharacter]. f contents: s. f contents = s", "true");
    expect(vm, "(File named: 'b') contents: #[1 0 255]. (File named: 'b') contents size", "3");
    expect(vm, "Settings at: 'b' put: 7. {(File named: 'b') size. Settings at: 'b'}", "(3 7)");
    expect(vm, "File show. 0", "config.json  3000\nb  3\n0");
    expect(vm, "(File named: 'b') remove; remove; exists", "false");
    expect(vm, "Settings at: 'b'. Settings remove: 'b'. File names", "('config.json')");
    expect(vm, "f contents: 3", "!only a String or a ByteArray");
    expect(vm, "f contents: nil", "!only a String or a ByteArray");
    expect(vm, "(File named: '') contents: 'x'", "!1 to 63");
    expect(vm, "Smalltalk continueFile: 12 with: 'abc' from: 1", "!no such file");
    expect(vm, "Smalltalk continueFile: 13 with: 'abc' from: 1", "!no such file");
    /* Something else is saved before all of it is there; what was begun last counts. */
    run(vm, "f contents: 'old'. h := Smalltalk beginFile: 'config.json' with: s. n := Smalltalk continueFile: h with: s from: 1");
    expect(vm, "{n. f contents}", "(257 'old')");
    expect(vm, "Settings at: 'b' put: 8. [n isNil] whileFalse: [n := Smalltalk continueFile: h with: s from: n]. {f contents = s. Settings at: 'b'}", "(true 8)");
    run(vm, "h := Smalltalk beginFile: 'config.json' with: 'abc'. f contents: 'mine'. Smalltalk continueFile: h with: 'abc' from: 1");
    expect(vm, "f contents", "'mine'");
    expect(vm, "Smalltalk continueFile: h with: 'abc' from: 1", "!no such file");
    run(vm, "Settings remove: 'b'");
    run(vm, "f remove");

    expect(vm, "{#[255 254] shortAt: 1 bigEndian: true. #[255 254] unsignedShortAt: 1 bigEndian: false. #[1 2] shortAt: 1 bigEndian: true}", "(-2 65279 258)");
    expect(vm, "(ByteArray new: 2) unsignedShortAt: 1 put: 258 bigEndian: false; yourself", "#[2 1]");
    expect(vm, "{Array with: 3. String with: 65 asCharacter}", "((3) 'A')");
    hal_log = NULL;
    vm_delete(vm);
}

/* In a fresh system. */
static const char *const process_snippets[][2] = {
    {"log := ''. n := 0. s := Semaphore new. t := Semaphore new. x := nil. p := nil. q := nil. m := Semaphore forMutualExclusion. 0", "0"},
    /* fork, order and priorities */
    {"p := [log := log , 'a'] fork. log := log , 'b'. Smalltalk wait: 1. log := log , 'c'. log", "'bac'"},
    {"p", "a Process (40, terminated)"}, {"p isTerminated", "true"}, {"p resume", "!it has ended"},
    {"log := ''. #('a' 'b' 'c') do: [:e | [log := log , e] fork]. Smalltalk wait: 1. log", "'abc'"},
    {"log := ''. [log := log , 'low'] forkAt: 30. [log := log , 'high '] forkAt: 45. Smalltalk wait: 1. log", "'high low'"},
    {"log := ''. [log := log , '1'] forkAt: 60. log := log , '2'. log", "'12'"},
    {"log := ''. [log := log , '1'. Processor yield. log := log , '3'] fork. [log := log , '2'. Processor yield. log := log , '4'] fork. Smalltalk wait: 1. log", "'1234'"},
    {"log := ''. [[log := log , 'in '] fork. log := log , 'out '] fork. Smalltalk wait: 1. log", "'out in '"},
    {"[p := [Processor activeProcess priority] fork. n := p priority] forkAt: 33. Smalltalk wait: 1. n", "33"},
    {"Processor activeProcess", "a Process (prompt, 50, running)"}, {"Processor processes", "(a Process (prompt, 50, running))"},
    {"[:e | e] fork", "!cannot take arguments"}, {"p := [| a b | a := 3. b := a + 1. n := a * b] newProcess. p", "a Process (40, new)"},
    {"p name: 'mul'. p", "a Process (mul, 40, new)"}, {"p suspend", "!not running"}, {"n := 0. p resume; resume. Smalltalk wait: 1. n", "12"},
    {"p := [] newProcess. p terminate. p state", "#terminated"}, {"p := [] fork. p terminate; terminate. p", "a Process (40, terminated)"},
    {"[p := Processor activeProcess. p terminate. n := 99] fork. Smalltalk wait: 1. {p state. n}", "(#terminated 12)"},
    {"p := [[true] whileTrue: [n := n + 1]] fork. Smalltalk wait: 5. p", "a Process (40, ready)"}, {"n > 100", "true"},
    {"p terminate. n := 0. Smalltalk wait: 2. n", "0"},
    {"Process new", "!cannot be instantiated"}, {"p become: Object new", "!relies on this object"}, {"3 perform: #fork", "!doesNotUnderstand: #fork"},
    /* a process that is never at a loop, and one that never waits */
    {"SmallInteger compile: 'fib self < 2 ifTrue: [^self]. ^(self - 1) fib + (self - 2) fib'", "#fib"},
    {"n := 0. p := [30 fib. n := -1] fork. 1 to: 5 do: [:i | Smalltalk wait: 1]. n := n + 5. p terminate. n", "5"},
    {"x := nil. p := [x := 15 fib] fork. q := [[Smalltalk wait: 1. x isNil] whileTrue] forkAt: 60. [q isTerminated] whileFalse: [Smalltalk wait: 1]. x", "610"},
    /* suspending */
    {"n := 0. p := [[true] whileTrue: [n := n + 1. Smalltalk wait: 1]] fork. Smalltalk wait: 5. p suspend. p", "a Process (40, suspended)"},
    {"n := 0. Smalltalk wait: 5. n", "0"}, {"p resume. Smalltalk wait: 5. n > 0", "true"}, {"p terminate. Processor processes size", "1"},
    {"Processor activeProcess suspend", "!the prompt cannot"}, {"Processor activeProcess terminate", "!the prompt cannot"},
    {"n := 0. p := [n := 1. Processor activeProcess suspend. n := 2] fork. Smalltalk wait: 1. n", "1"}, {"p resume. Smalltalk wait: 1. n", "2"},
    {"p := [s wait. n := 3] fork. Smalltalk wait: 1. p suspend. s signal. Smalltalk wait: 1. {n. p}", "(2 a Process (40, suspended))"},
    {"p resume. Smalltalk wait: 1. {n. p state}", "(3 #terminated)"},
    /* priority: */
    {"log := ''. p := [log := log , 'p'] fork. q := [log := log , 'q'] fork. p priority: 35. Smalltalk wait: 1. log", "'qp'"},
    {"log := ''. p := [log := log , 'p'] fork. p priority: 60. log := log , '.'. log", "'p.'"}, {"p priority: 0", "!from 1 to 100"}, {"p priority: 101", "!from 1 to 100"}, {"p priority: nil", "!from 1 to 100"},
    {"Processor activeProcess priority: 20. [log := 'x'] fork. log", "'x'"}, {"Processor activeProcess priority", "50"},
    /* Semaphores */
    {"s signal; signal. s wait; wait. 1", "1"},
    {"log := ''. #('a' 'b' 'c') do: [:e | [s wait. log := log , e] fork]. Smalltalk wait: 1. log := log , '.'. s signal; signal. Smalltalk wait: 1. log", "'.ab'"},
    {"s signal. Smalltalk wait: 1. log", "'.abc'"},
    {"log := ''. [s wait. log := log , '1'] forkAt: 60. log := log , '0'. s signal. log := log , '2'. log", "'012'"},
    {"n := 0. p := [1 to: 200 do: [:i | s wait. n := n + 1. t signal]] fork. 1 to: 200 do: [:i | s signal. t wait]. n", "200"},
    {"n := 0. 1 to: 4 do: [:k | [1 to: 25 do: [:i | m critical: [| old | old := n. Processor yield. n := old + 1]]. s signal] fork]. 1 to: 4 do: [:k | s wait]. n", "100"},
    {"m critical: ['value' size]", "5"},
    /* Time */
    {"n := Smalltalk milliseconds. (Delay forMilliseconds: 30) wait. (Smalltalk milliseconds - n between: 30 and: 45)", "true"},
    {"log := ''. #(20 5 12) do: [:ms | [Smalltalk wait: ms. log := log , ms printString , ' '] fork]. Smalltalk wait: 30. log", "'5 12 20 '"},
    {"Smalltalk wait: 0. Smalltalk wait: -1", "!must be a positive integer"},
    {"n := 0. p := [[n := n + 1. Smalltalk wait: 2] repeat] forkAt: 60. 1 to: 10 do: [:i | 15 fib. Smalltalk wait: 2]. p terminate. n >= 10", "true"},
    /* Timers */
    {"{5 ms. 5 milliseconds. 1.5 seconds. 1 second. 2 minutes. 1 minute. 0.5 hours. 1 hour. 1 day. 12 days. 0.4 ms}", "(5 5 1500 1000 120000 60000 1800000 3600000 86400000 1036800000 0)"},
    {"13 days", "!too large"},
    {"n := Smalltalk milliseconds. (Delay for: 0.02 seconds) wait. Smalltalk milliseconds - n between: 20 and: 35", "true"},
    {"n := 0. p := Timer every: 5 ms do: [n := n + 1. Smalltalk wait: 3]. Smalltalk wait: 103. p stop. n between: 1 and: 40", "true"},
    {"n := 0. Smalltalk wait: 15. {n. p isRunning. p error. Processor processes size}", "(0 false nil 1)"},
    {"p start. Smalltalk wait: 12. x := p isRunning. p stop. {x. n > 0}", "(true true)"},
    {"x := Smalltalk milliseconds. log := Array new: 5. n := 0. p := Timer every: 10 ms do: [:me | n := n + 1. log at: n put: Smalltalk milliseconds - x. Smalltalk wait: 4. n = 5 ifTrue: [me stop. log at: 5 put: 0]]. Smalltalk wait: 100. {n. (log at: 4) between: 39 and: 60. log at: 5. p isRunning}", "(5 true 0 false)"},
    {"n := 0. p := Timer every: 4 ms do: [n := n + 1. Smalltalk wait: 6]. Smalltalk wait: 82. p stop. n between: 1 and: 30", "true"},
    {"n := 0. p := Timer after: 10 ms do: [n := n + 1]. x := p isRunning. Smalltalk wait: 30. {x. n. p isRunning}", "(true 1 false)"},
    {"n := 0. p := Timer after: 60 ms do: [n := n + 1]. 1 to: 5 do: [:i | Smalltalk wait: 20. p restart]. x := n. Smalltalk wait: 80. {x. n}", "(0 1)"},
    {"n := 0. p := Timer after: 5 ms do: [n := n + 1]. p stop. Smalltalk wait: 12. {n. p isRunning}", "(0 false)"},
    {"n := 0. p := Timer after: 2 ms do: [:me | n := n + 1. n < 3 ifTrue: [me restart]]. Smalltalk wait: 40. {n. p isRunning. Processor processes size}", "(3 false 1)"},
    {"n := 0. p := Timer every: 1 ms do: [n := 1. [Smalltalk wait: 1 second] ensure: [n := 2]]. Smalltalk wait: 15. p stop. n", "2"},
    {"n := 0. p := Timer every: 3 ms do: [n := n + 1. n = 2 ifTrue: [nil zork]]. Smalltalk wait: 30. {n. p isRunning. p error}", "?(2 false 'UndefinedObject doesNotUnderstand: #zork')"},
    {"p start. Smalltalk wait: 12. x := p isRunning. p stop. {x. n > 2. p error}", "(true true nil)"},
    {"p := Timer every: 5 ms do: []. p priority: 45. x := Processor processes last priority. p stop. x", "45"},
    {"Timer every: 0 do: []", "!1 ms or more"},
    {"Timer every: 'a' do: []", "!doesNotUnderstand: #rounded"},
    {"Smalltalk waitForTick: 0 after: 0", "!must be a positive integer"},
    {"Smalltalk waitForTick: 5 after: nil", "!must be an integer"},
    {"n := Smalltalk milliseconds. x := Smalltalk waitForTick: 10 after: n - 34. {x - n. Smalltalk milliseconds - x < 10}", "(6 true)"},
    /* Errors stop only one process */
    {"n := 0. p := [n := 1. nil zork. n := 2] newProcess name: 'bad'; resume. q := [Smalltalk wait: 1. n := n + 10] fork. Smalltalk wait: 100. n", "?11"},
    {"p", "a Process (bad, 40, failed)"}, {"p error", "'UndefinedObject doesNotUnderstand: #zork'"}, {"p resume", "!because of an error"}, {"p terminate. Processor processes size", "1"},
    {"1 to: 20 do: [:i | [self error: i printString] fork]. Smalltalk wait: 20. {Processor processes size. Processor processes first error}", "?(9 '13')"},
    {"Processor terminateOthers. Processor processes size", "1"},
    {"[[^3] value] fork. Smalltalk wait: 1. 7", "?7"}, {"SmallInteger compile: 'deep ^self deep'. [3 deep] fork. Smalltalk wait: 50. 7", "?7"},
    {"x := [:k | k + 1]. SmallInteger compile: 'early [^self] fork. Smalltalk wait: 1. ^0'. 5 early", "?0"},
    /* Blocks, variables and recursion survive switching */
    {"x := Array new: 6. 1 to: 6 do: [:k | [| sum | sum := 0. 1 to: 30 do: [:i | sum := sum + (#(1 2 3) inject: k into: [:a :b | Processor yield. a + b])]. x at: k put: sum. s signal] fork]. 6 timesRepeat: [s wait]. x", "(210 240 270 300 330 360)"},
    {"SmallInteger compile: 'slow self < 2 ifTrue: [Processor yield. ^self]. ^(self - 1) slow + (self - 2) slow'. 1 to: 4 do: [:k | [x at: k put: (k + 6) slow. s signal] fork]. 4 timesRepeat: [s wait]. x copyFrom: 1 to: 4", "(13 21 34 55)"},
    {"Processor terminateOthers. Smalltalk garbageCollect. Processor processes size", "1"},
};

/* These too. The numbers are the order in which things have to happen. */
static const char *const unwind_snippets[][2] = {
    {"log := ''. t := [:x | log := log , x printString , ' ']. s := Semaphore new. m := Semaphore forMutualExclusion. p := q := x := n := nil. 0", "0"},
    {"{[3] ensure: [t value: 1]. log}", "(3 '1 ')"}, {"log := ''. {[3] ifCurtailed: [t value: 1]. log}", "(3 '')"},
    {"SmallInteger compile: 'leave: t [t value: 1. ^self] ensure: [t value: 2]. ^nil'. log := ''. {5 leave: t. log}", "(5 '1 2 ')"},
    {"SmallInteger compile: 'nest: t [[[^self + 1] ensure: [t value: 1]] ifCurtailed: [t value: 2]] ensure: [t value: 3]. ^nil'. log := ''. {5 nest: t. log}", "(6 '1 2 3 ')"},
    {"SmallInteger compile: 'inside: t [[^1] ensure: [t value: 1. ^2]] ensure: [t value: 2]'. log := ''. {5 inside: t. log}", "(2 '1 2 ')"},
    {"SmallInteger compile: 'cleanupReturns [^1] ensure: [#(7 8) do: [:e | ^e]]'. 5 cleanupReturns", "7"},
    {"SmallInteger compile: 'loop: t 1 to: 3 do: [:i | [i = 2 ifTrue: [^i]] ensure: [t value: i]]'. log := ''. {5 loop: t. log}", "(2 '1 2 ')"},
    {"log := ''. [^3] ensure: [t value: 1]", "3"}, {"log", "'1 '"},
    {"log := ''. [[nil zork] ensure: [t value: 1]] ensure: [t value: 2]", "!doesNotUnderstand: #zork"}, {"log", "'1 2 '"},
    {"log := ''. [[nil zork] ensure: [t value: 1. nil zork2]] ensure: [t value: 2]", "!doesNotUnderstand: #zork2"}, {"log", "'1 2 '"},
    {"[nil zork] ifCurtailed: [t value: 3]", "!#zork"}, {"log", "'1 2 3 '"}, {"[:a | a] ensure: [t value: 4]", "!takes 1 argument"}, {"log", "'1 2 3 4 '"},
    {"[3] ensure: 4", "!doesNotUnderstand: #value"}, {"[3] ensure: [:a | t value: 5]", "!takes 1 argument"}, {"3 foo: ([4] ensure: [])", "!#foo:"},
    {"[] unwindTo: 0 id: 0 with: 3", "!for the system"}, {"[] unwindTo: 0 id: 3 with: 3", "!cannot return"},
    {"SmallInteger compile: 'deep ^self deep'. log := ''. [3 deep] ensure: [t value: 1]", "!recursion too deep"}, {"log", "'1 '"},
    {"log := ''. [Smalltalk wait: 1. nil zork] ensure: [Smalltalk wait: 1. t value: 1]", "!#zork"}, {"log", "'1 '"},
    /* terminate */
    {"log := ''. p := [[Smalltalk wait: 9999] ensure: [t value: 1]] fork. Smalltalk wait: 1. p terminate. t value: 2. {log. p state}", "('1 2 ' #terminated)"},
    {"log := ''. p := [[s wait] ensure: [t value: 1. Smalltalk wait: 2. t value: 3]] fork. Smalltalk wait: 1. p terminate. t value: 2. x := p state. Smalltalk wait: 20. {log. x. p state}",
     "('1 2 3 ' #terminating #terminated)"},
    {"log := ''. p := [[s wait] ensure: [t value: 1. Smalltalk wait: 2. t value: 3]] fork. Smalltalk wait: 1. p terminate; terminate. t value: 2. Smalltalk wait: 20. {log. p state}", "('1 2 ' #terminated)"},
    {"log := ''. p := [[[t value: 0] ensure: [t value: 1. Smalltalk wait: 60. t value: 3]] ensure: [t value: 4]. t value: 9] fork. Smalltalk wait: 20. p terminate. t value: 2. Smalltalk wait: 90. {log. p state}",
     "('0 1 2 3 4 ' #terminated)"},
    {"log := ''. p := [[[Processor activeProcess terminate] ensure: [t value: 1]] ensure: [t value: 2]. t value: 9] fork. Smalltalk wait: 20. {log. p state}", "('1 2 ' #terminated)"},
    {"log := ''. p := [[[] ensure: [t value: 1. Processor activeProcess terminate]] ensure: [t value: 2]. t value: 9] fork. Smalltalk wait: 20. {log. p state}", "('1 2 ' #terminated)"},
    {"SmallInteger compile: 'esc: t wait: s [[t value: 0. s wait] ensure: [t value: 1. [^5] value]. t value: 8] value. ^6'. log := ''. p := [x := 3 esc: t wait: s. t value: 9] fork. "
     "Smalltalk wait: 20. p terminate. {log. p state}", "('0 1 ' #terminated)"},
    {"log := ''. p := [[s wait] ensure: [t value: 1]] fork. Smalltalk wait: 1. p suspend; terminate. log", "'1 '"},
    {"log := ''. p := [[] ensure: [t value: 1]] fork. p terminate. Smalltalk wait: 1. log", "''"},
    {"log := ''. p := [[nil zork] ensure: [t value: 1]. t value: 9] fork. Smalltalk wait: 20. {log. p state. p error}", "?('1 ' #failed 'UndefinedObject doesNotUnderstand: #zork')"},
    {"log := ''. p := [[nil zork] ensure: [nil zork2]. t value: 9] fork. Smalltalk wait: 20. {log. p state. p error}", "?('' #failed 'UndefinedObject doesNotUnderstand: #zork')"},
    {"Processor terminateOthers. Processor processes size", "1"},
    /* critical: always lets the next one in */
    {"m critical: [^3]", "3"}, {"m critical: [nil zork]", "!#zork"}, {"m critical: [4]", "4"},
    {"p := [m critical: [s wait]] fork. q := [m critical: [x := 77]] fork. Smalltalk wait: 1. p terminate. Smalltalk wait: 1. {x. q state}", "(77 #terminated)"},
    {"p := [m critical: [s wait]] fork. q := [m critical: [x := 78]] fork. Smalltalk wait: 1. q terminate. s signal. Smalltalk wait: 1. {x. m critical: [5]}", "(77 5)"},
    /* It was q's turn, but q was terminated before it could run. */
    {"q := [m critical: [x := 79]] newProcess. m critical: [q resume. Smalltalk wait: 1]. q terminate. Smalltalk wait: 1. {x. m critical: [6]}", "(77 6)"},
    {"q := [s wait. x := 80] fork. Smalltalk wait: 1. s signal. q terminate. s wait. x", "77"},
    {"q := [[s wait. x := 81] ensure: [t value: 5]] fork. Smalltalk wait: 1. s signal. q terminate. s wait. x", "77"},
    {"BlockClosure compile: 'ensure: aBlock | r | r := self value. aBlock value. ^r'. log := ''. {[3] ensure: [t value: 1]. log}", "(3 '1 ')"}, {"BlockClosure removeSelector: #ensure:. 1", "1"},
};

/* And these. */
static const char *const exception_snippets[][2] = {
    {"log := ''. t := [:x | log := log , x printString , ' ']. s := Semaphore new. p := q := x := n := nil. 0", "0"},
    {"[3] on: Error do: [:e | 4]", "3"}, {"[1 / 0. 3] on: Error do: [:e | 4]", "4"}, {"[1 / 0] on: Error do: [5]", "5"}, {"[nil foo] on: ZeroDivide do: [5]", "!#foo"},
    {"[1 / 0] on: Exception do: [:e | {e class. e messageText. e description}]", "(ZeroDivide 'SmallInteger>>#/: division by zero' 'SmallInteger>>#/: division by zero')"},
    {"[nil foo: 3 bar: 4] on: Error do: [:e | {e class. e message selector. e message arguments. e receiver}]", "(MessageNotUnderstood #foo:bar: (3 4) nil)"},
    {"[#(1 2) at: 3] on: Error do: [:e | e messageText]", "'Array>>#at:: index out of bounds'"}, {"[self error: 'oh'] on: Error do: [:e | e messageText]", "'oh'"},
    {"[Error signal: 'a'] on: Error do: [:e | e messageText]", "'a'"}, {"[Error new signal: 'b'] on: Error do: [:e | e messageText]", "'b'"},
    {"[Error signal] on: Error do: [:e | {e messageText. e description}]", "(nil 'Error')"}, {"[Error new messageText: 'c'; signal] on: Error do: [:e | e description]", "'c'"},
    {"[nil ifTrue: [3]] on: Error do: [:e | e messageText]", "'UndefinedObject is not a Boolean'"}, {"[[:a | a] value] on: Error do: [:e | e messageText]", "'block takes 1 argument, not 0'"},
    {"[SmallInteger compile: 'x ^('] on: Error do: [:e | 6]", "6"}, {"[3 foo. 4] on: Error do: [:e | e resume: 5]", "4"},
    /* Without a handler */
    {"Error signal: 'd'", "!d"}, {"Error signal", "!Error"}, {"ZeroDivide signal: 'e'", "!e"}, {"Exception signal: 'f'", "!Exception: f"}, {"[1 / 0] on: Error do: [:e | e pass]", "!SmallInteger>>#/: division by zero"},
    {"Notification signal", "nil"}, {"[Notification signal. 3] on: Error do: [:e | 4]", "3"},
    {"Exception subclass: #Odd instanceVariableNames: 'why'. 0", "0"}, {"Odd subclass: #Odder. 0", "0"}, {"Odd signal: 'g'", "!Odd: g"}, {"[Odder signal: 'h'] on: Odd do: [:e | e class]", "Odder"}, {"[Odd signal: 'h'] on: Odder do: [:e | 1]", "!Odd: h"},
    /* Which handler */
    {"[[1 / 0] on: MessageNotUnderstood do: [:e | 1]] on: ZeroDivide do: [:e | 2]", "2"}, {"[[1 / 0] on: Error do: [:e | 1]] on: ZeroDivide do: [:e | 2]", "1"},
    {"[1 / 0] on: MessageNotUnderstood , ZeroDivide do: [:e | 1]", "1"}, {"[nil foo] on: Notification , ZeroDivide , MessageNotUnderstood do: [:e | 2]", "2"}, {"[nil foo] on: Notification , (ZeroDivide , DeviceError) do: [:e | 2]", "!#foo"},
    {"[1 / 0] on: 5 do: [:e | 1]", "!division by zero"}, {"[1 / 0] on: Error do: 5", "!#cull:"}, {"[1 / 0] on: Error do: [:a :b | 5]", "!takes 2 arguments"},
    /* An error in a handler is for those outside */
    {"[[1 / 0] on: Error do: [:e | nil bar]] on: Error do: [:e | e messageText]", "'UndefinedObject doesNotUnderstand: #bar'"}, {"[1 / 0] on: Error do: [:e | nil bar]", "!#bar"},
    {"[[[1 / 0] on: Error do: [:e | nil bar]] on: ZeroDivide do: [:e | 1]] on: Error do: [:e | 2]", "2"}, {"[1 / 0] on: Error do: [:e | [nil bar] on: Error do: [:f | {e class. f class}]]", "(ZeroDivide MessageNotUnderstood)"},
    {"[[1 / 0] on: Error do: [:e | [nil bar] on: ZeroDivide do: [:f | 1]]] on: Error do: [:e | e class]", "MessageNotUnderstood"},
    /* return, resume, retry */
    {"[1 / 0. 3] on: Error do: [:e | e return: 7. 8]", "7"}, {"[1 / 0. 3] on: Error do: [:e | e return. 8]", "nil"},
    {"[(Notification signal: 'x') + 1] on: Notification do: [:e | e resume: 7. 9]", "8"}, {"[Notification signal. 5] on: Notification do: [:e | e resume]", "5"},
    {"[Odd signal + 1] on: Odd do: [:e | e resume: 5]", "6"}, {"[1 + nil foo * 2] on: MessageNotUnderstood do: [:e | e resume: 5]", "12"}, {"[{1. nil foo: 2 bar: 3. 4}] on: Error do: [:e | e resume: 5]", "(1 5 4)"},
    {"[1 / 0] on: Error do: [:e | e resume: 5]", "!cannot be resumed: SmallInteger"}, {"[[Error signal] on: Error do: [:e | e resume: 5]] on: Error do: [:e | 6]", "6"},
    {"n := 0. [n := n + 1. n < 4 ifTrue: [1 / 0]. n] on: Error do: [:e | e retry]", "4"}, {"[1 / 0] on: Error do: [:e | e retryUsing: [99]]", "99"},
    {"n := 0. [1 / 0] on: Error do: [:e | e retryUsing: [n := n + 1. n < 3 ifTrue: [1 / 0]. n]]", "3"},
    {"x := nil. [1 / 0] on: Error do: [:e | x := e]. x return: 3", "!not being handled any more"}, {"x retry", "!not being handled any more"}, {"x pass", "!division by zero"}, {"Error new return: 3", "!not being handled"}, {"Error new retry", "!not being handled"},
    {"x := Odd new. n := 0. 1 to: 50 do: [:i | [x signal] on: Odd do: [:e | n := n + 1]]. {n. [x signal] on: Odd do: [:e | e resume: 5]}", "(50 5)"},
    /* pass and outer */
    {"[[1 / 0] on: ZeroDivide do: [:e | e pass. 1]] on: Error do: [:e | {e class. 2}]", "(ZeroDivide 2)"}, {"[[Notification signal + 1] on: Notification do: [:e | e pass. 1]] on: Notification do: [:e | e resume: 5]", "6"},
    {"[[Notification signal] on: Notification do: [:e | {e outer}]] on: Notification do: [:e | e resume: 5]", "(5)"}, {"[Notification signal] on: Notification do: [:e | {e outer}]", "(nil)"}, {"[{Notification signal}] on: Notification do: [:e | e pass]", "(nil)"},
    {"[[{Odd signal}] on: Odd do: [:e | e resume: e outer + 1]] on: Odd do: [:e | e resume: 5]", "(6)"}, {"[[{Odd signal}] on: Odd do: [:e | e outer. e return: 3]] on: Odd do: [:e | e resume: 5]", "3"},
    {"[[[{Odd signal}] on: Odd do: [:e | e pass]] on: Odd do: [:e | e pass]] on: Odd do: [:e | e resume: 5]", "(5)"}, {"n := 0. [[Odd signal] on: Odd do: [:e | n := n + 1. e pass]] on: Odd do: [:e | n < 3 ifTrue: [e retry]. n]", "3"},
    /* ensure: runs after the handler has decided, before on:do: answers */
    {"log := ''. x := [[1 / 0] ensure: [t value: 2]] on: Error do: [:e | t value: 1. 3]. {x. log}", "(3 '1 2 ')"}, {"log := ''. x := [[1 / 0] ifCurtailed: [t value: 2]] on: Error do: [:e | t value: 1. 3]. {x. log}", "(3 '1 2 ')"},
    {"log := ''. x := [[Odd signal. 4] ensure: [t value: 2]] on: Odd do: [:e | t value: 1. e resume]. {x. log}", "(4 '1 2 ')"},
    {"log := ''. n := 0. x := [[n := n + 1. n < 3 ifTrue: [1 / 0]. n] ensure: [t value: n]] on: Error do: [:e | e retry]. {x. log}", "(3 '1 2 3 ')"},
    {"log := ''. x := [[1 / 0] on: Error do: [:e | [nil bar] ensure: [t value: 2]]] on: Error do: [:e | t value: 1. 3]. {x. log}", "(3 '1 2 ')"},
    {"log := ''. x := [[1 / 0] ensure: [nil bar. t value: 5]] on: Error do: [:e | t value: e class. 3]. {x. log}", "(3 'ZeroDivide MessageNotUnderstood ')"},
    {"log := ''. x := [[1 / 0] ensure: [[nil bar] on: Error do: [:e | t value: 2]. t value: 3]] on: Error do: [:e | t value: 1. 4]. {x. log}", "(4 '1 2 3 ')"},
    {"log := ''. [[1 / 0] ensure: [t value: 1]] on: MessageNotUnderstood do: [:e | t value: 2]", "!division"}, {"log", "'1 '"}, {"log := ''. [[nil foo] ensure: [[1 / 0] on: Error do: [:e | t value: 1]]] value", "!#foo"}, {"log", "'1 '"},
    {"SmallInteger compile: 'try: aBlock [aBlock value. ^1] on: Error do: [:e | ^2]. ^3'. {5 try: []. 5 try: [1 / 0]}", "(1 2)"}, {"m := Semaphore forMutualExclusion. [m critical: [1 / 0]] on: Error do: [:e | 0]. m critical: [8]", "8"},
    /* No room for a handler on top */
    {"SmallInteger compile: 'deep ^self deep'. SmallInteger compile: 'deepTry: t ^[[self deep] ensure: [t value: 1]] on: Error do: [:e | t value: 2. e messageText]'. log := ''. x := 3 deepTry: t. {x. log}", "('stack overflow (recursion too deep)' '1 2 ')"},
    {"[3 deep] on: Error do: [:e | e resume: 4]", "!cannot be resumed"}, {"[[3 deep] on: Error do: [:e | e pass]] on: Error do: [:e | 5]", "5"}, {"n := 0. [n := n + 1. n < 3 ifTrue: [3 deep]. n] on: Error do: [:e | e retry]", "3"},
    {"[3 deep] on: Error do: [:e | 3 deep]", "!recursion too deep"}, {"[3 deep] on: Error do: 5", "!must be a block"}, {"[3 deep] on: Error do: [6]", "6"}, {"[[3 deep] on: Error do: [:e | nil bar]] on: Error do: [:e | e message selector]", "#bar"},
    {"[1 / 0] on: Error do: [:e | [3 deep] on: Error do: [:f | f description size]]", "35"}, {"SmallInteger compile: 'nested: n n = 0 ifTrue: [^1 / 0]. ^[self nested: n - 1] on: ZeroDivide do: [:e | e pass]'. [3 nested: 12] on: Error do: [:e | e class]", "ZeroDivide"},
    {"SmallInteger compile: 'dig: n n = 0 ifTrue: [^1 / 0]. ^self dig: n - 1'. n := 0. 200 to: 260 do: [:i | [3 dig: i] on: Error do: [:e | n := n + 1]]. n", "61"},
    {"x := nil. n := [[x := {x. Array new: 3000}] repeat] on: Error do: [:e | x := nil. e messageText]. n", "'out of memory: heap is full'"},
    /* Processes */
    {"n := 0. p := [[Smalltalk wait: 2. 1 / 0] on: Error do: [:e | Smalltalk wait: 2. n := 5]. n := n + 1] fork. Smalltalk wait: 60. {n. p state}", "(6 #terminated)"},
    {"[[1 / 0] fork. Smalltalk wait: 1. 3] on: Error do: [:e | 4]", "?3"}, {"p := [[1 / 0] on: Error do: [:e | nil foo]] fork. Smalltalk wait: 20. {p state. p error}", "?(#failed 'UndefinedObject doesNotUnderstand: #foo')"},
    {"p := [Odd signal: 'z'] fork. Smalltalk wait: 1. p error", "?'Odd: z'"}, {"x := nil. p := [[1 / 0] on: Error do: [:e | x := e. s wait]] fork. Smalltalk wait: 1. x return: 3", "!not being handled any more"},
    {"log := ''. p terminate. p := [[[s wait] ensure: [t value: 1. 1 / 0]] on: Error do: [:e | t value: 2]] fork. Smalltalk wait: 1. p terminate. Smalltalk wait: 1. {log. p state}", "?('1 ' #failed)"},
    {"log := ''. p := [[[s wait] ensure: [[1 / 0] on: Error do: [:e | t value: 1]. t value: 2]] on: Error do: [:e | t value: 3]] fork. Smalltalk wait: 1. p terminate. Smalltalk wait: 1. {log. p state}", "('1 2 ' #terminated)"},
    {"1 to: 4 do: [:k | [20 timesRepeat: [[Processor yield. 1 / 0] on: Error do: [:e | Processor yield. n := n + 1]]. s signal] fork]. n := 0. 4 timesRepeat: [s wait]. n", "80"},
    {"[self halt] on: Error do: [:e | 1]", "!no debugger"}, {"Exception new findHandler", "!for the system"}, {"[] unwindTo: 0 id: -4 with: 3", "!for the system"}, {"Error subclass: #Odd2. Error instanceVariableNames", "!#instanceVariableNames"},
    {"Processor terminateOthers. Smalltalk garbageCollect. Processor processes size", "1"},
};

/* As expect; but ? means that error reports of processes come first. */
static void expect_process(VM *vm, const char *original, const char *want)
{
    /* A millisecond is enough for a board, but not on a busy PC or in stress mode. */
    static const char nap[] = "Smalltalk wait: 1. ";
    char src[1200];
    size_t used = 0;
    for (const char *p = original; *p;) {
        bool here = strncmp(p, nap, sizeof nap - 1) == 0;
        used += (size_t)snprintf(src + used, sizeof src - used, here ? "Smalltalk wait: %d. " : "%c", here ? (stress ? 30 : 10) : *p);
        p += here ? sizeof nap - 1 : 1;
    }
    if (want[0] != '?') { expect(vm, src, want); return; }
    bool ok = run(vm, src);
    size_t n = strlen(want + 1);
    check(ok && strstr(out, "Error in process") && nout > n + 1 && memcmp(out + nout - n - 1, want + 1, n) == 0, src);
}

static void test_processes(void)
{
    VM *vm = new_vm(256 * 1024, 8192);
    for (int again = 0; again < 2; again++)
        for (size_t i = 0; i < sizeof process_snippets / sizeof process_snippets[0]; i++) expect_process(vm, process_snippets[i][0], process_snippets[i][1]);
    if (!stress) { /* which is too slow for these */
        expect(vm, "n := 0. p := Timer every: 5 ms do: [n := n + 1. Smalltalk wait: 3]. Smalltalk wait: 203. p stop. n between: 30 and: 40", "true");
        expect(vm, "n := 0. p := Timer every: 4 ms do: [n := n + 1. Smalltalk wait: 6]. Smalltalk wait: 162. p stop. n between: 14 and: 20", "true");
    }
    for (int again = 0; again < 2; again++)
        for (size_t i = 0; i < sizeof unwind_snippets / sizeof unwind_snippets[0]; i++) expect_process(vm, unwind_snippets[i][0], unwind_snippets[i][1]);
    for (int again = 0; again < 2; again++)
        for (size_t i = 0; i < sizeof exception_snippets / sizeof exception_snippets[0]; i++) expect_process(vm, exception_snippets[i][0], exception_snippets[i][1]);
    /* Handling an error does not leave anything behind. */
    expect(vm, "Smalltalk garbageCollect. n := Smalltalk objectCount. 300 timesRepeat: [[1 / 0] on: Error do: [:e | [e pass] on: Error do: [:f | f return: 3]]]. Smalltalk garbageCollect. Smalltalk objectCount - n < 9", "true");
    /* Nor does Ctrl-C ask. */
    interrupt_soon(vm);
    expect(vm, "[[] repeat] on: Exception do: [:e | 3]", "!interrupted");
    interrupt_soon(vm);
    expect(vm, "[1 / 0] on: Error do: [:e | e retry]", "!interrupted");
    run(vm, "Warning signal: 'hot'");
    check(strcmp(out, "Warning: hot\nnil\n") == 0, "an unhandled warning is shown");
    /* Ctrl-C cleans up, and gets out of a cleanup that hangs. */
    interrupt_soon(vm);
    expect(vm, "log := ''. [[] repeat] ensure: [t value: 1]", "!interrupted");
    expect(vm, "log", "'1 '");
    signal(SIGALRM, on_timer);
    setitimer(ITIMER_REAL, &(struct itimerval){{0, 60000}, {0, 60000}}, NULL);
    expect(vm, "log := ''. [[[] repeat] ensure: [[] repeat]] ensure: [t value: 1]", "!interrupted");
    setitimer(ITIMER_REAL, &(struct itimerval){{0, 0}, {0, 0}}, NULL);
    expect(vm, "log", "'1 '");

    /* Ctrl-C */
    interrupt_soon(vm);
    expect(vm, "Semaphore new wait", "!interrupted");
    interrupt_soon(vm);
    expect(vm, "n := 0. p := [[n := n + 1] repeat] fork. Semaphore new wait", "!interrupted");
    expect(vm, "p", "a Process (40, ready)");
    run(vm, "p terminate. p := [[n := n + 1. Smalltalk wait: 1] repeat] forkAt: 60");
    interrupt_soon(vm);
    expect(vm, "[true] whileTrue", "!interrupted");
    expect(vm, "p state = #failed", "false"); /* it does let the prompt have its turn */
    run(vm, "p terminate");
    interrupt_soon(vm);
    expect_process(vm, "p := [[n := n + 1] repeat] forkAt: 60. 5", "?5");
    expect(vm, "p error", "'interrupted'");
    run(vm, "p terminate");

    /* While the prompt waits for keys */
    run(vm, "n := 0. p := [5 timesRepeat: [n := n + 1. Smalltalk wait: 1]. nil oops] fork");
    nout = 0;
    vm_idle(vm, true);
    check(strncmp(out, "\nError in process: UndefinedObject doesNotUnderstand: #oops\n", 58) == 0, "errors while idle");
    expect(vm, "n", "5");
    run(vm, "p terminate. p := [[n := n + 1] repeat] fork");
    vm_input(vm);
    vm_idle(vm, false);
    expect(vm, "n < 1000 and: [p state == #ready]", "true"); /* back at once, and it goes on later */
    vm_interrupt(vm);
    vm_input(vm);
    vm_idle(vm, false);
    expect(vm, "p state", "#ready"); /* Ctrl-C at an idle prompt leaves it alone */
    run(vm, "p terminate. p := [Smalltalk wait: 20. [n := n + 1] repeat] forkAt: 60");
    interrupt_soon(vm);
    vm_idle(vm, false); /* a hog, and the prompt idle */
    expect(vm, "p error", "'interrupted'");
    run(vm, "p terminate");
    Prompt pr = {0};
    run(vm, "p := [Smalltalk compile: 'x ^('] fork");
    prompt_line(vm, &pr, "x := 'a\n", 8);
    vm_idle(vm, true); /* compiling elsewhere does not disturb unfinished input */
    prompt_line(vm, &pr, "\n", 1);
    nout = 0;
    prompt_line(vm, &pr, "b' size\n", 8);
    check(strcmp(out, "4\n") == 0, "a string over three lines");
    test_hierarchy(vm);
    fuzz_vm = NULL;
    vm_delete(vm);

    /* Memory running out at any moment */
    int failed = 0, fine = 0;
    for (uint32_t heap = 0; heap < 16000; heap += stress ? 1300 : 60) {
        vm = new_vm(heap, BASE_OBJECTS + 145);
        static const char *const lines[] = {
            "n := 0. s := Semaphore new. SmallInteger compile: 'deep self = 0 ifTrue: [Processor yield. ^0]. ^(self - 1) deep + 1'",
            "1 to: 8 do: [:k | [k * 5 timesRepeat: [n := n + (k * 5) deep. Smalltalk wait: 0]. s signal] fork]",
            "[Smalltalk wait: 1. s signal] forkAt: 70",
            "k := nil. [[k := k -> 1. Smalltalk wait: 0] repeat] forkAt: 45",
            "1 to: 30 do: [:i | Smalltalk wait: 0]",
        };
        for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
            bool ok = run(vm, lines[i]);
            if (ok) fine++;
            else failed++;
            check(ok || strstr(out, "out of memory") || strstr(out, "undeclared"), "only memory runs out");
        }
        vm_input(vm);
        vm_idle(vm, false);
        check(gc_check(vm), "the heap is whole");
        run(vm, "Processor terminateOthers");
        run(vm, "k := nil");
        if (getenv("SHOW")) printf("heap %u: %s %u of %u, %u processes\n", heap, run(vm, "3 + 4") ? "fine" : "FULL", vm->heap_used, vm->heap_size, vm->nprocesses);
        if (heap > (flat ? 3000 : 3430)) expect(vm, "3 + 4", "7");
        vm_delete(vm);
    }
    check(failed > 3 && fine > 3, "memory ran out in some places");

    /* However processes end, each ensure: that was entered is cleaned up once. */
    uint32_t seed2 = 5;
    vm = new_vm(100 * 1024, 4096);
    run(vm, "in := out := again := 0. m := Semaphore forMutualExclusion. s := Semaphore new. p := q := nil. n := 0");
    run(vm, "SmallInteger compile: 'esc: b b value. #(1 2) do: [:e | ^e]. ^3'");
    run(vm, "Process compile: 'stop self state == #terminating ifFalse: [self terminate]'");
    run(vm, "Object subclass: #Try");
    static const char *const steps[] = {
        "Processor yield", "Smalltalk wait: 0", "Smalltalk wait: 1", "p stop", "q stop", "p := Processor activeProcess", "q := Processor activeProcess", "nil zork", "s signal", "s wait", "n := n + 1",
        "Processor activeProcess stop", "p priority: 41", "q priority: 57", "Smalltalk garbageCollect", "Processor processes do: [:e | Processor yield]", "p suspend", "q resume",
    };
    for (int i = 0; i < (stress ? 60 : 2500); i++) {
        char line[4000];
        size_t len = 0;
#define ADD(...) (len += (size_t)snprintf(line + len, sizeof line - len, __VA_ARGS__))
#define STEPS(most) for (uint32_t k_ = next_random(&seed2) % ((most) + 1); k_ > 0; k_--) ADD("%s. ", steps[next_random(&seed2) % (sizeof steps / sizeof *steps)])
        for (int part = 0; part < 3; part++) { /* methods, for ^ */
            len = 0;
            ADD("Try compile: 'part%d | open open2 | open := open2 := false. ", part);
            STEPS(2);
            ADD("[in := in + 1. open := true. ");
            STEPS(2);
            ADD("m critical: [");
            STEPS(2);
            if (next_random(&seed2) % 3 == 0) ADD("^1. ");
            ADD("]. [in := in + 1. open2 := true. ");
            STEPS(2);
            if (next_random(&seed2) % 3 == 0) ADD("^2. ");
            ADD("] ensure: [open2 ifTrue: [out := out + 1]. open2 := false. ");
            if (next_random(&seed2) % 3 == 0) ADD("Processor yield. ");
            if (next_random(&seed2) % 6 == 0) ADD("nil zork. ");
            if (next_random(&seed2) % 6 == 0) ADD("^5. ");
            ADD("]. ");
            STEPS(2);
            ADD("] ensure: [Processor yield. open ifTrue: [out := out + 1]. open := false]. ^3'");
            check(run(vm, line), line);
        }
        run(vm, "0 to: 2 do: [:k | [Try new part0. Try new part1] forkAt: 39 + k. [Try new part2] forkAt: 41]. Smalltalk wait: 1. s signal. Processor yield");
        run(vm, "Processor processes do: [:e | e == Processor activeProcess ifFalse: [e stop]]. Smalltalk wait: 1");
        for (int k = 0; k < 20; k++) {
            run(vm, "Processor processes do: [:e | e == Processor activeProcess ifFalse: [e resume]]"); /* fails for those with errors */
            if (run(vm, "(Processor processes inject: 0 into: [:a :e | a + (e state == #failed ifTrue: [0] ifFalse: [1])]) = 1") && strncmp(out, "true", 4) == 0) break;
            run(vm, "Processor processes do: [:e | e state == #suspended ifTrue: [e resume]]. s signal. Smalltalk wait: 1");
        }
        expect(vm, "in = out", "true");
        expect(vm, "Processor terminateOthers. s := Semaphore new. p := [m critical: [x := 1]] fork. x := 0. 100 timesRepeat: [p state == #terminated ifFalse: [Smalltalk wait: 1]]. {x. p state}", "(1 #terminated)");
        if (failures > 5) { printf("%s\n", line); break; }
    }
    expect(vm, "in > 100", "true");
    vm_delete(vm);

    /* Random programs in several processes at once, with random timing */
    uint32_t seed = 77;
    vm = new_vm(100 * 1024, 4096);
    static const char *const acts[] = {
        "Processor yield", "Smalltalk wait: 0", "s wait", "s signal", "s signal", "n := n + 1", "p suspend", "p resume", "q terminate", "p := Processor activeProcess",
        "p priority: 41", "q priority: 39", "p priority: 55", "q := [s wait. n := n + 1] fork", "n printString", "m critical: [Processor yield]", "nil zork", "[Processor yield. nil zork] ensure: [n := n + 1. Processor yield]", "[s wait] ifCurtailed: [Smalltalk wait: 0]", "#(1 2 3) collect: [:e | Processor yield. e]",
        "q := [[Smalltalk wait: 1] repeat] fork", "Smalltalk garbageCollect", "q := Processor processes last", "SmallInteger compile: 'tmp ^3'", "(Array new: 300) size", "s := Semaphore new",
    };
    run(vm, "n := 0. s := Semaphore new. m := Semaphore forMutualExclusion. p := q := nil");
    for (int i = 0; i < (stress ? 200 : 6000); i++) {
        char line[1000] = "";
        size_t n = 0;
        for (uint32_t k = 1 + next_random(&seed) % 4; k > 0; k--) {
            n += (size_t)snprintf(line + n, sizeof line - n, "[");
            for (uint32_t a = next_random(&seed) % 6; a > 0; a--) n += (size_t)snprintf(line + n, sizeof line - n, "%s. ", acts[next_random(&seed) % (sizeof acts / sizeof *acts)]);
            n += (size_t)snprintf(line + n, sizeof line - n, "] forkAt: %u. ", 38 + (unsigned)(next_random(&seed) % 16));
        }
        snprintf(line + n, sizeof line - n, "Smalltalk wait: 0. Processor yield. 1");
        check(run(vm, line), line);
        vm_input(vm);
        vm_idle(vm, false);
        check(gc_check(vm), "the heap is whole");
        if (i % 10 == 9) run(vm, "Processor terminateOthers");
    }
    expect(vm, "n > 1000 or: [n > 10]", "true");
    vm_delete(vm);
}

static void test_prompt(void)
{
    VM *vm = new_vm(64 * 1024, 4096);
    Prompt p = {0};
    static const struct { const char *line, *prompt, *out; } steps[] = {
        {"3 +\n", "... ", ""}, {"4\n", "st> ", "7\n"}, {"\n", "st> ", ""}, {"x := 'a\n", "... ", ""}, {"\n", "... ", ""}, {"b' size\n", "st> ", "4\n"},
        {"(3\n", "... ", ""}, {" \r\n", "st> ", "Error: line 3, column 1: ) expected\n"}, {"zork\n", "st> ", "Error: column 1: undeclared variable zork\n"},
    };
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        nout = 0;
        out[0] = 0;
        prompt_line(vm, &p, steps[i].line, strlen(steps[i].line));
        check(strcmp(out, steps[i].out) == 0 && strcmp(prompt_string(&p), steps[i].prompt) == 0, steps[i].line);
    }
    prompt_line(vm, &p, "(3\n", 3);
    prompt_cancel(&p);
    check(strcmp(prompt_string(&p), "st> ") == 0, "cancel");
    prompt_line(vm, &p, "(3\n", 3);
    check(prompt_end(vm, &p) == REPL_ERROR, "the end of input reports unfinished code");
    vm_delete(vm);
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
    for (size_t i = 0; i < sizeof dictionary_snippets / sizeof dictionary_snippets[0]; i++)
        expect(vm, dictionary_snippets[i][0], dictionary_snippets[i][1]);
    for (size_t i = 0; i < sizeof json_snippets / sizeof json_snippets[0]; i++)
        expect(vm, json_snippets[i][0], json_snippets[i][1]);
    test_hierarchy(vm);
    vm_delete(vm);
    vm = new_vm(256 * 1024, 8192);
    if (!stress) test_cache(vm); /* every collection empties the cache */
    test_interrupt(vm);
    test_methods(vm);
    test_limits(vm);
    vm_delete(vm);
}

/* test_vm section [normal|stress|copied] [fuzz rounds] [fuzz seed]
 * test_vm image [normal|stress] lib/...st Sections are
 * independent, so the Makefile runs them side by side. */
/* ---- The live link ------------------------------------------------------- */

static uint8_t link_buf[4000];
static Link test_link;
static char reply[20000];
static size_t nreply;
static void catch_reply(void *ctx, const char *s, size_t n)
{
    (void)ctx;
    if (nreply + n < sizeof reply) memcpy(reply + nreply, s, n);
    nreply += n;
}

static void feed_request(uint8_t op, const char *data, size_t n)
{
    uint8_t text[4];
    uint32_t passed = 0;
    nreply = 0;
    link_send(catch_reply, NULL, 7, op, data, (uint32_t)n);
    for (size_t i = 0; i < nreply; i++) passed += link_feed(&test_link, (uint8_t)reply[i], 0, text);
    check(passed == 0 && link_ready(&test_link), "a packet arrives");
    nreply = 0;
}

/* The answer's data with | for the zeros; "!" in front of an error. */
static const char *answer_text(void)
{
    static uint8_t buf[sizeof reply];
    static char text[sizeof reply + 2];
    Link l = {.buf = buf, .cap = sizeof buf};
    uint8_t passed[4];
    for (size_t i = 0; i < nreply; i++) link_feed(&l, (uint8_t)reply[i], 0, passed);
    check(link_ready(&l) && l.seq == 7, "an answer arrives");
    char *p = text;
    if (l.op == LINK_ERROR) *p++ = '!';
    for (uint32_t i = 0; i < l.size; i++) *p++ = buf[i] ? (char)buf[i] : '|';
    *p = 0;
    return text;
}

static const char *ask(VM *vm, uint8_t op, const char *data, size_t n)
{
    feed_request(op, data, n);
    link_serve(vm, &test_link, false, catch_reply, NULL);
    return answer_text();
}
static void expect_answer(VM *vm, uint8_t op, const char *data, size_t n, const char *want)
{
    const char *got = ask(vm, op, data, n);
    bool ok = want[0] == '!' ? got[0] == '!' && strstr(got, want + 1) : strcmp(got, want) == 0;
    check(ok, data);
    if (!ok) printf("     request %c, answer: %s\n", op, got);
}
#define ASK(op, data, want) expect_answer(vm, op, data, sizeof(data) - 1, want)

static const char *serve_data;
static size_t serve_size;
static uint8_t serve_op;
static int served;
static void serve_test(void *ctx, VM *vm)
{
    (void)ctx;
    served++;
    feed_request(serve_op, serve_data, serve_size);
    link_serve(vm, &test_link, true, catch_reply, NULL);
}
/* Run src with a request arriving in the middle of it. */
static void expect_served(VM *vm, uint8_t op, const char *data, size_t n, const char *src, const char *want)
{
    serve_op = op;
    serve_data = data;
    serve_size = n;
    served = 0;
    oop result;
    vm_request(vm); /* vm_eval leaves it alone, so it is served at the first chance */
    if (vm_eval(vm, src, strlen(src), &result)) {
        nout = 0;
        out[0] = 0;
        print_oop(vm, result, capture, NULL);
        check(strcmp(out, want) == 0, src);
        if (strcmp(out, want) != 0) printf("     expected: %s\n", want);
    } else {
        check(want[0] == '!' && strstr(vm->error, want + 1), src);
        if (want[0] != '!') printf("     error: %s\n", vm->error);
    }
    check(served == 1, "the request was served once");
}
#define SERVED(op, data, src, want) expect_served(vm, op, data, sizeof(data) - 1, src, want)

/* Files: every request can come twice, or not at all. */
static const char *file_request(VM *vm, const char *what, const char *handle, int at, const char *bytes)
{
    char data[80], hash[16];
    snprintf(hash, sizeof hash, "%08x", (unsigned)hash_bytes((const uint8_t *)"new on", 6)); /* 6 bytes */
    int n = snprintf(data, sizeof data, "%s%ca%c6%c%s%c%s%c%d%c%s", what, 0, 0, 0, hash, 0, handle, 0, at, 0, bytes);
    return ask(vm, LINK_FILE_WRITE, data, (size_t)n);
}
static void test_link_files(void)
{
    VM *vm = new_vm(64 * 1024, 8192);
    char handle[16];
    run(vm, "f := File named: 'a'. f contents: 'old'");
    file_request(vm, "b", "", 0, ""); /* say that this answer got lost */
    snprintf(handle, sizeof handle, "%d", atoi(file_request(vm, "b", "", 0, "")));
    check(atoi(handle) > 0, "begun");
    for (int i = 0; i < 2; i++) check(!*file_request(vm, "w", handle, 3, " on"), "the second part, twice");
    check(strstr(file_request(vm, "f", handle, 0, ""), "!the file did not arrive") != NULL, "a part is missing");
    expect(vm, "f contents", "'old'");
    expect(vm, "(File named: 'b') contents: 'other'. Settings at: #z put: 1", "1");
    check(!*file_request(vm, "w", handle, 0, "new"), "the first part");
    check(strstr(file_request(vm, "w", handle, 4, "new"), "!there is no such file") != NULL, "beyond the end");
    for (int i = 0; i < 2; i++) check(!*file_request(vm, "f", handle, 0, ""), "finished, twice");
    expect(vm, "{f contents. File names}", "('new on' ('a' 'b'))");
    check(!strcmp(file_request(vm, "b", "", 0, ""), "|"), "it is like that already");
    check(strstr(file_request(vm, "w", handle, 0, "new"), "!there is no such file") != NULL, "too late");
    ASK(LINK_FILES, "", "a|6|b|5|");
    ASK(LINK_FILE_READ, "a\0" "4\0" "9\0", "6||on");
    ASK(LINK_FILE_READ, "a\0" "9\0" "9\0", "6||");
    ASK(LINK_FILE_READ, "zork\0" "0\0" "9\0", "!there is no file zork");
    ASK(LINK_FILE_WRITE, "w\0", "!bad request");
    ASK(LINK_FILE_REMOVE, "a\0", "");
    ASK(LINK_FILE_REMOVE, "a\0", "");
    expect(vm, "(File named: 'b') remove. Settings remove: #z. File names", "()");
    vm_delete(vm);
}

static void test_link_requests(void)
{
    test_link = (Link){.buf = link_buf, .cap = sizeof link_buf};
    VM *vm = new_vm(64 * 1024, 4096);
    vm->serve = serve_test;

    /* Text and packets on one line */
    uint8_t text[4];
    const char *mixed = "a\x01" "b\x01ms\x01msx";
    char got[40];
    size_t n = 0;
    for (const char *p = mixed; *p; p++) {
        uint32_t k = link_feed(&test_link, (uint8_t)*p, 0, text);
        memcpy(got + n, text, k);
        n += k;
    }
    check(n == strlen(mixed) && memcmp(got, mixed, n) == 0, "what only looks like a packet is passed on");
    feed_request(LINK_INFO, "", 0);
    link_send(catch_reply, NULL, 8, LINK_LIST, "x", 2);
    for (size_t i = 0; i < nreply; i++) link_feed(&test_link, (uint8_t)reply[i], 0, text);
    check(test_link.seq == 7 && test_link.op == LINK_INFO, "a second packet does not disturb a waiting one");
    link_done(&test_link);
    nreply = 0;
    link_send(catch_reply, NULL, 9, LINK_LIST, "xyz", 4);
    reply[11] ^= 4;
    for (size_t i = 0; i < nreply; i++) link_feed(&test_link, (uint8_t)reply[i], 0, text);
    check(!link_ready(&test_link), "a damaged packet is ignored");
    static char large[sizeof link_buf + 1];
    feed_request(LINK_METHOD, large, sizeof large);
    link_serve(vm, &test_link, false, catch_reply, NULL);
    check(nreply > 14 && reply[5] == LINK_ERROR && memmem(reply, nreply, "too long", 8), "a packet that does not fit gets an error");
    nreply = 0;
    link_send(catch_reply, NULL, 9, LINK_LIST, "xyz", 4);
    for (size_t i = 0; i < 12; i++) link_feed(&test_link, (uint8_t)reply[i], 0, text);
    check(link_feed(&test_link, 'q', 5000, text) == 1 && text[0] == 'q', "half a packet is given up after a while");

    ASK(LINK_GLOBAL, "Total\0", "");
    expect(vm, "Total", "nil");
    ASK(LINK_CLASS, "Pump\0Object\0rate n\0", "");
    ASK(LINK_LIST, "Pump\0", "Object|rate n|");
    ASK(LINK_METHOD, "Pump\0i\0" "1\0rate ^rate\0", "");
    ASK(LINK_METHOD, "Pump\0c\0" "1\0fast ^self new\0", "");
    expect(vm, "Pump fast rate", "nil");
    expect(vm, "(Pump >> #rate) source", "'rate ^rate'");
    ASK(LINK_TYPED, "", "");
    ASK(LINK_METHOD, "Pump\0i\0" "12\0oops\n    ^zork\0", "!line 13, column 6: undeclared variable zork");
    ASK(LINK_METHOD, "Pomp\0i\0" "1\0a ^1\0", "!Pomp is not a class");
    ASK(LINK_METHOD, "Pump\0i", "!bad request");
    ASK('?', "", "!unknown request");
    ASK(LINK_CLASS, "Pump\0Pump\0\0", "!cannot inherit from itself");
    expect(vm, "Pump compile: 'rate ^7'", "#rate");
    ASK(LINK_TYPED, "", "Pump|i|rate|rate ^7|");
    ASK(LINK_METHOD, "Pump\0i\0" "1\0rate ^7\0", "");
    ASK(LINK_TYPED, "", "");
    ASK(LINK_REMOVE, "Pump\0i\0rate\0", "");
    ASK(LINK_REMOVE, "Pump\0i\0rate\0", "");
    expect(vm, "Pump new rate", "!doesNotUnderstand");
    ASK(LINK_METHOD, "Object\0i\0" "1\0isNil ^3\0", "");
    expect(vm, "4 isNil", "3");
    ASK(LINK_REMOVE, "Object\0i\0isNil\0", "");
    expect(vm, "4 isNil", "false");
    check(strstr(ask(vm, LINK_LIST, "Object", 7), "|i|f|") != NULL, "methods of the firmware are marked");
    check(strncmp(ask(vm, LINK_INFO, "", 0), "1|" MST_VERSION "|", 6) == 0, "info");
    check(strstr(ask(vm, LINK_INFO, "", 0), "|Linux|") != NULL, "what it runs on");
    expect(vm, "Pump removeSelector: #nope", "!does not define");
    expect(vm, "Pump compile: 'a ^1'. Pump compile: 'b ^2'. Pump removeSelector: #a. {Pump selectors. Pump new b}", "((#b) 2)");

    /* While code runs */
    expect(vm, "Object subclass: #Job instanceVariableNames: 'n'", "Job");
    expect(vm, "Job compile: 'done ^false'. Job compile: 'run n := 0. [self done] whileFalse: [n := n + 1. (Array new: 3) at: 1 put: n]. ^n > 0'", "#run");
    SERVED(LINK_METHOD, "Job\0i\0" "1\0done ^n > 50\0", "Job new run", "true");
    expect(vm, "Job compile: 'done ^true'", "#done");
    SERVED(LINK_METHOD, "Job\0i\0" "1\0run ^#new\0", "| j r | j := Job new. 1 to: 3 do: [:i | r := j run]. r", "#new");
    expect(vm, "Job compile: 'done ^true'. Job compile: 'nap Smalltalk wait: 1. ^self done'", "#nap");
    SERVED(LINK_METHOD, "Job\0i\0" "1\0done ^#woken\0", "Job new nap", "#woken");
    /* A class changes shape under a running method. */
    expect(vm, "Job compile: 'sum n := 0. 1 to: 30 do: [:i | n := n + i]. ^n'", "#sum");
    SERVED(LINK_CLASS, "Job\0Object\0extra n\0", "Job new sum", "465");
    SERVED(LINK_CLASS, "Job\0Object\0extra\0", "Job new sum", "!instance variable that was removed");
    /* Errors in the request leave the program alone. */
    SERVED(LINK_METHOD, "Job\0i\0" "1\0a ^((\0", "| x | x := 0. 1 to: 20 do: [:i | x := x + i]. x", "210");
    check(answer_text()[0] == '!', "the error went to the link");
    SERVED(LINK_REMOVE, "Job\0i\0sum\0", "| x | x := 0. #(1 2 3) do: [:i | 1 to: 2 do: [:k | x := x + i]]. x", "12");
    vm_delete(vm);

    /* Not much memory: requests may fail, but nothing breaks. */
    vm = new_vm(11000, BASE_OBJECTS + 85);
    vm->serve = serve_test;
    int refused = 0;
    ask(vm, LINK_CLASS, "Big\0Object\0\0", 13);
    for (int i = 0; i < 60; i++) {
        char data[600];
        int size = snprintf(data, sizeof data, "Big%ci%c1%cm%d ^'%0*d'", 0, 0, 0, i, 200, i) + 1;
        refused += ask(vm, LINK_METHOD, data, (size_t)size)[0] == '!';
    }
    check(refused > 5 && refused < 55 && strstr(vm->error, "out of memory"), "the heap filled up");
    vm->nsymbols += om_size(vm, vm->symbols); /* what is known needs no larger table */
    expect(vm, "3 + 4", "7");
    vm->nsymbols -= om_size(vm, vm->symbols);
    vm_delete(vm);

    /* Nonsense */
    vm = new_vm(64 * 1024, 4096);
    static const char ops[] = "ILCGMRTPSFOAEVHx", *const words[] = {"Object", "Leg", "i", "c", "1", "x ^1", "x", "", "nil", "a b", "Object class", "y: z ^z x", "-1", "isNil", "Smalltalk"};
    srand(5);
    for (int i = 0; i < (stress ? 300 : 20000); i++) {
        char data[200];
        size_t size = 0;
        for (int k = rand() % 6; k > 0; k--) {
            const char *w = words[(size_t)rand() % (sizeof words / sizeof *words)];
            memcpy(data + size, w, strlen(w) + 1);
            size += strlen(w) + 1;
        }
        if (size && rand() % 8 == 0) size--;
        ask(vm, (uint8_t)ops[(size_t)rand() % (sizeof ops - 1)], data, size);
    }
    expect(vm, "3 + 4", "7");
    vm_delete(vm);
}

/* ---- The debugger ---------------------------------------------------------- */

static const char *dbg(VM *vm, uint8_t op, const char *fmt, ...)
{
    char data[1000];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(data, sizeof data, fmt, ap);
    va_end(ap);
    for (int i = 0; i < n; i++) if (data[i] == '|') data[i] = 0; /* so code cannot use | here, but see ~ */
    for (int i = 0; i < n; i++) if (data[i] == '~') data[i] = '|';
    const char *got = ask(vm, op, data, (size_t)n);
    if (!gc_check(vm)) { printf("heap is damaged after request %c\n", op); exit(1); }
    return got;
}
/* Let the processes run until they have nothing more to do. */
static void settle(VM *vm) { vm_idle(vm, true); }

typedef struct { long handle, stops; char state[20], error[200]; } Seen;
static Seen see(VM *vm, const char *name)
{
    char text[20000], *p = text;
    Seen s = {.state = "none"};
    snprintf(text, sizeof text, "%s", dbg(vm, LINK_PROCESSES, "60|"));
    while (*p) {
        char *f[6];
        for (int i = 0; i < 6; i++) { f[i] = p; p = strchr(p, '|'); if (!p) { check(false, "process list"); return s; } *p++ = 0; }
        if (strcmp(f[1], name) != 0) continue;
        s.handle = atol(f[0]);
        s.stops = atol(f[4]);
        snprintf(s.state, sizeof s.state, "%s", f[3]);
        snprintf(s.error, sizeof s.error, "%s", f[5]);
    }
    return s;
}
static Seen act(VM *vm, const char *name, char action, int frame)
{
    Seen s = see(vm, name);
    const char *got = dbg(vm, LINK_ACTION, "%ld|%ld|%c|%d|", s.handle, s.stops, action, frame);
    if (*got) printf("     action %c: %s\n", action, got);
    check(!*got, "the action is accepted");
    settle(vm);
    return see(vm, name);
}
/* The stack as "2 Foo>>bar 1 [Foo>>baz] ..." */
static const char *stack_of(VM *vm, const char *name)
{
    static char text[4000];
    char got[20000], *p = got;
    size_t n = 0;
    snprintf(got, sizeof got, "%s", dbg(vm, LINK_STACK, "%ld|", see(vm, name).handle));
    p = strchr(p, '|');
    text[0] = 0;
    if (!p) return got[0] ? "error" : "";
    for (p++; *p;) {
        char *f[4];
        for (int i = 0; i < 4; i++) { f[i] = p; p = strchr(p, '|'); *p++ = 0; }
        n += (size_t)snprintf(text + n, sizeof text - n, *f[1] == 'b' ? "%s%s [%s>>%s]" : "%s%s %s>>%s", n ? " " : "", f[0], f[2], f[3]);
    }
    return text;
}
/* "current statement; self=text a=text", without handles */
static const char *frame_of(VM *vm, const char *name, int frame)
{
    static char text[4000];
    char got[20000], *f[200], *p = got;
    int n = 0;
    snprintf(got, sizeof got, "%s", dbg(vm, LINK_FRAME, "%ld|%d|", see(vm, name).handle, frame));
    if (got[0] == '!') { snprintf(text, sizeof text, "%.300s", got); return text; }
    /* The source can contain the separator that answer_text() makes, so read the packet itself. */
    static char raw[20000];
    static uint8_t buf[sizeof reply];
    Link l = {.buf = buf, .cap = sizeof buf};
    uint8_t passed[4];
    for (size_t i = 0; i < nreply; i++) link_feed(&l, (uint8_t)reply[i], 0, passed);
    memcpy(raw, buf, l.size);
    for (p = raw; p < raw + l.size && n < 200; p += strlen(p) + 1) f[n++] = p;
    size_t k = 0;
    if (*f[1]) k = (size_t)snprintf(text, sizeof text, "%.*s;", atoi(f[2]) - atoi(f[1]), f[0] + atoi(f[1]));
    else k = (size_t)snprintf(text, sizeof text, "?;");
    for (int i = 3; i + 2 < n; i += 3) k += (size_t)snprintf(text + k, sizeof text - k, " %s=%s", f[i], f[i + 2]);
    return text;
}
static void same(const char *got, const char *want, const char *what)
{
    check(strcmp(got, want) == 0, what);
    if (strcmp(got, want) != 0) printf("     answer: %s\n     expected: %s\n", got, want);
}
#define AT(name, frame, want) do { char what_[60]; snprintf(what_, sizeof what_, "line %d", __LINE__); same(frame_of(vm, name, frame), want, what_); } while (0)
#define STATE(seen, want) same((seen).state, want, "state")

static int eval_number;
static const char *evaluate_in(VM *vm, const char *name, int frame, const char *code)
{
    static char text[2000];
    const char *got;
    eval_number++;
    if (name) got = dbg(vm, LINK_EVALUATE, "%d|%ld|%d|%s|", eval_number, see(vm, name).handle, frame, code);
    else got = dbg(vm, LINK_EVALUATE, "%d||0|%s|", eval_number, code);
    if (got[0] == '!') return got;
    settle(vm);
    snprintf(text, sizeof text, "%s", dbg(vm, LINK_RESULT, "%d|", eval_number));
    if (strncmp(text, "done|", 5) == 0) { /* without the handle */
        char *p = strchr(text + 5, '|');
        memmove(text, p + 1, strlen(p + 1) + 1);
        text[strlen(text) - 1] = 0;
    }
    return text;
}

static void start(VM *vm, const char *name, const char *code)
{
    char src[500];
    snprintf(src, sizeof src, "p := [%s] newProcess. p name: '%s'; resume. 0", code, name);
    expect(vm, src, "0");
    settle(vm);
}

static void test_debugger(void)
{
    test_link = (Link){.buf = link_buf, .cap = sizeof link_buf};
    VM *vm = new_vm(128 * 1024, 8192);
    expect(vm, "log := ''. t := Object. Object subclass: #Calc instanceVariableNames: 'total'. 0", "0");
    static const char *const methods[] = {
        "add: n ~ twice ~ twice := n * 2. total := (total isNil ifTrue: [0] ifFalse: [total]) + twice. ^twice",
        "sum: list ~ all ~ all := 0. list do: [:each ~ ~ d ~ d := self add: each. all := all + d]. ^all",
        "bad: n ~ x ~ x := n + 1. x zork. ^x",
        "safe: n [self bad: n] ensure: [log := log , 'c']. ^n",
        "stop self halt. ^5",
        "loop: n 1 to: n do: [:i ~ ~ q ~ q := i * i. total := q]. ^total",
        "casc total := Array new: 2. total at: 1 put: 3; at: 2 put: 4; yourself. ^total",
    };
    for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
        char src[400];
        size_t n = (size_t)snprintf(src, sizeof src, "Calc compile: '%s'. 0", methods[i]);
        for (size_t k = 0; k < n; k++) if (src[k] == '~') src[k] = '|';
        /* quotes in the source are doubled */
        char quoted[500], *q = quoted;
        const char *body = strchr(src, '\'') + 1, *end = strrchr(src, '\'');
        for (const char *p = src; *p; p++) { *q++ = *p; if (*p == '\'' && p >= body && p < end) *q++ = '\''; }
        *q = 0;
        expect(vm, quoted, "0");
    }

    /* Without a debugger an error ends the process; with one it waits. */
    start(vm, "a", "Calc new safe: 3");
    expect(vm, "log", "'c'");
    see(vm, "a"); /* the debugger is there from now on */
    start(vm, "b", "Calc new safe: 3");
    Seen s = see(vm, "b");
    STATE(s, "halted");
    check(strstr(s.error, "doesNotUnderstand") != NULL, s.error);
    expect(vm, "log", "'c'"); /* not cleaned up yet */
    same(stack_of(vm, "b"), "4 Calc>>bad: 3 [Calc>>safe:] 2 BlockClosure>>ensure: 1 Calc>>safe: 0 [>>]", "stack");
    AT("b", 4, "x zork; self=a Calc n=3 x=4");
    AT("b", 3, "self bad: n; self=a Calc n=3");
    AT("b", 1, "[self bad: n] ensure: [log := log , 'c']; self=a Calc n=3");
    AT("b", 9, "!there is no such frame any more");
    s = see(vm, "b");
    same(dbg(vm, LINK_ACTION, "%ld|%ld|r|0|", s.handle, s.stops), "!it stopped because of an error; restart one of its methods in the debugger, or terminate it", "resume after an error");
    same(dbg(vm, LINK_ACTION, "%ld|%ld|v|0|", s.handle, s.stops), "!it cannot go on after an error; restart one of its methods, or terminate it", "step after an error");

    /* An error that is handled does not stop, and retry is not a step. */
    start(vm, "h", "n := 0. n := [n := n + 1. n < 3 ifTrue: [1 / 0]. n * 10] on: ZeroDivide do: [:e | e retry]");
    expect(vm, "n", "30");
    start(vm, "u", "[[Calc zork] on: ZeroDivide do: [:e | 3]] ensure: [n := 31]");
    s = see(vm, "u");
    STATE(s, "halted");
    expect(vm, "n", "30");
    act(vm, "u", 't', 0);
    expect(vm, "n", "31");

    /* Evaluate there, and change variables. */
    same(evaluate_in(vm, "b", 4, "x + n"), "7", "evaluate");
    same(evaluate_in(vm, "b", 4, "x := 40. x + 1"), "41", "assign");
    AT("b", 4, "x zork; self=a Calc n=3 x=40");
    same(evaluate_in(vm, "b", 4, "total := 9. self"), "a Calc", "instance variable");
    same(evaluate_in(vm, "b", 4, "n := 9"), "!column 1: cannot assign to argument n", "argument");
    same(evaluate_in(vm, "b", 4, "x + ("), "!column 6: expression expected, but the code ends here", "syntax");
    same(evaluate_in(vm, NULL, 0, "3 + 4"), "7", "evaluate outside");
    same(evaluate_in(vm, NULL, 0, "nil foo"), "error|UndefinedObject doesNotUnderstand: #foo|", "error in evaluation");
    same(evaluate_in(vm, NULL, 0, "3 + 5"), "8", "evaluate after an error");
    act(vm, "evaluation", 't', 0);

    /* Fix the method and go on. */
    expect(vm, "Calc compile: 'bad: n | x | x := n + 1. ^x'. 0", "0");
    s = act(vm, "b", 'b', 4);
    STATE(s, "halted");
    same(s.error, "", "the error is forgotten");
    AT("b", 4, "x := n + 1; self=a Calc n=3 x=nil");
    s = act(vm, "b", 'v', 4);
    AT("b", 4, "^x; self=a Calc n=3 x=4");
    s = act(vm, "b", 'r', 0);
    STATE(s, "none");
    expect(vm, "log", "'cc'");

    /* Restarting a method further down runs what there is to clean up. */
    expect(vm, "log := ''. Calc compile: 'bad: n ^n zork'. 0", "0");
    start(vm, "c", "log := log , (Calc new safe: 3) printString");
    expect(vm, "Calc compile: 'bad: n ^n'. 0", "0");
    s = act(vm, "c", 'b', 1);
    STATE(s, "halted");
    expect(vm, "log", "'c'");
    same(stack_of(vm, "c"), "1 Calc>>safe: 0 [>>]", "restarted below");
    s = act(vm, "c", 'r', 0);
    expect(vm, "log", "'3'"); /* log was read before the call */

    /* Terminate one that stands at an error. */
    expect(vm, "log := ''. Calc compile: 'bad: n ^n zork'. 0", "0");
    start(vm, "d", "Calc new safe: 3");
    s = act(vm, "d", 't', 0);
    STATE(s, "none");
    expect(vm, "log", "'c'");

    /* halt, and stepping */
    start(vm, "e", "t := Calc new. t stop. t sum: #(1 2). t casc");
    s = see(vm, "e");
    STATE(s, "halted");
    AT("e", 1, "self halt; self=a Calc");
    check(hal_linux_watchdog_paused, "the watchdog is paused at a halt");
    s = act(vm, "e", 'o', 1);
    AT("e", 0, "t stop; self=nil");
    s = act(vm, "e", 'v', 0);
    AT("e", 0, "t sum: #(1 2); self=nil");
    s = act(vm, "e", 'i', 0);
    AT("e", 1, "all := 0; self=a Calc list=(1 2) all=nil");
    s = act(vm, "e", 'v', 1);
    check(strncmp(frame_of(vm, "e", 1), "list do: [", 10) == 0, "at do:");
    s = act(vm, "e", 'i', 1); /* into do: */
    same(stack_of(vm, "e"), "2 ArrayedCollection>>do: 1 Calc>>sum: 0 [>>]", "in do:");
    for (int i = 0; i < 10 && !strstr(stack_of(vm, "e"), "[Calc>>sum:]"); i++) s = act(vm, "e", 'i', 2);
    AT("e", 3, "d := self add: each; self=a Calc all=0 each=1 d=nil");
    s = act(vm, "e", 'i', 3);
    AT("e", 4, "twice := n * 2; self=a Calc n=1 twice=nil");
    s = act(vm, "e", 'v', 4);
    AT("e", 4, "total := (total isNil ifTrue: [0] ifFalse: [total]) + twice; self=a Calc n=1 twice=2");
    s = act(vm, "e", 'o', 4);
    AT("e", 3, "d := self add: each; self=a Calc all=0 each=1 d=nil");
    s = act(vm, "e", 'v', 3);
    AT("e", 3, "all := all + d; self=a Calc all=0 each=1 d=2");
    /* A variable that is shared by a block and its method */
    same(evaluate_in(vm, "e", 3, "all := 100"), "100", "assign to a shared variable");
    AT("e", 1, "list do: [:each | | d | d := self add: each. all := all + d]; self=a Calc list=(1 2) all=100");
    s = act(vm, "e", 'o', 2);
    AT("e", 1, "list do: [:each | | d | d := self add: each. all := all + d]; self=a Calc list=(1 2) all=106");
    s = act(vm, "e", 'v', 1);
    AT("e", 1, "^all; self=a Calc list=(1 2) all=106");
    s = act(vm, "e", 'v', 1);
    s = act(vm, "e", 'v', 0);
    AT("e", 0, "t casc; self=nil");
    s = act(vm, "e", 'i', 0);
    s = act(vm, "e", 'v', 1);
    AT("e", 1, "total at: 1 put: 3; at: 2 put: 4; yourself; self=a Calc");
    s = act(vm, "e", 'v', 1);
    AT("e", 1, "^total; self=a Calc");
    s = act(vm, "e", 'r', 0);
    STATE(s, "none");
    expect(vm, "t casc", "(3 4)");
    same(hal_linux_watchdog_paused ? "paused" : "watching", "watching", "the watchdog, when nothing is held");

    /* An inlined loop with its own variables */
    start(vm, "f", "Object new halt. t loop: 3");
    s = act(vm, "f", 'i', 0);
    if (strcmp(stack_of(vm, "f"), "0 [>>]") == 0) s = act(vm, "f", 'i', 0);
    s = act(vm, "f", 'v', 1);
    AT("f", 1, "q := i * i; self=a Calc n=3 i=1 q=nil");
    s = act(vm, "f", 'v', 1);
    s = act(vm, "f", 'v', 1);
    AT("f", 1, "q := i * i; self=a Calc n=3 i=2 q=nil");
    long before = s.stops;
    dbg(vm, LINK_ACTION, "%ld|%ld|v|1|", s.handle, s.stops - 1);
    settle(vm);
    check(see(vm, "f").stops == before, "an old request is ignored");
    s = act(vm, "f", 'r', 0);

    /* Objects */
    expect(vm, "t loop: 3. t casc. 0", "0");
    evaluate_in(vm, NULL, 0, "t");
    {
        char got[2000];
        snprintf(got, sizeof got, "%s", dbg(vm, LINK_RESULT, "%d|", eval_number));
        long h = atol(got + 5);
        snprintf(got, sizeof got, "%s", dbg(vm, LINK_OBJECT, "%ld|0|50|", h));
        check(strncmp(got, "Calc|a Calc|1|total|", 20) == 0 && strstr(got, "|(3 4)|"), got);
        h = atol(got + 20);
        same(dbg(vm, LINK_OBJECT, "%ld|0|50|", h), "Array|(3 4)|2|1||3|2||4|", "an Array");
        same(dbg(vm, LINK_OBJECT, "%ld|1|50|", h), "Array|(3 4)|2|2||4|", "part of it");
        same(dbg(vm, LINK_OBJECT, "%ld|9|50|", h), "Array|(3 4)|2|", "beyond it");
        dbg(vm, LINK_FORGET, "");
        same(dbg(vm, LINK_OBJECT, "%ld|0|50|", h), "!this object is not known any more", "forgotten");
        same(dbg(vm, LINK_STACK, "0|"), "!this object is not known any more", "no handle");
    }

    /* Suspend and go on, while waiting and while running */
    expect(vm, "n := 0. s := Semaphore new. 0", "0");
    start(vm, "g", "s wait. n := n + 1");
    s = act(vm, "g", 's', 0);
    STATE(s, "suspended");
    AT("g", 0, "s wait; self=nil");
    expect(vm, "s signal. n", "0");
    s = act(vm, "g", 'r', 0);
    expect(vm, "n", "1");
    start(vm, "h", "s wait. n := 50. n := 51");
    act(vm, "h", 's', 0);
    s = see(vm, "h");
    same(dbg(vm, LINK_ACTION, "%ld|%ld|v|0|", s.handle, s.stops), "", "step while waiting");
    expect(vm, "s signal. Smalltalk wait: 1. n", "1");
    settle(vm);
    AT("h", 0, "n := 50; self=nil");
    act(vm, "h", 'r', 0);
    expect(vm, "n", "51");

    /* The debugger says goodbye, or is just gone. */
    expect(vm, "log := ''. 0", "0");
    start(vm, "i", "Calc new safe: 3");
    start(vm, "j", "self halt. log := log , 'j'");
    expect(vm, "log", "''");
    dbg(vm, LINK_PROCESSES, "0|");
    settle(vm);
    expect(vm, "log size", "2");
    see(vm, "");
    start(vm, "k", "[self halt. log := ''] ensure: [log := log , 'k']");
    expect(vm, "log size", "2");
    dbg(vm, LINK_PROCESSES, "1|");
    settle(vm);
    expect(vm, "Smalltalk wait: 1200. log", "'k'");
    expect(vm, "3 halt", "!no debugger");
    start(vm, "l", "3 halt. log := 0");
    expect(vm, "log", "'k'");
    vm_delete(vm);

    /* Random actions: whatever happens, the VM stays whole. */
    vm = new_vm(64 * 1024, 4096);
    see(vm, "");
    static const char *const jobs[] = {
        "| x | x := 0. [x < 30] whileTrue: [x := x + 1. Processor yield]", "[self halt. nil zork] ensure: [n := 3]", "#(3 4) do: [:e | [e zork] ensure: [e halt]]",
        "(1 to: 3) zork: [:z | z]", "Smalltalk wait: 1. [:a | a halt] value: 4", "[[nil halt] ensure: [nil zork]] ensure: [nil halt]",
    };
    expect(vm, "n := 0. 0", "0");
    srand(11);
    for (int i = 0; i < (stress ? 150 : 6000); i++) {
        char src[300];
        nout = 0;
        if (rand() % 6 == 0) {
            snprintf(src, sizeof src, "[%s] fork. 0", jobs[(size_t)rand() % (sizeof jobs / sizeof *jobs)]);
            run(vm, src);
        }
        long handles[60];
        int n = 0;
        char *list = strdup(dbg(vm, LINK_PROCESSES, "60|")), *p = list;
        long stops[60];
        while (*p && n < 60) {
            char *f[6];
            for (int k = 0; k < 6; k++) { f[k] = p; p = strchr(p, '|'); *p++ = 0; }
            handles[n] = atol(f[0]);
            stops[n++] = atol(f[4]);
        }
        free(list);
        if (!n) continue;
        int k = rand() % n, fr = rand() % 6;
        switch (rand() % 6) {
        case 0: dbg(vm, LINK_STACK, "%ld|", handles[k]); break;
        case 1: dbg(vm, LINK_FRAME, "%ld|%d|", handles[k], fr); break;
        case 2: dbg(vm, LINK_OBJECT, "%ld|0|20|", handles[k]); break;
        case 3: dbg(vm, LINK_EVALUATE, "%d|%ld|%d|%s|", ++eval_number, handles[k], fr, rand() % 2 ? "self printString" : "nil zork"); break;
        case 4: dbg(vm, LINK_RESULT, "%d|", eval_number); break;
        default: dbg(vm, LINK_ACTION, "%ld|%ld|%c|%d|", handles[k], stops[k], "srtivobbvi"[rand() % 10], fr);
        }
        if (n > 40) for (int j = 0; j < n; j++) dbg(vm, LINK_ACTION, "%ld|%ld|t|0|", handles[j], stops[j]);
        if (rand() % 3) run(vm, "Smalltalk wait: 0. 0");
        if (rand() % 50 == 0) dbg(vm, LINK_FORGET, "");
    }
    dbg(vm, LINK_PROCESSES, "0|");
    expect(vm, "Processor terminateOthers. 3 + 4", "7");
    vm_delete(vm);
}

/* Against the processor's own arithmetic, in twice the precision. */
static uint32_t random_bits(void)
{
    static uint64_t state = 88172645463325252u;
    state ^= state << 13; state ^= state >> 7; state ^= state << 17;
    return (uint32_t)(state >> 16);
}
static bool near_enough(double got, double want) /* half of the last of 22 bits, and the rounding to 24 before */
{
    double d = got > want ? got - want : want - got, size = want < 0 ? -want : want;
    return d <= size * 0x1.42p-22 || d < 3e-38;
}
static void test_floats(void)
{
    uint32_t bad_text = 0, bad_kind = 0, bad_result = 0, bad_order = 0, tried = 0;
    for (uint32_t i = 0; i < 1000000; i++) {
        uint32_t bits = random_bits(), other = random_bits();
        if (i & 1) { bits = (bits & 0x83FFFFFF) | 0x3C000000; other = (other & 0x83FFFFFF) | 0x3C000000; } /* ordinary sizes */
        float x, y;
        memcpy(&x, &bits, 4);
        memcpy(&y, &other, 4);
        oop a, b, r, back;
        if (!float_oop(x, &a) || !float_oop(y, &b)) continue;
        tried++;
        if (!is_float(a) || is_char(a) || is_int(a) || is_obj(a) || !float_oop(float_value(a), &back) || back != a || !near_enough(float_value(a), x)) bad_kind++;
        if (i % 4 < 2) {
            char text[FLOAT_TEXT];
            float_print(a, text);
            bool minus = text[0] == '-';
            size_t n = strlen(text) - minus;
            if (float_read(text + minus, n, minus, &back) != n || back != a) bad_text++;
        }
        double u = float_value(a), v = float_value(b);
        if (float_op(SP_ADD, a, b, &r) && !near_enough(float_value(r), u + v)) bad_result++;
        if (float_op(SP_SUB, a, b, &r) && !near_enough(float_value(r), u - v)) bad_result++;
        if (float_op(SP_MUL, a, b, &r) && !near_enough(float_value(r), u * v)) bad_result++;
        oop k = int_oop((int32_t)other >> 1);
        if (!float_op(SP_LT, k, a, &r) || (r == OOP_TRUE) != (oop_int(k) < u)) bad_order++;
        if (u > -1e9 && u < 1e9) { /* an integer close to it */
            int32_t c = (int32_t)u + (int32_t)(other % 3) - 1;
            if (!float_op(SP_LT, int_oop(c), a, &r) || (r == OOP_TRUE) != (c < u)) bad_order++;
            if (!float_op(SP_EQ, a, int_oop(c), &r) || (r == OOP_TRUE) != (c == u)) bad_order++;
        }
        if (!float_op(SP_LE, a, b, &r) || (r == OOP_TRUE) != (u <= v)) bad_order++;
    }
    check(tried > 900000, "enough floats tried");
    snprintf(out, sizeof out, "%u kind, %u text, %u results, %u order", bad_kind, bad_text, bad_result, bad_order);
    check(!bad_kind && !bad_text && !bad_result && !bad_order, "random floats");
}

/* Save at random, and let the power fail at random. Each name must have its
 * value of before, and only the one being saved may have the new one instead. */
enum { SETTINGS = 9, FILES = 3, SAVED_MAX = 600 };
typedef struct { uint8_t type, value[SAVED_MAX]; size_t size; } Saved;
static const char *const saved_names[SETTINGS + FILES] = {"id", "a", "b", "ab", "speed", "a much longer name than the others have", "x", "y", "z", "a", "x", "a.json"};
static bool setting_is(int k, const Saved *v)
{
    Setting s;
    const char *name = saved_names[k];
    if (!(k < SETTINGS ? settings_get : file_get)(name, strlen(name), &s)) return !v->type;
    return (k >= SETTINGS || s.type == v->type) && s.value_size == v->size && !memcmp(s.value, v->value, v->size);
}
static const char *save(int k, const Saved *v)
{
    const char *name = saved_names[k], *error;
    size_t n = strlen(name);
    if (k < SETTINGS) return settings_put(name, n, v->type, v->value, v->size);
    if (!v->type) return file_remove(name, n);
    uint32_t handle, at = 0;
    error = file_begin(name, n, v->value, v->size, &handle);
    if (error || !handle) return error;
    do {
        if (rand() % 16 == 0) return "given up";
        if (rand() % 4 == 0) settings_put("between", 7, 5, &at, 4); /* that another process saves */
        error = file_continue(handle, v->value, v->size, &at);
    } while (!error && at < v->size);
    if (!error) check(file_continue(handle, v->value, v->size, &at) != NULL, "it is finished");
    return error;
}
static void test_settings(void)
{
    static Saved is[SETTINGS + FILES], new;
    uint32_t failures_of_power = 0, moves = 0, full = 0, cut_files = 0, given_up = 0;
    size_t area_bytes;
    hal_linux_saved_size = 4096;
    hal_saved(0, &area_bytes);
    memset(hal_linux_saved, 0x5A, sizeof hal_linux_saved); /* something else was there */
    settings_start();
    for (int step = 0; step < 60000 && failures < 5; step++) {
        int k = rand() % (SETTINGS + FILES);
        bool file = k >= SETTINGS;
        new.type = rand() % 8 ? (uint8_t)(1 + rand() % 7) : 0;
        new.size = new.type ? (size_t)rand() % (file ? SAVED_MAX : 60) : 0;
        for (size_t i = 0; i < new.size; i++) new.value[i] = (uint8_t)rand();
        bool fails = rand() % 8 == 0;
        hal_linux_power = fails ? rand() % (file ? 160 : 12) : -1;
        const char *error = save(k, &new);
        bool cut = fails && hal_linux_power == 0;
        if (error && strstr(error, "no room")) full++;
        if (error && strstr(error, "given up")) given_up++;
        hal_linux_power = -1;
        if (cut || (error && strcmp(error, "given up")) || rand() % 2000 == 0) {
            uint32_t before = hal_linux_saved[0][0] ^ hal_linux_saved[1][0];
            failures_of_power += cut;
            cut_files += cut && file;
            while (rand() % 3 == 0) { /* and again while it starts */
                hal_linux_power = rand() % 1000;
                settings_start();
            }
            hal_linux_power = -1;
            settings_start();
            moves += before != (hal_linux_saved[0][0] ^ hal_linux_saved[1][0]);
        }
        if (!error || (cut && setting_is(k, &new))) is[k] = new;
        uint32_t settings = 0, files = 0;
        for (int i = 0; i < SETTINGS + FILES; i++) {
            if (i < SETTINGS) settings += is[i].type != 0; else files += is[i].type != 0;
            check(setting_is(i, &is[i]), saved_names[i]);
        }
        Setting s;
        settings += settings_get("between", 7, &s);
        check(!settings_at(settings, &s) && (!settings || settings_at(settings - 1, &s)), "how many settings there are");
        check(!file_at(files, &s) && (!files || file_at(files - 1, &s)), "how many files there are");
    }
    check(failures_of_power > 3000 && cut_files > 500 && given_up > 500 && moves > 200 && full > 5, "it did not test enough");
    printf("settings: the power failed %u times (files: %u), given up %u, moved %u, full %u times\n", (unsigned)failures_of_power, (unsigned)cut_files, (unsigned)given_up, (unsigned)moves, (unsigned)full);

    /* Without failures, it is only erased when that makes room. */
    hal_linux_power = 0; /* so that would fail */
    static uint32_t copy[2][32768];
    memset(hal_linux_saved, 0xFF, sizeof hal_linux_saved);
    hal_linux_power = -1;
    settings_start();
    char name[] = "n0";
    uint8_t big[SETTINGS_VALUE] = {1, 2, 3};
    for (int i = 0; i < 5; i++, name[1]++) check(!settings_put(name, 2, 5, big, sizeof big), "five large ones");
    memcpy(copy, hal_linux_saved, sizeof copy);
    settings_start();
    check(!settings_put("n1", 2, 5, big, sizeof big), "the same again");
    check(!memcmp(copy, hal_linux_saved, sizeof copy), "nothing was written");

    /* When it is full, something can still be removed, and that helps. */
    const char *error = NULL;
    memset(hal_linux_saved, 0xFF, sizeof hal_linux_saved);
    settings_start();
    char file[] = "f0";
    for (; file[1] <= '9' && !error; file[1]++) {
        Saved v = {.type = 1, .size = SAVED_MAX};
        uint32_t handle, at = 0;
        v.value[0] = (uint8_t)file[1];
        error = file_begin(file, 2, v.value, v.size, &handle);
        while (!error && at < v.size) error = file_continue(handle, v.value, v.size, &at);
    }
    check(error && strstr(error, "remove something"), "it is full");
    check(!file_remove("f0", 2) && !file_remove("f1", 2), "removed");
    settings_start();
    check(!settings_put("n1", 2, 5, big, sizeof big) && !settings_put("n2", 2, 5, big, sizeof big), "there is room again");
    Setting s;
    check(!file_get("f0", 2, &s) && file_get("f2", 2, &s) && s.value[0] == '2', "the others are still there");
}

int main(int argc, char **argv)
{
    const char *section = argc > 1 ? argv[1] : "";
    stress = argc > 2 && strcmp(argv[2], "stress") == 0;
    copied = argc > 2 && strcmp(argv[2], "copied") == 0;
    flat = argc > 2 && strcmp(argv[2], "flat") == 0;
    if (strcmp(section, "list") == 0) { /* for run_on_board.py */
#define LIST(a) for (size_t i = 0; i < sizeof a / sizeof a[0]; i++) printf("%s%c%s%c", a[i][0], 0, a[i][1], 0)
        LIST(snippets);
        LIST(block_snippets);
        LIST(dictionary_snippets);
        LIST(json_snippets);
        printf("RESET%c%c", 0, 0); /* these want a fresh system */
        LIST(change_snippets);
        printf("RESET%c%c", 0, 0);
        LIST(process_snippets);
        LIST(unwind_snippets);
        LIST(exception_snippets);
        return 0;
    }
    if (strcmp(section, "settings") == 0) {
        test_settings();
    } else if (strcmp(section, "snippets") == 0) {
        test_snippets();
        if (!stress && !copied && !flat) test_floats();
    } else if (strcmp(section, "link") == 0) {
        test_link_requests();
        test_link_files();
    } else if (strcmp(section, "debugger") == 0) {
        test_debugger();
    } else if (strcmp(section, "processes") == 0) {
        test_processes();
    } else if (strcmp(section, "gc") == 0) {
        VM *vm = stress ? NULL : new_vm(256 * 1024, 8192);
        if (vm) test_gc(vm); /* makes too much garbage for stress mode */
        vm_delete(vm);
        test_pinning();
        test_generations();
    } else if (strcmp(section, "changes") == 0) {
        VM *vm = new_vm(256 * 1024, 8192);
        for (size_t i = 0; i < sizeof change_snippets / sizeof change_snippets[0]; i++)
            expect(vm, change_snippets[i][0], change_snippets[i][1]);
        test_hierarchy(vm);
        test_unfinished(vm);
        /* A chain of perform: must not use up the C stack. */
        run(vm, "e := Array new: 2. e at: 1 put: #perform:withArguments:; at: 2 put: e");
        expect(vm, "3 perform: #perform:withArguments: withArguments: e", "!leads to itself");
        vm_delete(vm);
        for (uint32_t seed = 1; seed <= (stress ? 1 : 8); seed++) test_changes(stress ? 40 : 200, seed);
        if (!stress) test_change_without_room();
    } else if (strcmp(section, "image") == 0) {
        test_app(false);
        test_app(true);
        test_startup_errors();
        if (!stress) test_refusals();
        test_build_errors();
        test_hardware();
        test_prompt();
        test_firmware(argc - 3, argv + 3);
    } else if (strcmp(section, "exhaustion") == 0) {
        test_exhaustion();
    } else if (strcmp(section, "fuzz") == 0) {
        test_fuzz(argc > 3 ? atoi(argv[3]) : 100000, argc > 4 ? (uint32_t)atoi(argv[4]) : 12345);
    } else if (strcmp(section, "exceptions") == 0) {
        test_random_exceptions(argc > 3 ? atoi(argv[3]) : 20000, argc > 4 ? (uint32_t)atoi(argv[4]) : 12345);
    } else {
        fprintf(stderr, "usage: %s snippets|gc|changes|image|exhaustion|fuzz|exceptions [normal|stress|copied] [rounds] [seed]\n", argv[0]);
        return 2;
    }
    printf("%s%s: %d checks, %d failures\n", section, stress ? " (stress)" : copied ? " (copied)" : flat ? " (no young)" : "", checks, failures);
    return failures != 0;
}
