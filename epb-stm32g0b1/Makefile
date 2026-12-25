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
