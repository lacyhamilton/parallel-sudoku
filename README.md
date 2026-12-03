# Parallelized Sudoku Solving Through Task-Based Backtracking
A parallelized Sudoku engine for our CS450 Parallel Programming project.

The project utilizes the QQwing Sudoku puzzle generator and solver. Find out more information on the game engine here: https://qqwing.com/build.html. 

## Getting QQwing Started
Be sure to use Linux, or WSL on Windows. Copy and paste this below:

1. Get the code:
   ```bash
   sudo apt install git g++
   git clone https://github.com/lacyhamilton/parallelized_qqwing.git
   cd parallelized_qqwing/game-engine
   ```
2. Build it:
   ```bash
   mkdir -p target
   printf '#define VERSION "1.3.4"\n#define PACKAGE_STRING "qqwing 1.3.4"\n#define HAVE_GETTIMEOFDAY 1\n' > target/config.h
   g++ -O2 -fsigned-char -Itarget src/cpp/main.cpp src/cpp/qqwing.cpp -o target/qqwing
   ```
3. Generate a puzzle and its solution:
   ```bash
   ./target/qqwing --generate 1 --solution
   ```

The OpenMP code is on the `skyler-initial-work` branch. See `harness/README.md` there.

## Parameterizing Board Size
Change `GRID_SIZE` in `game-engine/src/cpp/qqwing.hpp` and rebuild (2 = 4x4, 3 = 9x9, 4 = 16x16).

4x4 already works. For 16x16, these need fixing:
- `qqwing.cpp`: change `minPossibilities = 10` to `ROW_COL_SEC_SIZE + 1`
- `main.cpp`: `readPuzzleFromStdIn()` only reads digits 1-9
- `qqwing.cpp`: `print()` is only laid out for 9x9

## Our Team
- Andrew Gajewski
- Lacy Hamilton 
- Myles Hill
- Skyler Guard 
- Tyler Edwards
