option dialect quickr
' snd: a raw slice and a WAV file's samples, a voice's numbering, settings and position
import fs
import snd
import text

' n as `bytes` little-endian bytes
function le(n as int, bytes as int) as string
    var s = ""
    var v = n
    for i = 1 to bytes
        s = s + text.chr(v mod 256)
        v = v div 256
    next
    return s
end function

var frames = ""
for i = 0 to 99
    frames = frames + le(i * 300, 2)
next
print fs.write_text("libsnd.raw", "head" + frames) is Error
let r = snd.sample_raw("libsnd.raw", 4, 200, 22050, 16, 1)
print r; " "; snd.sample_frames(r)
let fmt = le(1, 2) + le(2, 2) + le(11025, 4) + le(44100, 4) + le(4, 2) + le(16, 2)
let wav = "RIFF" + le(36 + 200, 4) + "WAVEfmt " + le(16, 4) + fmt + "data" + le(200, 4) + frames
print fs.write_text("libsnd.wav", wav) is Error
let w = snd.sample_load("libsnd.wav")
print w; " "; snd.sample_frames(w)
let v = snd.voice_new()
let u = snd.voice_new()
print v; " "; u
snd.voice_play(v, r)
print snd.voice_playing(v)
snd.voice_set_volume(v, 7.5)
snd.voice_set_pan(v, 3.25)
snd.voice_set_rate(v, 11025)
snd.voice_set_loop(v, true)
snd.voice_set_position(v, 40)
print snd.voice_position(v)
snd.voice_stop(v)
print snd.voice_playing(v)
snd.voice_free(v)
print snd.voice_new()
snd.sample_free(r)
print snd.sample_frames(r); " "; snd.sample_raw("libsnd.raw", 0, 8, 8000, 8, 2)
