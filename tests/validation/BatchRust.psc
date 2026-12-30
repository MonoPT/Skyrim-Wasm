Scriptname BatchRust

Int Function Arithmetic(Int a, Int b) Global
    Int product = (a - b) * 3
    Return product / b + product % b
EndFunction

Int Function Branch(Int n) Global
    If n < 0
        Return -n
    EndIf

    Int total = 0
    While n > 0
        total += n
        n -= 1
    EndWhile

    Return total
EndFunction

Int Function Mixed(Float x, Bool negate) Global
    Float value = (x + 0.5) * 4.0 / 2.0
    If !negate
        Return value as Int
    EndIf

    Return (-value) as Int
EndFunction

Int Function Wrap(Int value) Global
    Return value + 1
EndFunction

Int Function Ordering(Int left, Int right) Global
    If left < right
        Return 1
    EndIf

    Return 0
EndFunction

String Function JoinText(String value) Global
    String result = ""
    Int i = 0
    While i < 3
        result = result + value
        i += 1
    EndWhile

    If result == "abcabcabc"
        Return result + "!"
    EndIf

    Return "empty:" + result
EndFunction

Int Function Numbers(Int value) Global
    Int[] items = new Int[4]
    items[1] = value
    items[3] = value
    Return items.Length + items.Find(value) + items.RFind(value) + items[1]
EndFunction

Int Function OtherArrays(Float value) Global
    Float[] fractions = new Float[2]
    Bool[] flags = new Bool[2]
    String[] names = new String[2]
    fractions[1] = value
    flags[1] = True
    names[1] = "ice"
    If flags[1] && names[1] == "ice"
        Return (fractions[1] as Int) + names.Find("ice")
    EndIf

    Return -1
EndFunction

Int[] Function PassArray(Int[] values) Global
    values[0] = values[1] + 1
    Return values
EndFunction

Int Function ObjectList(Quest owner) Global
    Quest[] items = new Quest[2]
    items[1] = owner
    Return items.Find(owner)
EndFunction

Int Function ConvertText(String text) Global
    Return text as Int
EndFunction

Int Function Nested(Int value) Global
    Return BatchHelper.DoubleValue(value) + 2
EndFunction

String Function WaitLoop(String text) Global
    String saved = text + "-"
    Int i = 0
    While i < 2
        Utility.Wait(0.25)
        saved = saved + "x"
        i += 1
    EndWhile

    Return saved
EndFunction

Int Function Guard(Int value, Int divisor) Global
    Int quotient = value / divisor
    Int remainder = value % divisor
    Return quotient + remainder
EndFunction
