# Profile Dialog
keys: Profile Dialog

Opened by [Profile Command](Profile Command).

See also [dialog boxes](dialog boxes).

## Details
The line on top gives the samples, the time they cover and how far
apart they were. The list is a tree of call paths: the module's code
as (module), under it each procedure it called, under that each one
that procedure called. A row's times are that path's:

    Calls   the calls made along the path, counted
    Total   the time with the procedures it called
    Self    the time in its own lines

Each is in milliseconds and as a share of the whole. A native call is
a row of its own under the procedure that made it: a graphics or sound
statement (line, put, play), a statement or function the runtime does
(timer, sleep, input), or an extension's procedure. A procedure calling
itself is one row, marked (recursive).

    Right, +        open the row, or go to its first row under it
    Left, -         close the row, or go to the row it is under
    *               open every row

Callers First turns the tree over: each procedure by the time in its
own lines, and under it the procedures that time was called from.

    Go To           show the procedure chosen
    Expand All      open every row
    Callers First   the tree turned over, or back
    Cancel          leave

## Example
    Alt+V, R       the box opens on the module's calls
    *              every path shown
    Enter          go to the procedure chosen
