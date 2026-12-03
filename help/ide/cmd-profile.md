# Profile On Command
keys: Profile On Command

Debug, Profile On

Toggles profiling, shown with a bullet.

See also [Profile Command](Profile Command), [Debug Menu](Debug Menu).

## Details
While on, each run is sampled thousands of times a second: where it
is, and which SUBs and FUNCTIONs called it there. Start begins a new
profile; Continue adds to it. The program runs at nearly full speed.

## Example
    Alt+D, P       Profile On: a bullet appears
    Shift+F5       the program runs, sampled
    Alt+V, R       the Profile box shows where the time went
