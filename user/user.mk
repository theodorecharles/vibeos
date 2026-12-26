# Native VibeOS applications. Optional ports can add a name to USER_EXTRA
# and provide the corresponding $(BUILD_DIR)/user/<name>.o rule.
USER_NAMES := wc file probe fault spin vibe git \
    calc cal grep sort diff hash hex csv json base64 compress vpak units bench64 sysdiag search64 fmt \
    artsuite artcraft photocraft anicraft craftanything vectorcraft figcraft designcraft \
    wordcraft gridcraft deckcraft pdfcraft soundcraft filmcraft cadcraft solidcraft \
    effectcraft lightcraft texturecraft materialcraft \
    vibehub vibeinstall vibemixer vibethemes vibedebug vibeupdate vibesys vibegit \
    vibeide vibedb vibediff viberegex vibeflow hexstudio vibefont vibeforge vibebench vibenotes \
    planetarium circuitlab vibeplot vibechem vibephysics vibetracer chip8 vibefractal \
    vibemath vibecrypto vibematrix vibescope vibestats vibefluid vibecube vibegeo \
    vibenet vibepcb vibecpu vibelisp vibeoptics vibedna vibeturing vibemarket \
    vibeterrain vibeem vibedsp vibestruct vibezip \
    vibepiano vibesfx vibetracker vibedrums vibeguitar vibepod viberadio \
    vibe3d vibeart vibeplan vibecolor vibebooks vibedemo vibebox \
    vibechess vibemaze vibetype vibesudoku vibemind vibecards vibeworld vibemines \
    vibecity viberacer vibemap vibeinvaders vibehop viberogue vibegolf vibesurf \
    vibelaunch vibeflight vibeboard vibelex $(USER_EXTRA)
USER_ELFS := $(addprefix $(BUILD_DIR)/appdir/bin/,$(USER_NAMES))
USER_OBJS := $(addprefix $(BUILD_DIR)/user/,$(addsuffix .o,$(USER_NAMES))) $(BUILD_DIR)/user/start.o
USER_FLAGS := -m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-pie \
    -fno-pic -fno-asynchronous-unwind-tables -mno-red-zone -ffunction-sections -fdata-sections \
    -Wall -Wextra -MMD -MP -Iuser
USER_CFLAGS := $(USER_FLAGS) -std=gnu11
USER_CXXFLAGS := $(USER_FLAGS) -std=c++23 -fno-exceptions -fno-rtti -fno-threadsafe-statics

.PHONY: userland test-user
userland: $(USER_ELFS)

test-user: image
	python3 scripts/test-user.py $(DISK_IMAGE) --output $(BUILD_DIR)/test-user

$(BUILD_DIR)/user $(BUILD_DIR)/appdir/bin:
	mkdir -p $@

$(BUILD_DIR)/user/start.o: user/start.S kernel/x64/abi.h | $(BUILD_DIR)/user
	gcc -m64 -c $< -o $@

$(BUILD_DIR)/user/%.o: user/%.c user/vibe.h kernel/x64/abi.h | $(BUILD_DIR)/user
	gcc $(USER_CFLAGS) -c $< -o $@

$(BUILD_DIR)/user/%.o: user/%.cpp user/vibe.h kernel/x64/abi.h | $(BUILD_DIR)/user
	g++ $(USER_CXXFLAGS) -c $< -o $@

$(USER_ELFS): $(BUILD_DIR)/appdir/bin/%: $(BUILD_DIR)/user/%.o $(BUILD_DIR)/user/start.o user/user.ld | $(BUILD_DIR)/appdir/bin
	ld -m elf_x86_64 -nostdlib --gc-sections -s -z max-page-size=4096 -T user/user.ld -o $@ $(filter %.o,$^) $(filter %.a,$^)

-include $(USER_OBJS:.o=.d)
