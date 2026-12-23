# Problems

If Linux does not start, the tablet opens the rescue shell and shows the reason. Type
`diagnose` to see it again.

| What you see | Go to |
|---|---|
| I just want Android back | [Back to Android](#back-to-android) |
| `/data is encrypted`, `not ext4` or `f2fs` | [Encrypted or not ext4](#data-is-encrypted-or-not-ext4) |
| `/data is damaged` | [Damaged](#data-is-damaged) |
| `the file of ... does not open` | [A distro does not start](#a-distro-does-not-start) |
| The installer stopped | [The installer stopped](#the-installer-stopped) |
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

The boot menu cannot read such a tablet. You can:

**Recommended:** copy your files to a PC. Then in TWRP tap **Wipe**, **Format Data**.
**This deletes everything in `/data`, so all your data is gone.** Flash the Linux zip again
after it. `/data` is then unencrypted and the boot menu can read it.

**Also possible, not tested on this tablet:** flash
`Disable_Dm-Verity_ForceEncrypt_11.02.2020.1.zip` from
[ZORO2045's SM-T585 releases](https://github.com/ZORO2045/SM-T585-Custom-ROMs/releases/tag/1.0)
in TWRP. Then tap **Wipe**, **Format Data**, and flash the Linux zip. This should keep `/data`
unencrypted. The zip is made for Android 13 and newer, and your tablet runs Android 10. It
also turns off Samsung's kernel protections (RKP and defex), and it can fail silently on a
kernel that doesn't match. Test it on a backup before you use it.

- **Keep your files:** go [back to Android](#back-to-android).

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

Type `reboot`, and start another one. If its file is damaged, install it again. The other
distros are not touched.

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

## Still not working

Open an issue. Write what the screen shows after `diagnose`, and which Android you have.
