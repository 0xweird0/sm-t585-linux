// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */

#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/extcon.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/iio/consumer.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/workqueue.h>

#define SM5703_REG_STATUS1		0x08
#define SM5703_REG_STATUS3		0x0a
#define SM5703_REG_CNTL			0x0c
#define SM5703_REG_VBUSCNTL		0x0d
#define SM5703_REG_CHGCNTL2		0x0f
#define SM5703_REG_CHGCNTL3		0x10
#define SM5703_REG_CHGCNTL4		0x11
#define SM5703_REG_CHGCNTL5		0x12
#define SM5703_REG_CHGCNTL6		0x13
#define SM5703_REG_FLEDCNTL6		0x19
#define SM5703_REG_OTGCURRENTCNTL	0x60
#define SM5703_REG_Q3LIMITCNTL		0x66
#define SM5703_REG_STATUS5		0x6b

#define SM5703_STATUS1_OTGFAIL		BIT(7)
#define SM5703_STATUS3_DONE		BIT(3)
#define SM5703_STATUS3_TOPOFF		BIT(2)
#define SM5703_STATUS5_VBUSOVP		BIT(7)
#define SM5703_STATUS5_VBUSUVLO		BIT(6)
#define SM5703_STATUS5_VBUSOK		BIT(5)

#define SM5703_CNTL_MODE_MASK		GENMASK(2, 0)
#define SM5703_CNTL_MODE_CHARGING_OFF	0x4
#define SM5703_CNTL_MODE_CHARGING_ON	0x5
#define SM5703_CNTL_MODE_USB_OTG	0x7
#define SM5703_CNTL_AUTOSET		BIT(4)

#define SM5703_VBUSLIMIT_MASK		GENMASK(5, 0)
#define SM5703_BATREG_MASK		GENMASK(4, 0)
#define SM5703_CHGCNTL4_AUTOSTOP	BIT(7)
#define SM5703_CHGCNTL4_TOPOFF_MASK	GENMASK(6, 3)
#define SM5703_CHGCNTL5_AICLEN		BIT(7)
#define SM5703_CHGCNTL5_TOPOFF_TIMER	GENMASK(6, 5)
#define SM5703_CHGCNTL5_AICLTH		GENMASK(2, 0)
#define SM5703_CHGCNTL6_FREQSEL		GENMASK(3, 2)
#define SM5703_FLEDCNTL6_BSTOUT		GENMASK(3, 0)
#define SM5703_OTGCURRENT_MASK		GENMASK(1, 0)
#define SM5703_Q3LIMIT_BST_IQ3		BIT(7)

#define SM5703_BSTOUT_4P5V		0x05
#define SM5703_BSTOUT_5P0V		0x0a
#define SM5703_TOPOFF_TIMER_45M		0x3
#define SM5703_FREQSEL_1P5MHZ		0x2

#define SM5703_FLOAT_VOLTAGE_MV		4300
#define SM5703_TOPOFF_CURRENT_MA	375
#define SM5703_AICL_THRESHOLD_MV	4500
#define SM5703_STOCK_MAX_INPUT_UA	1650000
#define SM5703_STOCK_MAX_CHARGE_UA	2400000
#define SM5703_MIN_INPUT_UA		100000
#define SM5703_USB_INPUT_UA		460000
#define SM5703_USB_CHARGE_UA		460000
#define SM5703_CDP_INPUT_UA		1500000
#define SM5703_CDP_CHARGE_UA		1500000
#define SM5703_DCP_INPUT_UA		1650000
#define SM5703_DCP_CHARGE_UA		2400000

#define SM5703_NOTEMP_INPUT_UA		1000000
#define SM5703_NOTEMP_CHARGE_UA		850000

#define SM5703_T_STOP_HIGH		500
#define SM5703_T_RESUME_HIGH		450
#define SM5703_T_STOP_LOW		0
#define SM5703_T_RESUME_LOW		50
#define SM5703_T_HOT			410
#define SM5703_T_HOT_RECOV		390
#define SM5703_T_COOL			150
#define SM5703_T_COOL_RECOV		200
#define SM5703_T_COLD			50
#define SM5703_HOT_CHARGE_UA		1300000
#define SM5703_COOL_CHARGE_UA		850000
#define SM5703_COLD_CHARGE_UA		500000
#define SM5703_HOT_FLOAT_MV		4120

