<div align="center">

<img src="docs/images/hero.webp" alt="Two tablets: one shows Debian and Ubuntu, the other installs a distro from the boot menu" width="100%">

<sub>Debian 13 with GNOME, Ubuntu 26.04 with Phosh, and installing a distro from the boot menu (sped up).</sub>

# Linux for the Galaxy Tab A 10.1

**A tablet from 2016. Samsung left it on kernel 3.18. Now it runs Linux 7.3.**

Boots Debian and other distros alongside Android, from a touch boot menu.

### [⬇ Download](../../releases/latest)  ·  [How to install](#install)  ·  [What works](#what-works)

[![License: GPL-2.0](https://img.shields.io/badge/license-GPL--2.0-93ad6b.svg)](LICENSE)
![Linux 7.3.10](https://img.shields.io/badge/Linux-7.3.10-0f172a.svg)
![Tablet: SM-T585](https://img.shields.io/badge/tablet-SM--T585-3b82f6.svg)
![Chip: Exynos 7870](https://img.shields.io/badge/chip-Exynos%207870-64748b.svg)

[Kernel](#1-the-kernel) · [Boot menu](#2-the-boot-menu) · [Charging animations](#3-charging-animations) · [Install](#install) · [Distros](#distros) · [Guides](#guides)

</div>

> [!IMPORTANT]
> Only for the **SM-T585** (Galaxy Tab A6 10.1 LTE), not the SM-T580. You need TWRP, and
> `/data` must not be encrypted. Tested on LineageOS 17.1.

There was no Linux for this tablet, so I made it: the kernel port, the missing drivers, the boot
menu and the installer.

## How it fits together

| Part | What it is | Where it is on the tablet |
|---|---|---|
| **1. Kernel** | Linux 7.3.10 with drivers for this tablet | Boot image. Most modules: `/data/linux/modules` |
| **2. Boot menu** | Starts first, and starts everything else | The same boot image |
| **3. Charging animations** | What you see while it charges | `/data/linux/charging` |

Android's own system is not changed. Only its boot image is replaced, and you can put it
back.

## 1. The kernel

Linux 7.3.10 from kernel.org, with new and changed drivers for the hardware of the SM-T585. The
same kernel and its 308 modules are made for all the distros below.

### What works

| | Hardware | |
|---|---|---|
| ✅ | Screen, touch | |
| ✅ | Graphics | Some apps need the [patched Mesa](docs/PROBLEMS.md#missing-text-and-black-boxes), the installer offers it |
| ✅ | Wi-Fi, Bluetooth | |
| ✅ | Speakers, headphones, microphone | Choose headphones by hand |
| ✅ | Both cameras | Photos, and video with 30 pictures a second |
| ✅ | Video chip | H.264, H.265 and VP8. Not [VP9](docs/PROBLEMS.md#youtube-does-not-play-in-gnome-web). Needs [a file from Android](docs/PROBLEMS.md#s5p-mfc-v10fw-is-missing), the installer copies it |
| ✅ | Mobile data | |
| ✅ | Charging, battery level | |
| ❌ | Calls, SMS | |
| ❔ | USB keyboard and mouse | Not tested |

<details>
<summary><b>The driver for each part</b></summary>

<br>

| Hardware | Driver |
|---|---|
| Screen, touch | `exynos-drm`, `stmfts` |
| GPU | `panfrost` |
| Wi-Fi, Bluetooth | `ath10k`, `hci_uart` |
| Mobile data | `t585-modem`, new |
| Sound | `rt5659`, `s1402x` (new) |
| Cameras | `s5k4h5yc`, `sr259`, both new |
| Video chip | `s5p-mfc` |
| Charger, battery | `sm5703`, new |

</details>

Source: [`kernel/`](kernel), settings: [`configs/`](configs). Every change, and how to
build it: [docs/BUILD.md](docs/BUILD.md)

## 2. The boot menu

A small system inside the boot image, together with the kernel. It loads the first
drivers, shows the menu, and starts the Linux you choose.

<p align="center">
<img src="docs/images/three-steps.jpg" width="100%" alt="Three pictures: tap Install a distro, choose the Wi-Fi, check the answers and go">
</p>

| In the menu | What it does |
|---|---|
| Your distros | Each Linux is one file in the tablet's storage. A tap starts it |
| **Hold a distro** | Its options: start without modem, check and fix, reinstall drivers, rename, make default, delete |
| **Install a distro** | Downloads and installs one: distro, desktop, language, keyboard, and any package you search for |
| **Flash Android boot** | Goes back to Android |
| **Rescue shell** | A terminal with a touch keyboard, also from a PC over USB |
| **Charging look** | Chooses the charging animation |
| **Menu look** | Six colors, snow on or off, or your own picture |

If something does not start, the rescue shell opens and says what is wrong and what to do.

Source: [`initramfs/`](initramfs), [`tools/`](tools), [`installer/`](installer). All
settings: [docs/BOOT-MENU.md](docs/BOOT-MENU.md)

## 3. Charging animations

<p align="center">
<img src="docs/images/charging-looks.webp" width="100%" alt="Five tablets with five charging animations, all filling up from 0 to 100 percent">
</p>

Turned off and charging, the tablet shows one of these. They all follow the real battery. Choose
yours in the boot menu, under **Charging look**.

<details>
<summary><b>Make your own, from a video, GIF or picture</b></summary>

<br>

<img src="docs/images/send-to-tablet.gif" width="100%" alt="Open a GIF in the animation maker, make the file, send it over USB, and it arrives on the tablet">

Download `animation-maker.zip` from [Releases](../../releases), unpack it, and:

```
sudo apt install python3-flask ffmpeg
cd animation-maker
python3 maker.py
```

Source and all settings: [`animation-maker/`](animation-maker/README.md)

</details>

## Install

You need the tablet with [TWRP](https://twrp.me), and a PC. You do this at your own risk.

**1. Save your Android boot image on the PC.** Download `boot-backup.py` from
[Releases](../../releases), start TWRP on the tablet, connect the USB cable, and:

```
sudo apt install adb
python3 boot-backup.py backup
```

Keep the file `boot-android.img`. It is your way back.

**2. Flash the zip.** Copy `t585-linux.zip` from [Releases](../../releases) to the tablet. In
TWRP tap **Install**, choose the zip, swipe, and restart.

**3. Tap "Install a distro"** in the boot menu, answer the questions, and wait.

Every step in detail, also for updates and removing: [docs/INSTALL.md](docs/INSTALL.md)

> [!TIP]
> **Something went wrong?** The tablet opens the rescue shell and says why. Connect it to the PC
> and run `python3 boot-backup.py restore` in the folder with your backup. That puts Android's
> boot image back, in the rescue shell and in TWRP. More: [docs/PROBLEMS.md](docs/PROBLEMS.md)

<details>
<summary><b>Which Android was it tested on?</b></summary>

<br>

LineageOS 17.1 (Android 10) with `/data` not encrypted. An encrypted `/data` does not work.
[How to check](docs/INSTALL.md#what-you-need)

It is an unofficial build from ZORO2045's
[SM-T585 Custom ROMs page](https://zoro2045.github.io/SM-T585-Custom-ROMs/Android/10.html):
[LineageOS 17.1 for the SM-T585](https://onedrive.live.com/?redeem=aHR0cHM6Ly8xZHJ2Lm1zL3UvcyFBdV9qODBuY2ZaQ3FpZHhIekM4M2Vrazd6LXk0eVE%5FZT15NTkxTTg&cid=AA907DDC49F3E3EF&id=AA907DDC49F3E3EF%21159303&parId=AA907DDC49F3E3EF%21139831&o=OneUp),
with [BiTGApps](https://github.com/BiTGApps/BiTGApps) if you want the Google apps. These
downloads are not from this project.

</details>

<details>
<summary><b>Switch between Android and Linux</b></summary>

<br>

Once, make a backup of the Linux boot: in the boot menu tap **Reboot to recovery**. In TWRP tap
**Backup**, choose only **Boot**, and name it `linux`.

| You want | Do this |
|---|---|
| Android | Boot menu: **Flash Android boot** |
| Linux again | TWRP: **Restore**, choose `linux`, swipe |

</details>

## Distros

<p align="center">
<img src="docs/images/debian-gnome.png" width="49%" alt="Debian 13 with GNOME and fastfetch on the tablet">
<img src="docs/images/ubuntu-phosh.jpg" width="49%" alt="Ubuntu 26.04 with Phosh on the tablet">
</p>
<p align="center"><sub>Debian 13 with GNOME, and Ubuntu 26.04 with Phosh. Both on the tablet.</sub></p>

| Distro | Tested on the tablet |
|---|---|
| **Debian 13** | ✅ Yes |
| **Ubuntu 26.04** | ✅ Yes, with Phosh |
| **Alpine 3.25** | ✅ Yes |
| **Arch Linux ARM**, **Fedora 44** | Not yet. [Tell me](../../issues) if you try one |

**Made for touch:** Phosh, Plasma Mobile. **Also there:** GNOME, KDE Plasma, Xfce, LXQt, MATE,
Cinnamon, COSMIC. Not every distro has all of them. The tablet has 2 GB of memory, so a light
one feels faster.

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
