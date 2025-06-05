#!/bin/bash
# Steer specific IRQs to non-RT CPUs.
# Lists current IRQ assignments and applies steering.
#
# Usage: sudo ./irq_affinity.sh [non_rt_cpu_mask_hex]

set -euo pipefail

NON_RT_MASK=${1:-"03"}  # default: CPUs 0,1 (mask 0x03)

if [[ $EUID -ne 0 ]]; then
    echo "Error: must run as root"
    exit 1
fi

echo "Current IRQ assignments:"
echo "─────────────────────────────────────────────────"
printf "%-8s %-20s %-15s\n" "IRQ" "Name" "Affinity"
echo "─────────────────────────────────────────────────"

for irq_dir in /proc/irq/*/; do
    irq=$(basename "$irq_dir")
    [[ -f "${irq_dir}smp_affinity_list" ]] || continue
    name=$(cat "${irq_dir}../name" 2>/dev/null || echo "unknown")
    aff=$(cat "${irq_dir}smp_affinity_list" 2>/dev/null || echo "?")
    printf "%-8s %-20s %-15s\n" "$irq" "${name:0:20}" "$aff"
done

echo ""
echo "Applying affinity mask 0x${NON_RT_MASK} to all IRQs..."

for irq_dir in /proc/irq/*/; do
    irq=$(basename "$irq_dir")
    [[ "$irq" == "0" ]] && continue  # keep timer on CPU0
    echo "${NON_RT_MASK}" > "${irq_dir}smp_affinity" 2>/dev/null || true
done

echo "Done. RT CPUs are now free of IRQ handling."
