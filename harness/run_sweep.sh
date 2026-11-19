#!/bin/sh
# Sweep thread counts over each dataset; writes CSV to results/ and records the environment.
# Usage: ./run_sweep.sh [out.csv]   (env: THREADS="1 2 4 6 12" REPS=20 TRIALS=5 MODE=puzzle|branch SCHEDULE=dynamic CHUNK=1 CUTOFF_DEPTH=2 MIN_EMPTY=0)
set -e
cd "$(dirname "$0")"
make -s bench_batch
OUT=${1:-results/sweep_$(date +%Y%m%d_%H%M%S).csv}
mkdir -p "$(dirname "$OUT")"
THREADS=${THREADS:-"1 2 4 6 12"}
REPS=${REPS:-20}
TRIALS=${TRIALS:-5}
SCHEDULE=${SCHEDULE:-dynamic}
CHUNK=${CHUNK:-1}
MODE=${MODE:-puzzle}
CUTOFF_DEPTH=${CUTOFF_DEPTH:-2}
MIN_EMPTY=${MIN_EMPTY:-0}
{
  echo "# date: $(date -Is)"
  echo "# host: $(uname -srm)"
  echo "# cpu: $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^ *//')"
  echo "# logical cpus: $(nproc)"
  echo "# compiler: $(${CXX:-g++} --version | head -1)"
  echo "# OMP_PROC_BIND=${OMP_PROC_BIND:-unset} OMP_PLACES=${OMP_PLACES:-unset}"
  echo "# mode=$MODE reps=$REPS trials=$TRIALS schedule=$SCHEDULE chunk=$CHUNK cutoff_depth=$CUTOFF_DEPTH min_empty=$MIN_EMPTY"
} > "$OUT"
first=1
for f in data/all.txt data/guessing.txt data/hard.txt; do
  for p in $THREADS; do
    hdr=""
    [ $first -eq 0 ] && hdr="--no-header"
    ./bench_batch run --file "$f" --mode "$MODE" --threads "$p" --reps "$REPS" --trials "$TRIALS" \
        --schedule "$SCHEDULE" --chunk "$CHUNK" --cutoff-depth "$CUTOFF_DEPTH" --min-empty "$MIN_EMPTY" $hdr >> "$OUT"
    first=0
  done
done
echo "wrote $OUT"
