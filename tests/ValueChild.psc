Scriptname ValueChild Extends ValueBase

Int Function Read()
    Return Parent.Read() + 1
EndFunction

Int Function Exercise(ValueBase target)
    Int[] values = new Int[3]
    Int[] alias = values

    alias[1] = 9
    target.Counter = values[1]

    Return target.Read()
EndFunction

Bool Function Compare(String left, String right) Global
    Return left == right
EndFunction
