// SPDX-License-Identifier: GPL-2.0-only
#include <linux/bitfield.h>
#include <linux/clk.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <media/rc-core.h>

#define AON_CLOCKS		0x48
#define AON_IR_GATE		BIT(4)
#define AON_IR_RESET		BIT(5)
#define AON_IR_CLOCK_MASK	(AON_IR_GATE | AON_IR_RESET)

#define IR_ENABLE		0x00
#define IR_CONFIG		0x04
#define IR_BUSY			0x1c
#define IR_FIFO_COUNT		0x20
#define IR_FIFO_DATA		0x24
#define IR_IRQ_MASK		0x28
#define IR_IRQ_STATUS		0x2c
#define IR_IRQ_CLEAR		0x30
#define IR_START		0x34

#define IR_ENABLE_RX		(BIT(8) | BIT(0))
#define IR_CFG_WIDTH		GENMASK(31, 16)
#define IR_CFG_RAW		BIT(7)
#define IR_CFG_DIVIDER		GENMASK(6, 0)
#define IR_IRQ_RX		BIT(24)
#define IR_IRQ_TIMEOUT		BIT(25)
#define IR_IRQ_OVERFLOW		BIT(26)
#define IR_IRQ_EVENTS		(IR_IRQ_RX | IR_IRQ_TIMEOUT | IR_IRQ_OVERFLOW)
#define IR_FIFO_DEPTH		32
#define IR_TICK_US		10
#define IR_MAX_WIDTH		4000
#define IR_TIMEOUT_US		(IR_MAX_WIDTH * IR_TICK_US)
#define HG680KD_RC_MAP		"rc-fiberhome-hg680kd"

/* /vendor/etc/key.xml, fiberhome-key. The NEC address byte is 0x11. */
static struct rc_map_table hg680kd_keys[] = {
	{ 0x1110, KEY_PAGEDOWN },
	{ 0x1111, KEY_RIGHT },
	{ 0x1112, KEY_BACK },
	{ 0x1113, KEY_FASTFORWARD },
	{ 0x1114, KEY_UP },
	{ 0x1115, KEY_ENTER },
	{ 0x1116, KEY_DOWN },
	{ 0x1117, KEY_STOP },
	{ 0x1118, KEY_PAGEUP },
	{ 0x111a, KEY_F11 },
	{ 0x111b, KEY_PLAYPAUSE },
	{ 0x111c, KEY_VOLUMEDOWN },
	{ 0x111d, KEY_LEFT },
	{ 0x111e, KEY_HOME },
	{ 0x111f, KEY_REWIND },
	{ 0x112a, KEY_AUDIO },
	{ 0x1140, KEY_3 },
	{ 0x1141, KEY_2 },
	{ 0x1142, KEY_1 },
	{ 0x1143, KEY_POWER },
	{ 0x1144, KEY_6 },
	{ 0x1145, KEY_5 },
	{ 0x1146, KEY_4 },
	{ 0x1147, KEY_MUTE },
	{ 0x1148, KEY_9 },
	{ 0x1149, KEY_8 },
	{ 0x114a, KEY_7 },
	{ 0x114b, KEY_VOLUMEUP },
	{ 0x114d, KEY_0 },
	{ 0x1150, KEY_CHANNELDOWN },
	{ 0x1151, KEY_CHANNELUP },
	{ 0x1153, KEY_F4 },
	{ 0x1155, KEY_SETUP },
	{ 0x1157, KEY_F3 },
	{ 0x1159, KEY_BACKSPACE },
	{ 0x115b, KEY_F2 },
	{ 0x115d, KEY_MENU },
	{ 0x115f, KEY_F1 },
};

static struct rc_map_list hg680kd_keymap = {
	.map = {
		.scan = hg680kd_keys,
		.size = ARRAY_SIZE(hg680kd_keys),
		.rc_proto = RC_PROTO_NEC,
		.name = HG680KD_RC_MAP,
	},
};

struct mv320_ir {
	void __iomem *base;
	struct regmap *aon;
	struct rc_dev *rc;
	int irq;
};

static irqreturn_t mv320_ir_irq(int irq, void *data)
{
	struct mv320_ir *ir = data;
	u32 status = readl(ir->base + IR_IRQ_STATUS) & IR_IRQ_EVENTS;
	u32 count, symbol, pulse, space;
	bool timeout = false, overflow;

	if (!status)
		return IRQ_NONE;

	count = min_t(u32, readl(ir->base + IR_FIFO_COUNT), IR_FIFO_DEPTH);
	overflow = status & IR_IRQ_OVERFLOW;
	if (overflow)
		ir_raw_event_overflow(ir->rc);
	while (count--) {
		struct ir_raw_event event = {};

		symbol = readl(ir->base + IR_FIFO_DATA);
		if (overflow)
			continue;
		pulse = FIELD_GET(GENMASK(15, 0), symbol);
		space = FIELD_GET(GENMASK(31, 16), symbol);
		if (pulse) {
			event.pulse = true;
			event.duration = pulse * IR_TICK_US;
			ir_raw_event_store(ir->rc, &event);
		}
		if (space) {
			timeout = pulse + space >= IR_MAX_WIDTH;
			event.pulse = false;
			event.duration = space * IR_TICK_US;
			event.timeout = timeout;
			ir_raw_event_store(ir->rc, &event);
		}
	}
	if (!overflow && (status & IR_IRQ_TIMEOUT) && !timeout) {
		struct ir_raw_event event = { .duration = IR_TIMEOUT_US, .timeout = true };

		ir_raw_event_store(ir->rc, &event);
	}

	/* The overflow latch can only be cleared after the hardware FIFO is drained. */
	writel(status >> 8, ir->base + IR_IRQ_CLEAR);
	readl(ir->base + IR_IRQ_STATUS);
	ir_raw_event_handle(ir->rc);
	return IRQ_HANDLED;
}

