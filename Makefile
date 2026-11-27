# Host build of the portable core: unit tests and the pty simulator.
# The ESP32-S3 firmware is in firmware/ (ESP-IDF, see README.md).
CC ?= cc
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror
INC := -Icore/include
BUILD := build

.PHONY: all test clean
all: $(BUILD)/test_core $(BUILD)/ptysim

$(BUILD)/test_core: test/test_core.c core/src/modemsim.c core/include/modemsim.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -fsanitize=address,undefined $(INC) test/test_core.c core/src/modemsim.c -o $@

$(BUILD)/ptysim: tools/ptysim.c core/src/modemsim.c core/include/modemsim.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) tools/ptysim.c core/src/modemsim.c -o $@

test: $(BUILD)/test_core
	./$(BUILD)/test_core

clean:
	rm -rf $(BUILD)
