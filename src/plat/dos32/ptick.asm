; The tick (INT 1Ch) for pclk and pkey (plat/pclk.h, plat/pkey.h), the profiler's sampling (IRQ8),
; and the I/O ports and SYS for psys (plat/psys.h).
;
; # How it works
; The handler runs no C: it ORs pclk's bit into its flag and, with traps set, takes a trapped key
; at the BIOS buffer's head, as the asm's ev_tick.
;
; The sampling is the CMOS clock's periodic interrupt at 8192 Hz, which leaves the timer chip, the
; BIOS count and pclk_us alone. Its handler counts the period, ORs the bit, and acknowledges the
; clock (register C) and both PICs itself, not chaining: the BIOS's INT 15h waits do not run
; meanwhile. ptick_rtc_off puts
; registers A and B, IRQ8's mask and INT 70h back.
        .386
        .model  flat
        public  _ptick_flag, _ptick_bit, _ptick_kflag, _ptick_kbit, _ptick_traps
        public  _ptick_hook, _ptick_unhook, _pkey_taken
        public  _ptick_sflag, _ptick_sbit, _ptick_scount, _ptick_rtc_on, _ptick_rtc_off
        public  _psys_inp, _psys_outp, _psys_call
        .data
_ptick_flag  dd 0                       ; pclk_init's flag, 0 none
_ptick_kflag dd 0                       ; pkey_init's
_ptick_bit   db 0
_ptick_kbit  db 0
_ptick_traps db 64 dup(0)               ; PkeyTrap by slot: scan, shift (FFh any)
taken   dd      0                       ; the slots taken, bit n slot n
oldvec  df      0                       ; the vector replaced, 0 none
dsv     dw      0                       ; DS, for the handlers
_ptick_sflag dd 0                       ; pclk_sample's flag, 0 none
_ptick_sbit  db 0
_ptick_scount dd 0                      ; the periods so far
rtcvec  df      0                       ; INT 70h's vector replaced, 0 none
rtca    db      0                       ; the clock's registers A and B before
rtcb    db      0
mask2   db      0                       ; the second PIC's mask before
RTC_RATE equ    3                       ; register A's rate: 32768 >> (3 - 1), 8192 Hz
        .code

; ptick_hook: the handler in. ptick_unhook: the old one back.
_ptick_hook:
        push    ebx
        cmp     word ptr [oldvec+4],0
        jne     @F
        mov     [dsv],ds
        mov     ax,0204h
        mov     bl,1Ch
        int     31h
        mov     dword ptr [oldvec],edx
        mov     word ptr [oldvec+4],cx
        mov     ax,0205h
        mov     bl,1Ch
        mov     cx,cs
        mov     edx,offset tick
        int     31h
@@:
        pop     ebx
        ret
_ptick_unhook:
        push    ebx
        cmp     word ptr [oldvec+4],0
        je      @F
        mov     ax,0205h
        mov     bl,1Ch
        mov     edx,dword ptr [oldvec]
        mov     cx,word ptr [oldvec+4]
        int     31h
        mov     word ptr [oldvec+4],0
@@:
        pop     ebx
        ret

tick:
        push    ds
        pushad
        mov     ds,cs:[dsv]
        mov     eax,[_ptick_flag]
        test    eax,eax
        jz      @F
        mov     cl,[_ptick_bit]
        or      [eax],cl
@@:
        cmp     [_ptick_kflag],0
        je      @tk_x
        movzx   esi,word ptr ds:[41Ah]  ; the buffer's head
        cmp     si,ds:[41Ch]
        je      @tk_x
        mov     dl,ds:[esi+401h]        ; its scan code
        mov     dh,ds:[417h]            ; the shift flags
        and     dh,0Fh
        mov     ecx,1
@tk_l:
        mov     al,[_ptick_traps+ecx*2]
        test    al,al
        jz      @tk_n
        cmp     al,dl
        jne     @tk_n
        mov     al,[_ptick_traps+ecx*2+1]
        cmp     al,0FFh
        je      @tk_y
        and     al,0Fh
        cmp     al,dh
        je      @tk_y
@tk_n:
        inc     ecx
        cmp     ecx,31
        jbe     @tk_l
        jmp     @tk_x
@tk_y:
        add     esi,2                   ; taken from the buffer
        cmp     si,ds:[482h]
        jb      @F
        mov     si,ds:[480h]
