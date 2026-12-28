# Style

How the Smalltalk code here is written, and in the projects that use it. Older code does not all follow
this yet.

## Layout

    commandTimeout: milliseconds
        "Set after how long the bus master's command is too old. It is stored in units of 10 ms."

        device at: 71 put: milliseconds // 10.

- The signature and the comment are the public part of a method. A blank line separates them from
  the implementation, which is private. Methods without a comment have the blank line too.
- The last statement ends with a period, like the others.
- A cascade of several messages has the receiver on a line of its own, and then one message on
  each line:

        table
            speedLimit: 100;
            commandTimeout: 250 ms;
            linkTimeout: 6 seconds.

- A short block stays on one line: `ranges do: [:each | each update]`. The body of a longer one
  starts on the next line, indented.
- In a longer method, blank lines separate the steps, with a comment where a step needs one.

## Comments

- A method that is not obvious starts with a comment that says what it accomplishes.
- It begins with a verb: "Answer the count", "Set the pulse", "Switch the light off".
- A method that hands its work to a primitive always has a comment, because the code does not show what
  happens. It says what the arguments are and in which units, what is answered, and what can go wrong.
- If a comment has to explain each line, better names can usually replace it.

## Names

- A class name says what the class is for in this program: `ForwarderQueue`, not `LineQueue`, which only
  says what it is, and not `Mailbox`, which could be anything.
- A method name says what about: `hasDeviceAt:`, not `isThere:`, which leaves open what is there.
- A number with a meaning gets a name. Used once, right beside its name, as in
  `firmwareVersion: 2`, that is enough. Otherwise a method answers it.
- An address or register number appears only in the class that owns it, in the getter and setter of
  that field.
- Methods take and answer real units, and nil for no reading. Only the class that stores a value
  knows how it is stored.
- States are symbols, such as `#stopped`, and are asked about by name: `self isAutonomous`.
- A class names what it really depends on. A robot's board talks to the bus master, whatever kind
  of computer that is.

## Classes

- A generic class stays generic. What only one robot or device needs goes in a subclass: `BioloidDevice`
  knows about control tables, and its subclass `CrawlerDevice` what is in Crawler's.

## Methods with two names

- If a method has a second name, one of the two does the work and the other sends it: `ms` is
  `^self milliseconds`.

## Creating objects

- Setup methods are called `initialize`, or `initialize:` and so on if they take arguments.
- `new` does not send `initialize`. A class that wants that does it in its own creation methods.
