# input Module
keys: ~quickr input, ~quickr input.update, ~quickr input.key_down, ~quickr input.key_pressed, ~quickr input.key_released, ~quickr input.typed, ~quickr input.mouse_x, ~quickr input.mouse_y, ~quickr input.wheel, ~quickr input.mouse_down, ~quickr input.mouse_pressed, ~quickr input.mouse_released, ~quickr input.pads, ~quickr input.pad_down, ~quickr input.pad_pressed, ~quickr input.pad_released, ~quickr input.axis, ~quickr input.next, ~quickr input.Key, ~quickr input.Button, ~quickr input.Pad, ~quickr input.Axis, ~quickr input.InputEvent, ~quickr input.InputKind

The keys by their place, the mouse and the pads, each change kept.

    update()                       takes the changes since the last
    key_down(k as Key) as bool     k held now
    key_pressed(k), key_released(k) k went down, came up, this update
    typed() as string              the text typed, as the layout spells it
    mouse_x(), mouse_y() as int    the mouse's pixel
    wheel() as double              notches since the last update, up +
    mouse_down(b as Button)        and mouse_pressed, mouse_released
    pads() as int                  one past the last pad's slot
    pad_down(p, b as Pad)          and pad_pressed, pad_released
    axis(p, a as Axis) as double   a stick -1 to 1, a trigger 0 to 1
    next(mut e as InputEvent) as bool  this update's changes, in order

See also [Quickr](quickr index), [keys](quickr keys)

## Details
Call update() once a frame: the rest read what it took, and hold
still till the next. Nothing is lost between two updates.

A Key is a key's place on a US keyboard, whatever the layout types
with it. A key held repeats as the platform repeats it: an event of
kind key_repeat, never a second key_down. Pad buttons are SDL's
standard gamepad's: Pad.a is the bottom face button. DOS has no pads.

## Example
    option dialect quickr
    import input
    from input import Key
    while not input.key_pressed(Key.escape)
        input.update()
        if input.key_down(Key.left) then print "left"
    wend
