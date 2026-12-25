# FMC (STM32H742VGT6) top-level convenience targets
#
# Build is Docker-containerised; flash/debug talks to host USB (ST-Link).
# Use the cross-platform shell scripts under scripts/. This Makefile is
# mainly here for Linux/Mac muscle memory.
.PHONY: image build flash debug clean

image:
	docker build -t utat-rt-firmware-toolchain:latest ../toolchain/

build:
	bash scripts/build.sh

flash:
	bash scripts/flash.sh

debug:
	bash scripts/debug.sh

clean:
	rm -rf build/*
