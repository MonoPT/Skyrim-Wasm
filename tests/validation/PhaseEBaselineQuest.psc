Scriptname PhaseEBaselineQuest extends BatchParent

Bool started = False
Int Property Counter Auto
Int[] Property Items Auto
Quest Property Target Auto
Int[] memberValues

Int Function BatchProperty(Int value)
    Counter = value
    Return Counter
EndFunction

Int Function BatchMembers()
    memberValues[0] = 17
    Return memberValues[0] + Items[1]
EndFunction

Int Function BatchParentCall()
    Return Parent.ParentValue(41)
EndFunction

Int Function BatchReceiver(Quest localQuest)
    Return localQuest.GetCurrentStageID() - Target.GetCurrentStageID()
EndFunction

String Function BatchState()
    GoToState("Measured")
    Return GetState()
EndFunction

Event OnEndState()
    Debug.Trace("B25|STATE|END")
EndEvent

State Measured
    Event OnBeginState()
        Debug.Trace("B25|STATE|BEGIN")
    EndEvent
EndState

Event OnInit()
    If started || !IsRunning()
        Return
    EndIf

    started = True
    Debug.Trace("B25|BEGIN")
    RustPortCaller.Capture()

    Int[] inputValues
    Int[] outputValues
    memberValues = new Int[2]
    Items = new Int[2]
    Items[1] = 25
    Target = Self

    ; GENERATED CASES
    Debug.Trace("B25|END")
EndEvent
