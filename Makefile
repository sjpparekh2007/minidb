CXX      := g++
CXXFLAGS := -std=c++11 -O2 -Wall -Wextra -Iinclude

ifeq ($(OS),Windows_NT)
  LDFLAGS := -lws2_32
  EXE     := .exe
else
  LDFLAGS :=
  EXE     :=
endif

CORE_SRCS := src/bplus_tree.cpp src/storage.cpp src/sql_parser.cpp src/engine.cpp src/report_gen.cpp src/server.cpp
APP_BIN   := minidb$(EXE)
TEST_BIN  := test_minidb$(EXE)

all: $(APP_BIN)

$(APP_BIN): $(CORE_SRCS) src/main.cpp
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

test: $(CORE_SRCS) tests/test_minidb.cpp
	$(CXX) $(CXXFLAGS) -o $(TEST_BIN) $^ $(LDFLAGS)
	./$(TEST_BIN)

clean:
	rm -f $(APP_BIN) $(TEST_BIN)

.PHONY: all test clean
