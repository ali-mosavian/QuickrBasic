option dialect quickr
' input: the keys by their place, the mouse and the pads. update() takes every change since the
' last into the state the rest read, which holds still till the next; next() gives those changes
' in order. Nothing is lost between two updates, however many come.
import text

private native function input_poll()
private native function input_take() as int
private native function input_code() as int
private native function input_pad() as int
private native function input_x() as int
private native function input_y() as int
private native function input_value() as double
private native function input_at() as double

' the platform's kinds (plat/pinp.h)
private const KEY_DOWN = 1
private const KEY_UP = 2
private const KEY_REPEAT = 3
private const TEXT = 4
private const MOUSE_MOVE = 5
private const MOUSE_DOWN = 6
private const MOUSE_UP = 7
private const WHEEL = 8
private const PAD_ADDED = 9
private const PAD_REMOVED = 10
private const PAD_DOWN = 11
private const PAD_UP = 12
private const AXIS = 13

' a key's USB usage: the first's, and the modifiers' first and the Key it is
private const FIRST_USAGE = 4
private const MODIFIER_USAGE = 224

' a key by its place on a US keyboard, whatever the layout types with it: in USB usage order
enum Key
    a
    b
    c
    d
    e
    f
    g
    h
    i
    j
    k
    l
    m
    n
    o
    p
    q
    r
    s
    t
    u
    v
    w
    x
    y
    z
    one
    two
    three
    four
    five
    six
    seven
    eight
    nine
    zero
    enter
    escape
    backspace
    tab
    space
    minus
    equals
    left_bracket
    right_bracket
    backslash
    hash
    semicolon
    apostrophe
    grave
    comma
    period
    slash
    caps_lock
    f1
    f2
    f3
    f4
    f5
    f6
    f7
    f8
    f9
    f10
    f11
    f12
    print_screen
    scroll_lock
    pause
    insert
    home
    page_up
    delete
    end_key
    page_down
    right
    left
    down
    up
    num_lock
    kp_divide
    kp_multiply
    kp_minus
    kp_plus
    kp_enter
    kp_1
    kp_2
    kp_3
    kp_4
    kp_5
    kp_6
    kp_7
    kp_8
    kp_9
    kp_0
    kp_period
    non_us_backslash
    menu
    left_ctrl
    left_shift
    left_alt
    left_gui
    right_ctrl
    right_shift
    right_alt
    right_gui

    ' its code as INKEY$ gives it unshifted (keys.next()): a character's, 256 + an extended
    ' key's scan code; 0 none
    fn code(self) as int
        let i = int(self)
        if i <= int(Key.z) then return "a"[0] + i
        if i <= int(Key.nine) then return "1"[0] + i - int(Key.one)
        if i >= int(Key.f1) and i <= int(Key.f10) then return 256 + 59 + i - int(Key.f1)
        if i >= int(Key.kp_1) and i <= int(Key.kp_9) then return "1"[0] + i - int(Key.kp_1)
        select case self
            case zero, kp_0
                return "0"[0]
            case enter, kp_enter
                return 13
            case escape
                return 27
            case backspace
                return 8
            case tab
                return 9
            case space
                return " "[0]
            case minus, kp_minus
                return "-"[0]
            case equals
                return "="[0]
            case left_bracket
                return "["[0]
            case right_bracket
                return "]"[0]
            case backslash, non_us_backslash
                return "\\"[0]
            case hash
                return "#"[0]
            case semicolon
                return ";"[0]
            case apostrophe
                return "'"[0]
            case grave
                return "`"[0]
            case comma
                return ","[0]
            case period, kp_period
                return "."[0]
            case slash, kp_divide
                return "/"[0]
            case kp_multiply
                return "*"[0]
            case kp_plus
                return "+"[0]
            case f11
                return 256 + 133
            case f12
                return 256 + 134
            case insert
                return 256 + 82
            case home
                return 256 + 71
            case page_up
                return 256 + 73
            case delete
                return 256 + 83
            case end_key
                return 256 + 79
            case page_down
                return 256 + 81
            case right
                return 256 + 77
            case left
                return 256 + 75
            case down
                return 256 + 80
            case up
                return 256 + 72
            case else
                return 0
        end select
    end fn
