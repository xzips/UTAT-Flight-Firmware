.PHONY: image build flash clean
image:
	docker build -t utat-rt-firmware-toolchain:latest ../toolchain/
build:
	bash scripts/build.sh
flash:
	bash scripts/flash.sh
clean:
	rm -rf build/*
