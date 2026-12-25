# UTAT Rocketry flight firmware (2026)

This is the firmware and ground station for the avionics on the University of Toronto Aerospace Team's liquid rocket, from when I was avionics lead. It's last season's version.

There are 5 STM32 boards that talk to each other over CAN. The flight computer is the only one connected to the ground, and it passes commands and data back and forth, reads its own sensors, logs everything to an SD card and keeps all the boards on the same clock so the timestamps line up. The other boards run the valves and pressure sensors, and the power and battery charging. The ignition and recovery boards are only placeholders here, arming goes through the valve board instead.

The ground station is a Python server with a web page for live plots and controls. You can try it without any hardware by running `gs/start.bat --port MOCK`, which makes up fake data.

The firmware builds in Docker so nobody had to set up a toolchain. Build the image with `docker build -t utat-rt-firmware-toolchain:latest toolchain/`, then run `scripts/build.ps1` in whichever board's folder you want. Flashing is `flash.ps1` with an ST-Link.

I wrote most of it, but the FMC sensor drivers are by Amelia Ellis (GPS, IMU, magnetometer), Eric Chiang (magnetometer) and Sebastian Southworth (barometer), and the ADC driver is based on one by William Gomez. The SD card code uses FatFs by ChaN.
