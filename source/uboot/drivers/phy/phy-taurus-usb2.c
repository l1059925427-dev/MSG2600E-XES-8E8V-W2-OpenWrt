// SPDX-License-Identifier: GPL-2.0+
/*
 * Realtek Taurus (RTL9617C) USB2 host PHY.
 *
 * Ported from the vendor Linux driver (phy-taurus-usb2.c).  Only the USB2
 * path is brought up, which is enough to enumerate a mass-storage device from
 * U-Boot without touching the USB3 SerDes.
 */

#include <dm.h>
#include <dm/device_compat.h>
#include <generic-phy.h>
#include <asm-generic/gpio.h>
#include <asm/io.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/string.h>

#define USB2CFG_PHY_PORT0_CONFIG_OFFSET		0x00
#define USB2CFG_PHY_PORT1_CONFIG_OFFSET		0x08
#define USB2CFG_PHY_PORT_VSTATUS_IN_MASK(x)	((0xff & (x)) << 24)
#define USB2CFG_PHY_PORT_VCNTRL_MASK(x)		((0xf & (x)) << 20)
#define USB2CFG_PHY_PORT_VLOADM			BIT(19)
#define USB2CFG_PHY_PORT_DPPULLDOWN		BIT(6)
#define USB2CFG_PHY_PORT_DMPULLDOWN		BIT(5)
#define USB2CFG_PHY_PORT_TX_ENABLE_N		BIT(2)

#define USB2CFG_PHY_PORT0_FORCE_MODE_OFFSET	0x10
#define USB2CFG_PHY_PORT0_RX_TERM_SEL		BIT(9)
#define USB2CFG_PHY_PORT0_FSUS			BIT(7)
#define USB2CFG_PHY_PORT1_FORCE_MODE_OFFSET	0x14
#define USB2CFG_PHY_PORT1_RX_TERM_SEL		BIT(25)

#define TAURUS_USB2_PORT1_RESET_REG	0xf432009c
#define TAURUS_USB2_PORT1_RESET_BIT	5

#define TAURUS_USB2_PORTS		2
#define TAURUS_USB2_PARAM_LEN		10

static const u8 taurus_addr_b[TAURUS_USB2_PARAM_LEN] = {
	0xe0, 0xe2, 0xe4, 0xe7, 0xf4, 0xe7, 0xf4, 0xe0, 0xe0, 0xe0,
};

static const u8 taurus_data_b[TAURUS_USB2_PARAM_LEN] = {
	0x1f, 0xf9, 0x6b, 0x71, 0xdb, 0x83, 0xbb, 0x26, 0x22, 0x26,
};

struct taurus_usb2_priv {
	void __iomem *base;
	u32 port_mask;
	u8 addr[TAURUS_USB2_PARAM_LEN];
	u8 data[TAURUS_USB2_PARAM_LEN];
	struct gpio_desc vbus;
};

static void taurus_usb2_port_cfg(struct taurus_usb2_priv *priv, u8 vstat,
				 u8 vctrl, int port)
{
	u32 offset;
	u32 val;

	offset = port ? USB2CFG_PHY_PORT1_CONFIG_OFFSET :
			USB2CFG_PHY_PORT0_CONFIG_OFFSET;

	val = USB2CFG_PHY_PORT_VSTATUS_IN_MASK(vstat) |
	      USB2CFG_PHY_PORT_VCNTRL_MASK(vctrl & 0xf) |
	      USB2CFG_PHY_PORT_DPPULLDOWN |
	      USB2CFG_PHY_PORT_DMPULLDOWN |
	      USB2CFG_PHY_PORT_VLOADM |
	      USB2CFG_PHY_PORT_TX_ENABLE_N;

	writel(val, priv->base + offset);
	val &= ~USB2CFG_PHY_PORT_VLOADM;
	writel(val, priv->base + offset);
	val |= USB2CFG_PHY_PORT_VLOADM;
	writel(val, priv->base + offset);

	val &= ~USB2CFG_PHY_PORT_VCNTRL_MASK(0xf);
	val |= USB2CFG_PHY_PORT_VCNTRL_MASK((vctrl >> 4) & 0xf);
	writel(val, priv->base + offset);
	val &= ~USB2CFG_PHY_PORT_VLOADM;
	writel(val, priv->base + offset);
	val |= USB2CFG_PHY_PORT_VLOADM;
	writel(val, priv->base + offset);
}

