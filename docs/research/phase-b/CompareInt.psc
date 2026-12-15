Scriptname CompareInt

Int Function LessOrEqual(Int value) Global
    Int matched = 0

    While value <= 1
        matched = 1
        value = 2
    EndWhile

    Return matched
EndFunction

Int Function Greater(Int value) Global
    Int matched = 0

    While value > 1
        matched = 1
        value = 0
    EndWhile

    Return matched
EndFunction

Int Function GreaterOrEqual(Int value) Global
    Int matched = 0

    While value >= 1
        matched = 1
        value = 0
    EndWhile

    Return matched
EndFunction
