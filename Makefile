# QuickrBasic. `make` builds build/c/basic32.exe (the compiler and runtime) and build/c/ide32.exe
# (with the editor): DOS/32A programs, with DOS32A.EXE and BASIC.HLP beside them.
#
#   make             the DOS build; GCC=1 builds it with i686-elf-gcc instead, in build/gcc
#   make test        the DOS build's suites, under DOSBox-X
#   make host        the same core for this machine: build/host/basic
#   make host-test   the unit tests, the golden code and the suites on the host build
#   make wasm        the same core as WebAssembly: build/wasm/basic (node runs it), build/web (the IDE's page)
#   make lto         build/lto: the whole program optimized as one module (LLVM); PGO=1 trains it first
#   make format      the C sources formatted
#   make clean
#
# Tools: clang (any with the i386 target), python3, git and a C compiler for the pinned jwasm,
# jwlink and DOSBox-X, which tools/deps.sh builds into build/deps on first use.
# The retired asm builds on its own: make -C retired/asm32, make -C retired/asm16.

PY ?= python3
CLANG ?= clang
# the editor's Tab completion; AC=0 leaves it out
AC ?= 1

DEPS := build/deps/bin
JWASM ?= $(DEPS)/jwasm
JWLINK ?= $(DEPS)/jwlink
DOSBOX_BIN ?= $(DEPS)/dosbox-x
DOS32A ?= third_party/dos32a
export JWASM JWLINK DOSBOX_BIN DOS32A

.PHONY: all test host host-test wasm wasm-test web mac mac-zip mac-test linux-app linux-test dos-zip lto format clean shaders
all:

# one run builds both: two would clone into the same directory at once under -j
$(DEPS)/jwasm: tools/deps.sh
	sh tools/deps.sh build
$(DEPS)/jwlink: $(DEPS)/jwasm
$(DEPS)/dosbox-x: tools/deps.sh
	sh tools/deps.sh dosbox
$(DEPS)/glslang: tools/deps.sh
	sh tools/deps.sh shaders
$(DEPS)/spirv-cross: $(DEPS)/glslang

# gfx's shader for each host's GPU, committed: run after an edit of src/plat/gpu/draw.*
shaders: $(DEPS)/spirv-cross
	python3 tools/shaders.py

# ---- The DOS build: clang for i386 (COFF), the start-up and OS layer by jwasm, linked by jwlink ----

# BASIC.HLP: help/*.md and status.txt, compiled (tools/mkhelp.py)
HELP := build/BASIC.HLP
$(HELP): tools/mkhelp.py $(shell find help -type f)
	@mkdir -p $(@D)
	$(PY) tools/mkhelp.py help -o $@

B := $(if $(GCC),build/gcc,build/c)
CFLAGS := --target=i386-pc-win32 -march=i386 -mregparm=3 -std=c23 -O2 -ffreestanding -fno-asynchronous-unwind-tables \
	-fno-stack-protector -mno-stack-arg-probe -mstack-alignment=4 -Wall -Wextra -Wno-unused-parameter -Werror=undef \
	-DARENA_AT_ZERO=1 -isystem src/lib/include -Isrc -Isrc/core
DEPFLAGS = -MMD -MP -MF $@.d -MT $@

# GCC=1: i686-elf-gcc's assembly, made COFF by tools/gas2coff.py and assembled by clang
GCC_CC ?= i686-elf-gcc
GCCFLAGS = $(filter-out --target=i386-pc-win32 -mno-stack-arg-probe -mstack-alignment=4,$1) -mpreferred-stack-boundary=2 \
	-fleading-underscore -fno-pic -fno-delete-null-pointer-checks --param=min-pagesize=0  # data at address 0
ifdef GCC
compile = $(GCC_CC) $(call GCCFLAGS,$1) $(DEPFLAGS) -S $< -o $@.s && $(PY) tools/gas2coff.py $@.s $@.s && \
	$(CLANG) --target=i386-pc-win32 -march=i386 -c $@.s -o $@
else
compile = $(CLANG) $1 $(DEPFLAGS) -c $< -o $@
endif

# llrm's QB runtime (graphics, sound, the screen), src/qbrt/llrm: its portable part, then DOS's
QBRT := src/qbrt/llrm
QBRT_PORTABLE := $(addprefix qb/,console.c cntext.c cngfx.c gfx.c gline.c gcirc.c gpaint.c gputget.c gdraw.c play.c music.c song.c sample.c voices.c \
	screen.c scrfn.c sleep.c sticks.c timer.c varptr.c error.c rtinit.c nhstutil.c nheap.c)
QBRT_DOS_C := $(QBRT_PORTABLE) $(addprefix qb/,dos/m32/ad.c posix/block.c dev/dos/gfxdev.c \
	$(addprefix dev/dos/m32/,clock.c con.c key.c prn.c sb.c text.c tone.c))
QBRT_DOS_ASM := $(addprefix qb/dev/dos/m32/,bios.asm gdblit.asm gdcirc.asm gdfill.asm gdline.asm gdscan.asm gdxfer.asm ports.asm \
	sbisr.asm tick.asm) qb/dos/m32/block.asm
QBRT_DOS_INC := -Isrc/qbrt/include $(addprefix -I$(QBRT)/qb/,dos/m32 . dev dev/dos/m32 dev/dos) -I$(QBRT)/os/x86-m32
# the runtime's asm names, as Watcom's pragmas give them, for clang's C
NAMES := $(B)/qbrt/names.h

