/*
 * 3-axis accelerometer driver supporting following I2C Bosch-Sensortec chips:
 *  - BMC150
 *  - BMI055
 *  - BMA255
 *  - BMA250E
 *  - BMA222E
 *  - BMA280
 *
 * Copyright (c) 2014, Intel Corporation.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 */

#include <linux/device.h>
#include <linux/mod_devicetable.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/acpi.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/delay.h>

#include "bmc150-accel.h"

/* Power the sensor; optional, boards without a "vdd" supply are unchanged. */
static void bmc150_accel_vdd_off(void *vdd)
{
	regulator_disable(vdd);
}

/*
 * A chip that lost its bus state keeps the lines busy until it loses power.
 * Nothing on the bus answers in that case, so cut the supply once and retry.
 */
static int bmc150_accel_power_up(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct regulator *vdd;
	int ret;

	vdd = devm_regulator_get_optional(dev, "vdd");
	if (IS_ERR(vdd))
		return PTR_ERR(vdd) == -EPROBE_DEFER ? -EPROBE_DEFER : 0;

	ret = regulator_enable(vdd);
	if (ret)
		return ret;
	msleep(5);

	ret = i2c_smbus_read_byte_data(client, 0x00);
	if (ret < 0) {
		dev_info(dev, "no answer (%d), power cycling the sensor\n", ret);
		regulator_disable(vdd);
		msleep(50);
		ret = regulator_enable(vdd);
		if (ret)
			return ret;
		msleep(10);
		ret = i2c_smbus_read_byte_data(client, 0x00);
	}
	if (ret < 0) {
		static const u8 other[] = { 0x10, 0x11, 0x19, 0x1d, 0x1e, 0x28 };
		int i;

		dev_err(dev, "sensor does not answer (%d)\n", ret);
		/* tell a different chip from a dead bus in the log */
		for (i = 0; i < ARRAY_SIZE(other); i++) {
			union i2c_smbus_data v;

			if (!i2c_smbus_xfer(client->adapter, other[i], 0,
					    I2C_SMBUS_READ, 0,
					    I2C_SMBUS_BYTE, &v))
				dev_info(dev, "address 0x%02x answers\n",
					 other[i]);
		}
		regulator_disable(vdd);
		return -ENODEV;
	}
	dev_info(dev, "chip id 0x%02x\n", ret);

	return devm_add_action_or_reset(dev, bmc150_accel_vdd_off, vdd);
}

static int bmc150_accel_probe(struct i2c_client *client,
			      const struct i2c_device_id *id)
{
	struct regmap *regmap;
	const char *name = NULL;
	bool block_supported =
		i2c_check_functionality(client->adapter, I2C_FUNC_I2C) ||
		i2c_check_functionality(client->adapter,
					I2C_FUNC_SMBUS_READ_I2C_BLOCK);
	int ret;

	ret = bmc150_accel_power_up(client);
	if (ret)
		return ret;

	regmap = devm_regmap_init_i2c(client, &bmc150_regmap_conf);
	if (IS_ERR(regmap)) {
		dev_err(&client->dev, "Failed to initialize i2c regmap\n");
		return PTR_ERR(regmap);
	}

	if (id)
		name = id->name;

	return bmc150_accel_core_probe(&client->dev, regmap, client->irq, name,
				       block_supported);
}

static int bmc150_accel_remove(struct i2c_client *client)
{
	return bmc150_accel_core_remove(&client->dev);
}

static const struct acpi_device_id bmc150_accel_acpi_match[] = {
	{"BSBA0150",	bmc150},
	{"BMC150A",	bmc150},
	{"BMI055A",	bmi055},
	{"BMA0255",	bma255},
	{"BMA250E",	bma250e},
	{"BMA222E",	bma222e},
	{"BMA0280",	bma280},
	{"BOSC0200"},
	{ },
};
MODULE_DEVICE_TABLE(acpi, bmc150_accel_acpi_match);

static const struct i2c_device_id bmc150_accel_id[] = {
	{"bmc150_accel",	bmc150},
	{"bmi055_accel",	bmi055},
	{"bma255",		bma255},
	{"bma250e",		bma250e},
	{"bma222e",		bma222e},
	{"bma280",		bma280},
	{}
};

MODULE_DEVICE_TABLE(i2c, bmc150_accel_id);

static const struct of_device_id bmc150_accel_of_match[] = {
	{ .compatible = "bosch,bmc150_accel" },
	{ .compatible = "bosch,bmi055_accel" },
	{ .compatible = "bosch,bma255" },
	{ .compatible = "bosch,bma250e" },
	{ .compatible = "bosch,bma222e" },
	{ .compatible = "bosch,bma280" },
	{ },
};
MODULE_DEVICE_TABLE(of, bmc150_accel_of_match);

static struct i2c_driver bmc150_accel_driver = {
	.driver = {
		.name	= "bmc150_accel_i2c",
		.of_match_table = bmc150_accel_of_match,
		.acpi_match_table = ACPI_PTR(bmc150_accel_acpi_match),
		.pm	= &bmc150_accel_pm_ops,
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
	},
	.probe		= bmc150_accel_probe,
	.remove		= bmc150_accel_remove,
	.id_table	= bmc150_accel_id,
};
module_i2c_driver(bmc150_accel_driver);

MODULE_AUTHOR("Srinivas Pandruvada <srinivas.pandruvada@linux.intel.com>");
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("BMC150 I2C accelerometer driver");
