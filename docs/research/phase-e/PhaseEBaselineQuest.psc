Scriptname PhaseEBaselineQuest extends Quest

Event OnInit()
    RunBaseline()
EndEvent

Function RunBaseline()
    If !RunPass(1)
        Return
    EndIf

    RunPass(2)
EndFunction

Bool Function RunPass(Int passNumber)
    Debug.Trace("[PhaseE] pass=" + passNumber + " BEGIN Baseline()")
    Int baselineResult = PhaseECaller.Baseline()

    If !RecordReturn(passNumber, "Baseline()", baselineResult, 8)
        Return False
    EndIf

    Debug.Trace("[PhaseE] pass=" + passNumber + " BEGIN Control()")
    Int controlResult = PhaseECaller.Control()

    If !RecordReturn(passNumber, "Control()", controlResult, 8)
        Return False
    EndIf

    Debug.Trace("[PhaseE] pass=" + passNumber + " BEGIN Nested(16)")
    Int nestedResult = PhaseECaller.Nested(16)

    Return RecordReturn(passNumber, "Nested(16)", nestedResult, 42)
EndFunction

Bool Function RecordReturn(Int passNumber, String callName, Int actual, Int expected)
    String prefix = "[PhaseE] pass=" + passNumber
    Debug.Trace(prefix + " RETURN " + callName + " value=" + actual)

    If actual != expected
        Debug.Trace(prefix + " MISMATCH " + callName + " expected=" + expected)
        Return False
    EndIf

    Return True
EndFunction
