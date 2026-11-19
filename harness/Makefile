# Harness build. Compiles src/cpp/qqwing.cpp directly (harness/config.h stands in
# for the autoconf-generated one). Original sources are untouched apart from the
# -DQQWING_DETERMINISTIC RNG hook.
CXX      ?= g++
CXXFLAGS ?= -O2 -std=c++11 -Wall
DEFS      = -DQQWING_DETERMINISTIC -I.
SRC       = bench_batch.cpp ../src/cpp/qqwing.cpp

all: bench_batch bench_batch_serial

bench_batch: $(SRC) config.h
	$(CXX) $(CXXFLAGS) $(DEFS) -fopenmp $(SRC) -o $@

# Same code with no OpenMP runtime at all: the true sequential baseline (A).
bench_batch_serial: $(SRC) config.h
	$(CXX) $(CXXFLAGS) $(DEFS) $(SRC) -o $@

# ThreadSanitizer build for race checking
bench_batch_tsan: $(SRC) config.h
	$(CXX) -O1 -g -std=c++11 $(DEFS) -fopenmp -fsanitize=thread $(SRC) -o $@

data:
	./bench_batch gen --seed 20261105 --count 300 --out data/all.txt
	./bench_batch gen --seed 20261106 --count 300 --min-guesses 1 --out data/guessing.txt
	./bench_batch gen --seed 20261107 --count 100 --min-backtracks 3 --out data/hard.txt

clean:
	rm -f bench_batch bench_batch_serial bench_batch_tsan

.PHONY: all data clean
