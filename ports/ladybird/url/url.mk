# LibURL runs in the same VibeOS process as LibWeb and uses its allocator.
$(LADY_DIR)/libvibe_url.rlib: ports/ladybird/url/prepare.py ports/ladybird/url/lib.rs \
        $(LADYBIRD_SRC)/AK/Rust/src/string_conversions.rs \
        $(wildcard $(LADYBIRD_SRC)/Libraries/LibURL/Rust/src/url/*.rs)
	python3 ports/ladybird/url/prepare.py $(LADYBIRD_SRC) $(LADY_DIR)/liburl
	rustc --edition=2024 --crate-name=vibe_url --crate-type=rlib \
	    -Cpanic=abort -Copt-level=s -Cno-redzone=yes -Crelocation-model=static -Cembed-bitcode=yes \
	    $(LADY_DIR)/liburl/lib.rs -o $@

.PHONY: test-liburl
test-liburl: $(LADY_DIR)/libvibe_url.rlib
	python3 ports/ladybird/url/check.py $(LADYBIRD_SRC) $<
