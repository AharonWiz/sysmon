CC = gcc
CFLAGS = -Wall -Wextra -g -Iinc

BIN_DIR = bin
TARGETS = $(BIN_DIR)/sysmond $(BIN_DIR)/mem_sensor $(BIN_DIR)/cpu_sensor $(BIN_DIR)/proc_sensor

all: $(TARGETS)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(BIN_DIR)/sysmond: src/sysmond.c inc/sysmon_ipc.h | $(BIN_DIR)
	$(CC) $(CFLAGS) $< -o $@

$(BIN_DIR)/mem_sensor: src/mem_sensor.c inc/sysmon_ipc.h | $(BIN_DIR)
	$(CC) $(CFLAGS) $< -o $@

$(BIN_DIR)/cpu_sensor: src/cpu_sensor.c inc/sysmon_ipc.h | $(BIN_DIR)
	$(CC) $(CFLAGS) $< -o $@

$(BIN_DIR)/proc_sensor: src/proc_sensor.c inc/sysmon_ipc.h | $(BIN_DIR)
	$(CC) $(CFLAGS) $< -o $@

clean:
	rm -rf $(BIN_DIR)/*.o $(TARGETS)

.PHONY: all clean