end enum

' a mouse button
enum Button
    left
    right
    middle
    x1
    x2
end enum

' a pad's button, as SDL's standard gamepad lays them out: a the bottom face button
enum Pad
    a
    b
    x
    y
    back
    guide
    start
    left_stick
    right_stick
    left_shoulder
    right_shoulder
    dpad_up
    dpad_down
    dpad_left
    dpad_right
end enum

' a pad's axis: the sticks -1 to 1, right and down positive; the triggers 0 to 1
enum Axis
    left_x
    left_y
    right_x
    right_y
    left_trigger
    right_trigger
end enum

enum InputKind
    key_down
    key_up
    key_repeat
    mouse_down
    mouse_up
    wheel
    pad_added
    pad_removed
    pad_down
    pad_up
    axis
end enum

' a change: of key, button, pad_button or axis, as its kind says; pad, a pad's; value, a wheel's
' notches or an axis's; at, when, in seconds of gfx.display.clock()'s clock
type InputEvent
    kind as InputKind
    key as Key
    button as Button
    pad_button as Pad
    axis as Axis
    pad as int
    value as double
    at as double
end type

' each Key, Button, Pad and Axis by its number, as int() gives it: Quickr makes no enum of an int
private var keys = key_list()
private var buttons = button_list()
private var pad_buttons = pad_list()
private var axes = axis_list()

private function key_list() as list[Key]
    var all as list[Key]
    all.push(Key.a)
    all.push(Key.b)
    all.push(Key.c)
    all.push(Key.d)
    all.push(Key.e)
    all.push(Key.f)
    all.push(Key.g)
    all.push(Key.h)
    all.push(Key.i)
    all.push(Key.j)
    all.push(Key.k)
    all.push(Key.l)
    all.push(Key.m)
    all.push(Key.n)
    all.push(Key.o)
    all.push(Key.p)
    all.push(Key.q)
    all.push(Key.r)
    all.push(Key.s)
    all.push(Key.t)
    all.push(Key.u)
    all.push(Key.v)
    all.push(Key.w)
    all.push(Key.x)
    all.push(Key.y)
    all.push(Key.z)
    all.push(Key.one)
    all.push(Key.two)
    all.push(Key.three)
    all.push(Key.four)
    all.push(Key.five)
    all.push(Key.six)
    all.push(Key.seven)
    all.push(Key.eight)
    all.push(Key.nine)
    all.push(Key.zero)
    all.push(Key.enter)
    all.push(Key.escape)
    all.push(Key.backspace)
    all.push(Key.tab)
    all.push(Key.space)
    all.push(Key.minus)
    all.push(Key.equals)
    all.push(Key.left_bracket)
    all.push(Key.right_bracket)
    all.push(Key.backslash)
    all.push(Key.hash)
    all.push(Key.semicolon)
    all.push(Key.apostrophe)
    all.push(Key.grave)
    all.push(Key.comma)
    all.push(Key.period)
    all.push(Key.slash)
    all.push(Key.caps_lock)
    all.push(Key.f1)
    all.push(Key.f2)
    all.push(Key.f3)
    all.push(Key.f4)
    all.push(Key.f5)
    all.push(Key.f6)
    all.push(Key.f7)
    all.push(Key.f8)
    all.push(Key.f9)
    all.push(Key.f10)
    all.push(Key.f11)
    all.push(Key.f12)
    all.push(Key.print_screen)
    all.push(Key.scroll_lock)
    all.push(Key.pause)
    all.push(Key.insert)
    all.push(Key.home)
    all.push(Key.page_up)
    all.push(Key.delete)
    all.push(Key.end_key)
    all.push(Key.page_down)
    all.push(Key.right)
    all.push(Key.left)
    all.push(Key.down)
    all.push(Key.up)
    all.push(Key.num_lock)
    all.push(Key.kp_divide)
    all.push(Key.kp_multiply)
    all.push(Key.kp_minus)
    all.push(Key.kp_plus)
    all.push(Key.kp_enter)
    all.push(Key.kp_1)
    all.push(Key.kp_2)
    all.push(Key.kp_3)
    all.push(Key.kp_4)
    all.push(Key.kp_5)
    all.push(Key.kp_6)
    all.push(Key.kp_7)
    all.push(Key.kp_8)
    all.push(Key.kp_9)
    all.push(Key.kp_0)
    all.push(Key.kp_period)
    all.push(Key.non_us_backslash)
    all.push(Key.menu)
    all.push(Key.left_ctrl)
    all.push(Key.left_shift)
    all.push(Key.left_alt)
    all.push(Key.left_gui)
    all.push(Key.right_ctrl)
    all.push(Key.right_shift)
    all.push(Key.right_alt)
    all.push(Key.right_gui)
    return all
