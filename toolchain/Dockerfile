# Gigafloss FAS unified firmware build toolchain
#
# Single image used by every board project (FMC, EPB, PMB, IMC, RAB).
# Builds inside this container. Flash/debug runs on the host (host openocd
# talks directly to ST-Link USB, which avoids Windows USB-passthrough pain).
#
# Pinned upstream tags for reproducible builds.
FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

# Pinned versions
ARG STM32CUBE_H7_TAG=v1.12.1
ARG STM32CUBE_G0_TAG=v1.6.3

RUN apt-get update && apt-get install -y --no-install-recommends \
        gcc-arm-none-eabi \
        gdb-multiarch \
        binutils-arm-none-eabi \
        libnewlib-arm-none-eabi \
        libstdc++-arm-none-eabi-newlib \
        cmake \
        ninja-build \
        make \
        git \
        ca-certificates \
        python3 \
        python3-pip \
        xxd \
        srecord \
        file \
        ccache \
    && rm -rf /var/lib/apt/lists/*

# Compatibility symlink: some scripts call arm-none-eabi-gdb
RUN ln -sf /usr/bin/gdb-multiarch /usr/local/bin/arm-none-eabi-gdb

# STM32Cube HAL fetch
# We need only the HAL/CMSIS sources for the targeted MCUs. Sparse-checkout
# trims the clone to ~30 MB each instead of multi-GB full repos.
#
# Layout after this step:
#   /opt/stm32cube/H7/
#     Drivers/STM32H7xx_HAL_Driver/{Src,Inc,...}
#     Drivers/CMSIS/{Core,Device/ST/STM32H7xx,...}
#   /opt/stm32cube/G0/
#     Drivers/STM32G0xx_HAL_Driver/{Src,Inc,...}
#     Drivers/CMSIS/{Core,Device/ST/STM32G0xx,...}
# STM32CubeH7 stores the HAL driver and CMSIS device files as submodules
# pointing to separate repos (stm32h7xx_hal_driver, cmsis_device_h7, etc.).
# We need --recurse-submodules so the HAL Src/Inc actually lands on disk.
RUN mkdir -p /opt/stm32cube && cd /opt/stm32cube \
 && git clone --depth=1 --shallow-submodules --recurse-submodules \
        --branch ${STM32CUBE_H7_TAG} \
        https://github.com/STMicroelectronics/STM32CubeH7.git H7 \
 && cd H7 \
 && rm -rf Middlewares Projects Utilities Documentation _htmresc .git .gitmodules \
            Drivers/BSP \
 && find . -name ".git" -exec rm -rf {} + 2>/dev/null || true \
 && du -sh . Drivers/STM32H7xx_HAL_Driver/Src

RUN cd /opt/stm32cube \
 && git clone --depth=1 --shallow-submodules --recurse-submodules \
        --branch ${STM32CUBE_G0_TAG} \
        https://github.com/STMicroelectronics/STM32CubeG0.git G0 \
 && cd G0 \
 && rm -rf Middlewares Projects Utilities Documentation _htmresc .git .gitmodules \
            Drivers/BSP \
 && find . -name ".git" -exec rm -rf {} + 2>/dev/null || true \
 && du -sh . Drivers/STM32G0xx_HAL_Driver/Src

# Make HAL roots discoverable at fixed env paths so CMakeLists can find them
ENV STM32CUBE_H7_DIR=/opt/stm32cube/H7
ENV STM32CUBE_G0_DIR=/opt/stm32cube/G0

# Tag for image identification
LABEL org.opencontainers.image.title="utat-rt-firmware-toolchain"
LABEL org.opencontainers.image.description="Gigafloss FAS firmware build toolchain (STM32 H7 + G0)"

WORKDIR /workspace
