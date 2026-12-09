option dialect quickr
' keys: the keyboard, as INKEY$ reads it and as input holds it, and the mouse, as PEN does
import input
from input import Key

private native function inkey() as string
private native function pen(n as int) as int

private var waiting as list[int]
private var fresh as bool[512]

' the keys typed since the last look, taken
private function poll()
    var s = inkey()
    while len(s) > 0
        var c = int(s[0])
        if len(s) = 2 then c = 256 + int(s[1])
        if c >= "A"[0] and c <= "Z"[0] then c += 32
        waiting.push(c)
        fresh[c] = true
        s = inkey()
    wend
end function

' the next key's code, 0 none waiting
function next() as int
    poll()
    if len(waiting) = 0 then return 0
    let c = waiting[0]
    waiting.remove(0)
    return c
end function

' k pressed since the last pressed(k)
function pressed(k as Key) as bool
    poll()
    let c = k.code()
    let was = fresh[c]
    fresh[c] = false
    return was
end function

' k held now: input's key_down, after an input.update
function down(k as Key) as bool
    input.update()
    return input.key_down(k)
end function

' the mouse: its pixel, its buttons down now
type Mouse
    x as int
    y as int
    left as bool
    right as bool
end type

function mouse() as Mouse
    return Mouse(x: pen(4), y: pen(5), left: pen(3) <> 0, right: pen(13) <> 0)
end function

' the left button, or the right, pressed since the last clicked() of it
function clicked(right as bool = false) as bool
    if right then return pen(10) <> 0
    return pen(0) <> 0
end function
