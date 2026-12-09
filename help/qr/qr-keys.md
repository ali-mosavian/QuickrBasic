# keys Module
keys: ~quickr keys, ~quickr keys.next, ~quickr keys.pressed, ~quickr keys.down, ~quickr keys.Mouse, ~quickr keys.mouse, ~quickr keys.clicked

The keyboard, as INKEY$ reads it and as input holds it, and the
mouse, as PEN does.

    next() as int                  the next key's code, 0 none waiting
    pressed(k as Key) as bool      k pressed since the last pressed(k)
    down(k as Key) as bool         k held now
    k.code() as int                k's code, as next() gives it
    mouse() as Mouse               its pixel x, y; left, right down
    clicked(right = false) as bool a button pressed since the last look

See also [Quickr](quickr index), [input](quickr input)

## Details
Key is input's. down(k) is input.key_down(k) after an input.update():
a program that updates input itself asks input.

## Example
    option dialect quickr
    import keys
    from input import Key
    while not keys.pressed(Key.escape)
        if keys.down(Key.left) then print "left"
    wend
