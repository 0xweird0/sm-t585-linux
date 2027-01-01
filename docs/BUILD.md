# Build it yourself

You need Debian or Ubuntu, and about 6 GB of free space.

## 1. Get the tools and the code

```
sudo apt install build-essential bc bison flex libssl-dev libelf-dev libfdt-dev \
    gcc-aarch64-linux-gnu libc6-dev-arm64-cross python3 cpio zstd mkbootimg git
git clone --depth 1 https://github.com/0xweird0/sm-t585-linux
cd sm-t585-linux
```

## 2. Add the missing file

`board.bin` has the settings of the Wi-Fi chip for this tablet. It is not in git,
because it is not clear who may share it. It is best to take it from the Android on your
own tablet, so it fits your version. There it has another name:

```
/system/etc/firmware/bdwlan30.bin
```

Start Android, turn on USB debugging, connect the tablet to the PC, and run this in the
project folder:

```
adb pull /system/etc/firmware/bdwlan30.bin \
    initramfs/vendor/firmware/ath10k/QCA9377/hw1.0/board.bin
```

Without adb: copy the file with a file manager that can open `/system`, and put it here
with the name `board.bin`:

```
initramfs/vendor/firmware/ath10k/QCA9377/hw1.0/board.bin
```

The right file is 8124 bytes.

## 3. Build

```
scripts/build.sh            # kernel and boot image
scripts/build-release.sh    # the zips
```

| Result | What |
|---|---|
| `out/release/t585-linux.zip` | Flash it in TWRP |
| `out/release/animation-maker.zip` | The animation maker, for a PC |
| `out/release/boot-backup.py` | Saves and restores the boot image, for a PC |
| `out/release/connect.py` | Opens the rescue shell or a distro on a PC |
| `out/boot-gtaxllte-linux-root.img` | Only the boot image. At most 33,554,432 bytes |

The files contain the day of the build, but not your name, computer or time zone.
`BUILD_DAY=2026-01-31` sets another day.

## Change something

| You change | Then run |
|---|---|
| `tools/*.c`, `tools/ui/`, `animation-maker/fx.c` | `scripts/build-tools.sh`, then `scripts/build.sh` |
| `initramfs/`, `configs/`, `kernel/` | `scripts/build.sh` |
| `installer/` | `scripts/check-distros.py` (are all packages still there?), then `scripts/build-release.sh` |

| File | What is in it |
|---|---|
| `configs/exynos7870.config` | Kernel settings |
| `configs/initramfs-modules.txt` | Modules in the boot image |
| `installer/links.txt` | Distros, and where they come from |
| `installer/languages.txt` | Languages and keyboards the installer offers |
| `installer/shell.txt` | Desktops, login screens and their packages |

| Other scripts | What |
|---|---|
| `THEMES="a.anim b.anim" scripts/build-release.sh` | Puts charging animations in the zip |
| `scripts/build-camera-plugin.sh` | Builds the camera part of PipeWire, for `tools/camera/spa/` |
| `scripts/build-nano.sh` | Builds the nano editor of the rescue shell |
| `scripts/flash-boot.sh IMAGE` | On the tablet: writes a boot image, with backup and check |

## What is changed in the kernel

`kernel/` is Linux 7.3.10 from kernel.org. To see every change, unpack the original
next to it and run `diff -ru linux-7.3.10 kernel`.

New files:

| Path in `kernel/` | What |
|---|---|
| `arch/arm64/boot/dts/exynos/exynos7870-gtaxllte*` | The description of this tablet |
| `drivers/misc/t585-modem/` | Modem |
| `drivers/misc/t585-address.c` | Wi-Fi and Bluetooth addresses |
| `drivers/misc/t585-restart.c` | Makes a restart a real restart, not power off |
| `drivers/media/i2c/s5k4h5yc.c`, `sr259.c` | Rear and front camera |
| `drivers/media/platform/samsung/exynos7870-csis/` | Camera receiver |
| `drivers/power/supply/sm5703-*.c` | Charger and battery level |
| `drivers/input/keyboard/mip4_touchkey.c` | Touch keys |
| `sound/soc/codecs/s1402x.c`, `sound/soc/samsung/exynos7870*` | Sound |

Changed:

| Path in `kernel/` | What |
|---|---|
| `drivers/gpu/drm/exynos`, `bridge/samsung-dsim.c`, `panel/panel-boe-himax8279d.c` | Screen |
| `drivers/gpu/drm/panfrost` | GPU |
| `drivers/media/platform/samsung/s5p-mfc` | Video chip |
| `drivers/clk/samsung`, `drivers/thermal/samsung` | Speeds and temperature |
| `drivers/input/touchscreen/stmfts.c`, `zinitix.c` | Touch |
| `drivers/bluetooth`, `drivers/net/wireless/ath/ath10k` | Bluetooth and Wi-Fi |
| `drivers/mmc/host/dw_mmc*` | Storage, and a time limit for sending to the Wi-Fi card |
| `drivers/extcon/extcon-sm5502.c` | USB cable detection |
| `drivers/i2c`, `drivers/iio/adc`, `drivers/iommu` | Buses, sensors, memory for the devices |
| `sound/soc/codecs/rt5659.c` | Microphone and headphones |
