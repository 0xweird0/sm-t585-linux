# Tools

The release zip and "Install a distro" already contain all of this. You need this folder
only to change something, or for a Linux you installed yourself.

## For your own Linux on the tablet

Copy the folder to the tablet and run the commands in it.

**Sound** (`audio/`): speakers, headphones and microphone. Needs `amixer`, from the
package `alsa-utils`.

```
sudo install -m 755 gtaxllte-audio-init.sh /usr/local/bin/
sudo install -m 644 gtaxllte-audio-init.service /etc/systemd/system/
sudo systemctl enable --now gtaxllte-audio-init.service
```

Without systemd, run `gtaxllte-audio-init.sh` at every start. Headphones have to be
chosen by hand.

**Mobile data** (`modem/`): `sudo ./install.sh`. More in [docs/MODEM.md](../docs/MODEM.md).

**Camera** (`camera/`): `sudo ./install.sh USER`. Tells apps which camera is front and
rear, makes recording lighter, and gives PipeWire more picture buffers so that videos do
not stutter. `scripts/build-camera-plugin.sh` builds that part of PipeWire.

**Settings** (`debian/`): Bluetooth, the USB network, and the home button.

## Programs of the boot menu

`scripts/build-tools.sh` builds the first five.

| File | What |
|---|---|
| `bootmenu.c` | Boot menu |
| `rescueterm.c` | Rescue shell with the touch keyboard |
| `charger.c` | Charging screen, **Charging look** and **Add from PC** |
| `textscreen.c` | Hides the kernel's text until Linux starts |
| `wifiscan.c` | Finds Wi-Fi networks for the installer |
| `netshell.c` | Rescue shell over USB and Wi-Fi |
| `fbwrite.c`, `fbbutton.c` | Status text and buttons, if the rescue shell cannot start |
| `ui/` | Font, logo and picture. `ui/make-assets.py` makes the font and the picture |

`modem/test-mbim.py` and `modem/test-start.py` test the modem program on a PC, without a
tablet.
