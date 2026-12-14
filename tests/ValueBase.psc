Scriptname ValueBase

Int Property Counter Auto

Int Function Read()
    Return Counter
EndFunction

State Active
    Int Function Read()
        Return 17
    EndFunction
EndState
