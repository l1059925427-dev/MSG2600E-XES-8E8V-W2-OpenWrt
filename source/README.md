# 源码说明（ImmortalWrt 系统 + U-Boot）

本目录是 MSG2600E-XES-8E8V-W2 适配所用的**系统与 U-Boot 代码**，已去掉调试脚本、日志和构建产物。

## 1. ImmortalWrt（系统）— `immortalwrt/`

对应构建树 `/home/d/rtl9617c-immortalwrt`（ImmortalWrt SNAPSHOT，内核 6.18.64，`rtl9617c/generic` 目标）。

| 路径 | 说明 |
|---|---|
| `target/linux/rtl9617c/` | RTL9617C 目标完整目录：DTS、驱动（NI/FE/PHY/SPI）、内核补丁、`config-6.18`、默认配置、image Makefile 等 |
| `package/kernel/mac80211/patches/rtl/` | rtw89 Wi-Fi 补丁（AP 固件/校准/RFK、RTL8192XB、RTL8852CE、AP RA/TX 功率、WFO hook 等） |
| `feeds/rtl9617c/rtl9617c-wfo/firmware/` | WFO PE 固件源码；`Makefile` 中已改为 `-Os`（clang-21 下 `-O2` 会超出 8KB 邮箱窗口） |
| `.config` | 当前构建配置（含 `CONFIG_PACKAGE_kmod-rtl9617c-wfo=y`、`CONFIG_PACKAGE_rtl9617c-wfo-firmware=y`） |
| `git-diff.patch` | 相对仓库 HEAD 的未提交修改（含 DTS、驱动、131/133/134 补丁等变更） |

关键修复：
- 2.4G 40MHz：`134-wifi-rtw89-8192xb-cav-adc-decim.patch`（RTL8192XB CAV 芯片 20/40MHz ADC decimation 必须为 0）
- 5G 160MHz：radio1 配置 HE160 + 8852CE AP 补丁
- RTL8367SB 5–8 口：`patches-6.18/911/914/917/918` 等补丁（918 含片内 DW8051 SerDes 固件）
- 系统预置 DTS：`target/linux/rtl9617c/dts/rtl9617c-raisecom-msg2600e.dts`

> 注意：`rtl9617c-wfo/firmware/Makefile` 的 `-Os` 位于 feed 子模块内，`scripts/feeds update` 会覆盖，需要保留该修改。

## 2. U-Boot — `uboot/`

基线：公开源码 `https://github.com/lyq1996/rtl9617c-uboot`（U-Boot 2026.07，RTL9617C 多机型）。
本目录是**叠加文件（overlay）**：把 `uboot/` 下同路径文件复制到该基线源码树即可得到本项目使用的 U-Boot 源码（`board/raisecom/msg2600e`、`configs/raisecom-msg2600e_defconfig`、`drivers/phy/phy-taurus-usb2.c` 等为新增/修改文件）。

关键功能：
- `board/raisecom/msg2600e/board.c`：
  - `board_init()`：释放 USB 控制器复位并给 S2 USB lane 上电；`msg2600e_rf_enable()` 拉高 GPIO4.12（eFEM 射频前端使能，修复 2.4G/5G 信号弱约 45dB）
  - `board_late_init()`：设置 `usbboot`（从 U 盘 FAT 分区加载 `Image` + `msg2600e.dtb`，`root=/dev/sda2`）、`usbboot_bak`（`Image.bak` + `msg2600e.dtb.bak`）、`nandboot`（NAND `kernel0` 原厂系统回退）
- 网络：`rtl9617c_ni` 驱动 + `dhcp`/`ping`/`tftpboot`
- MTD/SPI-NAND：`mtd` 命令读写 NAND 分区
- 打包：`tools/release/pack_boot.py` + `tools/release/boards/raisecom-msg2600e.json`（BL2/BL31 保留原厂，重签 BL33 为 U-Boot，输出 786432B FIP）

构建/打包（参考）：
```sh
make raisecom-msg2600e_defconfig
make -j$(nproc) u-boot-dtb.bin
# 需要原厂 boot 分区镜像 tools/release/stocks/raisecom-msg2600e/stock-mtd0.bin
python3 tools/release/pack_boot.py pack --board raisecom-msg2600e
```
产物：`output/raisecom-msg2600e/raisecom-msg2600e.fip.bin`（即发布包中的 `fip_fix1.bin`，MD5 `9ac367055823b794955884ec774f8838`）。
