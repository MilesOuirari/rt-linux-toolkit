#!/bin/bash
# Automated RT latency benchmark using cyclictest.
# Outputs a CSV of (latency_us, count) and prints summary stats.
#
# Usage: ./cyclictest_runner.sh [duration_seconds] [output_csv]

set -euo pipefail

DURATION=${1:-60}         # benchmark duration in seconds
OUTPUT_CSV=${2:-latency_results.csv}
INTERVAL_US=1000          # 1ms interval
PRIORITY=99               # SCHED_FIFO priority
CPU_AFFINITY=2            # isolate to CPU2 (configure isolcpus first)
HISTOGRAM_BINS=200        # max latency bucket in µs

command -v cyclictest >/dev/null 2>&1 || {
    echo "Error: cyclictest not found. Install with: apt install rt-tests"
    exit 1
}

echo "Running cyclictest for ${DURATION}s on CPU${CPU_AFFINITY}..."
echo "interval=${INTERVAL_US}µs  priority=SCHED_FIFO:${PRIORITY}"
echo ""

# Run cyclictest with histogram output
TMPFILE=$(mktemp)
cyclictest \
    --duration="${DURATION}" \
    --interval="${INTERVAL_US}" \
    --priority="${PRIORITY}" \
    --affinity="${CPU_AFFINITY}" \
    --histogram="${HISTOGRAM_BINS}" \
    --quiet \
    --verbose 2>/dev/null | tee "${TMPFILE}"

# Parse min/avg/max from output
MIN=$(grep "Min Latencies:" "${TMPFILE}" | awk '{print $NF}')
AVG=$(grep "Avg Latencies:" "${TMPFILE}" | awk '{print $NF}')
MAX=$(grep "Max Latencies:" "${TMPFILE}" | awk '{print $NF}')

echo ""
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo " RT Latency Results"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━"
printf " Min: %5s µs\n" "${MIN:-N/A}"
printf " Avg: %5s µs\n" "${AVG:-N/A}"
printf " Max: %5s µs\n" "${MAX:-N/A}"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━"

# Extract histogram data for CSV
grep "^[0-9]" "${TMPFILE}" | awk '{print $1","$2}' > "${OUTPUT_CSV}"
echo "Histogram written to: ${OUTPUT_CSV}"
echo "Plot with: python3 plot_latency.py ${OUTPUT_CSV}"

rm -f "${TMPFILE}"
