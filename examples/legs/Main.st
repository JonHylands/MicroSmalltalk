class: Main
superclass: Object
globals: Legs

"Main start runs after every boot, like MicroPython's main.py."

class >> initialize
    Legs := #('left' 'right') collect: [:each | Leg named: each]

class >> start
    Legs do: [:each | each lift; lower]
