CC_HOST ?= cc
SDCC ?= sdcc
STCGAL ?= stcgal
PORT ?= /dev/cu.usbserial-*

BUILD_DIR := build
TARGET := $(BUILD_DIR)/hu058_stc8g.ihx

HOST_CFLAGS := -Wall -Wextra -Werror -std=c99
SDCC_CFLAGS := -mmcs51 --model-small --opt-code-speed --std-c99

STC_SRCS := src/protocol.c src/display_map.c src/hw_io.c src/main.c
STC_RELS := $(patsubst src/%.c,$(BUILD_DIR)/%.rel,$(STC_SRCS))

.PHONY: all test flash clean

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.rel: src/%.c | $(BUILD_DIR)
	$(SDCC) $(SDCC_CFLAGS) -c $< -o $@

$(TARGET): $(STC_RELS)
	$(SDCC) $(SDCC_CFLAGS) $(STC_RELS) -o $@
	@if [ -f $(BUILD_DIR)/hu058_stc8g.mem ]; then cat $(BUILD_DIR)/hu058_stc8g.mem; fi

test: | $(BUILD_DIR)
	$(CC_HOST) $(HOST_CFLAGS) tests/test_stc_logic.c src/protocol.c src/display_map.c -o $(BUILD_DIR)/test_stc_logic
	./$(BUILD_DIR)/test_stc_logic

flash: $(TARGET)
	$(STCGAL) -P stc8 -t 24000 -p $(PORT) $(TARGET)

clean:
	rm -rf $(BUILD_DIR)
