# ============================================================
# Fhzfhos Stage1.1 构建脚本
# 产物：build/fhos.img（裸磁盘镜像，dd 写 U 盘启动）
# 依赖：gcc(支持 -m32/-m64)、ld、objcopy、python3
# ============================================================

CC       := gcc
LD       := ld
OBJCOPY  := objcopy
PYTHON   := python3

BUILD    := build

# ---- 磁盘布局（LBA，512B/扇区） ----
STAGE2_SECTORS  := 31
BOOT32_LBA      := 32
BOOT32_SECTORS  := 96
BOOT32_MAX_KB   := 48
KERNEL64_LBA    := 128
KERNEL64_SECTORS := 512
KERNEL64_MAX_KB  := 256

# ---- 编译标志 ----
CFLAGS32 := -m32 \
    -ffreestanding -fno-pie -fno-pic -fno-stack-protector \
    -fno-builtin -fno-asynchronous-unwind-tables \
    -mno-sse -mno-mmx -mno-80387 \
    -O2 -Wall -Wextra -std=gnu99 -Iboot32

CFLAGS64 := -m64 \
    -ffreestanding -fno-pic -fno-pie -fno-stack-protector \
    -fno-builtin -mno-red-zone -fno-asynchronous-unwind-tables \
    -mno-sse -mno-mmx \
    -O2 -Wall -Wextra -std=gnu99 -Ikernel64

# ---- boot32 对象 ----
BOOT32_S := boot32/entry32.S boot32/longmode.S
BOOT32_C := boot32/paging.c
BOOT32_OBJS := $(patsubst %.S,$(BUILD)/%.o,$(BOOT32_S)) \
               $(patsubst %.c,$(BUILD)/%.o,$(BOOT32_C))

# ---- 用户程序（ring3 测试程序，链接基址 0x8000000000 = PML4[1] 用户槽） ----
USER_SRC  := user/user_prog.S
USER_SRC_HEAP := user/heap_prog.S
USER_ELF  := $(BUILD)/user_prog.elf
USER_BIN  := $(BUILD)/user_prog.bin
USER_BLOB := $(BUILD)/user_prog_blob.o
HEAP_BIN  := $(BUILD)/heap_prog.bin
HEAP_BLOB := $(BUILD)/heap_prog_blob.o

# ---- Stage1.8.4：fhcrt 用户态 CRT 支撑库（mingw 编译，固定基址 0x8050000000） ----
FHCRT_OBJ := $(BUILD)/fhcrt.o
FHCRT_PE  := $(BUILD)/fhcrt.pe
FHCRT_BIN := $(BUILD)/fhcrt.bin
FHCRT_BLOB:= $(BUILD)/fhcrt_blob.o
FHCRT_SYMS:= $(BUILD)/fhcrt_syms.h
FHCRT_LD  := tools/fhcrt.ld

# ---- kernel64 对象 ----
KERNEL64_S := kernel64/entry64.S kernel64/isr64.S kernel64/context.S \
               kernel64/syscall_entry.S kernel64/usermode_enter.S
KERNEL64_C := kernel64/kmain64.c kernel64/console.c kernel64/serial.c \
              kernel64/string.c kernel64/gdt.c kernel64/idt.c \
              kernel64/pic.c kernel64/pit.c kernel64/keyboard.c kernel64/mouse.c \
              kernel64/pmm.c kernel64/paging64.c kernel64/thread.c \
              kernel64/proc.c \
              kernel64/pci.c kernel64/ahci.c \
              kernel64/blk.c kernel64/fat32.c kernel64/vfs.c kernel64/fs_path.c \
              kernel64/fhrpc.c kernel64/syscall.c kernel64/usermode.c \
              kernel64/umsched.c kernel64/pe.c kernel64/win32.c \
              kernel64/wm.c \
              kernel64/gfx.c \
              kernel64/surf.c \
              kernel64/wincomp.c
