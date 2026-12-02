' CHARLIE's clock on a 72 Hz screen, its first two frames
' read as no time, as the loop's start and a flip without a
' draw can: it took every frame after for a stall, a frame
' for no time, and stepped six at once each tenth of a
' second, drawing 9 frames a second, not 60.
defint A-Z
option explicit

from engine.clock import Clock, Pace, Steps, STEPT

dim c as Clock, f as integer, drawn as integer

c.span = STEPT

for f = 1 to 720
    if f <= 2 then
        Pace 0, c
    else
        Pace 1 / 72, c
    end if

    if Steps%(c) then
        drawn = drawn + 1
    end if
next

print "drawn a second:"; cint(drawn / 10)
