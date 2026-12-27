<div align="center">

<img src="docs/images/logo.gif" alt="SM-T585 LINUX in a black window, with falling snow" width="480">

# Linux for the Galaxy Tab A 10.1

**Boots Linux alongside Android on the Samsung SM-T585.**

Install Debian and other distros from a touch boot menu. Linux kernel 7.3.10,
everything in `/data/linux`, and Android stays.

**[⬇ Download](../../releases/latest)** · **[How to install](docs/INSTALL.md)**

<sub>Only for the SM-T585 (Galaxy Tab A6 10.1 LTE) with TWRP. Tested on LineageOS 17.1.</sub>

[![License: GPL-2.0](https://img.shields.io/badge/license-GPL--2.0-93ad6b.svg)](LICENSE)
![Linux 7.3.10](https://img.shields.io/badge/Linux-7.3.10-0f172a.svg)
![Tablet: SM-T585](https://img.shields.io/badge/tablet-SM--T585-3b82f6.svg)
![Chip: Exynos 7870](https://img.shields.io/badge/chip-Exynos%207870-64748b.svg)
![Install: TWRP](https://img.shields.io/badge/install-TWRP%20zip-22c55e.svg)

[Kernel](#1-the-kernel) · [Boot menu](#2-the-boot-menu) · [Charging animations](#3-charging-animations) · [Install](#install) · [Distros](#distros) · [Guides](#guides)

![The GNOME desktop on the tablet: quick settings with Wi-Fi and mobile data, then the list of apps](docs/images/debian-gnome.gif)

<sub>Debian 13 with GNOME, recorded on the tablet.</sub>

</div>

## How it fits together

| Part | What it is | Where it is on the tablet |
|---|---|---|
| **1. Kernel** | Linux 7.3.10 with drivers for this tablet | Boot image. Most modules: `/data/linux/modules` |
| **2. Boot menu** | Starts first, and starts everything else | The same boot image |
| **3. Charging animations** | What you see while it charges | `/data/linux/charging` |

Android's own system is not changed. Only its boot image is replaced, and you can put it
back.

## 1. The kernel

Linux 7.3.10 from kernel.org, with new and changed drivers for the hardware of the
SM-T585. The same kernel and its 308 modules are made for all the distros below.

<p align="center">
<img src="docs/images/debian-gnome.png" width="70%" alt="fastfetch in GNOME: Debian 13, Linux 7.3.10, 8 cores, Mali GPU">
</p>

| Hardware | Driver | Works |
|---|---|---|
| Screen, touch | `exynos-drm`, `stmfts` | Yes |
| GPU | `panfrost` | Yes. Some apps need the [patched Mesa](docs/PROBLEMS.md#missing-text-and-black-boxes) |
| Wi-Fi, Bluetooth | `ath10k`, `hci_uart` | Yes |
| Mobile data | `t585-modem`, new | Yes. No calls or SMS |
| Speakers, headphones, microphone | `rt5659`, `s1402x` (new) | Yes. Choose headphones by hand |
| Cameras | `s5k4h5yc`, `sr259`, both new | Photos yes. Video is slow, about 4 pictures a second |
| Video chip | `s5p-mfc` | H.264 and VP8, not [VP9 and H.265](docs/PROBLEMS.md#youtube-does-not-play-in-gnome-web). Needs [a file from Android](docs/PROBLEMS.md#s5p-mfc-v10fw-is-missing), the installer copies it |
| Charger, battery | `sm5703`, new | Yes |
| USB keyboard and mouse | | Not tested |

Source: [`kernel/`](kernel), settings: [`configs/`](configs). Every change, and how to
build it: [docs/BUILD.md](docs/BUILD.md)

## 2. The boot menu

A small system inside the boot image, together with the kernel. It loads the first
drivers, shows the menu, and starts the Linux you choose.

<p align="center">
<img src="docs/images/boot-menu.gif" width="27%" alt="The boot menu with snow around the logo">
<img src="docs/images/install-settings.png" width="27%" alt="The installer with its settings and the touch keyboard">
</p>

| In the menu | What it does |
|---|---|
| Your distros | Each Linux is one file in the tablet's storage |
| **Install a distro** | Downloads and installs one: distro, desktop, Wi-Fi, swap, patched Mesa |
| **Flash Android boot** | Goes back to Android |
| **Rescue shell** | A terminal with a touch keyboard, also from a PC over USB |
| **Charging look** | Chooses the charging animation |

If something does not start, the rescue shell opens and says what is wrong and what to do.

Source: [`initramfs/`](initramfs), [`tools/`](tools), [`installer/`](installer). All
settings: [docs/BOOT-MENU.md](docs/BOOT-MENU.md)

## 3. Charging animations

Tap **Charging look** in the boot menu to choose one. Or make your own on a PC, from a
video, GIF or picture, and send it over USB.

<p align="center">
<img src="docs/images/charging-look.gif" width="27%" alt="Charging look: tap an animation, look at it, and tap Use this">
<img src="docs/images/send-to-tablet.gif" width="70%" alt="Open a GIF in the animation maker, make the file, send it, and it arrives on the tablet">
</p>

Download `animation-maker.zip` from [Releases](../../releases), unpack it, and:

```
sudo apt install python3-flask ffmpeg
cd animation-maker
python3 maker.py
```

Source and all settings: [`animation-maker/`](animation-maker/README.md)

## Install

You need an **SM-T585** (not the SM-T580) with [TWRP](https://twrp.me), and a PC. You do
this at your own risk.

**Tested on LineageOS 17.1 (Android 10) with `/data` not encrypted.** An encrypted `/data`
does not work. [How to check](docs/INSTALL.md#what-you-need)

The tested build is an unofficial one from ZORO2045's
[SM-T585 Custom ROMs page](https://zoro2045.github.io/SM-T585-Custom-ROMs/Android/10.html):
[LineageOS 17.1 for the SM-T585](https://onedrive.live.com/?redeem=aHR0cHM6Ly8xZHJ2Lm1zL3UvcyFBdV9qODBuY2ZaQ3FpZHhIekM4M2Vrazd6LXk0eVE%5FZT15NTkxTTg&cid=AA907DDC49F3E3EF&id=AA907DDC49F3E3EF%21159303&parId=AA907DDC49F3E3EF%21139831&o=OneUp),
with [BiTGApps](https://github.com/BiTGApps/BiTGApps)
if you want the Google apps. These downloads are not from this project.

**First, save your Android boot image on the PC.** Download `boot-backup.py` from
[Releases](../../releases), start TWRP on the tablet, connect the USB cable, and:

```
sudo apt install adb
python3 boot-backup.py backup
```

Keep the file `boot-android.img`. Then:

1. Copy `t585-linux.zip` from [Releases](../../releases) to the tablet.
2. In TWRP tap **Install**, choose the zip and swipe.
3. Restart. The boot menu comes.
4. Tap **Install a distro**, answer the questions, and wait.

### If something goes wrong

The tablet opens the rescue shell and shows the reason. Connect it to the PC, go to the
folder with your backup, and run:

```
python3 boot-backup.py restore
```

This puts Android's boot image back. It works in the rescue shell and in TWRP. All other
problems: [docs/PROBLEMS.md](docs/PROBLEMS.md)

### Switch between Android and Linux

Once, make a backup of the Linux boot: in the boot menu tap **Reboot to recovery**. In
TWRP tap **Backup**, choose only **Boot**, and name it `linux`.

| You want | Do this |
|---|---|
| Android | Boot menu: **Flash Android boot** |
| Linux again | TWRP: **Restore**, choose `linux`, swipe |

## Distros

<p align="center">
<img src="docs/images/ubuntu-phosh.jpg" width="49%" alt="Ubuntu 26.04 with Phosh on the tablet: the home screen with apps">
<img src="docs/images/ubuntu-details.jpg" width="49%" alt="System details in Ubuntu 26.04: 8 cores, Mali-T830, Linux 7.3.10">
</p>
<p align="center"><sub>Ubuntu 26.04 with Phosh on the tablet.</sub></p>

| Distro | State |
|---|---|
| Debian 13 | Works, tested on the tablet |
| Ubuntu 26.04 | Works, tested on the tablet with Phosh |
| Alpine 3.25 | Works, tested on the tablet |
| Arch Linux ARM, Fedora 44 | Not tested on the tablet yet |

Desktops: Phosh and Plasma Mobile (made for touch), GNOME, KDE Plasma, Xfce, LXQt,
MATE, Cinnamon, COSMIC. Not every distro has all of them.

**Graphics:** the normal Mesa has bugs on this GPU. The installer asks if you want the
[patched one](https://github.com/0xweird0/mesa-t830-fix).

## Guides

| Guide | For |
|---|---|
| [Install](docs/INSTALL.md) | Every step, update, remove |
| [Problems](docs/PROBLEMS.md) | What the tablet says, and how to fix it |
| [Connect from a PC](docs/CONNECT.md) | Repair a distro that does not start, over USB or Wi-Fi |
| [Boot menu](docs/BOOT-MENU.md) | Every line, all settings, the rescue shell |
| [SIM and modem](docs/MODEM.md) | How mobile data works, and your private data |
| [Build](docs/BUILD.md) | Make the zip yourself, and what is changed in the kernel |
| [Tools](tools/README.md) | Set up sound, SIM and camera in your own Linux |

## Licence

Copyright (C) 2026 [0xweird0/sm-t585-linux](https://github.com/0xweird0/sm-t585-linux). GPL-2.0, see [LICENSE](LICENSE).
