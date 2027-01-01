# Install

Something does not work? See [Problems](PROBLEMS.md).

## What you need

| | |
|---|---|
| Tablet | **SM-T585**. Look in Android: Settings, About tablet |
| Recovery | [TWRP](https://twrp.me) |
| Android | Tested on **LineageOS 17.1 (Android 10)**. Others are not tested |
| `/data` | **Not encrypted**, and ext4 |
| Free space | 200 MB, and 4 GB or more for each distro |
| Battery | 30 % or more |
| PC | With Python 3 and `adb`, for the backup |

**Is my `/data` encrypted?** With Android running and USB debugging on, run this on the PC:

```
adb shell getprop ro.crypto.state
```

`unencrypted` is good. `encrypted` does not work: see
[Problems](PROBLEMS.md#data-is-encrypted-or-not-ext4). The zip checks this too, and stops
before it changes anything.

## 1. Save your Android boot image

1. Download `boot-backup.py` from [Releases](../../../releases) to the PC.
2. Start TWRP on the tablet: hold Power, Home and Volume up.
3. Connect the USB cable and run:

```
python3 boot-backup.py backup
```

Keep `boot-android.img` and `boot-android.img.sha256`. You need them to go back.

Also make a backup of **EFS** in TWRP and copy it to the PC. It holds your IMEI. Nothing
here writes to EFS, but a copy is good to have.

## 2. Flash the zip

1. Copy `t585-linux.zip` from [Releases](../../../releases) to the tablet.
2. In TWRP tap **Install**, choose the zip and swipe.
3. Restart. The boot menu comes.

The zip changes only two things: the folder `/data/linux`, and the Boot partition.

## 3. Install a distro

In the boot menu tap **Install a distro** and answer with the touch keyboard.

<p>
<img src="images/install-desktop.png" width="300" alt="The question: which desktop?">
<img src="images/install-wifi.png" width="185" alt="Choose your Wi-Fi">
<img src="images/install-settings.png" width="185" alt="All answers in one list, to change or to start">
</p>

| Question | Good to know |
|---|---|
| Wi-Fi | Type the number of your network, then the password. Hidden network: `h`, then its name |
| Size | A limit from 4 to 20 GB. The space is only used when it is filled |
| Swap | **zram** is best: compressed in the RAM, fast, and it does not wear the storage. A file on the storage or no swap is possible too. The size is filled in for you |
| Patched Mesa | The graphics driver with fixes for this GPU, from [mesa-t830-fix](https://github.com/0xweird0/mesa-t830-fix). Without it Firefox can show no text and black boxes. You can turn it off later |
| Language | 21 languages. If a distro does not have yours, it stays English |
| Keyboard | The layout. Two with a comma, like `us,ara`: Alt+Shift changes |
| Tablet name | Its name in the network |
| More packages | Type a word, like `video player`. It searches all packages of the distro. Then type the numbers you want: `1 3-4`. Or a package name |

Keep the charger in. It can take an hour or more. Then the new system is in the boot menu.

## 4. Save the Linux boot image

You need it to come back to Linux after you were in Android.

1. In the boot menu tap **Reboot to recovery**.
2. In TWRP tap **Backup**, choose only **Boot**, and name it `linux`.

## Update

Flash the new zip in TWRP, then do step 4 again. Your distros, settings, animations and
Android backup stay.

## Remove

1. In the boot menu tap **Flash Android boot**.
2. Delete `/data/linux` with the file manager of TWRP. **Your distros are in there.**

## Other ways

**Your own image:** put an ext4 image with an arm64 system in
`/data/linux/images/NAME.img`. It appears in the boot menu. For sound, SIM and camera see
[tools](../tools/README.md).

**Without TWRP, but with root:** unpack the zip on the tablet, and in that folder run
`sh install-on-tablet.sh` as root.
