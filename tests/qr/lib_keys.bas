option dialect quickr
' keys: codes; nothing waits headless, and no mouse
import keys
import hid
print keys.code(hid.KEY_ESCAPE); " "; keys.code(hid.KEY_UP_ARROW); " "; keys.code(hid.KEY_Q); " "; keys.code(hid.KEY_SPACE); " "; hid.KEY_Q
print keys.next(); " "; keys.pressed(hid.KEY_B); " "; keys.down(hid.KEY_Z)
let m = keys.mouse()
print m.x; " "; m.y; " "; m.left; " "; m.right; " "; keys.clicked()
