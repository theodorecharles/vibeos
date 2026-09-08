.DEFAULT_GOAL := all
BUILD_DIR := build
DISK_IMAGE := $(BUILD_DIR)/vibeos.img
VIDEO_WIDTH ?= 1280
VIDEO_HEIGHT ?= 800
MEMORY ?= 128
CFLAGS := -m32 -std=gnu99 -ffreestanding -fno-builtin -fno-pic -fno-pie \
	-fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-sse2 \
	-mno-mmx -Wall -Wextra -O2

-include kernel/doom/doom.mk

.PHONY: all clean image run-qemu run screenshots test vmware FORCE
all: image vmware

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/start.o: kernel/start.asm | $(BUILD_DIR)
	nasm -f elf32 $< -o $@

$(BUILD_DIR)/kernel.o: kernel/kernel.c kernel/doom/platform.h | $(BUILD_DIR)
	gcc $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel.elf: $(BUILD_DIR)/start.o $(BUILD_DIR)/kernel.o $(DOOM_OBJECTS) kernel/linker.ld
	ld -m elf_i386 -nostdlib -T kernel/linker.ld -o $@ $(BUILD_DIR)/start.o $(BUILD_DIR)/kernel.o $(DOOM_OBJECTS)

$(BUILD_DIR)/kernel.bin: $(BUILD_DIR)/kernel.elf
	objcopy -O binary $< $@

$(BUILD_DIR)/video.cfg: FORCE | $(BUILD_DIR)
	@printf '%s %s\n' '$(VIDEO_WIDTH)' '$(VIDEO_HEIGHT)' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

$(BUILD_DIR)/stage2.bin: boot/stage2.asm $(BUILD_DIR)/kernel.bin $(BUILD_DIR)/video.cfg
	@bytes=$$(stat -c%s $(BUILD_DIR)/kernel.bin); sectors=$$(( (bytes + 511) / 512 )); \
	nasm -f bin -D KERNEL_SECTORS=$$sectors -D VIDEO_WIDTH=$(VIDEO_WIDTH) -D VIDEO_HEIGHT=$(VIDEO_HEIGHT) $< -o $@

$(BUILD_DIR)/boot.bin: boot/boot.asm | $(BUILD_DIR)
	nasm -f bin $< -o $@

image: $(DISK_IMAGE)
$(DISK_IMAGE): $(BUILD_DIR)/boot.bin $(BUILD_DIR)/stage2.bin $(BUILD_DIR)/kernel.bin scripts/build-image.py
	python3 scripts/build-image.py $@ --build $(BUILD_DIR)

vmware: $(BUILD_DIR)/vibeos.vmdk $(BUILD_DIR)/vibeos.vmx
$(BUILD_DIR)/vibeos.vmdk: $(DISK_IMAGE) scripts/mkvmdk.sh
	sh scripts/mkvmdk.sh $(DISK_IMAGE) $@
$(BUILD_DIR)/vibeos.vmx: $(BUILD_DIR)/vibeos.vmdk scripts/mkvmx.sh
	sh scripts/mkvmx.sh $@

run-qemu: image
	qemu-system-i386 -m $(MEMORY) -vga std -drive file=$(DISK_IMAGE),format=raw,if=ide -serial stdio -display none -no-reboot

run: image
	qemu-system-i386 -m $(MEMORY) -vga std -drive file=$(DISK_IMAGE),format=raw,if=ide -serial stdio -no-reboot

screenshots: image
	sh scripts/qemu-screenshots.sh $(DISK_IMAGE) $(BUILD_DIR)/screenshots

test: test-unit image
	python3 scripts/test-os.py $(DISK_IMAGE)

# This deletes the image and its saved data. Ordinary rebuilds preserve data.
clean:
	rm -rf $(BUILD_DIR)

.PHONY: doom-image
# Use WAD=/absolute/path/doom.wad for your own original game data.
doom-image: image
	$(if $(WAD),,python3 scripts/doom-assets.py fetch)
	python3 scripts/doom-assets.py install $(DISK_IMAGE) $(if $(WAD),"$(WAD)",assets/freedoom2.wad)
	$(MAKE) vmware

.PHONY: test-unit test-doom
test-unit: test-doom-runtime $(BUILD_DIR)/wm-check
	python3 tests/test_shell.py
	python3 tests/test_disk_images.py
	$(BUILD_DIR)/wm-check

$(BUILD_DIR)/wm-check: tests/wm-check.c kernel/kernel.c | $(BUILD_DIR)
	gcc -m32 -Os -ffreestanding -fno-builtin -fno-pie -no-pie -nostdlib -fno-stack-protector -ffunction-sections -fdata-sections -Wl,--gc-sections $< -o $@

test-doom: doom-image test-unit
	python3 scripts/test-os.py $(DISK_IMAGE) --doom