KERNEL64_OBJS := $(patsubst %.S,$(BUILD)/%.o,$(KERNEL64_S)) \
                 $(patsubst %.c,$(BUILD)/%.o,$(KERNEL64_C)) \
                 $(USER_BLOB) $(HEAP_BLOB) $(FHCRT_BLOB)


.PHONY: all clean check

# 默认目标带上 PE 测试映像：CI（干净克隆、无 build/）也能直接 `make && make check` 通过
all: $(BUILD)/fhos.img $(BUILD)/EXEC.EXE $(BUILD)/BIG.EXE

# ---------- MBR ----------
$(BUILD)/mbr.bin: boot/mbr.S | $(BUILD)
	$(CC) -m32 -c -DSTAGE2_SECTORS=$(STAGE2_SECTORS) $< -o $(BUILD)/mbr.o
	$(LD) -m elf_i386 -Ttext 0x7C00 --oformat binary $(BUILD)/mbr.o -o $@
	@test $$(stat -c%s $@) -eq 512 || (echo "ERROR: MBR 不是 512 字节"; exit 1)
	@echo "[ok] mbr.bin  512 bytes"

# ---------- Stage2 ----------
$(BUILD)/stage2.bin: boot/stage2.S | $(BUILD)
	$(CC) -m32 -c -DBOOT32_LBA=$(BOOT32_LBA) -DKERNEL64_LBA=$(KERNEL64_LBA) $< -o $(BUILD)/stage2.o
	$(LD) -m elf_i386 -e pm_entry -Ttext 0x7E00 --oformat binary $(BUILD)/stage2.o -o $@
	@sz=$$(stat -c%s $@); \
	 if [ $$sz -gt $$(( $(STAGE2_SECTORS) * 512 )) ]; then \
	   echo "ERROR: stage2.bin 过大"; exit 1; fi
	@echo "[ok] stage2.bin $$(stat -c%s $@) bytes"

# ---------- boot32 ----------
$(BUILD)/boot32/%.o: boot32/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS32) -c $< -o $@

$(BUILD)/boot32/%.o: boot32/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS32) -c $< -o $@

$(BUILD)/boot32.bin: $(BOOT32_OBJS) boot32/linker.ld
	$(LD) -m elf_i386 -nostdlib -z noexecstack -T boot32/linker.ld -o $(BUILD)/boot32.elf $(BOOT32_OBJS)
	$(OBJCOPY) -O binary $(BUILD)/boot32.elf $@
	@sz=$$(stat -c%s $@); \
	 if [ $$sz -gt $$(( $(BOOT32_MAX_KB) * 1024 )) ]; then \
	   echo "ERROR: boot32 超出 $(BOOT32_MAX_KB)KB"; exit 1; fi
	@echo "[ok] boot32.bin $$(stat -c%s $@) bytes"

# ---------- 用户程序 ----------
$(USER_BIN): $(USER_SRC) | $(BUILD)
	$(CC) $(CFLAGS64) -c $< -o $(BUILD)/user_prog.o
	$(LD) -m elf_x86_64 -nostdlib -z noexecstack \
	      -Ttext 0x8000000000 -e _start --oformat binary \
	      -o $@ $(BUILD)/user_prog.o
	@echo "[ok] user_prog.bin $$(stat -c%s $@) bytes"

$(HEAP_BIN): $(USER_SRC_HEAP)
	$(CC) -c $(CFLAGS64) -o $(BUILD)/heap_prog.o $<
	$(LD) -m elf_x86_64 -nostdlib -Ttext 0x8000000000 -e _start \
	      -o $(BUILD)/heap_prog.elf $(BUILD)/heap_prog.o
	$(OBJCOPY) -O binary $(BUILD)/heap_prog.elf $@
	@echo "[ok] heap_prog.bin $$(stat -c%s $@) bytes"

$(HEAP_BLOB): $(HEAP_BIN)
	cd $(BUILD) && $(LD) -m elf_x86_64 -r -b binary -o heap_prog_blob.o heap_prog.bin

