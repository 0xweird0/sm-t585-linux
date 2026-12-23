# SIM and modem

Mobile data has its normal switch in every desktop. Calls and SMS do not work.

"Install a distro" sets it up if you leave **SIM and modem** on yes.

## Your private data

The modem needs the file `nv_data.bin` from the tablet's EFS partition.
**It contains your IMEI.**

- The installer reads it from your own tablet. It never writes to EFS.
- The copies are in `/data/linux/modem/` and, inside the distro, in
  `/var/lib/t585-modem/`. Only root can read them.
- **Never share this file, or an image of your installed system.**

The modem's own software is not in this project. It is read from your tablet too.

## Set it up in your own Linux

Install ModemManager, `mbim-proxy` and Python 3. Copy the folder `tools/modem` to the
tablet and run in it:

```
sudo ./install.sh
```

It needs systemd. To take it away: `sudo ./install.sh remove`

## How it works

To Linux, the modem looks like a standard one that speaks MBIM. So ModemManager and
NetworkManager need no changes.

| Part | Where |
|---|---|
| Kernel driver | `kernel/drivers/misc/t585-modem/` |
| Starts the modem and speaks MBIM | `tools/modem/modemd-mbim.py` |
