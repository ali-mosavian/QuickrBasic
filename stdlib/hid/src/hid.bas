' :::::::::::
' hid: the keyboard, the mouse and the pads.
'
'     update takes every change since the last into the
'     state the rest read, which holds still till the
'     next, and poll gives those changes in order. None
'     is lost between two updates, however many come.
'     A key held repeats as the platform repeats it: an
'     EVENT_KEY_REPEAT, never a second EVENT_KEY_DOWN,
'     and no change of state. DOS has no pads.
' :::::::::::

' A key: its USB HID usage, its place on a US keyboard
' whatever the layout types with it.
const KEY_A = 4
const KEY_B = 5
const KEY_C = 6
const KEY_D = 7
const KEY_E = 8
const KEY_F = 9
const KEY_G = 10
const KEY_H = 11
const KEY_I = 12
const KEY_J = 13
const KEY_K = 14
const KEY_L = 15
const KEY_M = 16
const KEY_N = 17
const KEY_O = 18
const KEY_P = 19
const KEY_Q = 20
const KEY_R = 21
const KEY_S = 22
const KEY_T = 23
const KEY_U = 24
const KEY_V = 25
const KEY_W = 26
const KEY_X = 27
const KEY_Y = 28
const KEY_Z = 29
const KEY_1 = 30
const KEY_2 = 31
const KEY_3 = 32
const KEY_4 = 33
const KEY_5 = 34
const KEY_6 = 35
const KEY_7 = 36
const KEY_8 = 37
const KEY_9 = 38
const KEY_0 = 39
const KEY_ENTER = 40
const KEY_ESCAPE = 41
const KEY_BACKSPACE = 42
const KEY_TAB = 43
const KEY_SPACE = 44
const KEY_MINUS = 45
const KEY_EQUALS = 46
const KEY_LEFT_BRACKET = 47
const KEY_RIGHT_BRACKET = 48
const KEY_BACKSLASH = 49
const KEY_HASH = 50
const KEY_SEMICOLON = 51
const KEY_APOSTROPHE = 52
const KEY_GRAVE = 53
const KEY_COMMA = 54
const KEY_PERIOD = 55
const KEY_SLASH = 56
const KEY_CAPS_LOCK = 57
const KEY_F1 = 58
const KEY_F2 = 59
const KEY_F3 = 60
const KEY_F4 = 61
const KEY_F5 = 62
const KEY_F6 = 63
const KEY_F7 = 64
const KEY_F8 = 65
const KEY_F9 = 66
const KEY_F10 = 67
const KEY_F11 = 68
const KEY_F12 = 69
const KEY_PRINT_SCREEN = 70
const KEY_SCROLL_LOCK = 71
const KEY_PAUSE = 72
const KEY_INSERT = 73
const KEY_HOME = 74
const KEY_PAGE_UP = 75
const KEY_DELETE = 76
const KEY_END = 77
const KEY_PAGE_DOWN = 78
const KEY_RIGHT_ARROW = 79
const KEY_LEFT_ARROW = 80
const KEY_DOWN_ARROW = 81
const KEY_UP_ARROW = 82
const KEY_NUM_LOCK = 83
const KEY_KP_DIVIDE = 84
const KEY_KP_MULTIPLY = 85
const KEY_KP_MINUS = 86
const KEY_KP_PLUS = 87
const KEY_KP_ENTER = 88
const KEY_KP_1 = 89
const KEY_KP_2 = 90
const KEY_KP_3 = 91
const KEY_KP_4 = 92
const KEY_KP_5 = 93
const KEY_KP_6 = 94
const KEY_KP_7 = 95
const KEY_KP_8 = 96
const KEY_KP_9 = 97
const KEY_KP_0 = 98
const KEY_KP_PERIOD = 99
const KEY_NON_US_BACKSLASH = 100
const KEY_MENU = 101
const KEY_LEFT_CTRL = 224
const KEY_LEFT_SHIFT = 225
const KEY_LEFT_ALT = 226
const KEY_LEFT_GUI = 227
const KEY_RIGHT_CTRL = 228
const KEY_RIGHT_SHIFT = 229
const KEY_RIGHT_ALT = 230
const KEY_RIGHT_GUI = 231

' A mouse button.
const BUTTON_LEFT = 0
const BUTTON_RIGHT = 1
const BUTTON_MIDDLE = 2
const BUTTON_X1 = 3
const BUTTON_X2 = 4

' A pad's button, as SDL's standard gamepad lays them out:
' PAD_A is the bottom face button.
const PAD_A = 0
const PAD_B = 1
const PAD_X = 2
const PAD_Y = 3
const PAD_BACK = 4
const PAD_GUIDE = 5
const PAD_START = 6
const PAD_LEFT_STICK = 7
const PAD_RIGHT_STICK = 8
const PAD_LEFT_SHOULDER = 9
const PAD_RIGHT_SHOULDER = 10
const PAD_DPAD_UP = 11
const PAD_DPAD_DOWN = 12
const PAD_DPAD_LEFT = 13
const PAD_DPAD_RIGHT = 14