$(USER_BLOB): $(USER_BIN)
	cd $(BUILD) && $(LD) -m elf_x86_64 -r -b binary -o user_prog_blob.o user_prog.bin
	@echo "[ok] user_prog_blob.o"

# ---------- PE 测试映像（PE32+，ImageBase 0x8000000000） ----------
PE_CODE := $(BUILD)/pe_prog.bin
PE_EXE  := $(BUILD)/EXEC.EXE

$(PE_CODE): user/pe_prog.S | $(BUILD)
	$(CC) $(CFLAGS64) -c $< -o $(BUILD)/pe_prog.o
	$(LD) -m elf_x86_64 -nostdlib -z noexecstack \
	      -Ttext 0x1000 -e _start --oformat binary \
	      -o $@ $(BUILD)/pe_prog.o
	@echo "[ok] pe_prog.bin $$(stat -c%s $@) bytes"

$(PE_EXE): $(PE_CODE) tools/mkpe.py
	$(PYTHON) tools/mkpe.py --in $(PE_CODE) --out $@

# ---------- kernel64 ----------
$(BUILD)/kernel64/%.o: kernel64/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS64) -c $< -o $@

$(BUILD)/kernel64/%.o: kernel64/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS64) -I$(BUILD) -c $< -o $@

$(BUILD)/kernel64.bin: $(KERNEL64_OBJS) kernel64/linker.ld
	$(LD) -m elf_x86_64 -nostdlib -z noexecstack -T kernel64/linker.ld -o $(BUILD)/kernel64.elf $(KERNEL64_OBJS)
	$(OBJCOPY) -O binary $(BUILD)/kernel64.elf $@
	@sz=$$(stat -c%s $@); \
	 if [ $$sz -gt $$(( $(KERNEL64_MAX_KB) * 1024 )) ]; then \
	   echo "ERROR: kernel64 超出 $(KERNEL64_MAX_KB)KB"; exit 1; fi
	@echo "[ok] kernel64.bin $$(stat -c%s $@) bytes"

# ---------- 镜像 ----------
$(BUILD)/fhos.img: $(BUILD)/mbr.bin $(BUILD)/stage2.bin $(BUILD)/boot32.bin $(BUILD)/kernel64.bin tools/mkimg.py
	$(PYTHON) tools/mkimg.py \
		--mbr $(BUILD)/mbr.bin \
		--stage2 $(BUILD)/stage2.bin \
		--boot32 $(BUILD)/boot32.bin \
		--kernel64 $(BUILD)/kernel64.bin \
		--stage2-sectors $(STAGE2_SECTORS) \
		--boot32-sectors $(BOOT32_SECTORS) \
		--kernel64-sectors $(KERNEL64_SECTORS) \
		--out $@

$(BUILD):
	@mkdir -p $(BUILD)

check: $(BUILD)/fhos.img $(PE_EXE)
	$(PYTHON) tools/verify.py

# 写盘持久化掉电回环（需要 qemu-system-x86_64，不进默认 check/CI）
.PHONY: persist-test
persist-test: $(BUILD)/fhos.img
	$(PYTHON) tools/persist_test.py --img $(BUILD)/fhos.img

# ---- Stage1.11：真实 mingw PE 经 fhcrt stdio 写文件的掉电回环 ----
PERSIST_PE := $(BUILD)/PERSIST.EXE

$(PERSIST_PE): user/persist_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lmsvcrt -lkernel32
	@echo "[ok] PERSIST.EXE $$(stat -c%s $@) bytes (mingw PE32+ stdio)"

.PHONY: pe-persist-test
pe-persist-test: $(BUILD)/fhos.img $(PERSIST_PE)
	$(PYTHON) tools/pe_persist_test.py --profile stdio \
	    --img $(BUILD)/fhos.img --pe $(PERSIST_PE)

