# Harness: sequential (A), puzzle-level OpenMP (B), branch-level OpenMP tasks (C)

Standalone benchmark that links the unmodified QQWing 1.3.4 solver. The only change to
QQWing itself is the `-DQQWING_DETERMINISTIC` build flag (`src/cpp/qqwing.cpp`), which
replaces the global `rand()` with a thread-local xorshift generator and exposes
`qqwing::seedRandom()`. Without the flag, QQWing behaves exactly as upstream.

Why: `rand()` is shared, locked state. With it, threads contend on the lock and the
guess order (hence the work done) would depend on thread scheduling. The harness seeds
the RNG per puzzle (`base_seed * 1000003 + puzzle_index`), so every puzzle does
identical work in every mode and at every thread count.

## Build

    make            # bench_batch (OpenMP) and bench_batch_serial (no OpenMP runtime)
    make bench_batch_tsan   # ThreadSanitizer build (see Notes)

## Datasets (fixed seeds, committed under `data/`)

| file            | seed     | contents                                   |
|-----------------|----------|--------------------------------------------|
| `all.txt`       | 20261105 | 300 generated puzzles, any difficulty (about 1/3 need a guess) |
| `guessing.txt`  | 20261106 | 300 puzzles that need at least 1 guess     |
| `hard.txt`      | 20261107 | 100 puzzles with at least 3 backtracks     |

`make data` regenerates them (about 1 minute); output is reproducible. Format: one
81-character puzzle per line, `.` for blanks, `#` comment lines ignored.

## Run

    ./bench_batch run --file data/hard.txt --mode puzzle --threads 4 --reps 20 --trials 5
    ./bench_batch run --file data/all.txt --latency --per-puzzle lat.csv   # single-thread latency stats
    THREADS="1 2 4 6 12" ./run_sweep.sh                                    # full sweep -> results/*.csv

Options: `--mode seq|puzzle|branch`, `--cutoff-depth D`, `--min-empty M` (branch mode only), `--threads N`, `--reps R` (solve the whole collection R
times per trial), `--trials T`, `--schedule static|dynamic|guided`, `--chunk C`,
`--seed S`, `--latency`, `--per-puzzle FILE`, `--no-header`.

Each invocation: (1) untimed sequential profile pass with history on, which gives the
reference solutions and guess/backtrack counts; (2) timed sequential baseline trials;
(3) timed parallel trials. One warm-up trial is discarded. Speedup is
`median(seq wall) / parallel wall`, efficiency is speedup / threads, both measured in the
same process. Only the solve loop is timed. Validity (complete grid, every
row/column/box 1-9, givens kept, equal to the reference) is checked outside the timed
region and printed in the `valid` column; a mismatch makes the exit status non-zero.

## Branch-level mode (C)

`--mode branch` solves one puzzle at a time with all threads cooperating on its search
tree, via `SudokuBoard::solveParallel(maxDepth, minEmptyCells, stats)` in `qqwing.cpp`
(the sequential `solve()` is behaviour-identical; it was split into `solve` +
`solveByGuessing` and gained a cancellation check that is a no-op when not parallel).

- At a guess point, one OpenMP task per candidate value is created. Each task builds a
  private `SudokuBoard` copy of the parent's state (`copyStateFrom`) and runs the same
  deductions and guess order as the sequential solver. The parent waits in `taskwait`
  and does not modify its state meanwhile, so the copies are race-free without locks.
- Cutoff policy: tasks are created only while `depth < D` (`--cutoff-depth`, guess levels)
  and at least `M` cells are unsolved (`--min-empty`); below that the task finishes its
  subtree sequentially. `D=0` means no tasks; a large D means a task at every guess.
- Termination: the first solution wins a compare-exchange on a shared atomic `done`
  flag, writes the result once, and every other task stops at its next node.
- RNG: guess order is fixed by `shuffleRandomArrays()` on the calling thread before the
  parallel region and copied into each branch; workers never call the RNG.
- History recording is disabled in this mode. The `tasks` CSV column counts tasks created
  (it varies a little between runs because cancellation timing varies).
- For puzzles with a unique solution the result equals the sequential one; the harness
  checks this for every puzzle.

Use `bench_batch_serial` for a baseline with no OpenMP runtime at all.

## Notes

- Record the environment with every result set. `run_sweep.sh` writes CPU, compiler and
  `OMP_*` settings as `#` comments at the top of its CSV. The machine used for the
  smoke tests so far is an i3-1215U, not the proposal's Ryzen 5 7600X, and it is noisy:
  sequential trials vary by 10-40%. Use more trials and compare medians.
- Checked so far: 60 puzzle-mode runs at 2/6/12 threads on `hard.txt`, and branch mode
  across 3 datasets x depths {0,1,2,3,5,20} x threads {1,2,6,8}: no invalid results.
- ThreadSanitizer: on kernels with high ASLR entropy it aborts at startup
  ("unexpected memory mapping"); run it as
  `OMP_NUM_THREADS=4 setarch $(uname -m) -R ./bench_batch_tsan run ...`.
  It reports 5 warnings, all on the harness's pre-allocated result arrays across the
  OpenMP fork/join (libgomp is not TSan-instrumented, so its barriers are invisible).
  None involve QQWing code. In branch mode TSan reports a few hundred warnings in
  `qqwing.cpp`; every sample inspected is a task-creation, task-start or parallel-region
  join edge (e.g. libgomp's own firstprivate copy, or the root board read after the
  region ends), which TSan cannot see through the uninstrumented libgomp. This is not
  proof of freedom from races; a build with an instrumented OpenMP runtime would be.