static void mv320_ir_power_off(void *data)
{
	struct mv320_ir *ir = data;

	writel(0, ir->base + IR_ENABLE);
	regmap_update_bits(ir->aon, AON_CLOCKS, AON_IR_CLOCK_MASK, AON_IR_RESET);
}

static void mv320_ir_disable_irq(void *data)
{
	struct mv320_ir *ir = data;

	disable_irq(ir->irq);
}

static int mv320_ir_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mv320_ir *ir;
	struct clk *osc;
	const char *map = HG680KD_RC_MAP;
	unsigned long rate;
	u32 busy;
	int ret;

	ir = devm_kzalloc(dev, sizeof(*ir), GFP_KERNEL);
	if (!ir)
		return -ENOMEM;
	ir->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(ir->base))
		return PTR_ERR(ir->base);
	ir->aon = syscon_regmap_lookup_by_phandle(dev->of_node, "hisilicon,aon-syscon");
	if (IS_ERR(ir->aon))
		return PTR_ERR(ir->aon);
	ir->irq = platform_get_irq(pdev, 0);
	if (ir->irq < 0)
		return ir->irq;
	osc = devm_clk_get_enabled(dev, NULL);
	if (IS_ERR(osc))
		return dev_err_probe(dev, PTR_ERR(osc), "cannot enable the IR oscillator\n");
	rate = clk_get_rate(osc);
	if (rate < 1000000 || rate % 1000000 || rate / 1000000 > FIELD_MAX(IR_CFG_DIVIDER) + 1)
		return dev_err_probe(dev, -EINVAL, "unsupported IR oscillator rate %lu\n", rate);

	ret = regmap_update_bits(ir->aon, AON_CLOCKS, AON_IR_CLOCK_MASK, AON_IR_GATE);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, mv320_ir_power_off, ir);
	if (ret)
		return ret;
	writel(IR_ENABLE_RX, ir->base + IR_ENABLE);
	ret = readl_poll_timeout(ir->base + IR_BUSY, busy, !(busy & BIT(0)), 10, 10000);
	if (ret)
		return dev_err_probe(dev, ret, "IR controller busy\n");
	/* Format 0 is low pulse then high space. FIFO threshold is one symbol. */
	writel(FIELD_PREP(IR_CFG_WIDTH, IR_MAX_WIDTH) | IR_CFG_RAW |
	       FIELD_PREP(IR_CFG_DIVIDER, rate / 1000000 - 1), ir->base + IR_CONFIG);
	writel(IR_IRQ_EVENTS >> 8, ir->base + IR_IRQ_CLEAR);

	ir->rc = devm_rc_allocate_device(dev, RC_DRIVER_IR_RAW);
	if (!ir->rc)
		return -ENOMEM;
	device_property_read_string(dev, "linux,rc-map-name", &map);
	ir->rc->device_name = "HG680KD infrared receiver";
	ir->rc->driver_name = "hi3798mv320-ir";
	ir->rc->input_id.bustype = BUS_HOST;
	ir->rc->map_name = map;
	ir->rc->allowed_protocols = RC_PROTO_BIT_NEC | RC_PROTO_BIT_NECX | RC_PROTO_BIT_NEC32;
	ir->rc->rx_resolution = IR_TICK_US;
	ir->rc->timeout = IR_TIMEOUT_US;

	ret = devm_request_irq(dev, ir->irq, mv320_ir_irq, IRQF_NO_AUTOEN, dev_name(dev), ir);
	if (ret)
		return ret;
	ret = devm_rc_register_device(dev, ir->rc);
	if (ret)
		return ret;
	writel(0, ir->base + IR_IRQ_MASK);
	writel(1, ir->base + IR_START);
	enable_irq(ir->irq);
	return devm_add_action_or_reset(dev, mv320_ir_disable_irq, ir);
}

static const struct of_device_id mv320_ir_of_match[] = {
	{ .compatible = "hisilicon,hi3798mv320-ir" },
	{ }
};
MODULE_DEVICE_TABLE(of, mv320_ir_of_match);

static struct platform_driver mv320_ir_driver = {
	.probe = mv320_ir_probe,
	.driver = {
		.name = "hi3798mv320-ir",
		.of_match_table = mv320_ir_of_match,
	},
};

static int __init mv320_ir_init(void)
{
	int ret = rc_map_register(&hg680kd_keymap);

	if (ret)
		return ret;
	ret = platform_driver_register(&mv320_ir_driver);
	if (ret)
		rc_map_unregister(&hg680kd_keymap);
	return ret;
}
module_init(mv320_ir_init);

static void __exit mv320_ir_exit(void)
{
	platform_driver_unregister(&mv320_ir_driver);
	rc_map_unregister(&hg680kd_keymap);
}
module_exit(mv320_ir_exit);

MODULE_DESCRIPTION("HiSilicon Hi3798MV320 raw infrared receiver");
MODULE_LICENSE("GPL");