' A pad's axis: a stick's -1 to 1, right and down
' positive; a trigger's 0 to 1.
const AXIS_LEFT_X = 0
const AXIS_LEFT_Y = 1
const AXIS_RIGHT_X = 2
const AXIS_RIGHT_Y = 3
const AXIS_LEFT_TRIGGER = 4
const AXIS_RIGHT_TRIGGER = 5

' HidEvent.kind
const EVENT_KEY_DOWN = 1
const EVENT_KEY_UP = 2
const EVENT_KEY_REPEAT = 3
const EVENT_MOUSE_DOWN = 6
const EVENT_MOUSE_UP = 7
const EVENT_WHEEL = 8
const EVENT_PAD_ADDED = 9
const EVENT_PAD_REMOVED = 10
const EVENT_PAD_DOWN = 11
const EVENT_PAD_UP = 12
const EVENT_AXIS = 13

' :::::::::::
' A change.
'
'     Attributes:
'       kind:
'         EVENT_*.
'       code:
'         The KEY_*, BUTTON_*, PAD_* or AXIS_* that
'         changed, as kind says.
'       pad:
'         A pad's slot.
'       value:
'         A wheel's notches, up positive; an axis's.
'       at:
'         When, in seconds of gfx.display.clock's clock.
' :::::::::::
type HidEvent
    kind as integer
    code as integer
    pad as integer
    value as single
    at as double
end type

' :::::::::::
' Takes every change since the last update: call it
' once a frame.
' :::::::::::
declare sub update cdecl ()

' :::::::::::
' Takes this update's next change.
'
'     Args:
'       e:
'         Set to it.
'
'     Returns:
'       Its kind; 0 when none is left.
' :::::::::::
declare function poll cdecl (e as HidEvent) as integer

' :::::::::::
' Whether a key is held now.
'
'     Args:
'       k:
'         KEY_*.
'
'     Returns:
'       -1 held, 0 not.
'
'     Raises:
'       Illegal function call: k not 0 to 255.
' :::::::::::
declare function key_down cdecl (byval k as integer) as integer

' :::::::::::
' Whether a key went down, as key_down, at this update.
' :::::::::::
declare function key_pressed cdecl (byval k as integer) as integer

' :::::::::::
' Whether a key came up, as key_down, at this update.
' :::::::::::
declare function key_released cdecl (byval k as integer) as integer

' :::::::::::
' The text typed since the last update, as the layout
' spells it.
' :::::::::::
declare function typed cdecl () as string

' :::::::::::
' The mouse's pixel on the screen shown.
' :::::::::::
declare function mouse_x cdecl () as integer
declare function mouse_y cdecl () as integer

' :::::::::::
' The wheel's notches since the last update, up positive.
' :::::::::::
declare function wheel cdecl () as single

' :::::::::::
' Whether a mouse button is held now, went down or came
' up at this update, as key_down.
'
'     Args:
'       b:
'         BUTTON_*.
'
'     Raises:
'       Illegal function call: no such button.
' :::::::::::
declare function mouse_down cdecl (byval b as integer) as integer
declare function mouse_pressed cdecl (byval b as integer) as integer
declare function mouse_released cdecl (byval b as integer) as integer

' :::::::::::
' The pads' slots: one past the last pad's. A slot left
' empty has nothing down.
' :::::::::::
declare function pads cdecl () as integer

' :::::::::::
' Whether a pad's button is held now, went down or came
' up at this update, as key_down.
'
'     Args:
'       p:
'         The pad's slot, from 0.
'       b:
'         PAD_*.
'
'     Returns:
'       0 with no pad at p.
'
'     Raises:
'       Illegal function call: no such button.
' :::::::::::
declare function pad_down cdecl ( _
    byval p as integer, _
    byval b as integer _
) as integer
declare function pad_pressed cdecl ( _
    byval p as integer, _
    byval b as integer _
) as integer
declare function pad_released cdecl ( _
    byval p as integer, _
    byval b as integer _
) as integer

' :::::::::::
' A pad's axis now.
'
'     Args:
'       p:
'         The pad's slot, from 0.
'       a:
'         AXIS_*.
'
'     Returns:
'       A stick's -1 to 1, a trigger's 0 to 1; 0 with no
'       pad at p.
'
'     Raises:
'       Illegal function call: no such axis.
' :::::::::::
declare function axis cdecl ( _
    byval p as integer, _
    byval a as integer _
) as single
