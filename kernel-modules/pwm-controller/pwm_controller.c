// SPDX-License-Identifier: GPL-2.0
/*
 * PWM controller kernel module.
 *
 * Wraps the kernel PWM API to provide a sysfs interface for
 * configuring frequency and duty cycle at runtime.
 * Intended for fan control, LED dimming, or actuator PWM.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pwm.h>
#include <linux/sysfs.h>
#include <linux/mutex.h>
#include <linux/of.h>

#define DRIVER_NAME "pwm_controller"

struct pwm_ctrl_data {
    struct pwm_device *pwm;
    struct mutex       lock;
    u64                period_ns;    /* current period */
    u64                duty_ns;      /* current duty cycle */
    bool               enabled;
};

/* ─── sysfs: frequency_hz ─────────────────────────────────────────── */

static ssize_t frequency_hz_show(struct device *dev,
                                  struct device_attribute *attr, char *buf)
{
    struct pwm_ctrl_data *priv = dev_get_drvdata(dev);
    u64 freq = priv->period_ns ? (u64)1000000000ULL / priv->period_ns : 0;
    return sysfs_emit(buf, "%llu\n", freq);
}

static ssize_t frequency_hz_store(struct device *dev,
                                   struct device_attribute *attr,
                                   const char *buf, size_t count)
{
    struct pwm_ctrl_data *priv = dev_get_drvdata(dev);
    unsigned long freq;
    int ret;

    ret = kstrtoul(buf, 10, &freq);
    if (ret || freq == 0) return -EINVAL;

    mutex_lock(&priv->lock);
    priv->period_ns = (u64)1000000000ULL / freq;
    /* Clamp duty to new period */
    if (priv->duty_ns > priv->period_ns)
        priv->duty_ns = priv->period_ns;

    ret = pwm_config(priv->pwm, (int)priv->duty_ns, (int)priv->period_ns);
    mutex_unlock(&priv->lock);

    return ret ? ret : (ssize_t)count;
}

/* ─── sysfs: duty_cycle_percent ─────────────────────────────────────── */

static ssize_t duty_cycle_show(struct device *dev,
                                struct device_attribute *attr, char *buf)
{
    struct pwm_ctrl_data *priv = dev_get_drvdata(dev);
    u32 percent = priv->period_ns ?
        (u32)((priv->duty_ns * 100) / priv->period_ns) : 0;
    return sysfs_emit(buf, "%u\n", percent);
}

static ssize_t duty_cycle_store(struct device *dev,
                                 struct device_attribute *attr,
                                 const char *buf, size_t count)
{
    struct pwm_ctrl_data *priv = dev_get_drvdata(dev);
    unsigned long pct;
    int ret;

    ret = kstrtoul(buf, 10, &pct);
    if (ret || pct > 100) return -EINVAL;

    mutex_lock(&priv->lock);
    priv->duty_ns = (priv->period_ns * pct) / 100;
    ret = pwm_config(priv->pwm, (int)priv->duty_ns, (int)priv->period_ns);
    mutex_unlock(&priv->lock);

    return ret ? ret : (ssize_t)count;
}

/* ─── sysfs: enable ─────────────────────────────────────────────────── */

static ssize_t enable_show(struct device *dev,
                            struct device_attribute *attr, char *buf)
{
    struct pwm_ctrl_data *priv = dev_get_drvdata(dev);
    return sysfs_emit(buf, "%d\n", priv->enabled ? 1 : 0);
}

static ssize_t enable_store(struct device *dev,
                             struct device_attribute *attr,
                             const char *buf, size_t count)
{
    struct pwm_ctrl_data *priv = dev_get_drvdata(dev);
    unsigned long val;

    if (kstrtoul(buf, 10, &val)) return -EINVAL;

    mutex_lock(&priv->lock);
    if (val) {
        pwm_enable(priv->pwm);
        priv->enabled = true;
    } else {
        pwm_disable(priv->pwm);
        priv->enabled = false;
    }
    mutex_unlock(&priv->lock);

    return (ssize_t)count;
}

static DEVICE_ATTR_RW(frequency_hz);
static DEVICE_ATTR_RW(duty_cycle);
static DEVICE_ATTR_RW(enable);

static struct attribute *pwm_ctrl_attrs[] = {
    &dev_attr_frequency_hz.attr,
    &dev_attr_duty_cycle.attr,
    &dev_attr_enable.attr,
    NULL,
};
ATTRIBUTE_GROUPS(pwm_ctrl);

/* ─── Probe / remove ────────────────────────────────────────────────── */

static int pwm_ctrl_probe(struct platform_device *pdev)
{
    struct pwm_ctrl_data *priv;
    u32 default_freq_hz = 25000; /* 25 kHz fan PWM default */
    int ret;

    priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
    if (!priv) return -ENOMEM;

    priv->pwm = devm_pwm_get(&pdev->dev, NULL);
    if (IS_ERR(priv->pwm)) {
        dev_err(&pdev->dev, "Failed to get PWM device\n");
        return PTR_ERR(priv->pwm);
    }

    mutex_init(&priv->lock);
    of_property_read_u32(pdev->dev.of_node, "default-frequency-hz",
                          &default_freq_hz);

    priv->period_ns = (u64)1000000000ULL / default_freq_hz;
    priv->duty_ns   = priv->period_ns / 2; /* 50% default */

    ret = pwm_config(priv->pwm, (int)priv->duty_ns, (int)priv->period_ns);
    if (ret) return ret;

    platform_set_drvdata(pdev, priv);

    dev_info(&pdev->dev, "PWM controller ready (%u Hz, 50%% duty)\n",
             default_freq_hz);
    return 0;
}

static void pwm_ctrl_remove(struct platform_device *pdev)
{
    struct pwm_ctrl_data *priv = platform_get_drvdata(pdev);
    pwm_disable(priv->pwm);
}

static const struct of_device_id pwm_ctrl_of_match[] = {
    { .compatible = "pwm-controller" },
    {}
};
MODULE_DEVICE_TABLE(of, pwm_ctrl_of_match);

static struct platform_driver pwm_ctrl_driver = {
    .driver = {
        .name           = DRIVER_NAME,
        .of_match_table = pwm_ctrl_of_match,
        .dev_groups     = pwm_ctrl_groups,
    },
    .probe  = pwm_ctrl_probe,
    .remove = (void *)pwm_ctrl_remove,
};
module_platform_driver(pwm_ctrl_driver);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("Selim Ouirari");
MODULE_DESCRIPTION("PWM controller with sysfs interface");
