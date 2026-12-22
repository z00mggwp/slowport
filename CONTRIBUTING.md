# Contributing

The most useful thing is the output of `slowport --json` from your computer, together with what is plugged in where, above all with USB 3 and USB-C. Remove names that you do not want to show.

- `src/usb.cpp` has the rules and texts, without any Windows calls, and `tests/tests.cpp` tests them
- `src/scan.cpp` asks the USB hubs
- `src/main.cpp` is the window, drawn with Direct2D

`slowport --picture file.png en` draws the window with invented devices. Please keep it at one file without dependencies, and only let it read.