end function

private function button_list() as list[Button]
    var all as list[Button]
    all.push(Button.left)
    all.push(Button.right)
    all.push(Button.middle)
    all.push(Button.x1)
    all.push(Button.x2)
    return all
end function

private function pad_list() as list[Pad]
    var all as list[Pad]
    all.push(Pad.a)
    all.push(Pad.b)
    all.push(Pad.x)
    all.push(Pad.y)
    all.push(Pad.back)
    all.push(Pad.guide)
    all.push(Pad.start)
    all.push(Pad.left_stick)
    all.push(Pad.right_stick)
    all.push(Pad.left_shoulder)
    all.push(Pad.right_shoulder)
    all.push(Pad.dpad_up)
    all.push(Pad.dpad_down)
    all.push(Pad.dpad_left)
    all.push(Pad.dpad_right)
    return all
end function

private function axis_list() as list[Axis]
    var all as list[Axis]
    all.push(Axis.left_x)
    all.push(Axis.left_y)
    all.push(Axis.right_x)
    all.push(Axis.right_y)
    all.push(Axis.left_trigger)
    all.push(Axis.right_trigger)
    return all
end function

' a set of keys or buttons, the keys the most: each down now, and the update it last went down
' and came up in
private const HELD_MOST = 106
private type Held
    down as bool[HELD_MOST]
    went_down as int[HELD_MOST]
    came_up as int[HELD_MOST]

    fn press(mut self, i as int)
        self.down[i] = true
        self.went_down[i] = updates
    end fn

    fn release(mut self, i as int)
        self.down[i] = false
        self.came_up[i] = updates
    end fn
end type

private type PadState
    on as bool
    held as Held
    axes as double[6]
end type

' this update's number: from 1, so a Held's 0 is never
private var updates = 1
private var key_state as Held
private var mouse_state as Held
private var pad_states as list[PadState]
private var mouse_at_x = 0
private var mouse_at_y = 0
private var notches = 0.0
private var typed_text = ""
' this update's events: the first frame_n, the next read at frame_at
private var frame as list[InputEvent]
private var frame_n = 0
private var frame_at = 0

' every change since the last update taken: the state the rest read till the next
function update()
    updates += 1
    notches = 0
    typed_text = ""
    frame_n = 0
    frame_at = 0
    input_poll()
    var kind = input_take()
    while kind > 0
        take(kind)
        kind = input_take()
    wend
end function

