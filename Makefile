.DEFAULT_GOAL := all
BUILD_DIR := build
ifneq (,$(filter run-workstation run-codex ladybird-image run-ladybird lady test-lady test-lady-guest test-libweb test-libweb-dual test-browser-rich package-ladybird,$(MAKECMDGOALS)))
BUILD_DIR := build/accelerated
WITH_LADYBIRD := 1
LADYBIRD_ENTITIES := 1
endif
DISK_IMAGE := $(BUILD_DIR)/vibeos.img
VIDEO_WIDTH ?= 1280
VIDEO_HEIGHT ?= 800
MEMORY ?= 512
AUDIO_BACKEND ?= pipewire
QEMU_ACCEL ?= $(if $(wildcard /dev/kvm),-accel kvm -cpu host,-accel tcg -cpu max)
QEMU_BASE = qemu-system-x86_64 $(QEMU_ACCEL) -machine pc,vmport=on -m $(MEMORY) -drive file=$(DISK_IMAGE),format=raw,if=ide -serial stdio -nic user,model=e1000
QEMU_DISPLAY ?= sdl,gl=on
QEMU_GL = -vga none -device virtio-vga-gl -display $(QEMU_DISPLAY)
QEMU_SOUND = -device intel-hda -device hda-output,audiodev=vibe

CFLAGS := -m32 -std=gnu99 -ffreestanding -fno-builtin -fno-pic -fno-pie \
	-fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-sse2 \
	-mno-mmx -Wall -Wextra -O2

include kernel/doom/doom.mk
include kernel/net/net.mk
include ports/ladybird/port.mk
USER_EXTRA += cc
include user/user.mk
DRIVER_OBJECTS := $(addprefix $(BUILD_DIR)/,gpu/transport.o gpu/scanout.o gpu/virgl.o appfs.o)
DRIVER_OBJECTS += $(addprefix $(BUILD_DIR)/x64/,enter.o paging.o elf.o syscall.o)
GUEST_OBJECTS = $(BUILD_DIR)/kernel.o $(BUILD_DIR)/audio.o $(DRIVER_OBJECTS) $(NET_OBJECTS) $(DOOM_OBJECTS)

.PHONY: all clean image run-qemu run screenshots test vmware FORCE
all: image vmware

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/%.o: kernel/%.asm | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	nasm -f elf32 $< -o $@

$(BUILD_DIR)/%.o: kernel/%.c | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	gcc $(CFLAGS) -Os -MMD -MP -c $< -o $@

-include $(DRIVER_OBJECTS:.o=.d)

