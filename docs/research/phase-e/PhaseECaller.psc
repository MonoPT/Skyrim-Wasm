Scriptname PhaseECaller

Int Function Nested(Int value) Global
    Int result = Probe.Affine(value)

    Return result + 1
EndFunction

Int Function Original() Global
    Return 7
EndFunction

Int Function Baseline() Global
    Int result = Original()

    Return result + 1
EndFunction

Int Function Control() Global
    Int result = PhaseEControl.Original()

    Return result + 1
EndFunction
