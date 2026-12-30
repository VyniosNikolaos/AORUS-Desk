// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Modified for AORUS Desk on 2026-12-17 and prepared for distribution
 * on 2026-12-30. Reduced the WMI interface to FF2 monitoring, added
 * board checks, serialized observations and omitted unsafe PWM reads.
 * Derived from Albert Tang's gigabyte-laptop-wmi, 0fe01a8 (C) 2023 Albert Tang.
 * FF2 WMBC is mixed-use. Restrict it to the audited cases below.
 */
#include <linux/acpi.h>
#include <linux/dmi.h>
#include <linux/hwmon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/swab.h>
#include <linux/wmi.h>

#define WMBC "ABBC0F6F-8EA1-11D1-00A0-C90629100000"
#define POINTS 15
enum query {
	FAN_PWM = 0x50, SILENT = 0x57,
	CHARGING = 0x64, LIMIT = 0x65, CUSTOM = 0x67, POINT = 0x68,
	ADJUST = 0x6a, FAN1_RAW = 0x6b, GAMING = 0x71, TFAN = 0x7d,
	RPM1 = 0xe4, RPM2 = 0xe5, RPM3 = 0xe8
};

static struct platform_device *pdev;
static struct device *monitor;
static DEFINE_MUTEX(guard);
static atomic64_t sequence = ATOMIC64_INIT(0);

static int read_value(enum query id, u32 index, u32 *out)
{
	struct acpi_buffer request = { sizeof(index), &index };
	struct acpi_buffer reply = { ACPI_ALLOCATE_BUFFER, NULL };
	union acpi_object *obj;
	acpi_status status;
	int rc = 0;

	lockdep_assert_held(&guard);
	/* The method GUID alone does not establish direction on FF2.
	 * Sensor cases below only return fields. The explicit table query
	 * additionally selects its read index in XFNR, never the XFNW port.
	 */
	switch (id) {
	case FAN_PWM:
	case SILENT:
	case CHARGING:
	case LIMIT:
	case CUSTOM:
	case ADJUST:
	case FAN1_RAW:
	case GAMING:
	case TFAN:
	case RPM1:
	case RPM2:
	case RPM3:
		if (index)
			return -EINVAL;
		break;
	case POINT:
		if (index >= POINTS)
			return -EINVAL;
		break;
	default:
		return -EOPNOTSUPP;
	}
	status = wmi_evaluate_method(WMBC, 0, id, &request, &reply);
	obj = reply.pointer;
	if (ACPI_FAILURE(status) || !obj)
		rc = -EIO;
	else if (obj->type == ACPI_TYPE_INTEGER && obj->integer.value <= U32_MAX)
		*out = (u32)obj->integer.value;
	else if (obj->type == ACPI_TYPE_BUFFER && obj->buffer.pointer &&
		 obj->buffer.length && obj->buffer.length <= sizeof(*out)) {
		*out = 0;
		memcpy(out, obj->buffer.pointer, obj->buffer.length);
	} else
		rc = -ENODATA;
	kfree(obj);
	return rc;
}

static umode_t visible(const void *ctx, enum hwmon_sensor_types type, u32 attr, int channel)
{
	if ((type == hwmon_fan && attr == hwmon_fan_input) ||
	    (type == hwmon_pwm && attr == hwmon_pwm_input && channel == 0))
		return 0444;
	return 0;
}

static int read_channel(struct device *dev, enum hwmon_sensor_types type,
			u32 attr, int channel, long *value)
{
	static const enum query fans[] = { RPM1, RPM2, RPM3 };
	enum query id;
	u32 raw;
	int rc;

	if (type == hwmon_fan && attr == hwmon_fan_input && (unsigned int)channel < ARRAY_SIZE(fans))
		id = fans[channel];
	else if (type == hwmon_pwm && attr == hwmon_pwm_input && channel == 0)
		id = FAN_PWM;
	else
		return -EOPNOTSUPP;

	mutex_lock(&guard);
	rc = read_value(id, 0, &raw);
	mutex_unlock(&guard);
	if (rc)
		return rc;
	if (raw > (type == hwmon_fan ? U16_MAX : U8_MAX))
		return -ENODATA;
	*value = type == hwmon_fan ? swab16((u16)raw) : raw;
	return 0;
}

static const struct hwmon_ops ops = {
	.is_visible = visible,
	.read = read_channel,
};
static const struct hwmon_channel_info *channels[] = {
	HWMON_CHANNEL_INFO(fan, HWMON_F_INPUT, HWMON_F_INPUT, HWMON_F_INPUT),
	HWMON_CHANNEL_INFO(pwm, HWMON_PWM_INPUT),
	NULL
};
static const struct hwmon_chip_info chip = { .ops = &ops, .info = channels };

