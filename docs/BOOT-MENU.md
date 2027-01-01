# Boot menu and rescue shell

<img src="images/boot-menu.gif" width="300" alt="The boot menu">

Tap a line. Or move with the volume keys and start with the power button.

| Line | What it does |
|---|---|
| Your distros | A tap starts it, **holding it opens its options**. Each one is a file in `/data/linux/images` |
| Flash Android boot | Writes your saved Android boot image back and restarts |
| Install a distro | Downloads and installs a new one: [guide](INSTALL.md#3-install-a-distro) |
| Rescue shell | A terminal with a touch keyboard |
| Charging look | Choose a charging animation, or [add your own](../animation-maker/README.md) |
| Menu look | Six colors, and the snow on or off |
| Reboot to recovery | TWRP |
| Power off | |

## The options of a distro

Hold your finger on a distro, or move to it and hold the power button.

| Option | What it does |
|---|---|
| Start | |
| Start without modem | Only this time. Good to find out if the modem makes a problem |
| Make default | It starts by itself, if `timeout` is not 0 |
| Check and fix | Looks at the free space, the drivers and the system. When it is almost full, it deletes downloaded packages. Missing or old drivers are copied again. Your own files stay |
| Reinstall drivers | Copies the drivers of this kernel again |
| Rename | The name in the menu. The file keeps its name |
| Info | System, size, free space |
| Delete | The distro and all files in it. It asks twice |

**- problem** behind a distro: it is almost full, has errors, or its file is damaged. Hold it
to see which one.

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
| `theme=forest` | Colors: `forest` `ocean` `violet` `amber` `rose` `grey` |
| `snow=1` | `0`: no snow |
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

On a PC with Python and Pillow, in the folder of this project:

```
tools/ui/make-assets.py my-picture.jpg wallpaper
```

Copy the new file `wallpaper` to `/data/linux/wallpaper` on the tablet. Delete it there to
get the old picture back. The color `forest` shows your picture as it is, the others color it.

1200 × 1920 fits exactly. A calm, dark picture is best.