CORE_C := $(shell find src/core src/lib -name '*.c' -not -path 'src/core/ui/*') $(wildcard src/plat/dos32/*.c) \
	$(wildcard src/plat/dos32/accel/*.c) \
	src/plat/synth/synth.c src/plat/audio/paud.c $(wildcard src/plat/input/*.c) src/boot.c
UI_C := $(wildcard src/core/ui/*.c)
DOS_ASM := $(wildcard src/plat/dos32/*.asm)
ASM_OBJ := $(DOS_ASM:src/%.asm=$(B)/obj/%.obj) $(QBRT_DOS_ASM:%.asm=$(B)/qbrt/%.obj)
CORE_OBJ := $(CORE_C:src/%.c=$(B)/obj/%.obj) $(QBRT_DOS_C:%.c=$(B)/qbrt/%.obj) $(B)/obj/qbrt/qbrt.obj \
	$(B)/obj/qbrt/qbrt_dos.obj $(ASM_OBJ)
BASIC_OBJ := $(CORE_OBJ) $(B)/obj/app/basic32.obj
IDE_OBJ := $(CORE_OBJ) $(UI_C:src/%.c=$(B)/obj/%.obj) $(B)/obj/app/ide32.obj
DOS_DRIVERS := $(B)/lib/drivers/VOODOO1.DRV $(B)/lib/drivers/VOODOO2.DRV $(B)/lib/drivers/VOODOO3.DRV
DOS_EXE := $(B)/basic32.exe $(B)/ide32.exe $(B)/DOS32A.EXE $(B)/BASIC.HLP $(B)/lib/gfx.qbx $(B)/lib/hid.qbx $(B)/lib/.stdlib $(DOS_DRIVERS)
# the release: the programs by their DOS names, with the games (src/plat/wasm/web/demos)
DOS_GAMES := $(addprefix src/plat/wasm/web/demos/,GORILLA.BAS NIBBLES.BAS MOTHLITE.BAS RUSTLINE.BAS CHARLIE.BAS CHARLIE.DAT)
# CHARLIE.BAS imports its package and the engine, the barkley and engine folders beside it
DOS_MODULES := $(shell find src/plat/wasm/web/demos/barkley src/plat/wasm/web/demos/engine -name '*.bas')

all: $(DOS_EXE)

$(NAMES): $(QBRT)/qb/dev/dos/m32/device.h $(QBRT)/qb/dev/dos/m32/devsym.h
	@mkdir -p $(@D)
	sed -n 's/^#pragma aux \([a-z_0-9]*\) "\(B\$$[A-Z0-9]*\)"/#pragma redefine_extname \1 \2/p' $^ > $@
	echo '#pragma redefine_extname music_tick B$$MUSICTICK' >> $@
	echo 'void music_tick(void); /* gcc renames a declaration, not a first definition */' >> $@

$(B)/qbrt/%.obj: $(QBRT)/%.c $(NAMES)
	@mkdir -p $(@D)
	$(call compile,$(subst -std=c23,-std=gnu11,$(CFLAGS)) -w -D__cdecl= -include $(NAMES) $(QBRT_DOS_INC))
$(B)/qbrt/%.obj: $(QBRT)/%.asm | $(JWASM)
	@mkdir -p $(@D)
	$(JWASM) -q -coff -I$(QBRT)/qb/dev/dos/m32 -Fo$@ $<
$(B)/obj/qbrt/%.obj: src/qbrt/%.c $(NAMES)
	@mkdir -p $(@D)
	$(call compile,$(CFLAGS) -D__cdecl= -include $(NAMES) $(subst -I,-isystem ,$(QBRT_DOS_INC)))
$(B)/obj/core/ui/%.obj: src/core/ui/%.c
	@mkdir -p $(@D)
	$(call compile,$(CFLAGS) -DAC=$(AC))
$(B)/obj/%.obj: src/%.c
	@mkdir -p $(@D)
	$(call compile,$(CFLAGS))
$(B)/obj/%.obj: src/%.asm | $(JWASM)
	@mkdir -p $(@D)
	$(JWASM) -q -zf0 -Fo$@ $<

$(B)/basic32.exe: $(BASIC_OBJ) tools/doslink.py | $(JWASM) $(JWLINK)
	$(PY) tools/doslink.py $@ $(BASIC_OBJ)
$(B)/ide32.exe: $(IDE_OBJ) tools/doslink.py | $(JWASM) $(JWLINK)
	$(PY) tools/doslink.py $@ $(IDE_OBJ)
$(B)/DOS32A.EXE: $(DOS32A)/dos32a.exe tools/dos32a_quiet.py
	$(PY) tools/dos32a_quiet.py $< $@
$(B)/BASIC.HLP: $(HELP)
	cp $< $@
dos-zip: $(DOS_EXE) $(DOS_GAMES) $(DOS_MODULES)
	mkdir -p $(B)/release
	cp $(B)/ide32.exe $(B)/release/IDE32.EXE
	cp $(B)/basic32.exe $(B)/release/BASIC32.EXE
	cp $(B)/DOS32A.EXE $(B)/BASIC.HLP $(DOS_GAMES) $(GFX_DEMOS) $(B)/release/
	rm -rf $(B)/release/barkley $(B)/release/engine $(B)/release/lib
	mkdir -p $(B)/release/lib/drivers
	cp $(B)/lib/gfx.qbx $(B)/lib/hid.qbx $(STDLIB) $(B)/release/lib/
	cp $(DOS_DRIVERS) $(B)/release/lib/drivers/
	cp -R src/plat/wasm/web/demos/barkley $(B)/release/barkley
	cp -R src/plat/wasm/web/demos/engine $(B)/release/engine
	cd $(B)/release && zip -q -X -r ../QuickrBasic-dos.zip IDE32.EXE BASIC32.EXE DOS32A.EXE BASIC.HLP GORILLA.BAS NIBBLES.BAS MOTHLITE.BAS RUSTLINE.BAS CHARLIE.BAS CHARLIE.DAT GFXDEMO.BAS barkley engine lib

-include $(shell find $(B) -name '*.d' 2>/dev/null)

# ---- The tests ----

TOOLS_TEST := tools/cfmt_test.py tools/basic_src_test.py tools/libcalls_test.py tools/gas2coff_test.py tools/conformance_test.py tools/mkhelp_test.py tools/golden_test.py tools/qbx_test.py tools/fillers_test.py tools/reciprocal_test.py tools/mac_test_test.py tools/gfx_test_test.py tools/qr_test_test.py tools/dosship_test.py tools/fcompare_test.py tools/fround_test.py
test: $(DOS_EXE) | $(DOSBOX_BIN)
	sh tests/gen/dfa.sh
	sh tests/gen/messages.sh
	$(PY) tools/dosrun_test.py
	$(PY) tools/hid_test.py
	$(PY) tools/sb_test.py
	$(PY) tools/libcalls_test.py
	JWASM=$(JWASM) uv run --quiet --no-project --script tools/mem_asm_test.py
	BASIC_EXE=$(B)/basic32.exe $(PY) tools/regress_test.py $(B)/basic32.exe
	BASIC_EXE=$(B)/basic32.exe $(PY) tools/conformance.py
	BASIC_EXE=$(B)/basic32.exe $(PY) tools/fold_test.py $(B)/basic32.exe
	BASIC_EXE=$(B)/basic32.exe $(PY) tools/cost_test.py $(B)/basic32.exe
	BASIC_EXE=$(B)/basic32.exe $(PY) tools/gfx_test.py
	IDE_EXE=$(B)/ide32.exe $(PY) tools/ide_test.py
	IDE_EXE=$(B)/ide32.exe $(PY) tools/lowmem_test.py

# the native ABI's test extension (tests/ext): its glue, then a slice for each platform; native.sh packs them
build/ext/qxtest_qx.c: tests/ext/qxtest.bas tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py glue qxtest $(@D) $<
QXTEST := tests/ext/qxtest.c build/ext/qxtest_qx.c
QX_CFLAGS := -std=c23 -O2 -Wall -Wextra -ffreestanding -fno-math-errno -Isrc/qx -Ibuild/ext
build/host/ext/qxtest.so: $(QXTEST) src/qx/qx.h
	@mkdir -p $(@D)
	$(HOST_CC) $(QX_CFLAGS) $(HOST_SLICE) $(QXTEST) -o $@
# wasm's a side module, with the IDE's features; DOS's a DLL, checked by qbx.py pack
WASM_FEATURES := atomics,bulk-memory,bulk-memory-opt,mutable-globals,sign-ext,call-indirect-overlong,nontrapping-fptoint,reference-types,multivalue
build/wasm/ext/qxtest.wasm: $(QXTEST) src/qx/qx.h
	@mkdir -p $(@D)
	$(CLANG) --target=wasm32-unknown-unknown -matomics -mbulk-memory -fPIC -fvisibility=hidden $(QX_CFLAGS) \
		-c tests/ext/qxtest.c -o $(@D)/qxtest.o
	$(CLANG) --target=wasm32-unknown-unknown -matomics -mbulk-memory -fPIC -fvisibility=hidden $(QX_CFLAGS) \
		-c build/ext/qxtest_qx.c -o $(@D)/qxtest_qx.o
	$(WASM_LD) -shared --experimental-pic --shared-memory --features=$(WASM_FEATURES) -o $@ $(@D)/qxtest.o $(@D)/qxtest_qx.o
LLD_LINK ?= $(firstword $(wildcard /opt/homebrew/opt/lld/bin/lld-link) lld-link)
# no stack probes: __chkstk is the C library's, and a slice has none
DOS_SLICE_CC = $(CLANG) --target=i386-pc-win32 -march=i386 -fno-asynchronous-unwind-tables -mno-stack-arg-probe $(QX_CFLAGS)
$(B)/ext/qxtest.dll: $(QXTEST) src/qx/qx.h
	@mkdir -p $(@D)
	$(DOS_SLICE_CC) -c tests/ext/qxtest.c -o $(@D)/qxtest.obj
	$(DOS_SLICE_CC) -c build/ext/qxtest_qx.c -o $(@D)/qxtest_qx.obj
	$(LLD_LINK) /dll /noentry /nodefaultlib /out:$@ $(@D)/qxtest.obj $(@D)/qxtest_qx.obj
# gfx (stdlib/gfx): its glue from its parts' interfaces, scene's to come with 3D. Its core is linked
# into the unit tests with its tests; the runtime's font and palette (vgadata.c) are already there
GFX_PARTS := $(addprefix stdlib/gfx/src/api/,display.bas surface.bas draw.bas)
GFX_C := $(shell find stdlib/gfx/src -name '*.c' -not -path 'stdlib/gfx/src/platform/*')
GFX_INC := -Istdlib/gfx/src -Isrc
build/ext/gfx_qx.c: $(GFX_PARTS) tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py glue gfx $(@D) $(GFX_PARTS)
GFX_UNIT_OBJ := $(GFX_C:stdlib/gfx/src/%.c=build/host/gfx/%.o) build/host/gfx/gfx_qx.o \
	$(patsubst stdlib/gfx/tests/%.c,build/host/gfx/test/%.o,$(wildcard stdlib/gfx/tests/*.c))
build/host/gfx/%.o: stdlib/gfx/src/%.c | build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(QX_CFLAGS) -g $(GFX_INC) $(DEPFLAGS) -c $< -o $@
build/host/gfx/gfx_qx.o: build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(QX_CFLAGS) -g $(DEPFLAGS) -c $< -o $@
build/host/gfx/test/%.o: stdlib/gfx/tests/%.c | build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/qx -Ibuild/ext $(GFX_INC) -Itests/unit $(DEPFLAGS) -c $< -o $@

# gfx.qbx for this machine, in lib/ beside basic: its slice the core, its glue and its own font; it
# needs the host's minor 1
GFX_SLICE_C := $(GFX_C) build/ext/gfx_qx.c $(QBRT)/qb/dev/host/vgadata.c
build/host/ext/gfx.so: $(GFX_SLICE_C) $(shell find stdlib/gfx/src -name '*.h') src/qx/qx.h src/qx/qxlist.h
	@mkdir -p $(@D)
	$(HOST_CC) $(QX_CFLAGS) $(HOST_SLICE) $(GFX_INC) $(GFX_SLICE_C) -o $@
build/host/lib/gfx.qbx: $(GFX_PARTS) build/host/ext/gfx.so tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py pack $@ --minor 1 $(GFX_PARTS) $(HOST_TAG)=build/host/ext/gfx.so
# and for the page, in its lib/: its slice a wasm side module
GFX_WASM_OBJ := $(GFX_SLICE_C:%.c=build/wasm/gfx/%.o)
build/wasm/gfx/%.o: %.c | build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(CLANG) --target=wasm32-unknown-unknown -matomics -mbulk-memory -fPIC -fvisibility=hidden $(QX_CFLAGS) \
		$(GFX_INC) $(DEPFLAGS) -c $< -o $@
build/wasm/ext/gfx.wasm: $(GFX_WASM_OBJ)
	@mkdir -p $(@D)
	$(WASM_LD) -shared --experimental-pic --shared-memory --features=$(WASM_FEATURES) -o $@ $^
build/web/lib/gfx.qbx: $(GFX_PARTS) build/wasm/ext/gfx.wasm tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py pack $@ --minor 1 $(GFX_PARTS) wasm32=build/wasm/ext/gfx.wasm
# and for DOS, in lib/ beside basic32.exe: its slice an i386 DLL, which imports nothing, so it brings
# the runtime's copies and fills (mem.asm, cdecl) and 64-bit division
GFX_DOS_OBJ := $(patsubst %.c,$(B)/gfx/%.obj,$(GFX_SLICE_C) src/lib/lldiv.c src/lib/div64.c) $(B)/cdecl/mem.obj
# the runtime's memcpy and memset for what takes its arguments on the stack: gfx's slice and the drivers
$(B)/cdecl/mem.obj: src/plat/dos32/mem.asm | $(JWASM)
	@mkdir -p $(@D)
	$(JWASM) -q -coff -DCDECL -Fo$@ $<
$(B)/gfx/%.obj: %.c | build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(DOS_SLICE_CC) $(GFX_INC) $(DEPFLAGS) -c $< -o $@
# bench.py profile's pext.c: gfx's slice linked in beside the program, which then names it
$(B)/prof/pext.obj: src/plat/dos32/pext.c
	@mkdir -p $(@D)
	$(call compile,$(CFLAGS) -DPEXT_LINKED)
$(B)/ext/gfx.dll: $(GFX_DOS_OBJ)
	@mkdir -p $(@D)
	$(LLD_LINK) /dll /noentry /nodefaultlib /safeseh:no /out:$@ $^
$(B)/lib/gfx.qbx: $(GFX_PARTS) $(B)/ext/gfx.dll tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py pack $@ --minor 1 $(GFX_PARTS) dos-i386=$(B)/ext/gfx.dll
-include $(GFX_DOS_OBJ:%=%.d)
# hid (stdlib/hid): the keyboard, the mouse and the pads over the host's changes, which need its
# minor 9; a slice for each platform as gfx's
HID_PART := stdlib/hid/src/hid.bas
HID_SLICE_C := stdlib/hid/src/hid.c build/ext/hid_qx.c
build/ext/hid_qx.c: $(HID_PART) tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py glue hid $(@D) $(HID_PART)
# the unit tests link it beside gfx: its glue's globals renamed, as each slice has its own
HID_UNIT_OBJ := build/host/hid/hid.o build/host/hid/hid_qx.o build/host/hid/test/hid_test.o
HID_UNIT_DEFS := -Dqx_host=hid_qx_host -Dqx_fail=hid_qx_fail -Dqx_fail_why=hid_qx_fail_why
build/host/hid/hid.o: stdlib/hid/src/hid.c | build/ext/hid_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(QX_CFLAGS) $(HID_UNIT_DEFS) -g $(DEPFLAGS) -c $< -o $@
build/host/hid/hid_qx.o: build/ext/hid_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(QX_CFLAGS) $(HID_UNIT_DEFS) -g $(DEPFLAGS) -c $< -o $@
build/host/hid/test/%.o: stdlib/hid/tests/%.c | build/ext/hid_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(HID_UNIT_DEFS) -Isrc/qx -Ibuild/ext -Itests/unit $(DEPFLAGS) -c $< -o $@
build/host/ext/hid.so: $(HID_SLICE_C) src/qx/qx.h
	@mkdir -p $(@D)
	$(HOST_CC) $(QX_CFLAGS) $(HOST_SLICE) $(HID_SLICE_C) -o $@
build/host/lib/hid.qbx: $(HID_PART) build/host/ext/hid.so tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py pack $@ --minor 9 $(HID_PART) $(HOST_TAG)=build/host/ext/hid.so
build/wasm/hid/%.o: %.c | build/ext/hid_qx.c
	@mkdir -p $(@D)
	$(CLANG) --target=wasm32-unknown-unknown -matomics -mbulk-memory -fPIC -fvisibility=hidden $(QX_CFLAGS) \
		$(DEPFLAGS) -c $< -o $@
build/wasm/ext/hid.wasm: $(HID_SLICE_C:%.c=build/wasm/hid/%.o)
	@mkdir -p $(@D)
	$(WASM_LD) -shared --experimental-pic --shared-memory --features=$(WASM_FEATURES) -o $@ $^
build/web/lib/hid.qbx: $(HID_PART) build/wasm/ext/hid.wasm tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py pack $@ --minor 9 $(HID_PART) wasm32=build/wasm/ext/hid.wasm
$(B)/hid/%.obj: %.c | build/ext/hid_qx.c
	@mkdir -p $(@D)
	$(DOS_SLICE_CC) $(DEPFLAGS) -c $< -o $@
$(B)/ext/hid.dll: $(HID_SLICE_C:%.c=$(B)/hid/%.obj) $(B)/cdecl/mem.obj
	@mkdir -p $(@D)
	$(LLD_LINK) /dll /noentry /nodefaultlib /safeseh:no /out:$@ $^
$(B)/lib/hid.qbx: $(HID_PART) $(B)/ext/hid.dll tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py pack $@ --minor 9 $(HID_PART) dos-i386=$(B)/ext/hid.dll
# DOS's accelerator drivers (src/plat/dos32/drivers), in lib/drivers/ beside basic32.exe: each an
# i386 DLL as gfx's slice is, exporting the PCI IDs it drives (qbx.py driver); 3dfx's share all
# but their family's files
TDFX_SHARED := $(filter-out %/voodoo1.c %/voodoo2.c %/voodoo3.c %/sst.c %/dac.c %/cmdfifo.c %/cvg.c,$(wildcard src/plat/dos32/drivers/3dfx/*.c)) \
	src/plat/dos32/drivers/crt.c
$(B)/drivers/%.obj: src/plat/dos32/drivers/%.c
	@mkdir -p $(@D)
	$(DOS_SLICE_CC) -Isrc $(DEPFLAGS) -c $< -o $@
$(B)/drivers/%.dll: $(TDFX_SHARED:src/plat/dos32/drivers/%.c=$(B)/drivers/%.obj) $(B)/drivers/3dfx/%.obj \
		$(B)/cdecl/mem.obj
	$(LLD_LINK) /dll /noentry /nodefaultlib /safeseh:no /out:$@ /map:$(@:.dll=.map) $^
# the Voodoo Graphics and Voodoo 2 share their FBI's bring-up and DAC; the Voodoo 2, Banshee and
# Voodoo 3 the command FIFO
$(B)/drivers/voodoo1.dll $(B)/drivers/voodoo2.dll: $(B)/drivers/3dfx/sst.obj $(B)/drivers/3dfx/dac.obj
$(B)/drivers/voodoo2.dll: $(B)/drivers/3dfx/cvg.obj $(B)/drivers/3dfx/cmdfifo.obj
$(B)/drivers/voodoo3.dll: $(B)/drivers/3dfx/cmdfifo.obj
$(DOS_DRIVERS): tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py driver $@ $(filter %.dll,$^)
$(B)/lib/drivers/VOODOO1.DRV: $(B)/drivers/voodoo1.dll
$(B)/lib/drivers/VOODOO2.DRV: $(B)/drivers/voodoo2.dll
# the Banshee and the Voodoo 3
$(B)/lib/drivers/VOODOO3.DRV: $(B)/drivers/voodoo3.dll

host-test: build/host/basic build/host/unit_tests build/host/golden_dump build/hostperf/basic build/host/ext/qxtest.so \
		build/host/lib/gfx.qbx build/host/lib/hid.qbx $(NAMES)
	for t in $(TOOLS_TEST); do $(PY) $$t || exit 1; done
	CLANG=$(CLANG) $(PY) tools/rtstatic_test.py $(NAMES) $(addprefix $(QBRT)/,$(QBRT_DOS_C)) src/qbrt/qbrt.c src/qbrt/qbrt_dos.c
	CLANG=$(CLANG) $(PY) tools/rtstatic_test.py --objects $(QBRT_HOST_C:%.c=build/host/qbrt/%.o) \
		build/host/obj/qbrt/qbrt.o build/host/obj/qbrt/qbrt_host.o \
		build/host/obj/core/ui/debuglocals.o build/host/obj/core/ui/spelling.o
	build/host/unit_tests
	sh tests/host/longpath.sh build/host/basic
	sh tests/host/dosname.sh build/host/basic
	sh tests/host/check.sh build/host/basic
	sh tests/host/import.sh build/host/basic
	PY=$(PY) sh tests/host/native.sh build/host/basic build/host/ext/qxtest.so $(HOST_TAG)
	sh tests/host/gfx.sh build/host/basic
	sh tests/host/hid.sh build/host/basic
	$(PY) tools/golden.py
	BASIC_EXE=build/host/basic $(PY) tools/regress_test.py build/host/basic
	BASIC_EXE=build/host/basic $(PY) tools/conformance.py
	BASIC_EXE=build/host/basic $(PY) tools/qr_test.py
	$(PY) tools/fold_test.py build/host/basic
	$(PY) tools/mothlite_test.py build/host/basic
	$(PY) tools/charlie_test.py build/host/basic
	$(PY) tools/mid2play_test.py build/host/basic
	$(PY) tools/pterm_test.py build/host/basic
	$(PY) tools/bench_test.py

# ---- The host build: the same core on this machine (plat/host/pfpu.c: the x87's on x86-64, C's elsewhere) ----

SDK := $(shell xcrun --show-sdk-path 2>/dev/null)
HOST_CC ?= $(CLANG)$(if $(SDK), -isysroot $(SDK))
HOST_CFLAGS := -std=c23 -D_DEFAULT_SOURCE -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror=undef -DARENA_AT_ZERO=0 -DPFIL_PATH=4096 -DEXEC_COUNT \
	-Isrc/plat/host/include -Isrc -Isrc/core
HOST_C := $(shell find src/core -name '*.c' -not -path 'src/core/ui/*') src/core/ui/tree.c src/core/ui/indent.c \
	src/core/ui/helpfile.c src/core/ui/helpdoc.c \
	$(wildcard src/plat/host/*.c) src/plat/synth/synth.c src/plat/audio/paud.c $(wildcard src/plat/input/*.c) src/boot.c
QBRT_HOST_C := $(QBRT_PORTABLE) $(addprefix qb/,posix/block.c posix/ad.c posix/mathops.c dev/headless/headless.c dev/pixmem.c \
	dev/host/video.c dev/host/vgadata.c dev/host/tick.c) shared/posix/os.c
QBRT_HOST_INC := -Isrc/qbrt/include $(addprefix -I$(QBRT)/,qb/posix qb qb/dev qb/dev/headless qb/dev/host shared/posix)
# play.c's waits for the tick come to qbrt_idle: BREAK, and the tick in the tests
QBRT_IDLE := '-DQB_IDLE()=do { extern void qbrt_idle(void); qbrt_idle(); } while (0)'

# host_rules DIR,CFLAGS[,RTFLAGS]: the core and the runtime for this machine in DIR, its objects DIR_OBJ;
# RTFLAGS the runtime's own and its glue's (src/qbrt)
define host_rules
$1/obj/qbrt/%.o: src/qbrt/%.c
	@mkdir -p $$(@D)
	$$(HOST_CC) $2 $3 $$(subst -I,-isystem ,$$(QBRT_HOST_INC)) $$(DEPFLAGS) -c $$< -o $$@
$1/obj/%.o: src/%.c
	@mkdir -p $$(@D)
	$$(HOST_CC) $2 $$(APP_FLAGS) $$(DEPFLAGS) -c $$< -o $$@
$1/qbrt/%.o: $$(QBRT)/%.c
	@mkdir -p $$(@D)
	$$(HOST_CC) $(filter -O%,$2) $3 $$(VIEW_REAL) -std=gnu11 -w -D__cdecl= $$(QBRT_IDLE) $$(QBRT_HOST_INC) \
		$$(DEPFLAGS) -c $$< -o $$@
$1_OBJ := $$(HOST_C:src/%.c=$1/obj/%.o) $$(QBRT_HOST_C:%.c=$1/qbrt/%.o) $1/obj/qbrt/qbrt.o $1/obj/qbrt/qbrt_host.o
-include $$(shell find $1 -name '*.d' 2>/dev/null)
endef
$(eval $(call host_rules,build/host,$(HOST_CFLAGS)))
# tools/bench.py's: optimized, no op count; QB_INSNS reports the instructions it ran
$(eval $(call host_rules,build/hostperf,$(filter-out -O1 -g -DEXEC_COUNT,$(HOST_CFLAGS)) -O2))

# dlopen (plat/host/pext.c): in libc on the Mac, libdl on glibc before 2.34
HOST_OS := $(shell uname -s)
HOST_DL := $(if $(filter Linux,$(HOST_OS)),-ldl)
# this machine's slice in a .qbx, and how a slice is linked: the Mac's needs libSystem, though it uses none of it
HOST_TAG := $(if $(filter Darwin,$(HOST_OS)),macos,linux-x86_64)
# the Mac's slice universal, as the app is: its x86-64 half (Rosetta, an Intel Mac) loads it too
HOST_SLICE := -shared -fPIC -ffreestanding -fvisibility=hidden $(if $(filter Linux,$(HOST_OS)),-nostdlib) \
	$(if $(filter Darwin,$(HOST_OS)),-arch arm64 -arch x86_64 -mmacosx-version-min=13.0)

# Quickr's standard library, stdlib/*.bas, in lib/ beside each interpreter: where a module is looked for last
STDLIB := $(wildcard stdlib/*.bas)
build/%/lib/.stdlib: $(STDLIB)
	mkdir -p $(@D) && $(if $^,cp $^ $(@D) &&) touch $@

host: build/host/basic build/host/lib/gfx.qbx build/host/lib/hid.qbx
build/host/basic: $(build/host_OBJ) build/host/obj/app/basic32.o build/host/obj/plat/host/app/term.o | build/host/lib/.stdlib
	$(HOST_CC) $^ -lm $(HOST_DL) -o $@
build/hostperf/basic: $(build/hostperf_OBJ) build/hostperf/obj/app/basic32.o build/hostperf/obj/plat/host/app/insns.o | build/hostperf/lib/.stdlib
	$(HOST_CC) $^ -lm $(HOST_DL) -o $@

# ---- The window's: the IDE in a window. The Mac's build/mac/QuickrBasic.app, universal (arm64 and x86-64, macOS 13
# on); mac-zip, the app zipped. Linux's build/linux/app (linux-app): QuickrBasic with its help, gfx and demos beside
# it; linux-test, its window off-screen. SDL 3 is linked in, built by tools/deps.sh sdl. The display is plat/view's, as the browser's; wrap.h is ld's
# --wrap ----

SDL_DIR := build/deps/sdl3
SDL_LIB := $(SDL_DIR)/lib/libSDL3.a
$(SDL_LIB): tools/deps.sh
	sh tools/deps.sh sdl
SDL_LIBS = $(SDL_LIB) $(shell PKG_CONFIG_PATH=$(SDL_DIR)/lib/pkgconfig pkg-config --static --libs-only-other sdl3 2>/dev/null)
GUI := build/$(if $(filter Darwin,$(HOST_OS)),mac,linux)
GUI_ARCH := $(if $(filter Darwin,$(HOST_OS)),-arch arm64 -arch x86_64 -mmacosx-version-min=13.0)
GUI_CFLAGS := $(filter-out -O1 -DEXEC_COUNT,$(HOST_CFLAGS)) -O2 -DAC=$(AC) $(GUI_ARCH)
$(eval $(call host_rules,$(GUI),$(GUI_CFLAGS),$(GUI_ARCH) -include src/plat/view/wrap.h -DQBRT_SCREEN=1))
$(GUI)/qbrt/qb/dev/host/video.o: VIEW_REAL := -DVIEW_REAL_TEXT
$(GUI)/qbrt/qb/dev/headless/headless.o: VIEW_REAL := -DVIEW_REAL_TONE
$(GUI)/obj/plat/sdl/%.o: APP_FLAGS := -isystem $(SDL_DIR)/include
$(patsubst src/%.c,$(GUI)/obj/%.o,$(wildcard src/plat/sdl/*.c src/plat/sdl/app/*.c)): | $(SDL_LIB)
$(GUI)/obj/app/ide32.o: APP_FLAGS := -Dmain=qb_main
GUI_OBJ := $($(GUI)_OBJ) $(patsubst src/%.c,$(GUI)/obj/%.o,$(filter-out src/core/ui/tree.c src/core/ui/indent.c,\
	$(wildcard src/core/ui/*.c)) $(wildcard src/plat/view/*.c) $(wildcard src/plat/sdl/*.c)) $(GUI)/obj/app/ide32.o

APP := $(GUI)/QuickrBasic.app
DEMOS := $(shell find src/plat/wasm/web/demos -type f)

mac: $(APP)/Contents/Info.plist
$(GUI)/QuickrBasic: $(GUI_OBJ) $(GUI)/obj/plat/sdl/app/main.o $(SDL_LIB)
	$(HOST_CC) $(GUI_ARCH) $(filter %.o,$^) $(SDL_LIBS) -lm -o $@
# the bundle, signed ad hoc (Apple silicon runs nothing unsigned)
# gfx's demos, and the modules they import beside them
GFX_DEMOS := $(wildcard stdlib/gfx/demos/*.BAS stdlib/gfx/demos/*.bas)
# Quickr's library in Resources/lib: psys_self puts the app there, and codesign takes only code in MacOS
$(APP)/Contents/Info.plist: src/plat/sdl/Info.plist $(GUI)/QuickrBasic $(HELP) $(DEMOS) $(STDLIB) build/host/lib/gfx.qbx build/host/lib/hid.qbx $(GFX_DEMOS)
	rm -rf $(APP)/Contents/Resources/demos $(APP)/Contents/Resources/lib
	mkdir -p $(APP)/Contents/MacOS $(APP)/Contents/Resources/demos $(APP)/Contents/Resources/lib
	cp $(GUI)/QuickrBasic $(APP)/Contents/MacOS/
	cp build/host/lib/gfx.qbx build/host/lib/hid.qbx $(APP)/Contents/Resources/lib/
	cp $(HELP) $(APP)/Contents/Resources/BASIC.HLP
	cp -R src/plat/wasm/web/demos/. $(GFX_DEMOS) $(APP)/Contents/Resources/demos/
	cp $(STDLIB) $(APP)/Contents/Resources/lib/
	cp $< $@
	codesign --force -s - $(APP)
# gfx's first slice in the Mac's window: stdlib/gfx/tests/show.c draws CHARLIE's frame in the IDE's place,
# the core linked in beside the runtime's font (vgadata.c); gfx-shot runs it from here, QB_SHOT takes it
GFX_GUI_OBJ := $(GFX_C:stdlib/gfx/src/%.c=$(GUI)/gfx/%.o) $(GUI)/gfx/gfx_qx.o $(GUI)/gfx/test/charlie.o \
	$(GUI)/gfx/test/show.o
$(GUI)/gfx/%.o: stdlib/gfx/src/%.c | build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(GUI_ARCH) $(QX_CFLAGS) $(GFX_INC) $(DEPFLAGS) -c $< -o $@
$(GUI)/gfx/gfx_qx.o: build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(GUI_ARCH) $(QX_CFLAGS) $(DEPFLAGS) -c $< -o $@
$(GUI)/gfx/test/%.o: stdlib/gfx/tests/%.c | build/ext/gfx_qx.c
	@mkdir -p $(@D)
	$(HOST_CC) $(GUI_CFLAGS) -Isrc/qx -Ibuild/ext $(GFX_INC) $(DEPFLAGS) -c $< -o $@
$(GUI)/gfxshow: $(filter-out $(GUI)/obj/app/ide32.o,$(GUI_OBJ)) $(GFX_GUI_OBJ) $(GUI)/obj/plat/sdl/app/main.o $(SDL_LIB)
	$(HOST_CC) $(GUI_ARCH) $(filter %.o,$^) $(SDL_LIBS) -lm -o $@
gfx-shot: $(GUI)/gfxshow
	QB_SHOT=$(GUI)/charlie.ppm@30 $<

linux-app: $(GUI)/app/QuickrBasic
linux-test: linux-app
	$(PY) tools/linux_test.py $(GUI)/app/QuickrBasic
$(GUI)/app/QuickrBasic: $(GUI)/QuickrBasic $(HELP) $(DEMOS) build/host/lib/gfx.qbx build/host/lib/hid.qbx $(GFX_DEMOS)
	rm -rf $(@D)
	mkdir -p $(@D)/demos $(@D)/lib
	cp build/host/lib/gfx.qbx build/host/lib/hid.qbx $(@D)/lib/
	cp $(HELP) $(@D)/BASIC.HLP
	cp -R src/plat/wasm/web/demos/. $(GFX_DEMOS) $(@D)/demos/
	cp $< $@

mac-zip: mac
	cd $(GUI) && ditto -c -k --keepParent QuickrBasic.app QuickrBasic-mac.zip
# each architecture's half (x86-64's under Rosetta, where there is one)
mac-test: mac $(GUI)/ext/qxtest.qbx
	$(PY) tools/mac_test.py $(APP)/Contents/MacOS/QuickrBasic arm64 $(GUI)/ext/qxtest.qbx
	$(PY) tools/gfx_test.py --gpu
	if arch -x86_64 /usr/bin/true 2>/dev/null; then \
		$(PY) tools/mac_test.py $(APP)/Contents/MacOS/QuickrBasic x86_64 $(GUI)/ext/qxtest.qbx; fi
$(GUI)/ext/qxtest.qbx: tests/ext/qxtest.bas build/host/ext/qxtest.so tools/qbx.py
	@mkdir -p $(@D)
	$(PY) tools/qbx.py pack $@ $< macos=build/host/ext/qxtest.so

# The editor's pictures in docs/ide-design.md, taken from the Mac's window
feel-shots: mac
	$(PY) tools/diagrams/shots.py $(APP)/Contents/MacOS/QuickrBasic docs/img/feel

# The tutorial's pictures of the synthesizer, drawn from its own samples (docs/play-tutorial.md)
build/host/synthdump: tools/diagrams/synthdump.c src/plat/synth/synth.c src/plat/synth/synth.h
	$(HOST_CC) -std=c23 -O2 -Wall -Wextra -Isrc $(filter %.c,$^) -o $@
sound-diagrams: build/host/synthdump
	$(PY) tools/diagrams/sound.py $< docs/img/play

UNIT_OBJ := $(patsubst tests/unit/%.c,build/host/unit/%.o,$(wildcard tests/unit/*.c))
# the editor's, for tests/unit/editor_test.c
UNIT_UI_OBJ := $(patsubst src/%.c,build/host/obj/%.o,$(filter-out $(HOST_C),$(wildcard src/core/ui/*.c)))
$(UNIT_UI_OBJ): APP_FLAGS := -DAC=$(AC)
build/host/unit/%.o: tests/unit/%.c
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(DEPFLAGS) -c $< -o $@
build/host/test.hlp: tools/mkhelp.py $(wildcard tests/help/*)
	$(PY) tools/mkhelp.py tests/help -o $@
build/host/unit_tests: $(build/host_OBJ) $(UNIT_UI_OBJ) $(UNIT_OBJ) $(GFX_UNIT_OBJ) $(HID_UNIT_OBJ) build/host/obj/lib/div64.o build/host/obj/plat/dos32/vbe.o \
	build/host/obj/plat/dos32/pci.o build/host/obj/plat/dos32/mtrr.o \
	$(patsubst src/%.c,build/host/obj/%.o,$(filter-out %/load.c,$(wildcard src/plat/dos32/accel/*.c))) \
	build/host/obj/plat/dos32/drivers/3dfx/cmdfifo.o build/host/obj/plat/dos32/drivers/3dfx/cvg.o \
	build/host/obj/plat/dos32/drivers/3dfx/dac.o \
	build/host/obj/plat/dos32/drivers/3dfx/setup.o \
	build/host/obj/plat/dos32/drivers/3dfx/space.o build/host/obj/plat/dos32/drivers/3dfx/sst.o \
	build/host/obj/plat/dos32/drivers/3dfx/tdfx.o build/host/obj/plat/dos32/drivers/3dfx/voodoo3.o \
	build/host/test.hlp
	$(HOST_CC) $(filter-out %.hlp,$^) -lm $(HOST_DL) -o $@
build/host/golden/dump.o: tests/golden/dump.c
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(DEPFLAGS) -c $< -o $@
build/host/golden_dump: $(build/host_OBJ) build/host/golden/dump.o
	$(HOST_CC) $^ -lm $(HOST_DL) -o $@

# ---- WebAssembly: the host's platform where it is portable, src/plat/wasm for the rest. Stock clang and
# wasm-ld; longjmp is wasm's exceptions, the memory shared with the page's thread (src/plat/wasm/include/wasm.h) ----

# the music's tick, a second: the page's thread fires it (wasm.mjs's MUSIC_HZ)
WASM_MUSIC_HZ := 100
WASM_LD ?= $(firstword $(wildcard /opt/homebrew/opt/lld/bin/wasm-ld) wasm-ld)
WASM_TARGET := --target=wasm32-unknown-unknown -ffreestanding -mbulk-memory -mexception-handling -matomics \
	-mllvm -wasm-enable-sjlj
WASM_CFLAGS := $(WASM_TARGET) -std=c23 -O2 -g -Wall -Wextra -Wno-unused-parameter -Werror=undef -DARENA_AT_ZERO=0 \
	-DPFIL_PATH=1024 -DAC=$(AC) -isystem src/plat/wasm/include -isystem src/lib/include -Isrc -Isrc/core
# -MD, not -MMD: the shim's headers are -isystem, and -MMD leaves those out of the dependencies
WASM_DEPFLAGS = -MD -MP -MF $@.d -MT $@
WASM_C := $(filter-out src/plat/host/% src/plat/synth/% src/plat/audio/%,$(HOST_C)) $(addprefix src/plat/host/,pclk.c pfil.c pfpu.c pgfx.c pinp.c pkey.c pscr.c ports.c) $(wildcard src/plat/wasm/*.c) \
	$(wildcard src/plat/view/*.c)
WASM_QBRT_C := $(filter-out shared/posix/os.c,$(QBRT_HOST_C))
WASM_OBJ := $(WASM_C:src/%.c=build/wasm/obj/%.o) $(WASM_QBRT_C:%.c=build/wasm/qbrt/%.o) build/wasm/obj/qbrt/qbrt.o \
	build/wasm/obj/qbrt/qbrt_wasm.o
# the runtime's text screen is pscr's (src/plat/wasm/rtext.c), its tones the page's too (qbrt_wasm.c); frame and
# render_stack the page's display
WASM_WRAP := gd_set_mode dev_tone dev_voice $(addprefix dev_voice_,open close seek at sounding) $(addprefix dev_sample_,new put free) $(addprefix dev_text_,size cursor move cursor_show get put write scroll pages_reset pages copy)
WASM_LDFLAGS := --no-entry --export=__main_void --export=__wasm_call_ctors --export=__stack_pointer --export=host_tick_fire --import-memory \
	--export-table --growable-table \
	--shared-memory --initial-memory=33554432 --max-memory=1073741824 --stack-first -z stack-size=8388608 \
	$(addprefix --wrap=,$(WASM_WRAP))

build/wasm/obj/qbrt/%.o: src/qbrt/%.c
	@mkdir -p $(@D)
	$(CLANG) $(WASM_CFLAGS) $(subst -I,-isystem ,$(QBRT_HOST_INC)) $(WASM_DEPFLAGS) -c $< -o $@
build/wasm/obj/%.o: src/%.c
	@mkdir -p $(@D)
	$(CLANG) $(WASM_CFLAGS) $(WASM_DEPFLAGS) -c $< -o $@
build/wasm/qbrt/%.o: $(QBRT)/%.c
	@mkdir -p $(@D)
	$(CLANG) $(WASM_TARGET) -O2 -std=gnu11 -w -D__cdecl= $(QBRT_IDLE) -DTICKS_PER_MINUTE=$(WASM_MUSIC_HZ)*60000L \
		-isystem src/plat/wasm/include \
		-isystem src/lib/include $(QBRT_HOST_INC) $(WASM_DEPFLAGS) -c $< -o $@
-include $(shell find build/wasm -name '*.d' 2>/dev/null)

WASM_UI_OBJ := $(patsubst src/%.c,build/wasm/obj/%.o,$(filter-out src/core/ui/tree.c src/core/ui/indent.c,\
	$(wildcard src/core/ui/*.c)))

wasm: build/wasm/basic build/wasm/ide.wasm
build/wasm/basic.wasm: $(WASM_OBJ) build/wasm/obj/app/basic32.o
	$(WASM_LD) $(WASM_LDFLAGS) $^ -o $@
build/wasm/ide.wasm: $(WASM_OBJ) $(WASM_UI_OBJ) build/wasm/obj/app/ide32.o
	$(WASM_LD) $(WASM_LDFLAGS) $^ -o $@
build/wasm/basic: build/wasm/basic.wasm
	printf '#!/bin/sh\nexec node "$(CURDIR)/tools/wasm/run.mjs" "$(CURDIR)/$<" "$$@"\n' > $@
	chmod +x $@
# The IDE's page, for GitHub Pages or tools/wasm/serve.py: its scripts, the module, the help, the demos
WEB_SRC := $(wildcard src/plat/wasm/web/*.mjs src/plat/wasm/web/*.js src/plat/wasm/web/*.html) \
	$(shell find src/plat/wasm/web/demos -type f)
GFX_WEB_DEMOS := $(GFX_DEMOS:stdlib/gfx/demos/%=build/web/demos/%)
web: build/web/ide.wasm build/web/synth.wasm build/web/BASIC.HLP build/web/demos/MODULES build/web/lib/MODULES \
	$(WEB_SRC:src/plat/wasm/web/%=build/web/%) build/web/lib/gfx.qbx build/web/lib/hid.qbx $(GFX_WEB_DEMOS)
# Quickr's library, fetched to /lib beside C:\BASIC.EXE, where a module is looked for last; one name a line
build/web/lib/MODULES: $(STDLIB)
	@mkdir -p $(@D)
	cp $^ $(@D)
	cd stdlib && ls *.bas > $(CURDIR)/$@
$(GFX_WEB_DEMOS): build/web/demos/%: stdlib/gfx/demos/%
	@mkdir -p $(@D)
	cp $< $@
# the demos' modules, one path a line: the page fetches them from here, as the folders cannot be listed
build/web/demos/MODULES: $(shell find src/plat/wasm/web/demos -mindepth 2 -name '*.bas') $(filter %.bas,$(GFX_DEMOS))
	@mkdir -p $(@D)
	{ cd src/plat/wasm/web/demos && find . -mindepth 2 -name '*.bas' | sed 's|^\./||'; \
		printf '%s\n' $(notdir $(filter %.bas,$(GFX_DEMOS))); } | sort > $(CURDIR)/$@
# the synthesizer alone, for the page's AudioWorklet (web/synth.mjs)
build/web/synth.wasm: src/plat/wasm/worklet/worklet.c src/plat/synth/synth.c src/plat/synth/synth.h src/core/util/heap.c
	@mkdir -p $(@D)
	$(CLANG) --target=wasm32-unknown-unknown -ffreestanding -nostdlib -mbulk-memory -std=c23 -O2 -Wall -Wextra -Isrc -Isrc/core -Isrc/lib/include \
		-Wl,--no-entry -Wl,--export-dynamic $(filter %.c,$^) -o $@
build/web/ide.wasm: build/wasm/ide.wasm
	@mkdir -p $(@D)
	cp $< $@
build/web/BASIC.HLP: $(HELP)
	@mkdir -p $(@D)
	cp $< $@
build/web/%: src/plat/wasm/web/%
	@mkdir -p $(@D)
	cp $< $@

wasm-test: build/wasm/basic build/wasm/ide.wasm build/wasm/ext/qxtest.wasm build/web/lib/hid.qbx
	grep -q 'wasm/include/wasm.h' build/wasm/obj/plat/wasm/pterm.o.d # a changed WasmIrq rebuilds its users
	PY=$(PY) sh tests/host/native.sh $< build/wasm/ext/qxtest.wasm wasm32 audio
	BASIC_EXE=$< $(PY) tools/regress_test.py $<
	node tools/wasm/frame_test.mjs build/wasm/ide.wasm
	node tools/wasm/play_test.mjs build/wasm/basic.wasm
	node tools/wasm/scan_test.mjs build/wasm/basic.wasm
	node tools/wasm/hid_test.mjs build/wasm/basic.wasm
	node tools/wasm/upload_test.mjs
	node tools/wasm/gpu_test.mjs
	node tools/wasm/retrace_test.mjs build/wasm/basic.wasm
	BASIC_EXE=$< $(PY) tools/conformance.py

# ---- LTO: the C as bitcode, one module optimized whole by tools/lto.py (LLVM's tools), linked with the asm's
# objects into build/lto. PGO=1: what a training run never calls is cold (tools/pgo.py, build/lto/*.hot) ----

bitcode = $(patsubst build/c/%.obj,build/lto/%.bc,$(filter-out $(ASM_OBJ),$1))
hot = $(if $(PGO),--hot build/lto/$1.hot)

lto: build/lto/basic32.exe build/lto/ide32.exe build/lto/DOS32A.EXE build/lto/BASIC.HLP
build/lto/qbrt/%.bc: $(QBRT)/%.c build/c/qbrt/names.h
	@mkdir -p $(@D)
	$(CLANG) $(subst -std=c23,-std=gnu11,$(CFLAGS)) -flto -w -D__cdecl= -include build/c/qbrt/names.h $(QBRT_DOS_INC) \
		$(DEPFLAGS) -c $< -o $@
build/lto/obj/qbrt/%.bc: src/qbrt/%.c build/c/qbrt/names.h
	@mkdir -p $(@D)
	$(CLANG) $(CFLAGS) -flto -D__cdecl= -include build/c/qbrt/names.h $(subst -I,-isystem ,$(QBRT_DOS_INC)) \
		$(DEPFLAGS) -c $< -o $@
build/lto/obj/core/ui/%.bc: src/core/ui/%.c
	@mkdir -p $(@D)
	$(CLANG) $(CFLAGS) -flto -DAC=$(AC) $(DEPFLAGS) -c $< -o $@
build/lto/obj/%.bc: src/%.c
	@mkdir -p $(@D)
	$(CLANG) $(CFLAGS) -flto $(DEPFLAGS) -c $< -o $@

build/lto/prof/basic32.obj: $(call bitcode,$(BASIC_OBJ)) $(ASM_OBJ)
build/lto/prof/ide32.obj: $(call bitcode,$(IDE_OBJ)) $(ASM_OBJ)
build/lto/prof/%.obj:
	@mkdir -p $(@D)
	$(PY) tools/lto.py $(CLANG) $@ --profiling $(filter %.bc,$^) -- $(ASM_OBJ)
build/lto/%.hot: build/lto/prof/%.obj $(ASM_OBJ) | $(DOSBOX_BIN)
	$(PY) tools/pgo.py $@ build/lto/prof/$*.exe $(if $(findstring ide,$*),ide) -- $< $(ASM_OBJ)
.SECONDARY: build/lto/prof/basic32.obj build/lto/prof/ide32.obj

build/lto/basic32.exe: $(call bitcode,$(BASIC_OBJ)) $(ASM_OBJ) $(if $(PGO),build/lto/basic32.hot) | $(JWLINK)
	$(PY) tools/lto.py $(CLANG) build/lto/basic32.obj $(call hot,basic32) $(filter %.bc,$^) -- $(ASM_OBJ)
	$(PY) tools/doslink.py $@ build/lto/basic32.obj $(ASM_OBJ)
	$(PY) tools/lto_test.py $@
build/lto/ide32.exe: $(call bitcode,$(IDE_OBJ)) $(ASM_OBJ) $(if $(PGO),build/lto/ide32.hot) | $(JWLINK)
	$(PY) tools/lto.py $(CLANG) build/lto/ide32.obj $(call hot,ide32) $(filter %.bc,$^) -- $(ASM_OBJ)
	$(PY) tools/doslink.py $@ build/lto/ide32.obj $(ASM_OBJ)
build/lto/DOS32A.EXE: $(DOS32A)/dos32a.exe
	$(PY) tools/dos32a_quiet.py $< $@
build/lto/BASIC.HLP: $(HELP)
	cp $< $@
-include $(shell find build/lto -name '*.d' 2>/dev/null)

# ---- The rest ----

format:
	git ls-files 'src/*.[ch]' 'tests/*.[ch]' | grep -v -e qbrt/llrm/ -e comp/dfa.h -e io/gen.h -e io/msg.h \
		| xargs $(PY) tools/cfmt.py

clean:
	rm -rf build/c build/gcc build/host build/hostperf build/lto build/wasm build/web
