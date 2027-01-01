"A touch panel with the chip FT3168, or another one of FocalTech that works the same way, such as the FT6336. See TouchPanel."!

TouchPanel subclass: #FT3168
    instanceVariableNames: ''!

!FT3168 methodsFor: 'chip'!
update
    "From register 2 there are the number of fingers, and then x and y of the first and, two bytes further, of the second one. The
    upper half of the first byte of each says something else."

    | report count at |
    report := i2c read: 11 from: 16r38 register: 2.
    count := (report at: 1) bitAnd: 15.
    count > 2 ifTrue: [count := 0]. "nothing is ready yet"
    fingers := #().
    1 to: count do: [:i |
        at := i * 6 - 4.
        fingers := fingers , {{
            (report unsignedShortAt: at bigEndian: true) bitAnd: 4095.
            (report unsignedShortAt: at + 2 bigEndian: true) bitAnd: 4095}}].!

chipNumber
    "Answer 3 for an FT3168."

    ^i2c byteFrom: 16r38 register: 16rA0.! !
