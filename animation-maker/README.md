# Charging animation maker

Turns a video, GIF or picture into a charging animation for the SM-T585.

## Start it

```
sudo apt install python3-flask ffmpeg
python3 maker.py
```

Run it in this folder. It opens in your browser. Only your own computer can open the page.
On other systems: `pip install flask`, and install ffmpeg.

## Make an animation

1. Open a video, GIF or picture, or start from a built-in animation.
2. Choose what the battery changes, the style, and the font of the number.
3. Type a name and press **Make the .anim file**.

| Setting | Good to know |
|---|---|
| While it charges | 12 effects that follow the battery. They add nothing to the size |
| Quality | Small, Balanced, Sharp or Best. Or a limit in MB and **Fit to this size** |
| Remove noise | Saves the most space in filmed videos |

## Put it on the tablet

1. On the tablet, in the boot menu: **Charging look**, then **Add from PC**.
2. Connect the USB cable.
3. Press **Send to tablet**. The tablet uses it at once.

Other ways:

- Copy the `.anim` file to `/data/linux/charging/` and choose it in **Charging look**.
- Over SSH, to a running Linux: `python3 maker.py --tablet root@ADDRESS`

## For developers

| File | What |
|---|---|
| `maker.py` | The server |
| `index.html`, `anim.js`, `worker.js` | The page, and the packing of the file |
| `fx.c` | The effects, the same code as on the tablet. After a change: `./build-fx.sh` (needs clang and lld), and `scripts/build-tools.sh charger` in the main project |
| `preview.html`, `make-themes.py` | The built-in animations. `./make-themes.py` writes them to `themes/` (needs chromium, numpy, Pillow and lz4) |

### The .anim format

All numbers are little endian, 32 bits. `tools/charger.c` in the
main project reads it, `anim.js` writes it.

| Bytes | What |
|---|---|
| 8 | `GTXCHG1` and a zero |
| 24 | name, ends with a zero |
| 8 × 4 | width, height, zoom (1200 / width), pictures a second (1 to 60), number of battery levels (1 to 101), pictures in a loop (1 to 1000), colour of the number (0xRRGGBB), flags |
| 256 × 4 | palette, 0xRRGGBB |
| levels × 12 | from which battery % on, x and y of the number |
| 4 | height of the digits (up to 1024) |
| 11 × 4 | width of each digit: 0 to 9, then % (up to 1024) |
| | the digits, one byte per pixel: 0 clear, 255 solid |
| 0 to 3 | zeros, up to a multiple of 4 |
| (levels × loop + 1) × 4 | where each picture starts in the file, and where the last one ends |
| | the pictures |

Flags: 1 = the number starts at x (else it is centred there), 2 = show a % sign.
Bits 8 to 15 are the effect, by its number in `fx.c`. 65536 = the light breathes,
131072 = a finger makes ripples, 262144 = a stronger charger plays faster. x, y and the digits are for a screen 1200 pixels wide.

A picture is one LZ4 block holding one palette number per pixel. The first picture
of each loop is whole. Every other one is XORed with the picture before it.
