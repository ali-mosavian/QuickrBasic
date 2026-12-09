; The keyboard's bytes for input (plat/pinp.h), as IRQ 1 brings them.
;
; # How it works
; The handler reads port 60h's byte, runs the BIOS's INT 9 (the vector it replaced), then rings the
; byte with the character the BIOS put in its key buffer for it, 0 none. pinp.c takes from the ring;
; no C runs in the handler. The ring holds RING bytes: more between two takes overwrite the oldest.
; A full key buffer loses its oldest key first: a program that reads none, input's alone, would
; have the BIOS beep at every key.
        .386
        .model  flat
        public  _pkbd_hook, _pkbd_unhook, _pkbd_ring, _pkbd_pushed
RING    equ     4096                    ; pinp.c's KEYBOARD_RING
        .data
_pkbd_ring   dw RING dup(0)             ; byte | character << 8
_pkbd_pushed dd 0                       ; bytes rung, ever
oldvec  df      0                       ; the vector replaced, 0 none
dsv     dw      0                       ; DS, for the handler
        .code

; void pkbd_hook(void): the handler in. void pkbd_unhook(void): the old one back.
_pkbd_hook:
        push    ebx
        cmp     word ptr [oldvec+4],0
        jne     @F
        mov     [dsv],ds
        mov     ax,0204h                ; DPMI: the protected-mode vector
        mov     bl,09h
        int     31h
        mov     dword ptr [oldvec],edx
        mov     word ptr [oldvec+4],cx
        mov     ax,0205h
        mov     bl,09h
        mov     cx,cs
        mov     edx,offset kbd
        int     31h
@@:
        pop     ebx
        ret
_pkbd_unhook:
        push    ebx
        cmp     word ptr [oldvec+4],0
        je      @F
        mov     ax,0205h
        mov     bl,09h
        mov     edx,dword ptr [oldvec]
        mov     cx,word ptr [oldvec+4]
        int     31h
        mov     word ptr [oldvec+4],0
@@:
        pop     ebx
        ret

; INT 9: the byte, the BIOS's handler, then the byte and its character rung.
kbd:
        push    ds
        push    eax
        push    ebx
        push    ecx
        mov     ds,cs:[dsv]
        in      al,60h
        movzx   ecx,al
        movzx   ebx,word ptr ds:[41Ch]  ; the BIOS buffer's tail, before
        mov     eax,ebx
        call    next
        cmp     ax,ds:[41Ah]
        jne     @kb_bios
        call    next                    ; full: the head, the oldest, past
        mov     ds:[41Ah],ax
@kb_bios:
        pushfd
        call    fword ptr cs:[oldvec]
        cmp     bx,ds:[41Ch]
        je      @kb_ring
        mov     ch,ds:[ebx+400h]        ; the character the BIOS put
@kb_ring:
        mov     eax,[_pkbd_pushed]
        mov     ebx,eax
        and     ebx,RING-1
        mov     word ptr [_pkbd_ring+ebx*2],cx
        inc     eax
        mov     [_pkbd_pushed],eax
        pop     ecx
        pop     ebx
        pop     eax
        pop     ds
        iretd

; ax: the BIOS buffer's slot after ax's.
next:
        add     ax,2
        cmp     ax,ds:[482h]
        jb      @F
        mov     ax,ds:[480h]
@@:
        ret
        end
