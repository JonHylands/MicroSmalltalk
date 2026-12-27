class: Main
superclass: Object
globals: Light

class >> start
    Light := Blinker new.
    Light run
