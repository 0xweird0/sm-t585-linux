# Connect from a PC

Use the **rescue shell**. It works even when no distro starts, when the screen of a distro is
broken, and when SSH is off. Commands are also easier to paste on a PC than to type on the
tablet.

| You want | Go to |
|---|---|
| Repair a distro | [Go into a distro](#2-go-into-a-distro) |
| Use the rescue shell itself | [Open the rescue shell](#1-open-the-rescue-shell) |
| Work in a distro that runs well | [SSH](#ssh-into-a-running-distro) |

## 1. Open the rescue shell

1. Restart the tablet, and in the boot menu tap **Rescue shell**.
2. Download `connect.py` from [Releases](../../../releases) to the PC. It needs Python 3.
3. Connect the tablet, and in the folder with `connect.py` run:

| Over | On the PC |
|---|---|
| **USB cable** | `python3 connect.py` |
| **Wi-Fi** | Tap **Wi-Fi shell** on the tablet. The address is at the top: `python3 connect.py ADDRESS` |

You see `rescue#`. Now everything you type runs on the tablet. To leave: `exit`

`can't access tty` at the start is normal. Programs that fill the whole screen, like `nano`,
do not work here. Use them on the tablet.

## 2. Go into a distro

With the rescue shell open on the tablet:

```
python3 connect.py --distro
```

Over Wi-Fi: `python3 connect.py ADDRESS --distro`

It shows your distros. Type the number of one, and you are in its terminal, without starting
it. **It does not ask for the password of the distro**, and SSH does not have to be on. You
are root, so leave out `sudo`.

| To repair | Command |
|---|---|
| Missing text, black boxes | [Patched Mesa](PROBLEMS.md#missing-text-and-black-boxes) |
| Forgotten password | `passwd USER`. You can see what you type |
| Broken update in Debian or Ubuntu | `dpkg --configure -a` |
| Is it full? | `df -h /` |
| SSH from the next start on | Debian, Ubuntu: `systemctl enable ssh` |

Downloads need Wi-Fi on the tablet. Services do not run here, so `systemctl start` does not
work.

**When you are done, type `exit`** and wait until it says that the distro is closed. Then
restart the tablet.

> **Warning:** whoever has the tablet and a cable can do this too, without a password. Over
> Wi-Fi everyone in your network can. Turn on **Wi-Fi shell** only in a network you trust.

## Without the script

For a PC without Python. `nc` is on most Linux PCs and on macOS. On Windows use `ncat` from
[Nmap](https://nmap.org/download).

**Rescue shell:** `nc 10.55.0.2 4444` over USB, or `nc ADDRESS 4444` over Wi-Fi. There is no
`#`. Type `uname -r`: if it answers, you are connected. To restart the tablet from here:
`sync; busybox reboot -f`

**Go into a distro.** Change `ubuntu.img` to yours. `ls /mnt/data/linux/images` shows them:

```
mkdir -p /mnt/distro
mount -t ext4 -o loop /mnt/data/linux/images/ubuntu.img /mnt/distro
mount -t proc proc /mnt/distro/proc
for d in sys dev dev/pts; do mount -o bind /$d /mnt/distro/$d; done
mount -t tmpfs tmpfs /mnt/distro/run
chroot /mnt/distro /usr/bin/env -i HOME=/root TERM=dumb PATH=/usr/sbin:/usr/bin:/sbin:/bin /bin/sh
```

`cat /etc/os-release` shows the name of your distro when you are inside. Downloads do not find
the server? Then type:

```
mkdir -p /run/systemd/resolve
echo nameserver 1.1.1.1 > /etc/resolv.conf
```

**Close it**, always before you restart:

```
exit
for d in run dev/pts dev sys proc; do umount /mnt/distro/$d; done
umount /mnt/distro && sync && echo closed
```

It must say `closed`.

## SSH into a running distro

Only when the distro starts, is in your Wi-Fi, and SSH is on. **SSH is off if you did not
choose it in the installer** (text only: on).

1. Turn it on, in a terminal on the tablet:

   | Distro | Command |
   |---|---|
   | Debian, Ubuntu | `sudo systemctl enable --now ssh` |
   | Arch, Fedora | `sudo systemctl enable --now sshd` |
   | Alpine | `sudo rc-update add sshd && sudo rc-service sshd start` |

2. Find the address: `ip -4 addr show wlan0`. It is the number after `inet`, without `/24`.
3. On the PC: `ssh USER@ADDRESS`, with the user and password from the installer.

| It says | Do this |
|---|---|
| `Connection refused` | SSH is off: step 1 |
| `Connection timed out` | Wrong address, another Wi-Fi, or the tablet sleeps |
| `REMOTE HOST IDENTIFICATION HAS CHANGED` | Normal after another distro or a new install: `ssh-keygen -R ADDRESS` |

It does not work? Use the [rescue shell](#1-open-the-rescue-shell).
