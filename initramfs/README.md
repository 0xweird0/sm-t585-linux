# The system that starts first

`scripts/build-initramfs.sh` packs this folder into the boot image.

`init` is the first program. It loads the drivers, shows the charging screen or the boot
menu, and starts the distro you choose. If that fails, the rescue shell opens.

| Here | What | From |
|---|---|---|
| `init` | Does all of the above | This project |
| `bin/bootmenu`, `rescueterm`, `charger`, `textscreen`, `wifiscan`, `netshell`, `fbwrite`, `fbbutton` | Boot menu programs | [tools](../tools/README.md) |
| `bin/busybox` | Shell and small commands. The other names in `bin/` point to it | BusyBox 1.37.0 |
| `bin/wpa_supplicant` | Wi-Fi | wpa_supplicant 2.10 |
| `bin/nano` | Editor | `scripts/build-nano.sh` |
| `etc/wallpaper` | The picture behind the menu | `tools/ui/make-assets.py` |
| `etc/rescue.rc` | Settings and welcome text of the rescue shell | This project |
| `vendor/firmware/` | Wi-Fi firmware. `board.bin` is missing here: [why](../docs/BUILD.md#2-add-the-missing-file) | linux-firmware, wireless-regdb |

The kernel modules are added by the build. The list is `configs/initramfs-modules.txt`.

Your Wi-Fi name and password do not belong here. They are in `/data/linux/bootmenu.conf`
on the tablet: [settings](../docs/BOOT-MENU.md#settings)

## What it needs to start a distro

- An ext4 image with an arm64 system, `/data/linux/images/NAME.img`
- `/sbin/init` in it

If a start fails, look in `/cache/wifi-debug.log` in the rescue shell.
