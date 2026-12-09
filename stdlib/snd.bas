option dialect quickr
' snd: samples read from files, and voices of the program's own that play them through PLAY's synthesizer
' (docs/sound.md). A sample or voice is a number; a voice's volume and pan are PLAY's V and S, with hundredths.

' a WAV file's sample, 8-bit or 16-bit PCM, mono or stereo
native function sample_load(file as string) as int
' bytes of file from offset: frames of bits 8 (unsigned) or 16 (signed), of 1 or 2 channels, rate a second
native function sample_raw(file as string, offset as int, bytes as int, rate as int, bits as int, channels as int) as int
' the sample gone, its voices cut
native function sample_free(s as int)
native function sample_frames(s as int) as int

' a voice, silent: volume 15, pan 8, once
native function voice_new() as int
' it sounds on to its silence, then is gone
native function voice_free(v as int)
' sample s from its start, at the rate set; stopped, it releases
native function voice_play(v as int, s as int)
native function voice_stop(v as int)
native function voice_set_volume(v as int, volume as double)
native function voice_set_pan(v as int, pan as double)
' frames a second; 0, as a new voice's, the sample's own
native function voice_set_rate(v as int, hertz as double)
' from its end it plays on from its start
native function voice_set_loop(v as int, on as bool)
' the frame it is at, as last heard
native function voice_position(v as int) as int
native function voice_set_position(v as int, frame as int)
native function voice_playing(v as int) as bool
