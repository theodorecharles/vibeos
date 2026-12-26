NET_SOURCES := $(wildcard third_party/lwip/src/core/*.c third_party/lwip/src/core/ipv4/*.c) \
    third_party/lwip/src/netif/ethernet.c $(wildcard kernel/net/*.c)
NET_OBJECTS := $(patsubst %.c,$(BUILD_DIR)/net/%.o,$(NET_SOURCES))
NET_CPPFLAGS := -Ikernel/net -Ithird_party/lwip/src/include -Ikernel/doom/include
$(BUILD_DIR)/net/%.o: %.c kernel/net/lwipopts.h kernel/net/arch/cc.h kernel/net/net.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(NET_CPPFLAGS) -MMD -MP -c $< -o $@
-include $(NET_OBJECTS:.o=.d)

BEARSSL := third_party/bearssl
BEAR_SOURCES := $(wildcard $(BEARSSL)/src/*/*.c)
BEAR_OBJECTS := $(patsubst $(BEARSSL)/src/%.c,$(BUILD_DIR)/bearssl/%.o,$(BEAR_SOURCES))
NET_CPPFLAGS += -I$(BEARSSL)/inc
NET_OBJECTS += $(BUILD_DIR)/bearssl/libbearssl.a
$(BUILD_DIR)/bearssl/%.o: $(BEARSSL)/src/%.c $(wildcard $(BEARSSL)/inc/*.h) $(BEARSSL)/src/inner.h $(BEARSSL)/src/config.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Os -I$(BEARSSL)/inc -I$(BEARSSL)/src -Ikernel/doom/include \
	    -DBR_USE_URANDOM=0 -DBR_USE_UNIX_TIME=0 -DBR_RDRAND=0 -DBR_USE_GETENTROPY=0 \
	    -DBR_AES_X86NI=0 -DBR_SSE2=0 -DBR_64=0 -c $< -o $@
$(BUILD_DIR)/bearssl/libbearssl.a: $(BEAR_OBJECTS)
	$(AR) rcs $@ $^

$(BUILD_DIR)/kernel.o: kernel/net/document.h kernel/net/preferences.inc kernel/net/sshd.h
$(BUILD_DIR)/kernel.o: kernel/net/picture.h
$(BUILD_DIR)/net/kernel/net/picture.o: CFLAGS += -Os
$(BUILD_DIR)/net/kernel/net/http.o $(BUILD_DIR)/net/kernel/net/cookies.o $(BUILD_DIR)/net/kernel/net/sshd.o: CFLAGS += -Os

.PHONY: test-http
test-http:
	python3 kernel/net/tests/check-http.py

# Optional LibWeb source component. Ordinary builds need no Rust toolchain.
LADYBIRD_SRC ?= build/ladybird-src
LADYBIRD_ENTITIES ?= 0
$(BUILD_DIR)/ladybird-entities.cfg: FORCE | $(BUILD_DIR)
	@printf '%s\n' '$(LADYBIRD_ENTITIES)' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@
$(BUILD_DIR)/net/kernel/net/document.o: $(BUILD_DIR)/ladybird-entities.cfg
ifeq ($(LADYBIRD_ENTITIES),1)
NET_OBJECTS += $(BUILD_DIR)/net/ladybird-entities.o
$(BUILD_DIR)/net/kernel/net/document.o: NET_CPPFLAGS += -DLADYBIRD_ENTITIES
LADYBIRD_PARSER := $(LADYBIRD_SRC)/Libraries/LibWeb/HTML/Parser
$(BUILD_DIR)/net/ladybird-entities.o: kernel/net/ladybird.rs scripts/ladybird-build.sh \
    $(wildcard $(LADYBIRD_PARSER)/Entities.json $(LADYBIRD_PARSER)/Rust/build.rs \
    $(LADYBIRD_PARSER)/Rust/src/entities.rs $(LADYBIRD_SRC)/.git/HEAD)
	LADYBIRD_SRC="$(LADYBIRD_SRC)" scripts/ladybird-build.sh entities "$@"
endif
