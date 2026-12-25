CXX ?= g++
CXXFLAGS ?= -O3 -std=c++17 -Wall -Wextra -Wpedantic
CPPFLAGS ?= -Iinclude
BIN := build/stratadb
TEST := build/test_engine
.PHONY: all test demo verify clean benchmark
all: $(BIN)
build:
	mkdir -p build
$(BIN): src/main.cpp src/engine.cpp include/stratadb/engine.hpp | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/main.cpp src/engine.cpp -o $@
$(TEST): tests/test_engine.cpp src/engine.cpp include/stratadb/engine.hpp | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) tests/test_engine.cpp src/engine.cpp -o $@
test: $(TEST)
	./$(TEST)
demo: all
	python3 scripts/demo.py
verify: all test
	python3 tests/test_cli.py
	python3 scripts/demo.py
benchmark: all
	python benchmarks/run.py
clean:
	rm -rf build