# ---- Stage1.11：真实 PE 经 Win32 CreateFileA/WriteFile 写文件 ----
W32FILE_PE := $(BUILD)/W32FILE.EXE

$(W32FILE_PE): user/winfile_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lkernel32
	@echo "[ok] W32FILE.EXE $$(stat -c%s $@) bytes (mingw PE32+ Win32 file API)"

.PHONY: w32-persist-test
w32-persist-test: $(BUILD)/fhos.img $(W32FILE_PE)
	$(PYTHON) tools/pe_persist_test.py --profile win32 \
	    --img $(BUILD)/fhos.img --pe $(W32FILE_PE)

# ---- Stage2.1：PE 命名空间操作（目录/删除/改名/截断/chdir）掉电回环 ----
FSOPS_PE := $(BUILD)/FSOPS.EXE

$(FSOPS_PE): user/fsops_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lkernel32
	@echo "[ok] FSOPS.EXE $$(stat -c%s $@) bytes (mingw PE32+ namespace ops)"

.PHONY: fsops-test
fsops-test: $(BUILD)/fhos.img $(FSOPS_PE)
	$(PYTHON) tools/pe_persist_test.py --profile fsops \
	    --img $(BUILD)/fhos.img --pe $(FSOPS_PE)

# ---- Stage2.2a：真实 PE 经 user32/gdi32 stub 在帧缓冲画窗口 ----
GUI_PE := $(BUILD)/GUI.EXE

$(GUI_PE): user/gui_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lgdi32 -luser32 -lkernel32
	@echo "[ok] GUI.EXE $$(stat -c%s $@) bytes (mingw PE32+ GDI window)"

.PHONY: gui-test
gui-test: $(BUILD)/fhos.img $(GUI_PE)
	$(PYTHON) tools/gui_pe_test.py \
	    --img $(BUILD)/fhos.img --pe $(GUI_PE)

# ---- Stage2.2b：PE 经 73 号调用轮询键盘，按键改变画面 ----
INPUT_PE := $(BUILD)/INPUT.EXE

$(INPUT_PE): user/input_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lgdi32 -luser32 -lkernel32
	@echo "[ok] INPUT.EXE $$(stat -c%s $@) bytes (keyboard input PE)"

.PHONY: input-test
input-test: $(BUILD)/fhos.img $(INPUT_PE)
	$(PYTHON) tools/input_pe_test.py \
	    --img $(BUILD)/fhos.img --pe $(INPUT_PE)

# ---- Stage2.2c：GetMessageA 阻塞消息循环 PE ----
MSG_PE := $(BUILD)/MSG.EXE

$(MSG_PE): user/msg_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lgdi32 -luser32 -lkernel32
	@echo "[ok] MSG.EXE $$(stat -c%s $@) bytes (GetMessage loop PE)"

.PHONY: msg-test
msg-test: $(BUILD)/fhos.img $(MSG_PE)
	$(PYTHON) tools/msg_pe_test.py \
	    --img $(BUILD)/fhos.img --pe $(MSG_PE)

# ---- Stage2.2d：PE 退出回收 -> 内核 WM 接管 ----
.PHONY: handoff-test
handoff-test: $(BUILD)/fhos.img $(MSG_PE)
	$(PYTHON) tools/pe_wm_handoff_test.py \
	    --img $(BUILD)/fhos.img --pe $(MSG_PE)

# ---- Stage2.2e：完整键盘（VK/E0）+ 可编辑文本框 PE ----
EDIT_PE := $(BUILD)/EDIT.EXE

$(EDIT_PE): user/edit_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lgdi32 -luser32 -lkernel32
	@echo "[ok] EDIT.EXE $$(stat -c%s $@) bytes (editable textbox PE)"

.PHONY: edit-test
edit-test: $(BUILD)/fhos.img $(EDIT_PE)
	$(PYTHON) tools/edit_pe_test.py \
	    --img $(BUILD)/fhos.img --pe $(EDIT_PE)

