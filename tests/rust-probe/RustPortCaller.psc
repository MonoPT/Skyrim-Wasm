Scriptname RustPortCaller

Function Capture() Global
    Debug.Trace("SWASM_RUST|BEGIN", 0)
    Int result = RustPortProbe.Run(35)
    Debug.Trace("SWASM_RUST|35|" + result, 0)
    result = RustPortProbe.Run(-7)
    Debug.Trace("SWASM_RUST|-7|" + result, 0)
    result = RustPortProbe.Run(0)
    Debug.Trace("SWASM_RUST|0|" + result, 0)
    Debug.Trace("SWASM_RUST|END", 0)
EndFunction