static const struct { int adc; int temp; } sm5703_ntc[] = {
	{ 430, 900 }, { 500, 850 }, { 581, 800 }, { 676, 750 }, { 746, 700 },
	{ 838, 650 }, { 940, 600 }, { 1067, 550 }, { 1177, 500 }, { 1310, 450 },
	{ 1476, 400 }, { 1648, 350 }, { 1816, 300 }, { 2002, 250 },
	{ 2196, 200 }, { 2392, 150 }, { 2586, 100 }, { 2782, 50 }, { 2964, 0 },
	{ 3141, -50 }, { 3284, -100 }, { 3431, -150 }, { 3551, -200 },
};

#define SM5703_POLL_MS			5000
#define SM5703_POLL_OTG_MS		1000

static unsigned int max_input_ua = SM5703_STOCK_MAX_INPUT_UA;
module_param(max_input_ua, uint, 0644);
MODULE_PARM_DESC(max_input_ua, "Highest input current in uA (hard limit 1650000)");

static unsigned int max_charge_ua = SM5703_STOCK_MAX_CHARGE_UA;
module_param(max_charge_ua, uint, 0644);
MODULE_PARM_DESC(max_charge_ua, "Highest charging current in uA (hard limit 2400000)");

static unsigned int otg_current_ma = 900;
module_param(otg_current_ma, uint, 0644);
MODULE_PARM_DESC(otg_current_ma, "USB host (OTG) output current limit in mA: 500, 700, 900 or 1200");

static unsigned int max_charge_hours = 10;
module_param(max_charge_hours, uint, 0644);
MODULE_PARM_DESC(max_charge_hours, "Stop charging after this many hours until the cable is replugged");

struct sm5703_charger {
	struct device *dev;
	struct regmap *regmap;
	struct extcon_dev *extcon;
	struct gpio_desc *enable_gpio;
	struct power_supply *psy;
	struct delayed_work work;
	struct notifier_block nb;
	struct mutex lock;

	bool online;
	bool charging;
	bool otg;
	bool otg_failed;
	bool timed_out;
	struct iio_channel *adc;
	int temp;
	bool temp_valid;
	bool temp_halt;
	bool temp_hot;
	bool temp_cool;
	bool float_low;
	unsigned long charge_start;
	int input_ua;
	int charge_ua;
};

static int sm5703_read_temp(struct sm5703_charger *chg, int *temp)
{
	int raw, i, ret;

	if (!chg->adc)
		return -ENODEV;
	ret = iio_read_channel_raw(chg->adc, &raw);
	if (ret < 0)
		return ret;

	if (raw <= sm5703_ntc[0].adc) {
		*temp = sm5703_ntc[0].temp;
		return 0;
	}
	for (i = 1; i < ARRAY_SIZE(sm5703_ntc); i++) {
		if (raw <= sm5703_ntc[i].adc) {
			int a0 = sm5703_ntc[i - 1].adc, a1 = sm5703_ntc[i].adc;
			int t0 = sm5703_ntc[i - 1].temp, t1 = sm5703_ntc[i].temp;

			*temp = t0 + (t1 - t0) * (raw - a0) / (a1 - a0);
			return 0;
		}
	}
	*temp = sm5703_ntc[ARRAY_SIZE(sm5703_ntc) - 1].temp - 100;
	return 0;
}

static const enum power_supply_property sm5703_charger_properties[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE,
	POWER_SUPPLY_PROP_TEMP,
};

static int sm5703_ua_to_reg(int ua, int min_ua, int max_ua)
{
	int ma = clamp(ua, min_ua, max_ua) / 1000;

	return (ma - 100) / 50;
}

static bool sm5703_cable(struct sm5703_charger *chg, unsigned int id)
{
	return extcon_get_state(chg->extcon, id) > 0;
}

