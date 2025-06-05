#!/bin/bash
# Configure CPU isolation for real-time tasks.
#
# This script applies runtime tuning. For persistent isolation,
# add `isolcpus=2,3 nohz_full=2,3 rcu_nocbs=2,3` to kernel cmdline
# (GRUB_CMDLINE_LINUX in /etc/default/grub).
#
# Usage: sudo ./isolcpus_setup.sh [rt_cpu_list]
#   rt_cpu_list: comma-separated CPU numbers (default: 2,3)

set -euo pipefail

RT_CPUS=${1:-"2,3"}
ALL_CPUS=$(nproc --all)

echo "Configuring CPU isolation for RT CPUs: ${RT_CPUS}"
echo "Total CPUs: ${ALL_CPUS}"
echo ""

# Verify we are root
if [[ $EUID -ne 0 ]]; then
    echo "Error: must run as root"
    exit 1
fi

# ── 1. Move all non-RT IRQs away from RT CPUs ─────────────────────────
echo "[1/4] Steering IRQs away from RT CPUs..."
NON_RT_MASK=0
for cpu in $(seq 0 $((ALL_CPUS - 1))); do
    skip=0
    for rt in ${RT_CPUS//,/ }; do
        [[ "$cpu" == "$rt" ]] && skip=1
    done
    [[ $skip -eq 0 ]] && NON_RT_MASK=$((NON_RT_MASK | (1 << cpu)))
done
NON_RT_HEX=$(printf "%x" $NON_RT_MASK)

for irq_dir in /proc/irq/*/; do
    irq=$(basename "$irq_dir")
    [[ "$irq" == "0" ]] && continue  # skip timer
    echo "${NON_RT_HEX}" > "${irq_dir}smp_affinity" 2>/dev/null || true
done
echo "  IRQ affinity mask: 0x${NON_RT_HEX}"

# ── 2. Move kernel threads off RT CPUs ────────────────────────────────
echo "[2/4] Moving kernel threads off RT CPUs..."
for tid in $(ps -eLo tid,comm | grep -E '^\s*[0-9]' | awk '{print $1}'); do
    taskset -p "${NON_RT_HEX}" "$tid" >/dev/null 2>&1 || true
done

# ── 3. Set RCU callbacks on non-RT CPUs ──────────────────────────────
echo "[3/4] Configuring RCU affinity..."
if [[ -f /sys/bus/cpu/devices/cpu0/rcu_nocb_mask ]]; then
    for cpu in ${RT_CPUS//,/ }; do
        echo 1 > "/sys/bus/cpu/devices/cpu${cpu}/rcu_nocb_mask" 2>/dev/null || true
    done
fi

# ── 4. Disable timer tick on RT CPUs (adaptive-tick) ──────────────────
echo "[4/4] Disabling timer tick on RT CPUs (requires nohz_full in cmdline)..."
for cpu in ${RT_CPUS//,/ }; do
    if [[ -f /sys/devices/system/cpu/nohz_full ]]; then
        echo "${RT_CPUS}" > /sys/devices/system/cpu/nohz_full 2>/dev/null || true
    fi
done

echo ""
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo " RT CPU isolation applied"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo " RT CPUs    : ${RT_CPUS}"
echo " Non-RT mask: 0x${NON_RT_HEX}"
echo ""
echo " Persistent setup (add to kernel cmdline):"
echo "   isolcpus=${RT_CPUS} nohz_full=${RT_CPUS} rcu_nocbs=${RT_CPUS}"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
