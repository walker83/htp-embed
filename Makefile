# htp-embed — build for Android arm64 (Termux clang by default)
#
# Termux:    make
# Cross:     make CXX=$TOOLCHAIN/bin/aarch64-linux-android24-clang++

CXX      ?= clang++
CXXFLAGS ?= -O2 -std=c++17 -Wall
RUNTIME  ?= $(HOME)/htp-embed

INCLUDES := -Iinclude/litert-lm
LIBS     := -L$(RUNTIME)/lib -llitert-lm -ldl -lm

SRC := src/npu_embedd.cc
BIN := build/npu-embedd

.PHONY: all clean

all: $(BIN)

$(BIN): $(SRC) include/litert-lm/c/embedding_engine.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(SRC) -o $@ $(LIBS)

clean:
	rm -rf build
