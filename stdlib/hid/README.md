# hid

The keyboard, the mouse and the pads for QuickrBasic programs. It is a native extension, `hid.qbx`,
so QBasic and Quickr programs import it alike.

```basic
import hid
dim e as hid.HidEvent
do
    hid.update
    do while hid.poll(e)
        if e.kind = hid.EVENT_KEY_DOWN then print "down"; e.code
    loop
    if hid.key_down(hid.KEY_LEFT_ARROW) then x = x - 1
loop until hid.key_pressed(hid.KEY_ESCAPE)
```

`update` takes every change since the last into the state the rest read, and `poll` gives those
changes in order: none is lost between two updates. A key is its USB HID usage, its place on a US
keyboard whatever the layout types with it. The interface, with a docstring for each procedure, is
[src/hid.bas](src/hid.bas).

The host gives the changes (`src/qx/qx.h`'s `input_poll` and `input_next`, minor 9): SDL's events,
the page's, and on DOS its own INT 9 handler's and INT 33h's mouse. DOS has no pads.

`tests/hid_test.c` calls the entries over the host's scripted input; `tests/host/hid.sh` runs BASIC
programs through `hid.qbx`; `tools/mac_test.py`, `tools/wasm/hid_test.mjs` and `tools/hid_test.py`
check the Mac's window, the page and DOS.