struct baseline {
	u32 flags, fan1, charge, limit;
	u32 curve[POINTS];
};

/* Raw flags, not a mode prediction. On this FF2 DSDT, EC 0x0d bit 7
 * is TENF itself, not proof of Auto. Bit 0 is labelled GFAN. */
static int read_flags(u32 *flags)
{
	static const enum query ids[] = { SILENT, GAMING, CUSTOM, ADJUST, TFAN };
	u32 val, bits = 0;
	u8 status;
	int i, rc;

	for (i = 0; i < ARRAY_SIZE(ids); ++i) {
		rc = read_value(ids[i], 0, &val);
		if (rc || val > 1)
			return rc ?: -ENODATA;
		bits |= val << i;
	}
	if (ec_read(0x0d, &status))
		return -EIO;
	if (!!(status & BIT(7)) != !!(bits & BIT(2)))
		return -EAGAIN;
	*flags = bits | ((status & BIT(0)) << 5);
	return 0;
}

static int read_baseline(struct baseline *b, bool curve)
{
	int i, rc;
	rc = read_flags(&b->flags);
	if (!rc)
		rc = read_value(FAN1_RAW, 0, &b->fan1);
	if (!rc)
		rc = read_value(CHARGING, 0, &b->charge);
	if (!rc)
		rc = read_value(LIMIT, 0, &b->limit);
	if (rc || !curve)
		return rc;
	for (i = 0; i < POINTS; ++i) {
		rc = read_value(POINT, i, &b->curve[i]);
		if (rc)
			return rc;
	}
	return 0;
}

/* Queries run under one module lock. Firmware can still change externally. */
static ssize_t capture(char *buf, bool curve)
{
	struct baseline b = {};
	int i, len, rc;
	s64 serial;

	mutex_lock(&guard);
	rc = read_baseline(&b, curve);
	serial = atomic64_inc_return(&sequence);
	mutex_unlock(&guard);
	if (rc)
		return rc;
	len = sysfs_emit(buf, "FF2v2 %lld %u %u %u %u", serial, b.flags, b.fan1, b.charge, b.limit);
	if (curve)
		for (i = 0; i < POINTS; ++i)
			len += sysfs_emit_at(buf, len, " %u", b.curve[i]);
	return len + sysfs_emit_at(buf, len, "\n");
}

static ssize_t controller_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return capture(buf, false);
}
static DEVICE_ATTR_RO(controller_state);

static ssize_t firmware_snapshot_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return capture(buf, true);
}
static DEVICE_ATTR_RO(firmware_snapshot);

static struct attribute *desk_attrs[] = {
	&dev_attr_controller_state.attr,
	&dev_attr_firmware_snapshot.attr,
	NULL
};
ATTRIBUTE_GROUPS(desk);

static int __init desk_init(void)
{
	int rc;

	if (!dmi_match(DMI_BOARD_VENDOR, "GIGABYTE") ||
	    !dmi_match(DMI_PRODUCT_NAME, "AORUS 16X ASG") ||
	    !dmi_match(DMI_BIOS_VERSION, "FF2") ||
	    !dmi_match(DMI_BIOS_DATE, "01/29/2026") ||
	    !dmi_match(DMI_EC_FIRMWARE_RELEASE, "3.8") || !wmi_has_guid(WMBC))
		return -ENODEV;

	/* Reserve the same platform slot as the full driver. */
	pdev = platform_device_register_simple("aorus_laptop", -1, NULL, 0);
	if (IS_ERR(pdev))
		return PTR_ERR(pdev);
	monitor = hwmon_device_register_with_info(&pdev->dev, "aorus_desk", NULL, &chip, NULL);
	if (IS_ERR(monitor)) {
		rc = PTR_ERR(monitor);
		goto remove_platform;
	}
	rc = sysfs_create_groups(&pdev->dev.kobj, desk_groups);
	if (rc) {
		hwmon_device_unregister(monitor);
		goto remove_platform;
	}
	return 0;
remove_platform:
	platform_device_unregister(pdev);
	return rc;
}

static void __exit desk_exit(void)
{
	sysfs_remove_groups(&pdev->dev.kobj, desk_groups);
	hwmon_device_unregister(monitor);
	platform_device_unregister(pdev);
}
module_init(desk_init);
module_exit(desk_exit);
MODULE_DESCRIPTION("AORUS Desk 16X FF2 read-only sensors and indexed fan table observations");
MODULE_AUTHOR("AORUS Desk, based on work by Albert Tang");
MODULE_VERSION("2.1.1");
MODULE_LICENSE("GPL");
