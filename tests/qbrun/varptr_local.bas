' A local's and a parameter's bytes, through VARPTR: on a big-endian host the frame read in host order
' disagreed with PEEK.
DECLARE SUB Probe (n AS LONG)
CALL Probe(305419896)
SUB Probe (n AS LONG)
  DIM k AS LONG
  k = 287454020
  PRINT HEX$(PEEK(VARPTR(k))); HEX$(PEEK(VARPTR(k) + 1)); " ";
  PRINT HEX$(PEEK(VARPTR(n))); HEX$(PEEK(VARPTR(n) + 1))
  POKE VARPTR(k), &H99
  PRINT HEX$(k)
END SUB
