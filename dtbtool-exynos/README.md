# dtbtool-exynos

Packs the description of the tablet (DTB) into the format that Samsung's bootloader
reads. `scripts/build.sh` builds and runs it for you.

By hand, with `libfdt-dev` installed:

```
cc -O2 -o dtbTool-exynos dtbtool-exynos.c -lfdt
```
