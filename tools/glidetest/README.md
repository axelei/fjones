# glidetest

A small DOS program for finding out whether a 3dfx card, its Glide driver or
the emulator is what stops the game at start-up. It finds the card on the PCI
bus, reads its status register, loads the driver and opens a 640x480 window,
writing every step to `GLIDETST.TXT` before taking it.

    i586-pc-msdosdjgpp-gcc -O1 -Wall -march=pentium -o glidetst.exe glidetest.c

Run `GLIDETST [VOODOO1.DXE|VOODOO2.DXE|VOODOO3.DXE|VOODOO4.DXE] [-raw]` with the
drivers in a `GLIDE` folder next to it and `CWSDPMI.EXE`. `-raw` stops before the
driver. `SET SST_INITDEBUG=1` makes the Voodoo 1 driver print its own start-up.