static int sm5703_charger_set_input(struct sm5703_charger *chg, int ua)
{
	int ret;

	if (ua == chg->input_ua)
		return 0;

	ret = regmap_update_bits(chg->regmap, SM5703_REG_VBUSCNTL,
				 SM5703_VBUSLIMIT_MASK,
				 sm5703_ua_to_reg(ua, SM5703_MIN_INPUT_UA,
						  SM5703_STOCK_MAX_INPUT_UA));
	if (!ret)
		chg->input_ua = ua;
	return ret;
}

static int sm5703_charger_set_charge(struct sm5703_charger *chg, int ua)
{
	int ret;

	if (ua == chg->charge_ua)
		return 0;

	ret = regmap_write(chg->regmap, SM5703_REG_CHGCNTL2,
			   sm5703_ua_to_reg(ua, SM5703_MIN_INPUT_UA,
					    SM5703_STOCK_MAX_CHARGE_UA));
	if (!ret)
		chg->charge_ua = ua;
	return ret;
}

static int sm5703_charger_halt(struct sm5703_charger *chg)
{
	int ret;

	gpiod_set_value_cansleep(chg->enable_gpio, 0);
	ret = regmap_update_bits(chg->regmap, SM5703_REG_CNTL,
				 SM5703_CNTL_MODE_MASK,
				 SM5703_CNTL_MODE_CHARGING_OFF);
	chg->input_ua = -1;
	chg->charge_ua = -1;
	sm5703_charger_set_input(chg, SM5703_MIN_INPUT_UA);
	sm5703_charger_set_charge(chg, SM5703_MIN_INPUT_UA);
	chg->charging = false;
	return ret;
}

static void sm5703_charger_idle(struct sm5703_charger *chg)
{
	if (chg->charging || chg->input_ua != SM5703_MIN_INPUT_UA ||
	    chg->charge_ua != SM5703_MIN_INPUT_UA)
		sm5703_charger_halt(chg);
}

static int sm5703_otg_code(unsigned int ma)
{
	if (ma <= 500)
		return 0;
	if (ma <= 700)
		return 1;
	if (ma <= 900)
		return 2;
	return 3;
}

/* chg->otg only changes when the chip took it, so the next poll tries again */
static void sm5703_charger_set_otg(struct sm5703_charger *chg, bool on)
{
	int ret;

	if (on) {
		sm5703_charger_halt(chg);
		regmap_update_bits(chg->regmap, SM5703_REG_FLEDCNTL6,
				   SM5703_FLEDCNTL6_BSTOUT, SM5703_BSTOUT_5P0V);
		regmap_update_bits(chg->regmap, SM5703_REG_OTGCURRENTCNTL,
				   SM5703_OTGCURRENT_MASK,
				   sm5703_otg_code(otg_current_ma));
		ret = regmap_update_bits(chg->regmap, SM5703_REG_CNTL,
					 SM5703_CNTL_MODE_MASK,
					 SM5703_CNTL_MODE_USB_OTG);
		if (ret) {
			dev_warn_ratelimited(chg->dev,
					     "USB host: 5 V output not on: %d\n",
					     ret);
			sm5703_charger_halt(chg);
			return;
		}
		dev_info(chg->dev, "USB host: 5 V output on, %u mA limit\n",
			 otg_current_ma);
	} else {
		regmap_update_bits(chg->regmap, SM5703_REG_FLEDCNTL6,
				   SM5703_FLEDCNTL6_BSTOUT, SM5703_BSTOUT_4P5V);
		ret = sm5703_charger_halt(chg);
		if (ret) {
			dev_warn_ratelimited(chg->dev,
					     "USB host: 5 V output not off: %d\n",
					     ret);
			return;
		}
		dev_info(chg->dev, "USB host: output off\n");
	}
	chg->otg = on;
}

