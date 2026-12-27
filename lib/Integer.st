extend: Integer

timesRepeat: aBlock
    1 to: self do: [:i | aBlock value]

even
    ^(self bitAnd: 1) = 0

odd
    ^(self bitAnd: 1) = 1
