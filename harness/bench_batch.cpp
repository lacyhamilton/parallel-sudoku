/*
 * bench_batch - batch-solving harness for the parallel QQWing project.
 *
 * Subcommands:
 *   gen  : generate a fixed, reproducible puzzle file using QQWing's own generator
 *   run  : time sequential (A), puzzle-level OpenMP (B) and branch-level OpenMP
 *          tasks (C) solving of a puzzle file
 *
 * Must be built with -DQQWING_DETERMINISTIC so that guess ordering is
 * thread-local and seeded per puzzle (see src/cpp/qqwing.cpp).
 */
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#ifdef _OPENMP
#include <omp.h>
#endif

#include "../src/cpp/qqwing.hpp"

#ifndef QQWING_DETERMINISTIC
#error "bench_batch must be compiled with -DQQWING_DETERMINISTIC"
#endif

using namespace std;
using namespace qqwing;

typedef chrono::steady_clock Clock;
static inline double now() {
	return chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

static const int N = 81;
typedef vector<unsigned char> Grid; // 81 digits 0-9

// Per-puzzle RNG seed: depends only on the base seed and the puzzle's index,
// so the guess order (and therefore the work done) is identical in every mode
// and at every thread count.
static inline unsigned long long puzzleSeed(unsigned long long base, size_t idx) {
	return base * 1000003ULL + idx;
}

// ---------------------------------------------------------------- puzzle I/O
static bool parseLine(const string& line, Grid& g) {
	g.assign(N, 0);
	int k = 0;
	for (size_t i = 0; i < line.size(); i++) {
		char c = line[i];
		if (c == '\r' || c == ' ' || c == '\t') continue;
		if (k >= N) return false;
		if (c == '.' || c == '0') g[k++] = 0;
		else if (c >= '1' && c <= '9') g[k++] = c - '0';
		else return false;
	}
	return k == N;
}

static vector<Grid> loadPuzzles(const string& path) {
	ifstream in(path.c_str());
	if (!in) { fprintf(stderr, "cannot open %s\n", path.c_str()); exit(2); }
	vector<Grid> out;
	string line;
	while (getline(in, line)) {
		if (line.empty() || line[0] == '#') continue;
		Grid g;
		if (!parseLine(line, g)) { fprintf(stderr, "bad puzzle line %zu in %s\n", out.size() + 1, path.c_str()); exit(2); }
		out.push_back(g);
	}
	return out;
}

static string gridToString(const Grid& g) {
	string s(N, '.');
	for (int i = 0; i < N; i++) if (g[i]) s[i] = '0' + g[i];
	return s;
}

// ---------------------------------------------------------------- validation
static bool validSolution(const Grid& sol, const Grid& puzzle) {
	for (int i = 0; i < N; i++) {
		if (sol[i] < 1 || sol[i] > 9) return false;
		if (puzzle[i] && puzzle[i] != sol[i]) return false;
	}
	for (int u = 0; u < 9; u++) {
		int row = 0, col = 0, box = 0;
		for (int k = 0; k < 9; k++) {
			row |= 1 << sol[u * 9 + k];
			col |= 1 << sol[k * 9 + u];
			int r = (u / 3) * 3 + k / 3, c = (u % 3) * 3 + k % 3;
			box |= 1 << sol[r * 9 + c];
		}
		if (row != 0x3FE || col != 0x3FE || box != 0x3FE) return false;
	}
	return true;
}

// ---------------------------------------------------------------- solving
struct SolveResult {
	bool ok;
	int guesses, backtracks;
};

// Solve one puzzle with a fresh, thread-private board. Never touches shared state.
static inline bool solveOne(const Grid& p, unsigned long long seed, Grid* solOut, bool history, SolveResult* info) {
	int cells[N];
	for (int i = 0; i < N; i++) cells[i] = p[i];
	seedRandom(seed);
	SudokuBoard board;
	board.setRecordHistory(history);
	board.setPuzzle(cells);
	bool ok = board.solve();
	if (info) {
		info->ok = ok;
		info->guesses = history ? board.getGuessCount() : -1;
		info->backtracks = history ? board.getBacktrackCount() : -1;
	}
	if (ok && solOut) {
		const int* s = board.getSolution();
		solOut->resize(N);
		for (int i = 0; i < N; i++) (*solOut)[i] = (unsigned char)s[i];
	}
	return ok;
}

// Branch-level (C): one puzzle at a time, all threads cooperate on its search tree.
static inline bool solveOneBranch(const Grid& p, unsigned long long seed, Grid* solOut, int depth, int minEmpty, long* tasks) {
	int cells[N];
	for (int i = 0; i < N; i++) cells[i] = p[i];
	seedRandom(seed); // calling thread only; workers never touch the RNG
	SudokuBoard board;
	board.setPuzzle(cells);
	ParallelStats st;
	st.tasks = 0;
	bool ok = board.solveParallel(depth, minEmpty, &st);
	if (tasks) *tasks += st.tasks;
	if (ok && solOut) {
		const int* s = board.getSolution();
		solOut->resize(N);
		for (int i = 0; i < N; i++) (*solOut)[i] = (unsigned char)s[i];
	}
	return ok;
}

// ---------------------------------------------------------------- stats
static double pct(vector<double> v, double q) {
	if (v.empty()) return 0;
	sort(v.begin(), v.end());
	size_t i = (size_t)(q * (v.size() - 1) + 0.5);
	return v[i];
}

// ---------------------------------------------------------------- gen
static int cmdGen(int argc, char** argv) {
	unsigned long long seed = 1;
	int count = 300, minGuess = 0, minBack = 0;
	string out;
	for (int i = 2; i < argc; i++) {
		string a = argv[i];
		if (a == "--seed" && i + 1 < argc) seed = strtoull(argv[++i], 0, 10);
		else if (a == "--count" && i + 1 < argc) count = atoi(argv[++i]);
		else if (a == "--min-guesses" && i + 1 < argc) minGuess = atoi(argv[++i]);
		else if (a == "--min-backtracks" && i + 1 < argc) minBack = atoi(argv[++i]);
		else if (a == "--out" && i + 1 < argc) out = argv[++i];
		else { fprintf(stderr, "gen: unknown option %s\n", a.c_str()); return 2; }
	}
	seedRandom(seed);
	FILE* f = out.empty() ? stdout : fopen(out.c_str(), "w");
	if (!f) { perror("open out"); return 2; }
	fprintf(f, "# qqwing 1.3.4 generated, seed=%llu count=%d min-guesses=%d min-backtracks=%d\n", seed, count, minGuess, minBack);
	int kept = 0;
	long tried = 0;
	while (kept < count) {
		tried++;
		// solveOne() reseeds the thread RNG per puzzle, so give the generator its
		// own fresh, deterministic stream for every candidate.
		seedRandom(seed * 7919ULL + (unsigned long long)tried);
		SudokuBoard gen;
		if (!gen.generatePuzzle()) continue;
		Grid p(N);
		const int* pz = gen.getPuzzle();
		for (int i = 0; i < N; i++) p[i] = (unsigned char)pz[i];
		// Profile with the same seed the run mode will use for this slot.
		SolveResult r;
		if (!solveOne(p, puzzleSeed(1, kept), 0, true, &r) || !r.ok) continue;
		if (r.guesses < minGuess || r.backtracks < minBack) continue;
		fprintf(f, "%s\n", gridToString(p).c_str());
		kept++;
	}
	if (f != stdout) fclose(f);
	fprintf(stderr, "generated %d puzzles (%ld candidates) -> %s\n", kept, tried, out.empty() ? "stdout" : out.c_str());
	return 0;
}

// ---------------------------------------------------------------- run
struct Opts {
	string file, mode = "puzzle", schedule = "dynamic", perPuzzle;
	int threads = 1, reps = 20, trials = 5, chunk = 1, latencyReps = 20, cutoffDepth = 2, minEmpty = 0;
	unsigned long long seed = 1; // must match the base seed used by `gen` (1) for identical work
	bool header = true, latency = false;
};

static void runTrialSeq(const vector<Grid>& P, int reps, unsigned long long seed, double* wall, vector<Grid>* sols, vector<char>* ok) {
	size_t n = P.size(), total = n * reps;
	double t0 = now();
	for (size_t it = 0; it < total; it++) {
		size_t i = it % n;
		bool good = solveOne(P[i], puzzleSeed(seed, i), (it < n) ? &(*sols)[i] : 0, false, 0);
		if (it < n) (*ok)[i] = good;
	}
	*wall = now() - t0;
}

static void runTrialPar(const vector<Grid>& P, int reps, unsigned long long seed, const Opts& o, double* wall, vector<Grid>* sols, vector<char>* ok) {
	long total = (long)P.size() * reps;
	long n = (long)P.size();
	double t0 = now();
#ifdef _OPENMP
	#pragma omp parallel num_threads(o.threads)
	{
		// schedule(runtime) lets us pick static/dynamic/guided + chunk from the CLI
		#pragma omp for schedule(runtime)
		for (long it = 0; it < total; it++) {
			long i = it % n;
			bool good = solveOne(P[i], puzzleSeed(seed, i), (it < n) ? &(*sols)[i] : 0, false, 0);
			if (it < n) (*ok)[i] = good; // distinct slot per iteration: no race
		}
	}
#else
	(void)o;
	for (long it = 0; it < total; it++) {
		long i = it % n;
		bool good = solveOne(P[i], puzzleSeed(seed, i), (it < n) ? &(*sols)[i] : 0, false, 0);
		if (it < n) (*ok)[i] = good;
	}
#endif
	*wall = now() - t0;
}

static void runTrialBranch(const vector<Grid>& P, int reps, unsigned long long seed, const Opts& o, double* wall, long* tasks, vector<Grid>* sols, vector<char>* ok) {
	size_t n = P.size(), total = n * reps;
	long t = 0;
	double t0 = now();
	for (size_t it = 0; it < total; it++) {
		size_t i = it % n;
		bool good = solveOneBranch(P[i], puzzleSeed(seed, i), (it < n) ? &(*sols)[i] : 0, o.cutoffDepth, o.minEmpty, &t);
		if (it < n) (*ok)[i] = good;
	}
	*wall = now() - t0;
	*tasks = t;
}

static int cmdRun(int argc, char** argv) {
	Opts o;
	for (int i = 2; i < argc; i++) {
		string a = argv[i];
		bool more = i + 1 < argc;
		if (a == "--file" && more) o.file = argv[++i];
		else if (a == "--mode" && more) o.mode = argv[++i];
		else if (a == "--threads" && more) o.threads = atoi(argv[++i]);
		else if (a == "--reps" && more) o.reps = atoi(argv[++i]);
		else if (a == "--trials" && more) o.trials = atoi(argv[++i]);
		else if (a == "--seed" && more) o.seed = strtoull(argv[++i], 0, 10);
		else if (a == "--schedule" && more) o.schedule = argv[++i];
		else if (a == "--chunk" && more) o.chunk = atoi(argv[++i]);
		else if (a == "--cutoff-depth" && more) o.cutoffDepth = atoi(argv[++i]);
		else if (a == "--min-empty" && more) o.minEmpty = atoi(argv[++i]);
		else if (a == "--no-header") o.header = false;
		else if (a == "--latency") o.latency = true;
		else if (a == "--per-puzzle" && more) o.perPuzzle = argv[++i];
		else { fprintf(stderr, "run: unknown option %s\n", a.c_str()); return 2; }
	}
	if (o.file.empty() || (o.mode != "seq" && o.mode != "puzzle" && o.mode != "branch")) {
		fprintf(stderr, "usage: bench_batch run --file F [--mode seq|puzzle|branch] [--threads N] [--reps R] [--trials T]\n"
		                "       [--schedule static|dynamic|guided] [--chunk C]\n                [--cutoff-depth D] [--min-empty M] [--seed S] [--latency] [--per-puzzle out.csv] [--no-header]\n");
		return 2;
	}
	vector<Grid> P = loadPuzzles(o.file);
	size_t n = P.size();
	if (n == 0) { fprintf(stderr, "no puzzles\n"); return 2; }
#ifdef _OPENMP
	{
		char buf[64];
		snprintf(buf, sizeof buf, "%s,%d", o.schedule.c_str(), o.chunk);
		setenv("OMP_SCHEDULE", buf, 1);
		omp_set_dynamic(0);
		omp_set_num_threads(o.threads);
	}
#else
	if (o.mode != "seq") fprintf(stderr, "warning: built without OpenMP; '%s' mode runs serially\n", o.mode.c_str());
#endif

	// ---- Untimed sequential profile pass: reference solutions + guess/backtrack counts.
	vector<Grid> ref(n);
	vector<SolveResult> info(n);
	int needGuess = 0, totalGuess = 0, totalBack = 0, maxBack = 0, bad = 0;
	for (size_t i = 0; i < n; i++) {
		solveOne(P[i], puzzleSeed(o.seed, i), &ref[i], true, &info[i]);
		if (!info[i].ok || !validSolution(ref[i], P[i])) bad++;
		if (info[i].guesses > 0) needGuess++;
		totalGuess += info[i].guesses;
		totalBack += info[i].backtracks;
		maxBack = max(maxBack, info[i].backtracks);
	}
	fprintf(stderr, "file=%s puzzles=%zu  need-guess=%d  guesses(total)=%d backtracks(total)=%d backtracks(max)=%d  profile-invalid=%d\n",
	        o.file.c_str(), n, needGuess, totalGuess, totalBack, maxBack, bad);
	if (bad) { fprintf(stderr, "ERROR: sequential reference solver produced %d invalid/failed solutions\n", bad); return 1; }

	// ---- Optional single-threaded per-puzzle latency (min over latencyReps solves).
	if (o.latency) {
		vector<double> lat(n);
		Grid tmp;
		for (size_t i = 0; i < n; i++) {
			double best = 1e30;
			for (int r = 0; r < o.latencyReps; r++) {
				double t0 = now();
				solveOne(P[i], puzzleSeed(o.seed, i), &tmp, false, 0);
				best = min(best, now() - t0);
			}
			lat[i] = best * 1e3; // ms
		}
		fprintf(stderr, "latency ms (single-thread, min of %d): min=%.4f median=%.4f mean=%.4f p95=%.4f max=%.4f\n", o.latencyReps,
		        pct(lat, 0), pct(lat, 0.5), [&] { double s = 0; for (double x : lat) s += x; return s / lat.size(); }(), pct(lat, 0.95), pct(lat, 1));
		if (!o.perPuzzle.empty()) {
			FILE* f = fopen(o.perPuzzle.c_str(), "w");
			if (f) {
				fprintf(f, "index,latency_ms,guesses,backtracks\n");
				for (size_t i = 0; i < n; i++) fprintf(f, "%zu,%.6f,%d,%d\n", i, lat[i], info[i].guesses, info[i].backtracks);
				fclose(f);
			}
		}
	}

	// ---- Timed trials. A sequential baseline is always measured first so that
	//      speedup/efficiency are paired with it in the same process and run.
	if (o.header) printf("file,mode,threads,schedule,chunk,cutoff_depth,min_empty,puzzles,reps,trial,wall_s,puzzles_per_s,speedup,efficiency,tasks,valid\n");
	double puzzlesPerTrial = (double)n * o.reps;
	vector<double> seqWalls;
	int failures = 0;

	auto checkTrial = [&](const vector<Grid>& sols, const vector<char>& ok) {
		int f = 0;
		for (size_t i = 0; i < n; i++)
			if (!ok[i] || !validSolution(sols[i], P[i]) || sols[i] != ref[i]) f++;
		return f;
	};

	for (int t = 0; t < o.trials + 1; t++) { // trial 0 is an untimed-for-report warm-up
		vector<Grid> sols(n);
		vector<char> ok(n, 0);
		double w;
		runTrialSeq(P, o.reps, o.seed, &w, &sols, &ok);
		int f = checkTrial(sols, ok);
		failures += f;
		if (t == 0) continue;
		seqWalls.push_back(w);
		printf("%s,seq,1,-,-,-,-,%zu,%d,%d,%.6f,%.1f,1.000,1.000,0,%d\n", o.file.c_str(), n, o.reps, t, w, puzzlesPerTrial / w, f == 0);
	}
	double seqMed = pct(seqWalls, 0.5);

	if (o.mode == "puzzle") {
		vector<double> parWalls;
		for (int t = 0; t < o.trials + 1; t++) {
			vector<Grid> sols(n);
			vector<char> ok(n, 0);
			double w;
			runTrialPar(P, o.reps, o.seed, o, &w, &sols, &ok);
			int f = checkTrial(sols, ok);
			failures += f;
			if (t == 0) continue;
			parWalls.push_back(w);
			double sp = seqMed / w;
			printf("%s,puzzle,%d,%s,%d,-,-,%zu,%d,%d,%.6f,%.1f,%.3f,%.3f,0,%d\n", o.file.c_str(), o.threads, o.schedule.c_str(), o.chunk, n, o.reps, t, w,
			       puzzlesPerTrial / w, sp, sp / o.threads, f == 0);
		}
		double pm = pct(parWalls, 0.5);
		fprintf(stderr, "seq median=%.4fs (%.0f puzzles/s)  puzzle-parallel p=%d median=%.4fs (%.0f puzzles/s)  speedup=%.2f efficiency=%.2f\n",
		        seqMed, puzzlesPerTrial / seqMed, o.threads, pm, puzzlesPerTrial / pm, seqMed / pm, seqMed / pm / o.threads);
	} else if (o.mode == "branch") {
		vector<double> walls;
		for (int t = 0; t < o.trials + 1; t++) {
			vector<Grid> sols(n);
			vector<char> ok(n, 0);
			double w;
			long tasks;
			runTrialBranch(P, o.reps, o.seed, o, &w, &tasks, &sols, &ok);
			int f = checkTrial(sols, ok);
			failures += f;
			if (t == 0) continue;
			walls.push_back(w);
			double sp = seqMed / w;
			printf("%s,branch,%d,-,-,%d,%d,%zu,%d,%d,%.6f,%.1f,%.3f,%.3f,%ld,%d\n", o.file.c_str(), o.threads, o.cutoffDepth, o.minEmpty, n, o.reps, t, w,
			       puzzlesPerTrial / w, sp, sp / o.threads, tasks, f == 0);
		}
		double bm = pct(walls, 0.5);
		fprintf(stderr, "seq median=%.4fs (%.0f puzzles/s)  branch-parallel p=%d depth=%d min-empty=%d median=%.4fs (%.0f puzzles/s)  speedup=%.2f efficiency=%.2f\n",
		        seqMed, puzzlesPerTrial / seqMed, o.threads, o.cutoffDepth, o.minEmpty, bm, puzzlesPerTrial / bm, seqMed / bm, seqMed / bm / o.threads);
	} else {
		fprintf(stderr, "seq median=%.4fs (%.0f puzzles/s)\n", seqMed, puzzlesPerTrial / seqMed);
	}
	if (failures) { fprintf(stderr, "ERROR: %d puzzle results were wrong or mismatched the reference\n", failures); return 1; }
	return 0;
}

int main(int argc, char** argv) {
	if (argc < 2) { fprintf(stderr, "usage: bench_batch gen|run [options]\n"); return 2; }
	string cmd = argv[1];
	if (cmd == "gen") return cmdGen(argc, argv);
	if (cmd == "run") return cmdRun(argc, argv);
	fprintf(stderr, "unknown subcommand %s\n", cmd.c_str());
	return 2;
}
