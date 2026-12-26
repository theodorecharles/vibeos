# Original DOOM engine, compiled freestanding without host libc/SDL/X11.
DOOM_DIR := third_party/doomgeneric
DOOM_NAMES := dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop d_main d_mode d_net f_finale f_wipe g_game hu_lib hu_stuff info i_cdmus i_endoom i_joystick i_scale i_sound i_system i_timer memio mus2mid m_argv m_bbox m_cheat m_config m_controls m_fixed m_menu m_misc m_random p_ceilng p_doors p_enemy p_floor p_inter p_lights p_map p_maputl p_mobj p_plats p_pspr p_saveg p_setup p_sight p_spec p_switch p_telept p_tick p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky r_things sha1 sounds statdump st_lib st_stuff s_sound tables v_video wi_stuff w_checksum w_file w_main w_wad z_zone w_file_stdc i_input i_video doomgeneric
DOOM_OBJECTS := $(addprefix $(BUILD_DIR)/doom/,$(addsuffix .o,$(DOOM_NAMES))) $(BUILD_DIR)/doom/runtime.o $(BUILD_DIR)/doom/platform.o $(BUILD_DIR)/doom/sound.o $(BUILD_DIR)/doom/music.o
DOOM_CFLAGS := $(CFLAGS) -nostdinc -isystem $(shell gcc -print-file-name=include) -Ikernel/doom/include -I$(DOOM_DIR) -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -DNORMALUNIX -DVIBEOS_SOUND -fno-strict-aliasing -fwrapv -Wno-unused-parameter -Wno-unused-variable -Wno-unused-function -Wno-missing-field-initializers -Wno-sign-compare

$(BUILD_DIR)/doom:
	mkdir -p $@

$(BUILD_DIR)/doom/%.o: $(DOOM_DIR)/%.c $(wildcard $(DOOM_DIR)/*.h) $(wildcard kernel/doom/include/*.h) | $(BUILD_DIR)/doom
	gcc $(DOOM_CFLAGS) -c $< -o $@

$(BUILD_DIR)/doom/runtime.o: kernel/doom/runtime.c kernel/doom/platform.h $(wildcard kernel/doom/include/*.h) | $(BUILD_DIR)/doom
	gcc $(DOOM_CFLAGS) -c $< -o $@

$(BUILD_DIR)/doom/platform.o: kernel/doom/platform.c kernel/doom/platform.h $(wildcard kernel/doom/include/*.h) | $(BUILD_DIR)/doom
	gcc $(DOOM_CFLAGS) -c $< -o $@

.PHONY: doom-assets
# Freely distributable game data. A user-owned IWAD can be supplied with WAD=path.
doom-assets:
	python3 scripts/doom-assets.py fetch

.PHONY: doom-objects
doom-objects: $(DOOM_OBJECTS)

# Tests run our exact 32-bit freestanding runtime via Linux int 0x80 syscalls.
.PHONY: test-doom-runtime
test-doom-runtime: $(BUILD_DIR)/doom/runtime.o
	gcc $(DOOM_CFLAGS) -Ikernel/doom -c tests/doom-runtime-test.c -o $(BUILD_DIR)/doom-runtime-test.o
	ld -m elf_i386 -nostdlib -e _start -o $(BUILD_DIR)/doom-runtime-test $(BUILD_DIR)/doom-runtime-test.o $(BUILD_DIR)/doom/runtime.o
	$(BUILD_DIR)/doom-runtime-test

.PHONY: test-doom-save
test-doom-save: image
	python3 scripts/test-doom-saves.py $(DISK_IMAGE)

$(BUILD_DIR)/doom/sound.o: kernel/doom/sound.c kernel/audio.h kernel/doom/platform.h $(wildcard $(DOOM_DIR)/*.h) | $(BUILD_DIR)/doom
	gcc $(DOOM_CFLAGS) -c $< -o $@

$(BUILD_DIR)/doom/music.o: kernel/doom/music.c third_party/tinymidiloader/tml.h kernel/audio.h kernel/doom/platform.h $(wildcard $(DOOM_DIR)/*.h) | $(BUILD_DIR)/doom
	gcc $(DOOM_CFLAGS) -c $< -o $@