' the platform's event of kind taken into the state, a change kept for next()
private function take(kind as int)
    let code = input_code()
    var e as InputEvent
    e.at = input_at()
    e.pad = input_pad()
    select case kind
        case KEY_DOWN, KEY_UP, KEY_REPEAT
            let i = key_index(code)
            if i < 0 then return
            e.key = keys[i]
            if kind = KEY_DOWN then
                e.kind = InputKind.key_down
                key_state.press(i)
            elseif kind = KEY_UP then
                e.kind = InputKind.key_up
                key_state.release(i)
            else
                e.kind = InputKind.key_repeat
            end if
        case TEXT
            typed_text += text.chr(code)
            return
        case MOUSE_MOVE
            mouse_at_x = input_x()
            mouse_at_y = input_y()
            return
        case MOUSE_DOWN, MOUSE_UP
            if code >= len(buttons) then return
            mouse_at_x = input_x()
            mouse_at_y = input_y()
            e.button = buttons[code]
            if kind = MOUSE_DOWN then
                e.kind = InputKind.mouse_down
                mouse_state.press(code)
            else
                e.kind = InputKind.mouse_up
                mouse_state.release(code)
            end if
        case WHEEL
            e.kind = InputKind.wheel
            e.value = input_value()
            notches += e.value
        case PAD_ADDED, PAD_REMOVED
            var off as PadState
            while len(pad_states) <= e.pad
                pad_states.push(off)
            wend
            pad_states[e.pad] = off
            pad_states[e.pad].on = kind = PAD_ADDED
            e.kind = InputKind.pad_added if kind = PAD_ADDED else InputKind.pad_removed
        case PAD_DOWN, PAD_UP
            if not pad_on(e.pad) or code >= len(pad_buttons) then return
            e.pad_button = pad_buttons[code]
            if kind = PAD_DOWN then
                e.kind = InputKind.pad_down
                pad_states[e.pad].held.press(code)
            else
                e.kind = InputKind.pad_up
                pad_states[e.pad].held.release(code)
            end if
        case AXIS
            if not pad_on(e.pad) or code >= len(axes) then return
            e.kind = InputKind.axis
            e.axis = axes[code]
            e.value = input_value()
            pad_states[e.pad].axes[code] = e.value
        case else
            return
    end select
    keep(e)
end function

' a key's place in keys by its USB usage; -1 none
private function key_index(usage as int) as int
    if usage >= FIRST_USAGE and usage < FIRST_USAGE + int(Key.left_ctrl) then
        return usage - FIRST_USAGE
    end if
    let modifier = usage - MODIFIER_USAGE
    if modifier >= 0 and modifier <= int(Key.right_gui) - int(Key.left_ctrl) then
        return int(Key.left_ctrl) + modifier
    end if
    return -1
end function

private function keep(e as InputEvent)
    if frame_n < len(frame) then
        frame[frame_n] = e
    else
        frame.push(e)
    end if
    frame_n += 1
end function

' this update's next change into e, in the order they came; false: none left
function next(mut e as InputEvent) as bool
    if frame_at >= frame_n then return false
    e = frame[frame_at]
    frame_at += 1
    return true
end function

' k held now
function key_down(k as Key) as bool
    return key_state.down[int(k)]
end function

' k went down since the last update
function key_pressed(k as Key) as bool
    return key_state.went_down[int(k)] = updates
end function

' k came up since the last update
function key_released(k as Key) as bool
    return key_state.came_up[int(k)] = updates
end function

' the text typed since the last update, as the layout spells it
function typed() as string
    return typed_text
end function

' the mouse's pixel
function mouse_x() as int
    return mouse_at_x
end function

function mouse_y() as int
    return mouse_at_y
end function

' the wheel's notches since the last update, up positive
function wheel() as double
    return notches
end function

function mouse_down(b as Button) as bool
    return mouse_state.down[int(b)]
end function

function mouse_pressed(b as Button) as bool
    return mouse_state.went_down[int(b)] = updates
end function

function mouse_released(b as Button) as bool
    return mouse_state.came_up[int(b)] = updates
end function

' the pads' slots, from 0: one past the last added; a slot left empty has nothing down
function pads() as int
    var n = len(pad_states)
    while n > 0 and not pad_states[n - 1].on
        n -= 1
    wend
    return n
end function

private function pad_on(p as int) as bool
    return p >= 0 and p < len(pad_states) and pad_states[p].on
end function

function pad_down(p as int, b as Pad) as bool
    return pad_on(p) and pad_states[p].held.down[int(b)]
end function

function pad_pressed(p as int, b as Pad) as bool
    return pad_on(p) and pad_states[p].held.went_down[int(b)] = updates
end function

function pad_released(p as int, b as Pad) as bool
    return pad_on(p) and pad_states[p].held.came_up[int(b)] = updates
end function

' a pad's axis: a stick's -1 to 1, a trigger's 0 to 1; 0 with no pad there
function axis(p as int, a as Axis) as double
    if not pad_on(p) then return 0
    return pad_states[p].axes[int(a)]
end function
