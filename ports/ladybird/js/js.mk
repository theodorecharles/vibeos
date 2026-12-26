# LibJS Parser is already no_std. Stage its unmodified Rust modules with a
# guest allocator for AK zones and offline Unicode property tables.
LADY_JS := $(LADY_DIR)/libjs
LADY_JS_PARSER := $(LADYBIRD_SRC)/Libraries/LibJS/Parser/Rust/src
LADY_JS_AK := $(LADYBIRD_SRC)/AK/Rust/src
LADY_JS_PORT := ports/ladybird/js
LADY_JS_RLIB := $(LADY_DIR)/libvibe_js.rlib

$(LADY_LIB): $(LADY_JS_RLIB)

$(LADY_JS)/unicode: $(LADY_JS_PORT)/unicode.c
	@mkdir -p $(dir $@)
	gcc -std=c11 -Wall -Wextra -O2 $< -licuuc -o $@

$(LADY_JS_RLIB): $(LADY_JS)/unicode $(LADY_JS_PORT)/js.mk $(LADY_JS_PORT)/bridge.rs $(LADY_JS_PORT)/region.rs \
        $(wildcard $(LADY_JS_PARSER)/*.rs) $(addprefix $(LADY_JS_AK)/,zone.rs zone_map.rs fast_hash.rs)
	cp $(LADY_JS_PARSER)/*.rs $(LADY_JS)/
	cp $(LADY_JS_AK)/zone_map.rs $(LADY_JS_AK)/fast_hash.rs $(LADY_JS_PORT)/region.rs $(LADY_JS)/
	sed '/^use core::cell/i use alloc::vec::Vec;' $(LADY_JS_AK)/zone.rs > $(LADY_JS)/zone.rs
	$(LADY_JS)/unicode > $(LADY_JS)/character_types.rs
	cat $(LADY_JS_PORT)/bridge.rs >> $(LADY_JS)/lib.rs
	rustc --edition=2024 --crate-name=vibe_js --crate-type=rlib \
	    -Cpanic=abort -Copt-level=s -Cno-redzone=yes -Crelocation-model=static -Cembed-bitcode=yes \
	    $(LADY_JS)/lib.rs -o $@

.PHONY: test-libjs
test-libjs: $(LADY_JS_RLIB)
	rustc --edition=2024 -Cpanic=abort -Crelocation-model=static --extern vibe_js=$< $(LADY_JS_PORT)/check.rs -o $(LADY_JS)/check
	$(LADY_JS)/check $(LADYBIRD_SRC)/Tests/LibJS/AST
