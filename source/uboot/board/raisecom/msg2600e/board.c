// SPDX-License-Identifier: GPL-2.0+
/*
 * Raisecom MSG2600E-XES-8E8V-W2 (RTL9617CVW / Taurus).
 *
 * Minimal board support for RAM-resident development builds: UART, GPIO and
 * USB only. NAND, Ethernet and the PON block are left untouched.
 */
#include <config.h>
#include <env.h>
#include <init.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/kernel.h>
#include <asm/global_data.h>
#include <asm/io.h>
#include <asm/armv8/mmu.h>
#include <asm/arch/soc.h>

#define TAURUS_USB_RESET_REG	0xf4320098
#define TAURUS_USB_RESET_BIT	13
#define TAURUS_LANE_CTRL_REG	0xf43200c4
#define TAURUS_LANE_PWR_REG	0xf432036c
#define TAURUS_USB3_HOST_REG	0xf432b000

DECLARE_GLOBAL_DATA_PTR;

/*
 * The DWC3 core and its SerDes PLL are powered from the S2 USB lane.  The
 * vendor USB3 PHY driver performs this before the xHCI driver touches the
 * controller, so do the same here.
 */
static void msg2600e_usb_power_on(void)
{
	u32 ctrl = readl((void __iomem *)TAURUS_LANE_CTRL_REG);
	u32 pwr = readl((void __iomem *)TAURUS_LANE_PWR_REG);

	/* Select S2 USB3, power the lane, release the analog isolation. */
	ctrl |= BIT(20) | BIT(19);
	ctrl &= ~(BIT(21) | BIT(22));
	pwr |= BIT(11) | BIT(18) | BIT(28) | BIT(29);
	pwr &= ~(BIT(4) | BIT(12));
	writel(ctrl, (void __iomem *)TAURUS_LANE_CTRL_REG);
	writel(pwr, (void __iomem *)TAURUS_LANE_PWR_REG);
	mdelay(20);

	/* Release the USB3 PHY VAUX reset for both USB2 ports. */
	setbits_le32((void __iomem *)TAURUS_USB3_HOST_REG,
		     BIT(31) | BIT(9) | BIT(8));
	mdelay(20);
}

extern struct mm_region *mem_map;

static u32 msg2600e_dram_mb(void)
{
	u32 mb = rtl9617c_dram_size_mb();

	/* Fall back to the fitted 1 GiB if BL2 did not publish a sane value. */
	if (mb < 256 || mb > 2048 || (mb & (mb - 1)))
		mb = 1024;

	return mb;
}

int dram_init(void)
{
	gd->ram_size = (phys_size_t)msg2600e_dram_mb() << 20;
	return 0;
}

int dram_init_banksize(void)
{
	phys_addr_t size = gd->ram_size;

	gd->bd->bi_dram[0].start = 0;
	gd->bd->bi_dram[0].size = min_t(phys_addr_t, size,
					RTL9617C_SECURE_DRAM_START);
	gd->bd->bi_dram[1].start = RTL9617C_SECURE_DRAM_END;
	gd->bd->bi_dram[1].size = size > RTL9617C_SECURE_DRAM_END ?
				  size - RTL9617C_SECURE_DRAM_END : 0;
	mem_map[0].size = size;

	return 0;
}

/*
 * The stock U-Boot drives GPIO bank4 pin12 high before booting.  This pin
 * enables the board RF front-end (eFEM/PA); leaving it unconfigured makes
 * both 2.4G and 5G TX roughly 45 dB too weak.
 */
static void msg2600e_rf_enable(void)
{
	/* GPIO_MUX_4 bit12 = 1: GPIO function */
	setbits_le32((void __iomem *)0xf4320110, BIT(12));
	/* bank4 OUT bit12 = 1, then CFG bit12 = 0 (output) */
	setbits_le32((void __iomem *)0xf4329354, BIT(12));
	clrbits_le32((void __iomem *)0xf4329350, BIT(12));
}

int board_init(void)
{
	rtl9617c_early_init();

	/*
	 * The DWC3 driver reads the xHCI capability registers before it calls
	 * the PHY setup, so the USB core reset must already be released here.
	 */
	clrbits_le32((void __iomem *)TAURUS_USB_RESET_REG,
		     BIT(TAURUS_USB_RESET_BIT));
	mdelay(20);

	msg2600e_usb_power_on();

	msg2600e_rf_enable();

	return 0;
}

int board_late_init(void)
{
	/*
	 * USB boot by default: a FAT32 stick with the vendor kernel and DTB in
	 * its root boots the stock Linux (rootfs stays in NAND).  The names can
	 * be changed at runtime through usb_kernel / usb_dtb; Ctrl+C at the
	 * bootdelay prompt drops to the shell as usual.
	 */
	env_set("usb_kernel", "Image");
	env_set("usb_dtb", "msg2600e.dtb");
	env_set("usb_bootargs",
		"console=ttyS0,115200 loglevel=7 clk_ignore_unused "
		"root=/dev/sda2 rootfstype=ext4 rootwait");
	env_set("nand_bootargs",
		"earlycon=serial,0xf43291b0 console=ttyS0,115200 "
		"root=/dev/mtdblock5 rootfstype=squashfs "
		"mtdparts=ca_spinand_flash:2M(boot),256K@0x200000(env),"
		"256K@0x240000(env2),16M@0x300000(pondata),"
		"16M@0x1300000(kernel0),120M@0x2300000(rootfs0),"
		"16M@0x9B00000(kernel1),120M@0xAB00000(rootfs1),"
		"1M@0x12300000(wifidata),64M@0x12400000(config),"
		"48M@0x16400000(fwk1),20M@0x19400000(fwk2),"
		"80M@0x1A800000(app),8M@0x1F800000(reserve)");
	/*
	 * OpenWrt Image is ~34 MiB, so the FDT lives at 0x8000000 to stay clear
	 * of the kernel copy at 0x5000000.
	 */
	env_set("usbboot",
		"usb start; "
		"if fatload usb 0:1 0x5000000 ${usb_kernel}; then "
		"if fatload usb 0:1 0x8000000 ${usb_dtb}; then "
		"setenv bootargs ${usb_bootargs}; "
		"booti 0x5000000 - 0x8000000; "
		"fi; fi; echo USB boot failed");
	/*
	 * Fallback when the primary kernel/DTB is missing or rejected: same
	 * flow against Image.bak / msg2600e.dtb.bak on the BOOT partition.
	 */
	env_set("usbboot_bak",
		"usb start; "
		"if fatload usb 0:1 0x5000000 Image.bak; then "
		"if fatload usb 0:1 0x8000000 msg2600e.dtb.bak; then "
		"setenv bootargs ${usb_bootargs}; "
		"booti 0x5000000 - 0x8000000; "
		"fi; fi; echo USB backup boot failed");
	/*
	 * Fallback without a USB stick: kernel0 keeps the vendor DTB at offset 0
	 * and the raw ARM64 Image at 0x20000.
	 */
	env_set("nandboot",
		"mtd read kernel0 0x6000000 0x0 0x20000; "
		"mtd read kernel0 0x5000000 0x20000 0xE70000; "
		"setenv bootargs ${nand_bootargs}; "
		"booti 0x5000000 - 0x6000000");
	return 0;
}

void board_preboot_os(void)
{
	rtl9617c_xram_restore();
}
