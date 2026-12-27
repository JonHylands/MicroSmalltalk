!Array methodsFor: 'comparing'!
= other
    self == other ifTrue: [^true].
    (other class == self class and: [other size = self size]) ifFalse: [^false].
    1 to: self size do: [:i | (self at: i) = (other at: i) ifFalse: [^false]].
    ^true!

hash
    ^self inject: self size into: [:h :each | (h * 31 + (each hash bitAnd: 16rFFFFF)) bitAnd: 16rFFFFF]! !
