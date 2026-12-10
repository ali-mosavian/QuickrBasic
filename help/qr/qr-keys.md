# keys Module
keys: ~quickr keys, ~quickr keys.code, ~quickr keys.next, ~quickr keys.pressed, ~quickr keys.down, ~quickr keys.Mouse, ~quickr keys.mouse, ~quickr keys.clicked

The keyboard, as INKEY$ reads it and as hid holds it, and the
mouse, as PEN does.

    next() as int                  the next key's code, 0 none waiting
    pressed(k as int) as bool      k pressed since the last pressed(k)
    down(k as int) as bool         k held now
    code(k as int) as int          k's code, as next() gives it
    mouse() as Mouse               its pixel x, y; left, right down
    clicked(right = false) as bool a button pressed since the last look

See also [Quickr](quickr index), [time](quickr time)

## Details
A key k is hid's: hid.KEY_A and the rest, its place on a US
keyboard. down(k) is hid.key_down(k) after a hid.update(): a
program that updates hid itself asks hid.

## Example
    option dialect quickr
    import keys
    import hid
    while not keys.pressed(hid.KEY_ESCAPE)
        if keys.down(hid.KEY_LEFT_ARROW) then print "left"
    wend
