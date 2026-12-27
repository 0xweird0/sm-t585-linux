# Problems

If Linux does not start, the tablet opens the rescue shell and shows the reason. Type
`diagnose` to see it again.

**Connect from a PC first.** Then you can paste the commands of this page. Open the **Rescue
shell** in the boot menu, connect the USB cable, and run on the PC:

| You want to repair | On the PC |
|---|---|
| A distro | `python3 connect.py --distro` |
| Something else | `python3 connect.py` |

It works without SSH and without the password of the distro. Every step, and Wi-Fi:
[Connect from a PC](CONNECT.md)

| What you see | Go to |
|---|---|
| I just want Android back | [Back to Android](#back-to-android) |
| `/data is encrypted`, `not ext4` or `f2fs` | [Encrypted or not ext4](#data-is-encrypted-or-not-ext4) |
| `/data is damaged` | [Damaged](#data-is-damaged) |
| `the file of ... does not open` | [A distro does not start](#a-distro-does-not-start) |
| The installer stopped | [The installer stopped](#the-installer-stopped) |
| Firefox shows no text, or black boxes | [Missing text](#missing-text-and-black-boxes) |
| Green flickering in Chromium | [Green flickering](#green-flickering) |
| `s5p-mfc-v10.fw failed with error -2` | [Video chip](#s5p-mfc-v10fw-is-missing) |
| Apps close, or the desktop restarts by itself | [No memory](#apps-close-by-themselves) |
| Black screen, or it restarts again and again | [The tablet does not start](#the-tablet-does-not-start) |

## Back to Android

**The boot menu works:** tap **Flash Android boot**.

**It does not:**

1. Connect the tablet to the PC. It can be in the rescue shell or in TWRP.
2. On the PC, go to the folder with `boot-android.img`.
3. Run `python3 boot-backup.py restore`, and type `yes`.

The tablet restarts into Android. Does the PC not find the rescue shell? Tap **Recovery**
on the tablet and do step 3 again in TWRP.

## /data is encrypted or not ext4

The boot menu cannot read such a tablet. Choose one:

**Keep your files:** go [back to Android](#back-to-android).

**Use Linux (recommended way):**

1. Copy your files to a PC.
2. In TWRP tap **Wipe**, **Format Data**. **This deletes everything in `/data`.**
3. Flash the Linux zip again.

**Android encrypts it again?** There is a zip that should stop this. It is **not tested on
this tablet**, and it also turns off some of Samsung's kernel protections. Make a backup
first.

1. Download `Disable_Dm-Verity_ForceEncrypt_11.02.2020.1.zip` from
   [ZORO2045's SM-T585 releases](https://github.com/ZORO2045/SM-T585-Custom-ROMs/releases/tag/1.0)
   and flash it in TWRP.
2. Tap **Wipe**, **Format Data**, and flash the Linux zip again.

Some Android versions encrypt `/data` again when they start. LineageOS 17.1 did not on the
test tablet.

## /data is damaged

This can happen when the tablet goes off suddenly. In TWRP tap **Wipe**, **Advanced
Wipe**, choose **Data**, then **Repair or Change File System**, **Repair File System**.
Restart. Your files stay.

Going back to Android does not repair it. Android uses the same `/data`.

If it says that the storage gives read errors, copy your files first. The storage chip may
be broken.

## A distro does not start

Type `reboot`, and start another one. The other distros are not touched.

To repair it, [go into it from the PC](CONNECT.md#2-go-into-a-distro).
If its file is damaged, install it again.

## The installer stopped

The reason is on the screen, and in `/data/linux/tmp/install.log`. Often it is the Wi-Fi.
In the rescue shell:

```
cd /mnt/data/linux/installer
sh install.sh continue
```

It tries the failed step again. To forget it and free the space: `sh install.sh clean`

## The tablet does not start

1. Hold **Power, Home and Volume up** until TWRP comes.
2. Connect the PC and run `python3 boot-backup.py restore`.

TWRP does not come? Hold **Power, Home and Volume down** for download mode, and flash your
backup from the PC with Odin or Heimdall.

## Missing text and black boxes

That is a bug in Mesa, the graphics driver of the distro, not in the kernel. The patched Mesa
fixes it. The same page in Firefox on Debian 13:

| Mesa | GPU errors |
|---|---|
| Debian's 26.1.6 | 465 |
| Patched 26.3.3 | 0 |

**New distro:** answer `y` when the installer asks for the patched Mesa.

**Distro you already have:**

1. [Go into the distro from the PC](CONNECT.md#2-go-into-a-distro). The tablet needs Wi-Fi.
2. Debian and Ubuntu: `apt update && apt install -y wget xz-utils`
3. Paste this:

```
cd /root
wget https://github.com/0xweird0/mesa-t830-fix/releases/latest/download/mesa-t830-glibc.tar.xz
tar xJf mesa-t830-glibc.tar.xz -C /
sh /usr/lib/mt830/setup.sh on
```

4. Type `exit`, wait until the distro is closed, and restart the tablet.

For Alpine take `mesa-t830-musl.tar.xz`, in both lines.

**Does the distro still run well?** Then you can paste it in its own terminal too. Type
`sudo -i` first.

| Good to know | |
|---|---|
| `wget` not found, or `xz: Cannot exec` | Step 2 is missing |
| Back to the normal Mesa | `sh /usr/lib/mt830/setup.sh off`, then restart |
| You have it in `/opt/mesa-t830` | That is the first version. Web pages in GNOME Web cannot use it. Do the steps above, restart, then `rm -r /opt/mesa-t830` |
| Flatpak and Snap apps | They bring their own Mesa, so the bug can stay there |
| Tested | Debian and Ubuntu. Alpine only shortly. Arch and Fedora not yet |

**Is it this bug?** This counts the GPU errors, in a terminal of the running distro:

```
sudo dmesg | grep -c "js fault"
```

## Green flickering

The cause is not proven yet, and there is no sure fix. It comes and goes, for example with
videos. Try the patched Mesa from above. If it stays, open an issue.

## s5p-mfc-v10.fw is missing

The video chip needs this file of Samsung. Without it videos still play, but the processor does
all the work. The first v1.2 zip and older ones did not copy it.

The file is on your tablet, in Android's system partition. [Go into the
distro](CONNECT.md#2-go-into-a-distro), or type `sudo -i` in its own terminal. Then paste:

```
mkdir -p /run/android
mount -t ext4 -o ro,noload /dev/mmcblk0p19 /run/android
cp /run/android/system/vendor/firmware/mfc_fw.bin /lib/firmware/s5p-mfc-v10.fw
umount /run/android
ls -l /lib/firmware/s5p-mfc-v10.fw
```

This only reads from Android. The last line must show the file.

**Also do the next step**, or YouTube stops in GNOME Web. Then restart the tablet.

Tested with LineageOS 17.1. If `cp` does not find the file, search it before `umount`:
`find /run/android -name mfc_fw.bin`

## YouTube does not play in GNOME Web

The video chip plays H.264, H.265 and VP8, but not VP9, which YouTube uses. The processor has to
play that. The installer sets this up since v1.3. In an older distro paste this as root:

```
v=GST_PLUGIN_FEATURE_RANK=v4l2vp9dec:NONE
echo $v >> /etc/environment
mkdir -p /etc/environment.d
echo $v > /etc/environment.d/51-t585-video.conf
```

Alpine needs one more line: `echo "export $v" > /etc/profile.d/t585-video.sh`

Then restart the tablet.

## Camera videos stutter

Two reasons, both solved in v1.4:

- The camera driver was slow. The new boot image has the new one.
- PipeWire 1.6 gives a camera only 4 picture buffers. "Install a distro" sets up 10.
  Debian 13 has PipeWire 1.4, which gives 16 and needs nothing.

In a distro you installed before v1.4, copy the folder `tools/camera` to the tablet, then in
that folder:

```
sudo ./install.sh YOUR_USER
```

Restart the tablet. `sudo ./install.sh YOUR_USER remove` takes it away again.

## Scrolling is slow

Changing the processor clock is slow on this tablet. With the full clock all the time, scrolling
in GNOME Web went from 10 to 21 pictures a second. It needs about 15% more power. The
installer sets this up since v1.3. In an older distro with systemd paste this as root, then restart:

```
for p in 0 4; do
echo "w /sys/devices/system/cpu/cpufreq/policy$p/scaling_governor - - - - performance"
done > /etc/tmpfiles.d/t585-clock.conf
```

| Rather save battery? | |
|---|---|
| New distro | `sudo systemctl disable --now t585-clock` |
| Alpine | `rc-update del t585-clock`, then restart |
| You pasted the lines above | `sudo rm /etc/tmpfiles.d/t585-clock.conf`, then restart |

## Apps close by themselves

Often the memory is full. Is there swap? In a terminal of the running distro:

```
cat /proc/swaps
```

Only one line means no swap. The installer sets it up since v1.2. In an older distro, install
zram, for example `sudo apt install systemd-zram-generator` in Debian and Ubuntu, and write
this into `/etc/systemd/zram-generator.conf`:

```
[zram0]
zram-size = ram * 5 / 4
compression-algorithm = lz4
```

Then restart. Change the swap of a new distro in `/etc/t585-swap.conf`.

## Still not working

Open an issue. Write what the screen shows after `diagnose`, and which Android you have.
