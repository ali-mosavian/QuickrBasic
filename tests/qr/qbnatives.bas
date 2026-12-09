' A QBasic program calls stdlib natives as it calls any Quickr
' fn: a native had no procedure, and each call was Parameter
' type mismatch.
IMPORT math
IMPORT text
IMPORT time
IMPORT snd
PRINT math.sqrt(16); math.atan2(0, 1)
PRINT text.upper("ab"); text.find("abc", "c")
PRINT time.ticks >= 0
OPEN "qbnat.raw" FOR OUTPUT AS #1
PRINT #1, STRING$(100, 128);
CLOSE #1
s& = snd.sample_raw("qbnat.raw", 0, 100, 8000, 8, 1)
v& = snd.voice_new
PRINT s&; snd.sample_frames(s&); v&
snd.voice_play v&, s&
PRINT snd.voice_playing(v&)
snd.voice_free v&
snd.sample_free s&
KILL "qbnat.raw"
