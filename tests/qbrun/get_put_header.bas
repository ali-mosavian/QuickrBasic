' GET's image starts with its width in bits and its height, 2-byte words low byte first: the program
' reads and changes them. On a big-endian host the runtime's words were left in host order.
DEFINT A-Z
DIM a(40)
SCREEN 13
LINE (0, 0)-(3, 2), 5, BF
GET (0, 0)-(3, 2), a
PRINT a(0) AND &HFFFF&; a(0) \ 65536; PEEK(VARPTR(a(0))); PEEK(VARPTR(a(0)) + 2)
a(0) = 32 + 65536 * 1 ' one row
PUT (10, 10), a
PRINT POINT(10, 10); POINT(10, 11)
SCREEN 0
