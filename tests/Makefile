# Host build of the sync core with unit tests. Usage: make -C tests
CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O1 -g -Wall -Wextra -fno-exceptions -fno-rtti \
            -fsanitize=address,undefined
CORE     := ../source/core
SRCS     := test_main.cpp $(wildcard $(CORE)/*.cpp)

.PHONY: test clean
test: build/tests
	./build/tests

build/tests: $(SRCS) $(wildcard $(CORE)/*.h) fake_backend.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -I$(CORE) -o $@ $(SRCS)

clean:
	rm -rf build
