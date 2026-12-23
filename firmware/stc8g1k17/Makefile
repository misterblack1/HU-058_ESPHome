CC_HOST ?= cc
SDCC ?= sdcc
STCGAL ?= stcgal
PORT ?= /dev/cu.usbserial-*

BUILD_DIR := build
TARGET := $(BUILD_DIR)/hu058_stc8g.ihx

HOST_CFLAGS := -Wall -Wextra -Werror -std=c99
SDCC_CFLAGS := -mmcs51 --model-large --opt-code-speed --std-c99
SDCC_LDFLAGS := --iram-size 256 --xram-size 1024 --code-size 17408

STC_SRCS := src/protocol.c src/display_map.c src/hw_io.c src/main.c
STC_RELS := $(patsubst src/%.c,$(BUILD_DIR)/%.rel,$(STC_SRCS))

.PHONY: all test flash clean

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/protocol.rel: src/protocol.c src/protocol.h | $(BUILD_DIR)
	$(SDCC) $(SDCC_CFLAGS) -c $< -o $@

$(BUILD_DIR)/display_map.rel: src/display_map.c src/display_map.h src/protocol.h | $(BUILD_DIR)
	$(SDCC) $(SDCC_CFLAGS) -c $< -o $@

$(BUILD_DIR)/hw_io.rel: src/hw_io.c src/hw_io.h src/display_map.h src/protocol.h src/stc8g.h | $(BUILD_DIR)
	$(SDCC) $(SDCC_CFLAGS) -c $< -o $@

$(BUILD_DIR)/main.rel: src/main.c src/display_map.h src/hw_io.h src/protocol.h src/stc8g.h | $(BUILD_DIR)
	$(SDCC) $(SDCC_CFLAGS) -c $< -o $@

$(TARGET): $(STC_RELS)
	$(SDCC) $(SDCC_CFLAGS) $(SDCC_LDFLAGS) $(STC_RELS) -o $@
	@if [ -f $(BUILD_DIR)/hu058_stc8g.mem ]; then cat $(BUILD_DIR)/hu058_stc8g.mem; fi

test: tests/test_stc_logic.c src/protocol.c src/display_map.c src/protocol.h src/display_map.h | $(BUILD_DIR)
	$(CC_HOST) $(HOST_CFLAGS) tests/test_stc_logic.c src/protocol.c src/display_map.c -o $(BUILD_DIR)/test_stc_logic
	./$(BUILD_DIR)/test_stc_logic

flash: $(TARGET)
	$(STCGAL) -P stc8g -t 24000 -p $(PORT) $(TARGET)

clean:
	rm -rf $(BUILD_DIR)
