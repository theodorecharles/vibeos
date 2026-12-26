# Include before user/user.mk so normal builds need no Ladybird checkout.
LADYBIRD_SRC ?= build/ladybird-src
LADY_DIR := $(BUILD_DIR)/libweb
LADY_APP := $(BUILD_DIR)/appdir/bin/lady
LADY_LICENSE := $(BUILD_DIR)/appdir/share/ladybird/LICENSE
LADY_RUST := $(LADYBIRD_SRC)/Libraries/LibWeb/HTML/Parser/Rust
LADY_FLAGS = $(USER_CXXFLAGS) -I$(LADY_DIR) -I$(LADYBIRD_SRC) -I$(LADYBIRD_SRC)/Libraries -DNDEBUG -Wno-literal-suffix
LADY_COMPONENTS := $(addprefix $(LADY_DIR)/,links.o Port.o StringView.o StringUtils.o)
LADY_LIB := $(LADY_DIR)/libhtml.a

include ports/ladybird/url/url.mk
include ports/ladybird/js/js.mk

LADY_FONT := $(BUILD_DIR)/appdir/share/fonts/reader.vf
$(LADY_FONT): scripts/browser-font.py scripts/font.py
	python3 scripts/browser-font.py $@


ifneq (,$(filter 1,$(WITH_LADYBIRD))$(filter lady ladybird-image run-ladybird test-lady test-lady-guest,$(MAKECMDGOALS)))
USER_EXTRA += lady
endif

.PHONY: lady
lady: $(LADY_APP)
$(LADY_APP): $(LADY_COMPONENTS) $(LADY_LIB) $(LADY_LICENSE) $(LADY_FONT)

$(LADY_DIR)/AK/Debug.h: $(LADYBIRD_SRC)/AK/Debug.h.in
	@mkdir -p $(dir $@)
	sed -E 's/^# *cmakedefine01 (.*)$$/#define \1 0/' $< > $@

$(LADY_LICENSE): docs/LADYBIRD-LICENSE.txt ports/ladybird/port.mk
	@mkdir -p $(dir $@)
	cp $< $@

$(BUILD_DIR)/user/lady.o: ports/ladybird/main.cpp user/vibe.h kernel/x64/abi.h $(LADY_DIR)/AK/Debug.h | $(BUILD_DIR)/user
	g++ $(LADY_FLAGS) -c $< -o $@

$(LADY_DIR)/links.o: ports/ladybird/links.cpp
$(LADY_DIR)/Port.o: $(LADYBIRD_SRC)/Libraries/LibHTTP/Port.cpp
$(LADY_DIR)/StringView.o: $(LADYBIRD_SRC)/AK/StringView.cpp
$(LADY_DIR)/StringUtils.o: $(LADYBIRD_SRC)/AK/StringUtils.cpp
$(LADY_COMPONENTS): $(LADY_DIR)/AK/Debug.h
	g++ $(LADY_FLAGS) -c $(filter %.cpp,$^) -o $@

LADY_MODULES := $(addprefix ports/ladybird/,lib.rs document.rs style.rs resources.rs layout.rs forms.rs scripting.rs)
$(LADY_LIB): $(LADY_DIR)/libvibe_url.rlib ports/ladybird/port.mk ports/ladybird/prepare.py \
             $(LADY_MODULES) ports/ladybird/style/colors.py $(LADYBIRD_SRC)/Libraries/LibGfx/Color.cpp \
             $(LADY_RUST)/build.rs $(LADY_RUST)/../Entities.json \
             $(LADY_RUST)/../../TagNames.h $(LADY_RUST)/../../AttributeNames.h \
             $(LADY_RUST)/../../../SVG/TagNames.h $(LADY_RUST)/../../../MathML/TagNames.h \
             $(wildcard $(LADYBIRD_SRC)/Libraries/LibWeb/CSS/Syntax/Rust/src/*.rs $(LADY_RUST)/src/*.rs $(LADYBIRD_SRC)/AK/Rust/src/*.rs)
	python3 ports/ladybird/prepare.py $(LADYBIRD_SRC) $(LADY_DIR)/upstream
	python3 ports/ladybird/style/colors.py $(LADYBIRD_SRC) $(LADY_DIR)/upstream/colors.rs
	cp $(LADY_MODULES) $(LADY_DIR)/
	OUT_DIR=$(abspath $(LADY_DIR)/upstream) rustc --edition=2024 --crate-type=staticlib \
	    -C panic=abort -C lto=fat -C opt-level=s -C no-redzone=yes -C relocation-model=static \
	    --extern vibe_js=$(LADY_JS_RLIB) --extern vibe_url=$(LADY_DIR)/libvibe_url.rlib --cfg vibeos $(LADY_DIR)/lib.rs -o $@

-include $(LADY_COMPONENTS:.o=.d)

.PHONY: test-lady test-browser-font
test-lady: lady $(LADY_DIR)/check test-browser-font
	python3 ports/ladybird/check.py $(LADY_DIR)/check $(LADY_APP)
	python3 ports/ladybird/style/check.py $(LADY_DIR)/check
	python3 ports/ladybird/layout/check.py $(LADY_DIR)/check
	python3 ports/ladybird/js/check-runtime.py $(LADY_DIR)/check

test-browser-font: $(LADY_DIR)/browser-font-check $(LADY_FONT)
	$(LADY_DIR)/browser-font-check
	$(LADY_DIR)/browser-font-check $(LADY_FONT)

$(LADY_DIR)/browser-font-check: tests/browser-font-check.c kernel/font.inc kernel/net/font.inc kernel/appfs.h
	@mkdir -p $(dir $@)
	gcc -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all $< -o $@

$(LADY_DIR)/check: ports/ladybird/check.cpp $(LADY_COMPONENTS) $(LADY_LIB)
	g++ -std=c++23 -no-pie -Wl,--gc-sections $^ -o $@

.PHONY: test-lady-guest
test-lady-guest: image
	python3 ports/ladybird/guest.py $(DISK_IMAGE)
