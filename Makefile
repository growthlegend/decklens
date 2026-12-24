CXX ?= g++
PKGS = tesseract libcurl json-c glib-2.0 sqlite3
INC ?= $(shell pkg-config --cflags $(PKGS))
LIBS ?= $(shell pkg-config --libs $(PKGS)) $(shell pkg-config --libs x11 2>/dev/null)
CXXFLAGS ?= -O3 -g0
FLAGS = -std=c++20 -Wall -Wextra -Wpedantic -pthread -fopenmp
CORE = core batch search history vision media multilingual nickname cjk index panel live recovery badge store database catalog sync
OBJECTS = $(addprefix build/,$(addsuffix .o,$(CORE)))
TEST_TOOLS = tests matches ocr store-tests api offline-live bench badge-bench store-bench nick-eval hud-eval
PACKAGE = build/package/decklens-arch-x86_64.tar.gz
.PHONY: all clean test
all: decklens
build:
	mkdir -p build
build/%.o: src/%.cpp | build
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc -MMD -MP -c $< -o $@
build/tests.o: tests/tests.cpp | build
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc -MMD -MP -c $< -o $@
decklens: $(OBJECTS) build/main.o
	$(CXX) $(FLAGS) $(LDFLAGS) $^ $(LIBS) -o $@
build/tests: $(OBJECTS) build/tests.o
	$(CXX) $(FLAGS) $(LDFLAGS) $^ $(LIBS) -o $@
build/api build/matches build/ocr build/store-tests: build/%: tests/%.cpp tests/scenarios.hpp $(OBJECTS)
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc $(LDFLAGS) $< $(OBJECTS) $(LIBS) -o $@
test: decklens build/tests build/matches build/ocr build/store-tests build/nick-eval build/hud-eval
	./build/tests
	./build/matches
	./build/store-tests
	./build/ocr
	./tests/database.sh
	./tests/nicks.sh
	./tests/video.sh
	./decklens demo
.PHONY: test-rtmp test-api
test-api: build/api
	./build/api
build/offline-live: tests/offline-batch.cpp tests/scenarios.hpp build/main.o $(filter-out build/batch.o,$(OBJECTS))
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc $(LDFLAGS) $< $(filter %.o,$^) $(LIBS) -o $@
test-rtmp: decklens build/ocr build/offline-live
	./tests/rtmp.sh
	python3 -B tests/live-rtmp.py
# Training data, checkpoints and the optional CUDA environment also live in build/.
clean:
	$(RM) decklens $(OBJECTS) $(OBJECTS:.o=.d) build/main.o build/main.d build/tests.o build/tests.d
	$(RM) $(addprefix build/,$(TEST_TOOLS)) $(PACKAGE) $(PACKAGE).sha256
-include $(OBJECTS:.o=.d) build/main.d build/tests.d
.PHONY: bench
build/bench: tests/bench.cpp $(OBJECTS)
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc $(LDFLAGS) $^ $(LIBS) -o $@
bench: build/bench
	./build/bench
build/badge-bench: tests/badge-bench.cpp build/core.o build/media.o build/badge.o
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc $(LDFLAGS) $^ $(LIBS) -o $@
.PHONY: package
package: decklens
	./tests/package.sh
.PHONY: bench-db
build/store-bench: tests/store-bench.cpp $(OBJECTS)
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc $(LDFLAGS) $^ $(LIBS) -o $@
bench-db: build/store-bench
	./build/store-bench
build/nick-eval: tests/nick-eval.cpp $(OBJECTS)
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc $(LDFLAGS) $< $(OBJECTS) $(LIBS) -o $@
.PHONY: bench-ocr
bench-ocr: build/nick-eval
	python3 -B tools/evaluate_nicks.py --baseline
.PHONY: bench-hud
build/hud-eval: tests/hud-eval.cpp $(OBJECTS)
	$(CXX) $(INC) $(CXXFLAGS) $(FLAGS) -Isrc $(LDFLAGS) $< $(OBJECTS) $(LIBS) -o $@
bench-hud: build/ocr build/hud-eval
	python3 -B tools/evaluate_hud.py
