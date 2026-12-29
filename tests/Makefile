CXX ?= c++
CXXFLAGS ?= -O2 -Wall -Wextra -Wconversion -Werror
SOURCES = firmware_checks.cpp ../src/controls.cpp ../src/delay.cpp
HEADERS = ../src/controls.h ../src/delay.h
BUILD_DIR = ../build/host-tests
TEST_BIN = $(BUILD_DIR)/firmware_checks
ECHO_BIN = $(BUILD_DIR)/echo_benchmark
FEEDBACK_BIN = $(BUILD_DIR)/feedback_stability

.PHONY: check
check: $(TEST_BIN) $(ECHO_BIN) $(FEEDBACK_BIN)
	$(TEST_BIN)
	$(ECHO_BIN)
	$(FEEDBACK_BIN)

$(TEST_BIN): $(SOURCES) $(HEADERS) Makefile
	mkdir -p $(BUILD_DIR)
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) -I../src $(SOURCES) $(LDFLAGS) -o $@

.PHONY: benchmark
benchmark: $(ECHO_BIN)
	$(ECHO_BIN) --benchmark

$(ECHO_BIN): echo_benchmark.cpp Makefile
	mkdir -p $(BUILD_DIR)
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) -o $@

$(FEEDBACK_BIN): feedback_stability.cpp Makefile
	mkdir -p $(BUILD_DIR)
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) -o $@
