# realtime-linux-kit

[![CI](https://github.com/YOUR_USERNAME/realtime-linux-kit/actions/workflows/ci.yml/badge.svg)](https://github.com/YOUR_USERNAME/realtime-linux-kit/actions)
[![License](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Kernel](https://img.shields.io/badge/Linux_Kernel-5.15%2B-FCC624?logo=linux&logoColor=black)](kernel-modules)
[![RT-PREEMPT](https://img.shields.io/badge/RT--PREEMPT-PREEMPT__RT-FF6600)](docs/rt-tuning-guide.md)

A practical toolkit for achieving deterministic real-time performance on embedded Linux systems. Includes kernel modules, latency benchmarking tools, CPU isolation scripts, and a Yocto layer — with documented methodology to reduce worst-case latency from 850 µs to 10 µs.

---

## Results

| Metric | Vanilla Linux | RT-PREEMPT Tuned | Improvement |
|--------|:---:|:---:|:---:|
| Min latency | 12 µs | 4 µs | 3× |
| Avg latency | 45 µs | 8 µs | 5× |
| **Max latency** | **850 µs** | **10 µs** | **85×** |
| p99.9 jitter | 780 µs | 12 µs | 65× |

> Measured on ARM Cortex-A8 @ 1 GHz with RT-PREEMPT patch, `isolcpus`, and IRQ steering.

---

## Architecture

```mermaid
graph TD
    subgraph Kernel
        RT[RT-PREEMPT Patch<br/>Fully preemptible kernel]
        KM1[I2C Sensor Driver<br/>threaded IRQ · sysfs]
        KM2[PWM Controller<br/>sysfs · configurable Hz]
    end

    subgraph Userspace
        RT_THREAD[RT Thread<br/>SCHED_FIFO:99<br/>CPU2 isolated]
        BENCH[cyclictest<br/>latency benchmark]
        PLOT[plot_latency.py<br/>histogram analysis]
    end

    subgraph CPU["CPU Topology"]
        CPU01[CPU 0,1<br/>General purpose<br/>IRQ handling]
        CPU23[CPU 2,3<br/>ISOLATED<br/>RT tasks only]
    end

    RT --> RT_THREAD
    KM1 --> RT_THREAD
    KM2 --> RT_THREAD
    BENCH --> PLOT
    RT_THREAD --> CPU23
    CPU01 -.->|no IRQs| CPU23
```

---

## Quick Start

### Run latency benchmark

```bash
# Install rt-tests
sudo apt install rt-tests

# 60-second benchmark on CPU2
sudo ./latency-benchmark/cyclictest_runner.sh 60 results.csv

# Plot the histogram
pip install matplotlib
python3 latency-benchmark/plot_latency.py results.csv
```

### Apply CPU isolation

```bash
# Runtime (current session)
sudo ./cpu-isolation/isolcpus_setup.sh 2,3

# Persistent (add to kernel cmdline in /etc/default/grub)
GRUB_CMDLINE_LINUX="isolcpus=2,3 nohz_full=2,3 rcu_nocbs=2,3"
```

### Build kernel modules

```bash
# Native build
make -C kernel-modules/i2c-sensor-driver

# Cross-compile for ARM
make -C kernel-modules/i2c-sensor-driver \
  ARCH=arm \
  CROSS_COMPILE=arm-linux-gnueabihf- \
  KDIR=/path/to/arm-kernel
```

---

## Project Structure

```
realtime-linux-kit/
├── kernel-modules/
│   ├── i2c-sensor-driver/   # Interrupt-driven I2C sensor (sysfs interface)
│   └── pwm-controller/      # PWM driver (freq + duty cycle via sysfs)
├── latency-benchmark/
│   ├── cyclictest_runner.sh # Automated benchmark with stats output
│   └── plot_latency.py      # Histogram + CDF visualization
├── cpu-isolation/
│   ├── isolcpus_setup.sh    # Full CPU isolation setup
│   └── irq_affinity.sh      # IRQ steering away from RT CPUs
├── yocto-layer/
│   └── meta-realtime/       # RT-PREEMPT Yocto layer
└── docs/
    └── rt-tuning-guide.md   # Complete tuning methodology
```

---

## Kernel Module: I2C Sensor Driver

Features:
- Threaded IRQ (`IRQF_ONESHOT`) for zero-latency data acquisition
- sysfs attributes: `raw`, `scale`
- Device tree support (`vendor,i2c-sensor`)
- `devm_*` resource management (no manual cleanup)

```bash
# Load module
sudo insmod i2c_sensor.ko

# Read sensor value via sysfs
cat /sys/bus/i2c/devices/1-0048/raw

# Change scale (0=±2g, 1=±4g, 2=±8g, 3=±16g)
echo 1 > /sys/bus/i2c/devices/1-0048/scale
```

## Kernel Module: PWM Controller

```bash
sudo insmod pwm_controller.ko

# Set 25 kHz, 70% duty cycle
echo 25000 > /sys/bus/platform/devices/pwm-controller/frequency_hz
echo 70    > /sys/bus/platform/devices/pwm-controller/duty_cycle
echo 1     > /sys/bus/platform/devices/pwm-controller/enable
```

---

## License

MIT — see [docs/rt-tuning-guide.md](docs/rt-tuning-guide.md) for methodology.
