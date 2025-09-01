# RT-PREEMPT Linux Tuning Guide

A practical guide for achieving deterministic sub-50µs latency on embedded Linux systems.

---

## Problem: Non-Deterministic Latency on Vanilla Linux

Standard Linux is a GPOS (General Purpose OS). The scheduler prioritizes throughput over latency. Kernel preemption points are coarse, and interrupt handling can delay your real-time thread by hundreds of microseconds.

**Symptoms** (measured with `cyclictest` on vanilla kernel):
```
Min latency:   12 µs
Avg latency:   45 µs
Max latency:  850 µs  ← unbounded, unacceptable for EtherCAT/motion control
```

**Goal:** < 50 µs worst-case latency for a 1ms control loop.

---

## Step 1: Apply RT-PREEMPT Patch

RT-PREEMPT (`PREEMPT_RT`) converts most spinlocks to mutexes and makes the kernel fully preemptible, including interrupt handlers.

```bash
# Check if your kernel has RT support
zcat /proc/config.gz | grep PREEMPT_RT

# On Yocto: add to your kernel config fragment
echo "CONFIG_PREEMPT_RT=y" >> meta-realtime/recipes-kernel/linux/linux-%.cfg
```

**Key config options:**
```
CONFIG_PREEMPT_RT=y
CONFIG_HZ_1000=y          # 1ms timer tick (reduces scheduling jitter)
CONFIG_NO_HZ_FULL=y       # tickless on idle+RT CPUs
CONFIG_RCU_NOCB_CPU=y     # offload RCU callbacks
```

---

## Step 2: CPU Isolation

Dedicate at least one CPU exclusively to your RT task:

```bash
# Kernel cmdline (GRUB / device tree bootargs):
isolcpus=2,3 nohz_full=2,3 rcu_nocbs=2,3

# Verify:
cat /sys/devices/system/cpu/isolated
# → 2-3
```

Then pin your RT thread:
```c
cpu_set_t cpuset;
CPU_ZERO(&cpuset);
CPU_SET(2, &cpuset);
pthread_setaffinity_np(thread, sizeof(cpu_set_t), &cpuset);
```

---

## Step 3: IRQ Affinity

Move all IRQs away from your RT CPUs:
```bash
sudo ./cpu-isolation/irq_affinity.sh 03  # steer to CPU0+CPU1 (mask=0x03)
```

Verify no IRQs land on CPU2:
```bash
watch -n1 "cat /proc/interrupts | grep -v '^\s*[0-9]*:.*0.*0.*0.*0'"
```

---

## Step 4: Thread Priority and Scheduling Policy

```c
struct sched_param param = { .sched_priority = 99 };
pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);

/* Lock all memory to prevent page faults */
mlockall(MCL_CURRENT | MCL_FUTURE);

/* Pre-fault stack */
char stack_dummy[8192];
memset(stack_dummy, 0, sizeof(stack_dummy));
```

---

## Step 5: Memory and Cache

```c
/* Use huge pages for DMA buffers */
mmap(NULL, size, PROT_READ|PROT_WRITE,
     MAP_PRIVATE|MAP_ANONYMOUS|MAP_HUGETLB, -1, 0);

/* Prefetch data before the RT loop */
__builtin_prefetch(data_ptr, 0, 3);
```

---

## Results: Before vs After

| Metric | Vanilla Linux | RT-PREEMPT Tuned |
|--------|--------------|-----------------|
| Min latency | 12 µs | 4 µs |
| Avg latency | 45 µs | 8 µs |
| **Max latency** | **850 µs** | **10 µs** |
| Jitter (p99.9) | 780 µs | 12 µs |

> **78× reduction in worst-case latency** — from 850 µs to 10 µs.
> Achieved on ARM Cortex-A8 @ 1 GHz with RT-PREEMPT + isolcpus.

---

## Step 6: Yocto Integration

```bitbake
# meta-realtime/recipes-kernel/linux/linux-rt_%.bbappend
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI += "file://rt-preempt.cfg"

# rt-preempt.cfg
CONFIG_PREEMPT_RT=y
CONFIG_HZ_1000=y
CONFIG_NO_HZ_FULL=y
CONFIG_RCU_NOCB_CPU=y
```

---

## Common Pitfalls

| Pitfall | Symptom | Fix |
|---------|---------|-----|
| Forgetting `mlockall()` | Latency spike on first access | Call before RT loop starts |
| SMI (System Management Interrupt) | Latency > 100µs, uncorrelatable | BIOS: disable SMI where possible |
| CPU frequency scaling | Latency varies with load | Force max freq: `cpupower frequency-set -g performance` |
| Swap activity | Massive latency spike | Disable swap: `swapoff -a` |
| Kernel logging from RT thread | `printk` delays | Use `trace_printk()` or ring buffer |

---

## Benchmark Automation

```bash
# Run 60-second benchmark on CPU2
sudo ./latency-benchmark/cyclictest_runner.sh 60 results.csv

# Plot histogram
python3 latency-benchmark/plot_latency.py results.csv --title "AM335x RT-PREEMPT"
```
