// SPDX-License-Identifier: GPL-2.0
/*
 * Generic I2C sensor driver with sysfs interface and threaded IRQ.
 *
 * Exposes raw and scaled readings via /sys/bus/i2c/devices/<dev>/
 * Supports data-ready interrupt for zero-latency acquisition.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/gpio/consumer.h>
#include <linux/sysfs.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_device.h>

#define DRIVER_NAME       "i2c_sensor"

/* Register map (adapt to your sensor) */
#define REG_DEVICE_ID     0x0F
#define REG_CTRL          0x20
#define REG_STATUS        0x27
#define REG_DATA_L        0x28
#define REG_DATA_H        0x29
#define REG_SCALE_CFG     0x23

#define CTRL_ENABLE       0x47   /* ODR 100Hz, all axes enabled */
#define STATUS_DATA_READY 0x08
#define EXPECTED_CHIP_ID  0x33

struct sensor_data {
    struct i2c_client  *client;
    struct mutex        lock;
    struct gpio_desc   *irq_gpio;
    int                 irq;
    s16                 raw;
    u8                  scale_cfg;   /* 0–3: ±2/4/8/16 units full-scale */
};

/* ─── I2C helpers ──────────────────────────────────────────────────── */

static int sensor_read_reg(struct sensor_data *priv, u8 reg, u8 *val)
{
    int ret = i2c_smbus_read_byte_data(priv->client, reg);
    if (ret < 0) return ret;
    *val = (u8)ret;
    return 0;
}

static int sensor_write_reg(struct sensor_data *priv, u8 reg, u8 val)
{
    return i2c_smbus_write_byte_data(priv->client, reg, val);
}

static int sensor_read_raw(struct sensor_data *priv, s16 *out)
{
    u8 lo, hi, status;
    int ret;

    ret = sensor_read_reg(priv, REG_STATUS, &status);
    if (ret < 0) return ret;
    if (!(status & STATUS_DATA_READY)) return -EAGAIN;

    ret = sensor_read_reg(priv, REG_DATA_L, &lo);
    if (ret < 0) return ret;
    ret = sensor_read_reg(priv, REG_DATA_H, &hi);
    if (ret < 0) return ret;

    *out = (s16)((hi << 8) | lo);
    return 0;
}

/* ─── Threaded IRQ ─────────────────────────────────────────────────── */

static irqreturn_t sensor_irq_handler(int irq, void *dev_id)
{
    struct sensor_data *priv = dev_id;
    s16 raw;

    mutex_lock(&priv->lock);
    if (sensor_read_raw(priv, &raw) == 0)
        priv->raw = raw;
    mutex_unlock(&priv->lock);

    return IRQ_HANDLED;
}

/* ─── sysfs attributes ─────────────────────────────────────────────── */

static ssize_t raw_show(struct device *dev, struct device_attribute *attr,
                        char *buf)
{
    struct sensor_data *priv = i2c_get_clientdata(to_i2c_client(dev));
    s16 raw;

    mutex_lock(&priv->lock);
    raw = priv->raw;
    mutex_unlock(&priv->lock);

    return sysfs_emit(buf, "%d\n", raw);
}

static ssize_t scale_show(struct device *dev, struct device_attribute *attr,
                           char *buf)
{
    struct sensor_data *priv = i2c_get_clientdata(to_i2c_client(dev));
    static const int full_scale[] = { 2, 4, 8, 16 };
    u8 idx = priv->scale_cfg & 0x03;
    return sysfs_emit(buf, "%d\n", full_scale[idx]);
}

static ssize_t scale_store(struct device *dev, struct device_attribute *attr,
                            const char *buf, size_t count)
{
    struct sensor_data *priv = i2c_get_clientdata(to_i2c_client(dev));
    unsigned long val;
    int ret;

    ret = kstrtoul(buf, 10, &val);
    if (ret) return ret;
    if (val > 3) return -EINVAL;

    mutex_lock(&priv->lock);
    priv->scale_cfg = (u8)val;
    sensor_write_reg(priv, REG_SCALE_CFG, (u8)(val << 4));
    mutex_unlock(&priv->lock);

    return count;
}

static DEVICE_ATTR_RO(raw);
static DEVICE_ATTR_RW(scale);

static struct attribute *sensor_attrs[] = {
    &dev_attr_raw.attr,
    &dev_attr_scale.attr,
    NULL,
};
ATTRIBUTE_GROUPS(sensor);

/* ─── Probe / remove ───────────────────────────────────────────────── */

static int sensor_probe(struct i2c_client *client,
                         const struct i2c_device_id *id)
{
    struct sensor_data *priv;
    u8 chip_id;
    int ret;

    if (!i2c_check_functionality(client->adapter,
                                  I2C_FUNC_SMBUS_BYTE_DATA)) {
        dev_err(&client->dev, "I2C SMBUS byte not supported\n");
        return -EOPNOTSUPP;
    }

    priv = devm_kzalloc(&client->dev, sizeof(*priv), GFP_KERNEL);
    if (!priv) return -ENOMEM;

    priv->client = client;
    mutex_init(&priv->lock);
    i2c_set_clientdata(client, priv);

    ret = sensor_read_reg(priv, REG_DEVICE_ID, &chip_id);
    if (ret < 0) {
        dev_err(&client->dev, "Failed to read chip ID\n");
        return ret;
    }
    if (chip_id != EXPECTED_CHIP_ID) {
        dev_err(&client->dev, "Unknown chip ID 0x%02x\n", chip_id);
        return -ENODEV;
    }

    ret = sensor_write_reg(priv, REG_CTRL, CTRL_ENABLE);
    if (ret < 0) return ret;

    /* Optional data-ready IRQ */
    priv->irq_gpio = devm_gpiod_get_optional(&client->dev, "drdy",
                                               GPIOD_IN);
    if (!IS_ERR_OR_NULL(priv->irq_gpio)) {
        priv->irq = gpiod_to_irq(priv->irq_gpio);
        ret = devm_request_threaded_irq(&client->dev, priv->irq,
                                         NULL, sensor_irq_handler,
                                         IRQF_TRIGGER_RISING | IRQF_ONESHOT,
                                         DRIVER_NAME, priv);
        if (ret) {
            dev_warn(&client->dev, "IRQ request failed, using polling\n");
            priv->irq = 0;
        }
    }

    dev_info(&client->dev, "Sensor probed (chip 0x%02x, IRQ %d)\n",
             chip_id, priv->irq);
    return 0;
}

static void sensor_remove(struct i2c_client *client)
{
    struct sensor_data *priv = i2c_get_clientdata(client);
    sensor_write_reg(priv, REG_CTRL, 0x00); /* power down */
}

/* ─── Module boilerplate ────────────────────────────────────────────── */

static const struct i2c_device_id sensor_id[] = {
    { DRIVER_NAME, 0 },
    {}
};
MODULE_DEVICE_TABLE(i2c, sensor_id);

static const struct of_device_id sensor_of_match[] = {
    { .compatible = "vendor,i2c-sensor" },
    {}
};
MODULE_DEVICE_TABLE(of, sensor_of_match);

static struct i2c_driver sensor_driver = {
    .driver = {
        .name           = DRIVER_NAME,
        .of_match_table = sensor_of_match,
        .dev_groups     = sensor_groups,
    },
    .probe    = sensor_probe,
    .remove   = sensor_remove,
    .id_table = sensor_id,
};
module_i2c_driver(sensor_driver);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("Selim Ouirari");
MODULE_DESCRIPTION("Generic I2C sensor driver with sysfs and threaded IRQ");
