Scriptname Probe

Int Function Sum(Int limit) Global
    Int total = 0
    Int index = 0

    While index < limit
        total = total + index
        index = index + 1
    EndWhile

    Return total
EndFunction

Int Function Affine(Int value) Global
    Return value * 3 - 7
EndFunction

Int Function Divide(Int value) Global
    Return 100 / value
EndFunction

Int Function Indirect(Int value) Global
    Return Affine(value)
EndFunction
