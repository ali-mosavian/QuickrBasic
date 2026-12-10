option dialect quickr
' keys: the keyboard, as INKEY$ reads it and as hid holds it, and the mouse, as PEN does. A key k
' is hid's: hid.KEY_A and the rest.
import hid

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

' k's code as next() gives it, unshifted: a character's, 256 + an extended key's scan code; 0 none
function code(k as int) as int
    if k >= hid.KEY_A and k <= hid.KEY_Z then return "a"[0] + k - hid.KEY_A
    if k >= hid.KEY_1 and k <= hid.KEY_9 then return "1"[0] + k - hid.KEY_1
    if k >= hid.KEY_KP_1 and k <= hid.KEY_KP_9 then return "1"[0] + k - hid.KEY_KP_1
    if k >= hid.KEY_F1 and k <= hid.KEY_F10 then return 256 + 59 + k - hid.KEY_F1
    select case k
        case hid.KEY_0, hid.KEY_KP_0
            return "0"[0]
        case hid.KEY_ENTER, hid.KEY_KP_ENTER
            return 13
        case hid.KEY_ESCAPE
            return 27
        case hid.KEY_BACKSPACE
            return 8
        case hid.KEY_TAB
            return 9
        case hid.KEY_SPACE
            return " "[0]
        case hid.KEY_MINUS, hid.KEY_KP_MINUS
            return "-"[0]
        case hid.KEY_EQUALS
            return "="[0]
        case hid.KEY_LEFT_BRACKET
            return "["[0]
        case hid.KEY_RIGHT_BRACKET
            return "]"[0]
        case hid.KEY_BACKSLASH, hid.KEY_NON_US_BACKSLASH
            return "\\"[0]
        case hid.KEY_HASH
            return "#"[0]
        case hid.KEY_SEMICOLON
            return ";"[0]
        case hid.KEY_APOSTROPHE
            return "'"[0]
        case hid.KEY_GRAVE
            return "`"[0]
        case hid.KEY_COMMA
            return ","[0]
        case hid.KEY_PERIOD, hid.KEY_KP_PERIOD
            return "."[0]
        case hid.KEY_SLASH, hid.KEY_KP_DIVIDE
            return "/"[0]
        case hid.KEY_KP_MULTIPLY
            return "*"[0]
        case hid.KEY_KP_PLUS
            return "+"[0]
        case hid.KEY_F11
            return 256 + 133
        case hid.KEY_F12
            return 256 + 134
        case hid.KEY_INSERT
            return 256 + 82
        case hid.KEY_HOME
            return 256 + 71
        case hid.KEY_PAGE_UP
            return 256 + 73
        case hid.KEY_DELETE
            return 256 + 83
        case hid.KEY_END
            return 256 + 79
        case hid.KEY_PAGE_DOWN
            return 256 + 81
        case hid.KEY_RIGHT_ARROW
            return 256 + 77
        case hid.KEY_LEFT_ARROW
            return 256 + 75
        case hid.KEY_DOWN_ARROW
            return 256 + 80
        case hid.KEY_UP_ARROW
            return 256 + 72
        case else
            return 0
    end select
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
function pressed(k as int) as bool
    poll()
    let c = code(k)
    let was = fresh[c]
    fresh[c] = false
    return was
end function

' k held now: hid.key_down(k), after a hid.update
function down(k as int) as bool
    hid.update()
    return hid.key_down(k) <> 0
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