DESKTOP_HEADERS := $(wildcard kernel/*.inc kernel/net/*.inc kernel/net/*.h kernel/*.h kernel/gpu/*.h kernel/gpu/*.inc kernel/ui/*.inc kernel/ui/*.h kernel/x64/*.inc kernel/x64/*.h) kernel/doom/platform.h
$(BUILD_DIR)/kernel.o: kernel/kernel.c $(DESKTOP_HEADERS) | $(BUILD_DIR)
	gcc $(CFLAGS) -Ikernel/doom/include -MMD -MP -c $< -o $@

$(BUILD_DIR)/audio.o: kernel/audio.c kernel/audio.h kernel/pci.h | $(BUILD_DIR)
	gcc $(CFLAGS) -MMD -MP -c $< -o $@

-include $(BUILD_DIR)/kernel.d $(BUILD_DIR)/audio.d

$(BUILD_DIR)/kernel.elf: $(BUILD_DIR)/start.o $(BUILD_DIR)/jobs.o $(GUEST_OBJECTS) kernel/linker.ld
	ld -m elf_i386 --build-id=sha1 -nostdlib -T kernel/linker.ld -o $@ $(BUILD_DIR)/start.o $(BUILD_DIR)/jobs.o $(GUEST_OBJECTS)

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

SHARE_SAMPLE_NAMES := palette.c orbit.vibe ui_demo.c ui_demo.vibe life.vibe synth.vibe pong.vibe mandel.vibe
SHARE_SAMPLES := $(addprefix $(BUILD_DIR)/appdir/share/,$(SHARE_SAMPLE_NAMES))
$(BUILD_DIR)/appdir/share/%: user/samples/%
	@mkdir -p $(dir $@)
	cp $< $@

AGENT_SHARE := $(BUILD_DIR)/appdir/share/agent/AGENTS.md $(BUILD_DIR)/appdir/share/agent/TROUBLESHOOTING.md
$(BUILD_DIR)/appdir/share/agent/AGENTS.md: AGENTS.md
	@mkdir -p $(dir $@)
	cp $< $@
$(BUILD_DIR)/appdir/share/agent/TROUBLESHOOTING.md: docs/TROUBLESHOOTING.md
	@mkdir -p $(dir $@)
	cp $< $@

WALLPAPER_SOURCES := $(wildcard assets/wallpapers/*)
WALLPAPER_STAMP := $(BUILD_DIR)/wallpapers.stamp
$(WALLPAPER_STAMP): scripts/build-wallpapers.py $(WALLPAPER_SOURCES) | $(BUILD_DIR)
	python3 scripts/build-wallpapers.py assets/wallpapers $(BUILD_DIR)/appdir/share/wallpapers
	touch $@

REPO_STAMP := $(BUILD_DIR)/repo.stamp
$(REPO_STAMP): scripts/build-vpkg.py scripts/build-vku.py $(USER_ELFS) $(BUILD_DIR)/kernel.bin | $(BUILD_DIR)
	python3 scripts/build-vpkg.py repo $(BUILD_DIR)/appdir/bin $(BUILD_DIR)/appdir/share/repo
	python3 scripts/build-vku.py $(BUILD_DIR)/kernel.bin $(BUILD_DIR)/appdir/share/repo/kernel-update.vku --verify
	touch $@

HELP_BOOK := $(BUILD_DIR)/appdir/share/help.vhb
$(HELP_BOOK): scripts/build-help.py $(wildcard docs/help/*.md) docs/help
	python3 scripts/build-help.py docs/help $@

image: $(DISK_IMAGE)
$(DISK_IMAGE): $(LADY_FONT) $(HELP_BOOK) $(SHARE_SAMPLES) $(AGENT_SHARE) $(WALLPAPER_STAMP) $(REPO_STAMP) $(BUILD_DIR)/boot.bin $(BUILD_DIR)/stage2.bin $(BUILD_DIR)/kernel.bin $(USER_ELFS) scripts/build-image.py scripts/disk_access.py scripts/appfs.py
	python3 scripts/build-image.py $@ --build $(BUILD_DIR) --appdir $(BUILD_DIR)/appdir

.PHONY: iso
iso: $(BUILD_DIR)/vibeos-installer.iso
$(BUILD_DIR)/vibeos-installer.iso: $(DISK_IMAGE) boot/iso_boot.asm scripts/build-iso.py
	python3 scripts/build-iso.py $@ --build $(BUILD_DIR) --image $(DISK_IMAGE)

vmware: $(BUILD_DIR)/vibeos.vmdk $(BUILD_DIR)/vibeos.vmx
$(BUILD_DIR)/vibeos.vmdk: $(DISK_IMAGE) scripts/mkvmdk.sh
	sh scripts/mkvmdk.sh $(DISK_IMAGE) $@
$(BUILD_DIR)/vibeos.vmx: scripts/mkvmx.sh | $(BUILD_DIR)/vibeos.vmdk
	sh scripts/mkvmx.sh $@

run-qemu: image
	$(QEMU_BASE) -vga std -audiodev none,id=vibe $(QEMU_SOUND) -display none

run: image
	qemu-system-x86_64 $(QEMU_ACCEL) -machine pc,vmport=on -m $(MEMORY) -drive file=$(DISK_IMAGE),format=raw,if=ide -serial stdio -nic user,model=e1000,hostfwd=tcp:127.0.0.1:2222-:22 -vga std -audiodev $(AUDIO_BACKEND),id=vibe $(QEMU_SOUND)

.PHONY: run-gl test-graphics test-virgl test-svga
run-gl: image
	qemu-system-x86_64 $(QEMU_ACCEL) -machine pc,vmport=on -m $(MEMORY) -drive file=$(DISK_IMAGE),format=raw,if=ide -serial stdio -nic user,model=e1000,hostfwd=tcp:127.0.0.1:2222-:22 $(QEMU_GL) -audiodev $(AUDIO_BACKEND),id=vibe $(QEMU_SOUND)

# Only ladybird-source accesses the network. These build the ported
# HTML and URL components with VibeOS, not the upstream GUI executable.
.PHONY: ladybird-source ladybird-image run-ladybird test-libweb test-libweb-dual test-browser-rich package-ladybird
ladybird-source:
	LADYBIRD_SRC="$(LADYBIRD_SRC)" scripts/ladybird-build.sh fetch
ladybird-image: all
package-ladybird: package-desktop
run-ladybird: run-gl
.PHONY: run-workstation run-codex test-vibecc test-help
run-workstation run-codex: vmware
	python3 scripts/run-workstation.py $(BUILD_DIR)/vibeos.vmx $(if $(filter run-codex,$@),--codex)
test-vibecc: image
	python3 scripts/test-vibecc.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-vibecc-guest
.PHONY: test-login test-canvas test-vibe test-vibeui test-artcraft test-antigravity test-ssh test-themes-mixer-telemetry test-update-rollback test-iso-install
test-canvas: image
	python3 scripts/test-canvas.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-canvas-guest
test-vibe: image
	python3 scripts/test-vibe.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-vibe-guest
test-vibeui: image
	python3 scripts/test-vibeui.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-vibeui-guest
test-artcraft: image
	python3 scripts/test-artcraft.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-artcraft-guest
test-antigravity: image
	python3 scripts/test-antigravity-suite.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-antigravity-guest
test-ssh: image
	python3 scripts/test-ssh.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-ssh-guest
test-themes-mixer-telemetry: image
	python3 scripts/test-themes-mixer-telemetry.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-themes-guest
test-update-rollback: image
	python3 scripts/test-update-rollback.py --image $(DISK_IMAGE) --output $(BUILD_DIR)/test-update-guest
test-iso-install: iso
	python3 scripts/test-iso-install.py $(BUILD_DIR)/vibeos-installer.iso --output $(BUILD_DIR)/test-iso-guest
test-login: image
	python3 scripts/test-login.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-login
test-help: image
	python3 scripts/test-help.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-help
test-libweb-dual: image
	python3 scripts/test-libweb-dual.py $(DISK_IMAGE) --output $(BUILD_DIR)/libweb-dual
test-browser-rich: image
	python3 scripts/test-browser-rich.py $(DISK_IMAGE) --output $(BUILD_DIR)/rich
test-libweb: image test-lady test-liburl test-libjs
	python3 scripts/test-libweb.py $(DISK_IMAGE) --output $(BUILD_DIR)/libweb-test
	python3 scripts/test-ladybird-entities.py $(BUILD_DIR) --source "$(LADYBIRD_SRC)" --liburl

test-graphics: image
	python3 scripts/test-graphics.py $(DISK_IMAGE) --output $(BUILD_DIR)/graphics-test

test-svga: image
	python3 scripts/test-svga.py $(DISK_IMAGE)

test-virgl: | $(BUILD_DIR)
	gcc -std=gnu11 -Wall -Wextra -O2 -Ikernel/gpu tests/virgl-render.c kernel/gpu/virgl.c -lvirglrenderer -o $(BUILD_DIR)/virgl-render
	$(BUILD_DIR)/virgl-render

screenshots: image
	sh scripts/qemu-screenshots.sh $(DISK_IMAGE) $(BUILD_DIR)/screenshots

test: test-unit image
	python3 scripts/test-os.py $(DISK_IMAGE)

# This deletes the image and its saved data. Ordinary rebuilds preserve data.
clean:
	rm -rf $(BUILD_DIR)

.PHONY: run-vmware doom-image
run-vmware: vmware
	vmrun -T ws start "$(abspath $(BUILD_DIR)/vibeos.vmx)" gui
# Use WAD=/absolute/path/doom.wad for your own original game data.
doom-image: image
	$(if $(WAD),,python3 scripts/doom-assets.py fetch)
	python3 scripts/doom-assets.py install $(DISK_IMAGE) $(if $(WAD),"$(WAD)",assets/freedoom2.wad)
	$(MAKE) vmware

.PHONY: test-unit test-doom
test-unit: test-doom-runtime test-native $(BUILD_DIR)/wm-check $(BUILD_DIR)/scroll-check
	python3 tests/test_shell.py
	python3 tests/test_disk_images.py
	$(BUILD_DIR)/wm-check
	$(BUILD_DIR)/scroll-check
	python3 tests/test_accounts.py
	python3 tests/test_account_repair.py
	python3 tests/test_codex_bridge.py
	gcc -Wall -Wextra -O2 tests/test-vibecc.c -o $(BUILD_DIR)/test-vibecc
	$(BUILD_DIR)/test-vibecc
	gcc -Wall -Wextra -O2 tests/test-vibe.c -o $(BUILD_DIR)/test-vibe
	$(BUILD_DIR)/test-vibe
	gcc -Wall -Wextra -O2 tests/test-vibeui.c -o $(BUILD_DIR)/test-vibeui
	$(BUILD_DIR)/test-vibeui
	gcc -Wall -Wextra -O2 -DAUDIO_HOST_TEST tests/test-audio-mixer.c -o $(BUILD_DIR)/test-audio-mixer
	$(BUILD_DIR)/test-audio-mixer
	gcc -Wall -Wextra -O2 -fsanitize=address,undefined tests/test-telemetry.c -o $(BUILD_DIR)/test-telemetry
	$(BUILD_DIR)/test-telemetry
	gcc -Wall -Wextra -O2 -fsanitize=address,undefined tests/test-vpkg.c -o $(BUILD_DIR)/test-vpkg
	$(BUILD_DIR)/test-vpkg
	gcc -Wall -Wextra -O2 -fsanitize=address,undefined tests/test-snapshot.c -o $(BUILD_DIR)/test-snapshot
	$(BUILD_DIR)/test-snapshot

.PHONY: test-native
test-native: $(USER_ELFS)
	python3 tests/test_appfs.py
	gcc -Wall -Wextra -O2 tests/test-elf64.c kernel/x64/elf.c -o $(BUILD_DIR)/test-elf64
	$(BUILD_DIR)/test-elf64 $(USER_ELFS)
	gcc -m32 -ffreestanding -fno-builtin -fno-pie -no-pie -fno-stack-protector -nostdlib -Wl,-Ttext-segment=0x12000000 -O2 tests/test-syscall.c kernel/x64/syscall.c kernel/x64/paging.c -o $(BUILD_DIR)/test-syscall
	$(BUILD_DIR)/test-syscall

$(BUILD_DIR)/wm-check $(BUILD_DIR)/scroll-check: $(BUILD_DIR)/%: tests/%.c kernel/kernel.c $(DESKTOP_HEADERS) | $(BUILD_DIR)
	gcc -m32 -Ikernel/doom/include -Os -ffreestanding -fno-builtin -fno-pie -no-pie -nostdlib -fno-stack-protector -ffunction-sections -fdata-sections -Wl,--gc-sections $< -o $@

test-doom: doom-image test-unit
	python3 scripts/test-os.py $(DISK_IMAGE) --doom

.PHONY: test-desktop test-audio test-network test-files test-vmware
test-network: image
	python3 scripts/test-browser.py $(DISK_IMAGE)

test-files: image
	python3 scripts/test-files.py $(DISK_IMAGE)

test-vmware: doom-image
	python3 scripts/test-vmware.py $(DISK_IMAGE)

test-desktop: image
	python3 scripts/test-desktop.py $(DISK_IMAGE)
test-audio: doom-image
	python3 scripts/test-audio.py $(DISK_IMAGE)

.PHONY: test-jobs
test-jobs: image
	python3 scripts/test-jobs.py $(DISK_IMAGE)

.PHONY: package-desktop test-session test-game-window
package-desktop: $(LADY_FONT) $(HELP_BOOK) $(SHARE_SAMPLES) $(AGENT_SHARE) $(WALLPAPER_STAMP) $(REPO_STAMP) $(BUILD_DIR)/boot.bin $(BUILD_DIR)/stage2.bin $(BUILD_DIR)/kernel.bin $(USER_ELFS) doom-assets
	python3 scripts/package-vm.py --build $(BUILD_DIR) --apps $(USER_ELFS)

test-session: doom-image
	python3 scripts/test-session.py $(DISK_IMAGE)

test-game-window: doom-image
	python3 scripts/test-doom-window.py $(DISK_IMAGE)