static void sm5703_charger_update(struct work_struct *work)
{
	struct sm5703_charger *chg = container_of(to_delayed_work(work),
						  struct sm5703_charger, work);
	unsigned int st1, st3, st5;
	int in_ua, charge_ua, ret, delay = SM5703_POLL_MS;
	bool vbus_ok, vbus_bad, host, changed = false;

	mutex_lock(&chg->lock);

	ret = regmap_read(chg->regmap, SM5703_REG_STATUS5, &st5);
	if (ret) {
		dev_err_once(chg->dev, "cannot read status, charging halted\n");
		if (chg->otg)
			sm5703_charger_set_otg(chg, false);
		else
			sm5703_charger_halt(chg);
		goto out;
	}
	vbus_ok = st5 & SM5703_STATUS5_VBUSOK;
	vbus_bad = st5 & (SM5703_STATUS5_VBUSOVP | SM5703_STATUS5_VBUSUVLO);
	host = sm5703_cable(chg, EXTCON_USB_HOST);

	if (host) {
		if (!chg->otg && !chg->otg_failed)
			sm5703_charger_set_otg(chg, true);
		if (chg->otg) {
			delay = SM5703_POLL_OTG_MS;
			if (chg->otg_failed) {
				sm5703_charger_set_otg(chg, false);
			} else if (regmap_read(chg->regmap, SM5703_REG_STATUS1, &st1) ||
				   (st1 & SM5703_STATUS1_OTGFAIL)) {
				dev_err(chg->dev,
					"USB host overcurrent, output off\n");
				sm5703_charger_set_otg(chg, false);
				chg->otg_failed = true;
			}
		}
		if (chg->online) {
			chg->online = false;
			changed = true;
		}
		goto out;
	}
	if (chg->otg) {
		sm5703_charger_set_otg(chg, false);
		if (chg->otg) {
			delay = SM5703_POLL_OTG_MS;
			goto out;
		}
	}
	chg->otg_failed = false;

	if (!vbus_ok || vbus_bad) {
		if (vbus_bad && vbus_ok)
			dev_warn_ratelimited(chg->dev,
					     "VBUS over/under-voltage (0x%02x)\n",
					     st5);
		sm5703_charger_idle(chg);
		chg->timed_out = false;
		if (chg->online) {
			chg->online = false;
			changed = true;
		}
		goto out;
	}

	if (sm5703_cable(chg, EXTCON_CHG_USB_DCP)) {
		in_ua = SM5703_DCP_INPUT_UA;
		charge_ua = SM5703_DCP_CHARGE_UA;
	} else if (sm5703_cable(chg, EXTCON_CHG_USB_CDP)) {
		in_ua = SM5703_CDP_INPUT_UA;
		charge_ua = SM5703_CDP_CHARGE_UA;
	} else if (sm5703_cable(chg, EXTCON_CHG_USB_SDP)) {
		in_ua = SM5703_USB_INPUT_UA;
		charge_ua = SM5703_USB_CHARGE_UA;
	} else {
		sm5703_charger_idle(chg);
		if (chg->online) {
			chg->online = false;
			changed = true;
		}
		goto out;
	}

	{
		int t, cap = SM5703_STOCK_MAX_CHARGE_UA;
		bool want_low_float;

		if (sm5703_read_temp(chg, &t)) {
			chg->temp_valid = false;
			if (chg->adc)
				dev_warn_ratelimited(chg->dev,
						     "battery temperature unreadable, limiting current\n");
			in_ua = min(in_ua, SM5703_NOTEMP_INPUT_UA);
			cap = SM5703_NOTEMP_CHARGE_UA;
			if (chg->temp_cool && chg->temp < SM5703_T_COLD)
				cap = SM5703_COLD_CHARGE_UA;
		} else {
			chg->temp = t;
			chg->temp_valid = true;
			if (t > SM5703_T_STOP_HIGH || t < SM5703_T_STOP_LOW)
				chg->temp_halt = true;
			else if (t < SM5703_T_RESUME_HIGH && t > SM5703_T_RESUME_LOW)
				chg->temp_halt = false;
			if (t > SM5703_T_HOT && !chg->temp_hot) {
				chg->temp_hot = true;
				dev_info(chg->dev, "battery warm, normal charging\n");
			} else if (t < SM5703_T_HOT_RECOV && chg->temp_hot) {
				chg->temp_hot = false;
				dev_info(chg->dev, "battery cooled down, fast charging\n");
			}
			if (t < SM5703_T_COOL)
				chg->temp_cool = true;
			else if (t > SM5703_T_COOL_RECOV)
				chg->temp_cool = false;

			if (chg->temp_hot)
				cap = min(cap, SM5703_HOT_CHARGE_UA);
			if (chg->temp_cool)
				cap = min(cap, t < SM5703_T_COLD ?
					  SM5703_COLD_CHARGE_UA :
					  SM5703_COOL_CHARGE_UA);
		}
		charge_ua = min(charge_ua, cap);

		/* Without a new reading the last limits stay */
		want_low_float = chg->temp_hot;
		if (want_low_float != chg->float_low &&
		    !regmap_write(chg->regmap, SM5703_REG_CHGCNTL3,
				  ((want_low_float ? SM5703_HOT_FLOAT_MV :
				    SM5703_FLOAT_VOLTAGE_MV) - 4120) / 10))
			chg->float_low = want_low_float;
	}

	if (chg->temp_halt) {
		dev_warn_ratelimited(chg->dev,
				     "battery %s %s%d.%d C, charging paused\n",
				     chg->temp_valid ? "at" : "was last at",
				     chg->temp < 0 ? "-" : "",
				     abs(chg->temp) / 10, abs(chg->temp) % 10);
		sm5703_charger_idle(chg);
		if (chg->online) {
			chg->online = false;
			changed = true;
		}
		goto out;
	}

	in_ua = min3(in_ua, (int)min(max_input_ua, (unsigned int)SM5703_STOCK_MAX_INPUT_UA),
		     SM5703_STOCK_MAX_INPUT_UA);
	charge_ua = min3(charge_ua,
			 (int)min(max_charge_ua, (unsigned int)SM5703_STOCK_MAX_CHARGE_UA),
			 SM5703_STOCK_MAX_CHARGE_UA);
	in_ua = max(in_ua, SM5703_MIN_INPUT_UA);
	charge_ua = max(charge_ua, SM5703_MIN_INPUT_UA);

	ret = regmap_read(chg->regmap, SM5703_REG_STATUS3, &st3);
	if (ret) {
		sm5703_charger_halt(chg);
		goto out;
	}

	if (st3 & SM5703_STATUS3_DONE) {
		chg->charge_start = jiffies;
	} else if (chg->charging &&
		   time_after(jiffies, chg->charge_start +
				       (unsigned long)max_charge_hours * 3600 * HZ)) {
		dev_warn(chg->dev, "charge time limit reached, charging stopped\n");
		chg->timed_out = true;
	}
	if (chg->timed_out) {
		sm5703_charger_halt(chg);
		goto out;
	}

	if (sm5703_charger_set_input(chg, in_ua) ||
	    sm5703_charger_set_charge(chg, charge_ua)) {
		sm5703_charger_halt(chg);
		goto out;
	}

	if (!chg->charging) {
		regmap_update_bits(chg->regmap, SM5703_REG_CNTL,
				   SM5703_CNTL_MODE_MASK,
				   SM5703_CNTL_MODE_CHARGING_ON);
		gpiod_set_value_cansleep(chg->enable_gpio, 1);
		chg->charging = true;
		chg->charge_start = jiffies;
		dev_info(chg->dev, "charging: input %d mA, charge %d mA\n",
			 in_ua / 1000, charge_ua / 1000);
		changed = true;
	}
	if (!chg->online) {
		chg->online = true;
		changed = true;
	}

out:
	mutex_unlock(&chg->lock);

	if (changed)
		power_supply_changed(chg->psy);

	queue_delayed_work(system_freezable_wq, &chg->work,
			   msecs_to_jiffies(delay));
}

