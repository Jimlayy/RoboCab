CC       ?= gcc
CFLAGS   ?= -std=gnu11 -Wall -Wextra -O2 -g
CFLAGS   += -pthread
CPPFLAGS += -Iinclude -I$(COMMON)
LDLIBS   += -pthread

BUILD  := build
TARGET := $(BUILD)/communications_module

COMMON := ../Common/logic

SRCS := $(wildcard src/*.c) $(filter-out ${COMMON}/uart_common.c, $(wildcard $(COMMON)/*.c))
OBJS := $(patsubst %.c,$(BUILD)/%.o,$(notdir $(SRCS)))

# Where make looks for the .c files named in OBJS
vpath %.c src $(COMMON)

# Tests and tools link every component except main().
LIB_OBJS := $(filter-out $(BUILD)/main.o,$(OBJS))
TOOLS    := $(patsubst tools/%.c,$(BUILD)/tools/%,$(wildcard tools/*.c))

.PHONY: all run test tools clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/tools/%: tools/%.c $(LIB_OBJS) | $(BUILD)/tools
	$(CC) $(CPPFLAGS) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD) $(BUILD)/tools:
	mkdir -p $@

run: $(TARGET)
	./$(TARGET)

test:
	$(MAKE) -C .. comms-test

tools: $(TOOLS)

clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)