# ---- Stage1.13：多簇写/跨簇追加/覆盖收缩 掉电边界测试 ----
FSBIG_PE := $(BUILD)/FSBIG.EXE

$(FSBIG_PE): user/fsbound_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lmsvcrt -lkernel32
	@echo "[ok] FSBIG.EXE $$(stat -c%s $@) bytes (FAT boundary PE)"

.PHONY: fsbound-test
fsbound-test: $(BUILD)/fhos.img $(FSBIG_PE)
	$(PYTHON) tools/fsbound_test.py --img $(BUILD)/fhos.img --pe $(FSBIG_PE)

# ---- Stage2.2f1：离屏表面 + wm 桌面合成 ----
.PHONY: surf-test
surf-test: $(BUILD)/fhos.img
	$(PYTHON) tools/surf_comp_test.py --img $(BUILD)/fhos.img

# ---- Stage2.2f1b：PE GDI 重定向到窗口表面 + ReleaseDC 合成 ----
WND_PE := $(BUILD)/WND.EXE

$(WND_PE): user/wnd_demo.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lgdi32 -luser32 -lkernel32
	@echo "[ok] WND.EXE $$(stat -c%s $@) bytes (client-surface window PE)"

.PHONY: wnd-test
wnd-test: $(BUILD)/fhos.img $(WND_PE)
	$(PYTHON) tools/wnd_comp_test.py \
	    --img $(BUILD)/fhos.img --pe $(WND_PE)

clean:
	rm -rf $(BUILD)
# 6MB 映像的同一份代码：验证"映像可以超过 2MB"（Stage1.8.2）
$(BUILD)/BIG.EXE: $(BUILD)/pe_prog.bin
	python3 tools/mkpe.py --in $< --out $@ --image-mb 6

# ---- Stage1.8.3：真正的 Windows PE32+ 程序（mingw-w64 交叉编译，带导入表） ----
MINGW := x86_64-w64-mingw32-gcc

$(BUILD)/WIN.EXE: user/win32_hello.c | $(BUILD)
	$(MINGW) -nostartfiles -O2 -Wall \
	    -Wl,--entry,_start -Wl,--subsystem,console \
	    -Wl,--image-base,0x8000000000 \
	    -o $@ $< -lkernel32
	@echo "[ok] WIN.EXE $$(stat -c%s $@) bytes (mingw-w64 PE32+)"

# ---- Stage1.8.4：fhcrt 规则 ----
$(FHCRT_OBJ): user/fhcrt.c | $(BUILD)
	$(MINGW) -ffreestanding -nostdlib -fno-builtin -fno-stack-protector \
	    -fno-asynchronous-unwind-tables -mno-red-zone -O2 -Wall -Wextra \
	    -c $< -o $@

$(FHCRT_PE): $(FHCRT_OBJ) $(FHCRT_LD)
	x86_64-w64-mingw32-ld -m i386pep -nostdlib -e 0 -T $(FHCRT_LD) \
	    --image-base 0 --file-alignment 0x200 --section-alignment 0x200 \
	    -o $@ $(FHCRT_OBJ)

$(FHCRT_BIN): $(FHCRT_PE)
	x86_64-w64-mingw32-objcopy -O binary -j .fcrt $< $@
	@echo "[ok] fhcrt.bin $$(stat -c%s $@) bytes"

$(FHCRT_SYMS): $(FHCRT_PE) tools/mkfhcrt.py
	$(PYTHON) tools/mkfhcrt.py $(FHCRT_PE) $@

$(FHCRT_BLOB): $(FHCRT_BIN)
	cd $(BUILD) && $(LD) -m elf_x86_64 -r -b binary -o fhcrt_blob.o fhcrt.bin
	@echo "[ok] fhcrt_blob.o"

# win32.c 需要生成的符号表头文件
$(BUILD)/kernel64/win32.o: $(FHCRT_SYMS)
