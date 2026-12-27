/* The part of the class library written in Smalltalk. Compiled at boot
 * until there are bundles (milestone 5).
 *
 * The control messages here (ifTrue:, whileTrue:, to:do: ...) only run when
 * the compiler could not inline them, for example when a block arrives in a
 * variable. Inside these definitions the literal blocks are inlined. */
#include "vm.h"

const PreludeMethod prelude[] = {
    {"ProtoObject", "~~ other ^(self == other) not"},

    {"Object", "~= other ^(self = other) not"},
    {"Object", "yourself ^self"},
    {"Object", "isNil ^false"},
    {"Object", "notNil ^true"},
    {"Object", "ifNil: aBlock ^self"},
    {"Object", "ifNotNil: aBlock ^aBlock cull: self"},
    {"Object", "ifNil: nilBlock ifNotNil: aBlock ^aBlock cull: self"},
    {"Object", "ifNotNil: aBlock ifNil: nilBlock ^aBlock cull: self"},
    {"Object", "isKindOf: aClass ^self class == aClass or: [self class inheritsFrom: aClass]"},
    {"Object", "subclassResponsibility self error: 'my subclass should have overridden this method'"},

    {"Object", "respondsTo: aSymbol ^self class canUnderstand: aSymbol"},

    {"UndefinedObject", "isNil ^true"},
    {"UndefinedObject", "notNil ^false"},
    {"UndefinedObject", "ifNil: aBlock ^aBlock value"},
    {"UndefinedObject", "ifNotNil: aBlock ^nil"},
    {"UndefinedObject", "ifNil: nilBlock ifNotNil: aBlock ^nilBlock value"},
    {"UndefinedObject", "ifNotNil: aBlock ifNil: nilBlock ^nilBlock value"},

    {"True", "not ^false"},
    {"True", "& other ^other"},
    {"True", "| other ^true"},
    {"True", "and: aBlock ^aBlock value"},
    {"True", "or: aBlock ^true"},
    {"True", "ifTrue: aBlock ^aBlock value"},
    {"True", "ifFalse: aBlock ^nil"},
    {"True", "ifTrue: trueBlock ifFalse: falseBlock ^trueBlock value"},
    {"True", "ifFalse: falseBlock ifTrue: trueBlock ^trueBlock value"},
    {"False", "not ^true"},
    {"False", "& other ^false"},
    {"False", "| other ^other"},
    {"False", "and: aBlock ^false"},
    {"False", "or: aBlock ^aBlock value"},
    {"False", "ifTrue: aBlock ^nil"},
    {"False", "ifFalse: aBlock ^aBlock value"},
    {"False", "ifTrue: trueBlock ifFalse: falseBlock ^falseBlock value"},
    {"False", "ifFalse: falseBlock ifTrue: trueBlock ^falseBlock value"},

    {"BlockClosure", "whileTrue: aBlock [self value] whileTrue: [aBlock value]. ^nil"},
    {"BlockClosure", "whileFalse: aBlock [self value] whileFalse: [aBlock value]. ^nil"},
    {"BlockClosure", "whileTrue [self value] whileTrue. ^nil"},
    {"BlockClosure", "whileFalse [self value] whileFalse. ^nil"},
    {"BlockClosure", "repeat [self value] repeat"},
    {"BlockClosure", "cull: anObject ^self numArgs = 0 ifTrue: [self value] ifFalse: [self value: anObject]"},

    {"Behavior", "superclass ^superclass"},
    {"Behavior", "inheritsFrom: aClass | c | c := superclass. "
                 "[c == nil] whileFalse: [c == aClass ifTrue: [^true]. c := c superclass]. ^false"},
    {"Class", "name ^name"},
    {"Metaclass", "soleInstance ^thisClass"},
    {"Metaclass", "name ^thisClass name asString , ' class'"},

    {"Magnitude", "max: other ^self > other ifTrue: [self] ifFalse: [other]"},
    {"Magnitude", "min: other ^self < other ifTrue: [self] ifFalse: [other]"},
    {"Magnitude", "between: low and: high ^self >= low and: [self <= high]"},

    {"Number", "to: stop do: aBlock | i | i := self. "
               "[i <= stop] whileTrue: [aBlock value: i. i := i + 1]"},
    {"Number", "to: stop by: step do: aBlock | i | i := self. "
               "step = 0 ifTrue: [self error: 'step must not be zero']. "
               "step > 0 ifTrue: [[i <= stop] whileTrue: [aBlock value: i. i := i + step]] "
               "ifFalse: [[i >= stop] whileTrue: [aBlock value: i. i := i + step]]"},
    {"Number", "negated ^0 - self"},
    {"Number", "abs ^self < 0 ifTrue: [self negated] ifFalse: [self]"},
    {"Number", "squared ^self * self"},
    {"Number", "isZero ^self = 0"},
    {"Integer", "timesRepeat: aBlock 1 to: self do: [:i | aBlock value]"},
    {"Integer", "even ^(self bitAnd: 1) = 0"},
    {"Integer", "odd ^(self bitAnd: 1) = 1"},

    {"Character", "asCharacter ^self"},
    {"Character", "asInteger ^self value"},
    {"Character", "< other ^self value < other value"},
    {"Character", "> other ^self value > other value"},
    {"Character", "<= other ^self value <= other value"},
    {"Character", ">= other ^self value >= other value"},

    {"Association", "key ^key"},
    {"Association", "value ^value"},
    {"Association", "value: anObject value := anObject"},

    {"Message", "selector ^selector"},
    {"Message", "arguments ^arguments"},
    {"Message", "sendTo: anObject ^anObject perform: selector withArguments: arguments"},

    {"Collection", "isEmpty ^self size = 0"},
    {"Collection", "notEmpty ^self size > 0"},
    {"Collection", "do: aBlock self subclassResponsibility"},
    {"Collection", "do: aBlock separatedBy: gap | first | first := true. "
                   "self do: [:each | first ifTrue: [first := false] ifFalse: [gap value]. aBlock value: each]"},
    {"Collection", "inject: start into: aBlock | acc | acc := start. "
                   "self do: [:each | acc := aBlock value: acc value: each]. ^acc"},
    {"Collection", "detect: aBlock ifNone: none self do: [:each | (aBlock value: each) ifTrue: [^each]]. ^none value"},
    {"Collection", "anySatisfy: aBlock self do: [:each | (aBlock value: each) ifTrue: [^true]]. ^false"},
    {"Collection", "allSatisfy: aBlock self do: [:each | (aBlock value: each) ifFalse: [^false]]. ^true"},
    {"Collection", "includes: anObject ^self anySatisfy: [:each | each = anObject]"},

    {"ArrayedCollection", "species ^self class"},
    {"ArrayedCollection", "first ^self at: 1"},
    {"ArrayedCollection", "last ^self at: self size"},
    {"ArrayedCollection", "do: aBlock 1 to: self size do: [:i | aBlock value: (self at: i)]"},
    {"ArrayedCollection", "reverseDo: aBlock self size to: 1 by: -1 do: [:i | aBlock value: (self at: i)]"},
    {"ArrayedCollection", "doWithIndex: aBlock 1 to: self size do: [:i | aBlock value: (self at: i) value: i]"},
    {"ArrayedCollection", "indexOf: anObject 1 to: self size do: [:i | (self at: i) = anObject ifTrue: [^i]]. ^0"},
    {"ArrayedCollection", "collect: aBlock | r | r := self species new: self size. "
                          "1 to: self size do: [:i | r at: i put: (aBlock value: (self at: i))]. ^r"},
    {"ArrayedCollection", "select: aBlock | r n | r := self species new: self size. n := 0. "
                          "self do: [:each | (aBlock value: each) ifTrue: [r at: (n := n + 1) put: each]]. "
                          "^r copyFrom: 1 to: n"},
    {"ArrayedCollection", "reject: aBlock ^self select: [:each | (aBlock value: each) not]"},
    {"ArrayedCollection", "copyFrom: start to: stop | r | r := self species new: stop - start + 1. "
                          "start to: stop do: [:i | r at: i - start + 1 put: (self at: i)]. ^r"},
    {"ArrayedCollection", "reversed | r n | n := self size. r := self species new: n. "
                          "1 to: n do: [:i | r at: i put: (self at: n + 1 - i)]. ^r"},
    {"Array", "= other self == other ifTrue: [^true]. "
              "(other class == self class and: [other size = self size]) ifFalse: [^false]. "
              "1 to: self size do: [:i | (self at: i) = (other at: i) ifFalse: [^false]]. ^true"},
    {"Array", "hash ^self inject: self size into: [:h :each | (h * 31 + (each hash bitAnd: 16rFFFFF)) bitAnd: 16rFFFFF]"},
    {"String", "asString ^self"},
    {"Symbol", "asSymbol ^self"},
    {"Symbol", "species ^String"},

    {"TranscriptStream", "cr self show: ((String new: 1) at: 1 put: 10 asCharacter; yourself)"},
    {"TranscriptStream", "print: anObject self show: anObject printString"},
    {NULL, NULL},
};