static int sm5703_charger_extcon_event(struct notifier_block *nb,
				       unsigned long event, void *data)
{
	struct sm5703_charger *chg = container_of(nb, struct sm5703_charger, nb);

	mod_delayed_work(system_freezable_wq, &chg->work, 0);
	return NOTIFY_OK;
}

static int sm5703_charger_get_property(struct power_supply *psy,
				       enum power_supply_property prop,
				       union power_supply_propval *val)
{
	struct sm5703_charger *chg = power_supply_get_drvdata(psy);
	unsigned int st3;

	switch (prop) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = chg->online;
		break;
	case POWER_SUPPLY_PROP_STATUS:
		if (!chg->online) {
			val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
		} else if (!chg->charging) {
			val->intval = POWER_SUPPLY_STATUS_NOT_CHARGING;
		} else if (!regmap_read(chg->regmap, SM5703_REG_STATUS3, &st3) &&
			   (st3 & (SM5703_STATUS3_DONE | SM5703_STATUS3_TOPOFF))) {
			val->intval = POWER_SUPPLY_STATUS_FULL;
		} else {
			val->intval = POWER_SUPPLY_STATUS_CHARGING;
		}
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		val->intval = max(chg->input_ua, 0);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		val->intval = max(chg->charge_ua, 0);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		val->intval = (chg->float_low ? SM5703_HOT_FLOAT_MV :
			       SM5703_FLOAT_VOLTAGE_MV) * 1000;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		if (sm5703_read_temp(chg, &val->intval))
			return -ENODATA;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static const struct power_supply_desc sm5703_charger_desc = {
	.name = "sm5703-charger",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = sm5703_charger_properties,
	.num_properties = ARRAY_SIZE(sm5703_charger_properties),
	.get_property = sm5703_charger_get_property,
};

static const struct regmap_config sm5703_charger_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = SM5703_REG_STATUS5,
};

