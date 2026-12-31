CXX ?= g++
CXXFLAGS ?= -O3 -std=c++20 -Wall -Wextra -Wpedantic -DNDEBUG
CPPFLAGS ?=
LDFLAGS ?=
BUILD ?= build
MODEL ?= model
HEADERS := src/common.hpp src/model.hpp src/classes.hpp src/experts.hpp src/engine.hpp
.PHONY: all train test check clean
all: hl_ime_cpp libhlime.so

$(BUILD):
	mkdir -p $@

$(BUILD)/engine.o: src/engine.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -fPIC -fvisibility=hidden -c $< -o $@

hl_ime_cpp: src/main.cpp $(BUILD)/engine.o $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/main.cpp $(BUILD)/engine.o $(LDFLAGS) -o $@

libhlime.so: src/api.cpp $(BUILD)/engine.o $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -shared -fPIC -fvisibility=hidden src/api.cpp $(BUILD)/engine.o $(LDFLAGS) -o $@

train: $(BUILD)/count $(BUILD)/pack $(BUILD)/association $(BUILD)/class_counts $(BUILD)/experts

$(BUILD)/%: train/%.cpp train/data.hpp train/trie.hpp $(HEADERS) | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -fopenmp $< $(LDFLAGS) -o $@

test: all
	HL_MODEL_DIR="$(abspath $(MODEL))" /usr/bin/python3 -m unittest discover -s tests -v
check: all
	./hl_ime_cpp "$(MODEL)/base.hlm" --verify
clean:
	$(RM) $(BUILD)/engine.o $(BUILD)/pack $(BUILD)/count $(BUILD)/association $(BUILD)/class_counts hl_ime_cpp libhlime.so