static void taurus_usb2_port_setup(struct taurus_usb2_priv *priv)
{
	void __iomem *ext = (void __iomem *)TAURUS_USB2_PORT1_RESET_REG;

	if ((priv->port_mask & BIT(1)) &&
	    (readl(ext) & BIT(TAURUS_USB2_PORT1_RESET_BIT)))
		clrbits_le32(ext, BIT(TAURUS_USB2_PORT1_RESET_BIT));

	if (priv->port_mask & BIT(0))
		setbits_le32(priv->base + USB2CFG_PHY_PORT0_CONFIG_OFFSET,
			     0x00080064);
	if (priv->port_mask & BIT(1))
		setbits_le32(priv->base + USB2CFG_PHY_PORT1_CONFIG_OFFSET,
			     0x00080064);
}

static int taurus_usb2_phy_init(struct phy *phy)
{
	struct taurus_usb2_priv *priv = dev_get_priv(phy->dev);
	int port, i;

	taurus_usb2_port_setup(priv);

	for (port = 0; port < TAURUS_USB2_PORTS; port++) {
		if (!(priv->port_mask & BIT(port)))
			continue;
		for (i = 0; i < TAURUS_USB2_PARAM_LEN; i++)
			taurus_usb2_port_cfg(priv, priv->data[i],
					     priv->addr[i], port);
	}

	if (priv->port_mask & BIT(0)) {
		u32 v = readl(priv->base + USB2CFG_PHY_PORT0_FORCE_MODE_OFFSET);

		v &= ~USB2CFG_PHY_PORT0_RX_TERM_SEL;
		v |= USB2CFG_PHY_PORT0_FSUS;
		writel(v, priv->base + USB2CFG_PHY_PORT0_FORCE_MODE_OFFSET);
	}
	if (priv->port_mask & BIT(1)) {
		u32 v = readl(priv->base + USB2CFG_PHY_PORT1_FORCE_MODE_OFFSET);

		v &= ~USB2CFG_PHY_PORT1_RX_TERM_SEL;
		writel(v, priv->base + USB2CFG_PHY_PORT1_FORCE_MODE_OFFSET);
	}

	return 0;
}

static int taurus_usb2_phy_power_on(struct phy *phy)
{
	struct taurus_usb2_priv *priv = dev_get_priv(phy->dev);

	if (dm_gpio_is_valid(&priv->vbus)) {
		dm_gpio_set_value(&priv->vbus, 1);
		mdelay(100);
	}

	return 0;
}

static int taurus_usb2_phy_power_off(struct phy *phy)
{
	struct taurus_usb2_priv *priv = dev_get_priv(phy->dev);

	if (dm_gpio_is_valid(&priv->vbus))
		dm_gpio_set_value(&priv->vbus, 0);

	return 0;
}

static int taurus_usb2_phy_probe(struct udevice *dev)
{
	struct taurus_usb2_priv *priv = dev_get_priv(dev);
	int ret;

	priv->base = dev_read_addr_ptr(dev);
	if (!priv->base)
		return -EINVAL;

	priv->port_mask = dev_read_u32_default(dev, "portmask", 0x3);

	memcpy(priv->addr, taurus_addr_b, sizeof(priv->addr));
	memcpy(priv->data, taurus_data_b, sizeof(priv->data));

	{
		const u8 *p;

		p = dev_read_u8_array_ptr(dev, "phy_data_addrB",
					  TAURUS_USB2_PARAM_LEN);
		if (p)
			memcpy(priv->addr, p, TAURUS_USB2_PARAM_LEN);

		p = dev_read_u8_array_ptr(dev, "phy_data_arrayB",
					  TAURUS_USB2_PARAM_LEN);
		if (p)
			memcpy(priv->data, p, TAURUS_USB2_PARAM_LEN);
	}

	ret = gpio_request_by_name(dev, "vbus-gpios", 0, &priv->vbus,
				   GPIOD_IS_OUT);
	if (ret && ret != -ENOENT)
		return ret;

	return 0;
}

static const struct phy_ops taurus_usb2_phy_ops = {
	.init = taurus_usb2_phy_init,
	.power_on = taurus_usb2_phy_power_on,
	.power_off = taurus_usb2_phy_power_off,
};

static const struct udevice_id taurus_usb2_phy_ids[] = {
	{ .compatible = "realtek,taurus-usb2phy" },
	{ }
};

U_BOOT_DRIVER(taurus_usb2_phy) = {
	.name = "taurus-usb2-phy",
	.id = UCLASS_PHY,
	.of_match = taurus_usb2_phy_ids,
	.ops = &taurus_usb2_phy_ops,
	.probe = taurus_usb2_phy_probe,
	.priv_auto = sizeof(struct taurus_usb2_priv),
};
