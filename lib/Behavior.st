!Behavior methodsFor: 'accessing'!
superclass
    ^superclass!

instSize
    "Answer how many named instance variables each instance has, with the inherited ones."

    ^format bitShift: -4! !

!Behavior methodsFor: 'testing'!
inheritsFrom: aClass
    | c |
    c := superclass.
    [c == nil] whileFalse: [c == aClass ifTrue: [^true]. c := c superclass].
    ^false!

isVariable
    "Answer whether instances have indexed elements, as those of Array and String do."

    ^self isBytes or: [(format bitAnd: 15) = 1]!

isBytes
    "Answer whether those elements are bytes."

    ^(format bitAnd: 15) = 2! !

!Behavior methodsFor: 'variables'!
allInstVarNames
    "Answer the names of all instance variables, in the order of instVarAt:."

    ^superclass isNil ifTrue: [self instVarNames] ifFalse: [superclass allInstVarNames , self instVarNames]!

instVarIndexFor: aString
    "Answer the position of a variable, for instVarAt:. It is an error if there is none with that
    name."

    | index |
    index := self allInstVarNames indexOf: aString asSymbol.
    index = 0 ifTrue: [self error: self name asString , ' has no instance variable ' , aString asString].
    ^index! !

!Behavior methodsFor: 'methods'!
compiledMethodAt: aSymbol
    "Answer the CompiledMethod of that name. It is an error if this class does not define it itself."

    ^self >> aSymbol!

compiledMethodAt: aSymbol ifAbsent: aBlock
    "The same, but answer the value of aBlock if this class does not define it."

    methodDictionary ifNil: [^aBlock value].
    2 to: methodDictionary size by: 2 do: [:i |
        (methodDictionary at: i) == aSymbol ifTrue: [^methodDictionary at: i + 1]].
    ^aBlock value!

includesSelector: aSymbol
    "Answer whether this class defines that method itself."

    self compiledMethodAt: aSymbol ifAbsent: [^false].
    ^true!

whichClassIncludesSelector: aSymbol
    "Answer the class whose method runs when an instance gets that message, or nil if there is none."

    | c |
    c := self.
    [c == nil or: [c includesSelector: aSymbol]] whileFalse: [c := c superclass].
    ^c!

lookupSelector: aSymbol
    "Answer the CompiledMethod that runs when an instance gets that message, or nil if there is none."

    | c |
    c := self whichClassIncludesSelector: aSymbol.
    ^c ifNotNil: [c compiledMethodAt: aSymbol]!

sourceCodeAt: aSymbol
    "Answer the text of a method, or nil if it is written in C or was built without source."

    ^(self compiledMethodAt: aSymbol) source!

allSelectors
    "Answer an Array with the names of all messages that instances understand."

    | all |
    all := self selectors.
    superclass ifNotNil: [
        superclass allSelectors do: [:each | (all includes: each) ifFalse: [all := all , {each}]]].
    ^all! !

!Behavior methodsFor: 'hierarchy'!
allSuperclasses
    "Answer an Array with the superclass, its superclass, and so on."

    ^superclass isNil ifTrue: [#()] ifFalse: [superclass withAllSuperclasses]!

withAllSuperclasses

    ^{self} , self allSuperclasses!

subclasses
    "Answer an Array with the classes that have this one as their superclass."

    ^Smalltalk allClasses select: [:each | each superclass == self]!

allSubclasses
    "Answer an Array with the subclasses, and theirs, and so on."

    ^Smalltalk allClasses select: [:each | each inheritsFrom: self]!

withAllSubclasses

    ^{self} , self allSubclasses! !

!Behavior methodsFor: 'instances'!
allSubInstances
    "Answer an Array with all instances of this class and of its subclasses."

    | all |
    all := self allInstances.
    self allSubclasses do: [:each | all := all , each allInstances].
    ^all!

instanceCount
    "Answer how many instances this class has, without those of its subclasses."

    ^self allInstances size! !