static int sm5703_charger_configure(struct sm5703_charger *chg)
{
	struct regmap *rm = chg->regmap;
	int ret;

	ret = regmap_update_bits(rm, SM5703_REG_CNTL, SM5703_CNTL_MODE_MASK,
				 SM5703_CNTL_MODE_CHARGING_OFF);
	if (ret)
		return ret;
	chg->input_ua = -1;
	chg->charge_ua = -1;
	ret = sm5703_charger_set_input(chg, SM5703_MIN_INPUT_UA);
	if (ret)
		return ret;

	ret = regmap_write(rm, SM5703_REG_CHGCNTL3,
			   (SM5703_FLOAT_VOLTAGE_MV - 4120) / 10);
	if (ret)
		return ret;

	ret = regmap_update_bits(rm, SM5703_REG_CHGCNTL4,
				 SM5703_CHGCNTL4_AUTOSTOP |
				 SM5703_CHGCNTL4_TOPOFF_MASK,
				 SM5703_CHGCNTL4_AUTOSTOP |
				 FIELD_PREP(SM5703_CHGCNTL4_TOPOFF_MASK,
					    (SM5703_TOPOFF_CURRENT_MA - 100) / 25));
	if (ret)
		return ret;
	ret = regmap_update_bits(rm, SM5703_REG_CNTL, SM5703_CNTL_AUTOSET,
				 SM5703_CNTL_AUTOSET);
	if (ret)
		return ret;

	ret = regmap_update_bits(rm, SM5703_REG_CHGCNTL5,
				 SM5703_CHGCNTL5_AICLEN |
				 SM5703_CHGCNTL5_AICLTH |
				 SM5703_CHGCNTL5_TOPOFF_TIMER,
				 SM5703_CHGCNTL5_AICLEN |
				 FIELD_PREP(SM5703_CHGCNTL5_AICLTH,
					    (SM5703_AICL_THRESHOLD_MV - 4300) / 100) |
				 FIELD_PREP(SM5703_CHGCNTL5_TOPOFF_TIMER,
					    SM5703_TOPOFF_TIMER_45M));
	if (ret)
		return ret;

	ret = regmap_update_bits(rm, SM5703_REG_CHGCNTL6,
				 SM5703_CHGCNTL6_FREQSEL,
				 FIELD_PREP(SM5703_CHGCNTL6_FREQSEL,
					    SM5703_FREQSEL_1P5MHZ));
	if (ret)
		return ret;

	ret = regmap_update_bits(rm, SM5703_REG_OTGCURRENTCNTL,
				 SM5703_OTGCURRENT_MASK,
				 sm5703_otg_code(otg_current_ma));
	if (ret)
		return ret;
	return regmap_update_bits(rm, SM5703_REG_Q3LIMITCNTL,
				  SM5703_Q3LIMIT_BST_IQ3, 0);
}

