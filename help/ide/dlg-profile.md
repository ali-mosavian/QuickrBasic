# Profile Dialog
keys: Profile Dialog

Opened by [Profile Command](Profile Command).

See also [dialog boxes](dialog boxes).

## Details
The line on top gives the samples, the time they cover and how far
apart they were. Each row is a procedure, the module's code as
(module):

    Self    the time in its own lines
    Total   the time with the procedures it called

Each is in milliseconds and as a share of the whole. A call into an
extension, or a wait for a key, counts for the procedure that made it.

    Go To           show the procedure chosen
    Calls...        its callers and callees
    Sort by Total   order by Total, or back by Self
    Cancel          leave

Calls... opens the [Calls Dialog](Calls Dialog).

## Example
    Alt+V, R       the box opens, the slowest by Self first
    Alt+T          sort by Total
    Enter          go to the procedure chosen
