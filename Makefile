# Gigafloss FAS top-level convenience targets.
# Per-board work happens in the per-board sub-Makefiles.

BOARDS = fmc-stm32h742 epb-stm32g0b1 pmb-stm32g0b1 imc-stm32g0b1 rab-stm32g0b1

.PHONY: image build clean $(BOARDS) $(addsuffix .build,$(BOARDS)) $(addsuffix .clean,$(BOARDS))

## Build the shared toolchain image.
image:
	docker build -t utat-rt-firmware-toolchain:latest toolchain/

## Build all boards (sequential, Docker rebuilds the CMake config each time).
build: $(addsuffix .build,$(BOARDS))

%.build:
	$(MAKE) -C $* build

clean: $(addsuffix .clean,$(BOARDS))

%.clean:
	$(MAKE) -C $* clean
