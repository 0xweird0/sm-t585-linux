# Boot menu and rescue shell

<img src="images/boot-menu.gif" width="300" alt="The boot menu">

Tap a line. Or move with the volume keys and start with the power button.

| Line | What it does |
|---|---|
| Your distros | Starts it. Each one is a file in `/data/linux/images` |
| Flash Android boot | Writes your saved Android boot image back and restarts |
| Install a distro | Downloads and installs a new one: [guide](INSTALL.md#3-install-a-distro) |
| Rescue shell | A terminal with a touch keyboard |
| Charging look | Choose a charging animation, or [add your own](../animation-maker/README.md) |
| Reboot to recovery | TWRP |
| Power off | |

## Settings

They are in `/data/linux/bootmenu.conf`. To change them, open the rescue shell and type:

```
nano /mnt/data/linux/bootmenu.conf
```

| Setting | What |
|---|---|
| `default=debian.img` | What starts by itself |
| `timeout=15` | After how many seconds. `0`: it waits for you, as after the install |
| `logo=0xWeird0` | The word in the snow, up to 16 letters |
| `wifiname=`, `password=` | Wi-Fi of the rescue shell and the installer. Empty password: an open network |
| `remote_shell=1` | The rescue shell is open over Wi-Fi from the start |
| `charging=plug` | Charging screen only when plugging in started the tablet. `0`: never |
| `usb=0` | No USB connection to a PC in the boot menu. The rescue shell and **Add from PC** still turn it on |
| `android_boot=` | The file that **Flash Android boot** writes |

## When something does not start

The rescue shell opens by itself and says what is wrong. Type `diagnose` to see it again.
How to fix it: [Problems](PROBLEMS.md)

## Rescue shell from a PC

| Over | How |
|---|---|
| USB | Always on: `python3 connect.py` |
| Wi-Fi | Tap **Wi-Fi shell**. The address is at the top: `python3 connect.py ADDRESS` |

Every step, and how to go into a distro from here: [Connect from a PC](CONNECT.md)

> **Warning:** this is a root shell without a password. Turn on Wi-Fi only in a network
> you trust.

## Your own picture behind the menu

The picture is inside the boot image, so you have to [build](BUILD.md) after:

```
tools/ui/make-assets.py my-picture.jpg
```

1200 × 1920 fits exactly. Use a calm, dark picture: it must stay small.