static int sm5703_charger_probe(struct i2c_client *client)
{
	struct power_supply_config psy_cfg = {};
	struct device *dev = &client->dev;
	struct sm5703_charger *chg;
	int ret;

	chg = devm_kzalloc(dev, sizeof(*chg), GFP_KERNEL);
	if (!chg)
		return -ENOMEM;
	chg->dev = dev;
	mutex_init(&chg->lock);

	chg->regmap = devm_regmap_init_i2c(client, &sm5703_charger_regmap_config);
	if (IS_ERR(chg->regmap))
		return PTR_ERR(chg->regmap);

	chg->extcon = extcon_get_edev_by_phandle(dev, 0);
	if (IS_ERR(chg->extcon))
		return dev_err_probe(dev, PTR_ERR(chg->extcon),
				     "failed to get the MUIC extcon\n");

	chg->enable_gpio = devm_gpiod_get(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(chg->enable_gpio))
		return dev_err_probe(dev, PTR_ERR(chg->enable_gpio),
				     "failed to get the enable GPIO\n");

	chg->adc = devm_iio_channel_get(dev, "adc-temp");
	if (IS_ERR(chg->adc)) {
		ret = PTR_ERR(chg->adc);
		if (ret == -EPROBE_DEFER)
			return ret;
		dev_warn(dev, "no battery thermistor (%d), charging limited to %u mA\n",
			 ret, SM5703_NOTEMP_CHARGE_UA / 1000);
		chg->adc = NULL;
	}

	ret = sm5703_charger_configure(chg);
	if (ret)
		return dev_err_probe(dev, ret, "failed to configure the charger\n");

	psy_cfg.drv_data = chg;
	psy_cfg.fwnode = dev_fwnode(dev);
	chg->psy = devm_power_supply_register(dev, &sm5703_charger_desc, &psy_cfg);
	if (IS_ERR(chg->psy))
		return PTR_ERR(chg->psy);

	INIT_DELAYED_WORK(&chg->work, sm5703_charger_update);
	i2c_set_clientdata(client, chg);

	chg->nb.notifier_call = sm5703_charger_extcon_event;
	ret = devm_extcon_register_notifier_all(dev, chg->extcon, &chg->nb);
	if (ret)
		return dev_err_probe(dev, ret, "failed to watch the MUIC\n");

	queue_delayed_work(system_freezable_wq, &chg->work, 0);

	dev_info(dev, "SM5703 charger: input <= %u mA, charge <= %u mA, 4.30 V float%s\n",
		 min(max_input_ua, 1650000u) / 1000,
		 min(max_charge_ua, (unsigned int)SM5703_STOCK_MAX_CHARGE_UA) / 1000,
		 chg->adc ? ", battery thermistor in use" : "");
	return 0;
}

static void sm5703_charger_remove(struct i2c_client *client)
{
	struct sm5703_charger *chg = i2c_get_clientdata(client);

	devm_extcon_unregister_notifier_all(chg->dev, chg->extcon, &chg->nb);
	cancel_delayed_work_sync(&chg->work);
	mutex_lock(&chg->lock);
	if (chg->otg)
		sm5703_charger_set_otg(chg, false);
	sm5703_charger_halt(chg);
	mutex_unlock(&chg->lock);
}

static const struct of_device_id sm5703_charger_of_match[] = {
	{ .compatible = "siliconmitus,sm5703-charger" },
	{ }
};
MODULE_DEVICE_TABLE(of, sm5703_charger_of_match);

static struct i2c_driver sm5703_charger_driver = {
	.driver = {
		.name = "sm5703-charger",
		.of_match_table = sm5703_charger_of_match,
	},
	.probe = sm5703_charger_probe,
	.remove = sm5703_charger_remove,
};
module_i2c_driver(sm5703_charger_driver);

MODULE_AUTHOR("SM-T585 Linux port");
MODULE_DESCRIPTION("Silicon Mitus SM5703 battery charger driver (SM-T585)");
MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("IIO_CONSUMER");