@@:
        mov     ds:[41Ah],si
        bts     [taken],ecx
        mov     eax,[_ptick_kflag]
        mov     cl,[_ptick_kbit]
        or      [eax],cl
@tk_x:
        popad
        pop     ds
        jmp     fword ptr cs:[oldvec]

; CMOS register al read to al; NMI off meanwhile (bit 7).
cmos_rd:
        or      al,80h
        out     70h,al
        in      al,71h
        ret
; CMOS register al set to ah.
cmos_wr:
        or      al,80h
        out     70h,al
        mov     al,ah
        out     71h,al
        ret

; ptick_rtc_on: the sampling on, IRQ8 handled. ptick_rtc_off: as before.
_ptick_rtc_on:
        push    ebx
        cmp     word ptr [rtcvec+4],0
        jne     @rt_on_x
        mov     [dsv],ds
        mov     ax,0204h
        mov     bl,70h
        int     31h
        mov     dword ptr [rtcvec],edx
        mov     word ptr [rtcvec+4],cx
        mov     ax,0205h
        mov     bl,70h
        mov     cx,cs
        mov     edx,offset rtc
        int     31h
        cli
        mov     al,0Ah
        call    cmos_rd
        mov     [rtca],al
        and     al,0F0h
        or      al,RTC_RATE
        mov     ah,al
        mov     al,0Ah
        call    cmos_wr
        mov     al,0Bh
        call    cmos_rd
        mov     [rtcb],al
        or      al,40h                  ; PIE: the periodic interrupt
        mov     ah,al
        mov     al,0Bh
        call    cmos_wr
        mov     al,0Ch                  ; one pending, read away
        call    cmos_rd
        mov     al,0Dh                  ; NMI back on
        out     70h,al
        in      al,71h
        in      al,0A1h
        mov     [mask2],al
        and     al,0FEh                 ; IRQ8
        out     0A1h,al
        in      al,21h
        and     al,0FBh                 ; IRQ2, the second PIC's
        out     21h,al
        sti
@rt_on_x:
        pop     ebx
        ret
_ptick_rtc_off:
        push    ebx
        cmp     word ptr [rtcvec+4],0
        je      @rt_off_x
        cli
        mov     ah,[rtcb]
        mov     al,0Bh
        call    cmos_wr
        mov     ah,[rtca]
        mov     al,0Ah
        call    cmos_wr
        mov     al,0Ch
        call    cmos_rd
        mov     al,0Dh
        out     70h,al
        in      al,71h
        in      al,0A1h
        and     al,0FEh
        mov     ah,[mask2]
        and     ah,1
        or      al,ah
        out     0A1h,al
        sti
        mov     ax,0205h
        mov     bl,70h
        mov     edx,dword ptr [rtcvec]
        mov     cx,word ptr [rtcvec+4]
        int     31h
        mov     word ptr [rtcvec+4],0
@rt_off_x:
        pop     ebx
        ret

rtc:
        push    ds
        push    eax
        push    ecx
        mov     ds,cs:[dsv]
        mov     al,0Ch                  ; register C read: the interrupt taken
        out     70h,al
        in      al,71h
        test    al,40h                  ; the periodic one's
        jz      @rt_x
        inc     dword ptr [_ptick_scount]
        mov     eax,[_ptick_sflag]
        test    eax,eax
        jz      @rt_x
        mov     cl,[_ptick_sbit]
        or      [eax],cl
@rt_x:
        mov     al,20h
        out     0A0h,al
        out     20h,al
        pop     ecx
        pop     eax
        pop     ds
        iretd

; uint32_t pkey_taken(void): the slots taken, cleared.
_pkey_taken:
        xor     eax,eax
        xchg    eax,[taken]
        ret

; uint8_t psys_inp(uint16_t port); void psys_outp(uint16_t port, uint8_t v)
_psys_inp:
        mov     edx,[esp+4]
        xor     eax,eax
        in      al,dx
        ret
_psys_outp:
        mov     edx,[esp+4]
        mov     eax,[esp+8]
        out     dx,al
        ret

; void psys_call(Addr a): SYS, every register kept.
_psys_call:
        mov     eax,[esp+4]
        pushad
        call    eax
        popad
        ret
        end
