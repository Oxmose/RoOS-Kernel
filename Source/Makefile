################################################################################
# roOs Makefile
#
# Created: 29/03/2023
#
# Author: Alexy Torres Aurora Dugo
#
# Main makefile. This makefile will proceed to compile all required modules
# and configurations.
# Once compiled it will produce the final binary file for the desired
# architecture
################################################################################

CPU_ARCH_LIST= x86_64
TARGET_LIST= x86_64
KERNEL_SRC_DIR= ./Kernel
USER_SRC_DIR = ./User
CONFIG_DIR= ./Config

KERNEL_ARTIFACTS_DIR = Kernel/ARTIFACTS
KERNEL_BUILD_DIR = build/kernel
USER_BUILD_DIR = build/user

KERNEL = roOs

.PHONY: all init build_modules build_modules_start build_kernel_arch build_kernel_libs \
	build_kernel_core build_kernel_time build_kernel_io build_kernel_net \
	build_kernel_fs build_kernel_user build_kernel_tests build_user_modules \
	build_initrd build_kernel clean run debug qemu-test-mode
all: build_kernel

init:
ifeq ($(target), x86_64)
	$(CONFIG_DIR)/arch/x86_64/init_build.sh
else
	@echo "\e[1m\e[31m\n=== ERROR: Unknown target $(target)\e[22m\e[39m"
	@echo "Available targets: $(TARGET_LIST)\n"
	@exit 1
endif

build_modules: build_modules_start build_kernel_arch build_kernel_libs build_kernel_core \
	build_kernel_time build_kernel_io build_kernel_net build_kernel_fs \
	build_kernel_user
ifeq ($(TESTS), TRUE)
build_modules: build_kernel_tests
endif
build_modules_start: | init
	@echo "\e[1m\e[34m\n#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Building kernel modules for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

ifeq ($(target), x86_64)
build_kernel_arch: | init build_modules_start
	@$(MAKE) -C $(KERNEL_SRC_DIR)/arch target_board=x86 target_cpu=x86_64
else
build_kernel_arch: | init build_modules_start
	@echo "\e[1m\e[31m\n=== ERROR: Unknown target $(target)\e[22m\e[39m"
	@echo "Available targets: $(TARGET_LIST)\n"
	@exit 1
endif

build_kernel_libs build_kernel_core build_kernel_time build_kernel_io \
build_kernel_net build_kernel_fs build_kernel_user: | init build_modules_start

build_kernel_libs:
	@$(MAKE) -C $(KERNEL_SRC_DIR)/libs

build_kernel_core:
	@$(MAKE) -C $(KERNEL_SRC_DIR)/core

build_kernel_time:
	@$(MAKE) -C $(KERNEL_SRC_DIR)/time

build_kernel_io:
	@$(MAKE) -C $(KERNEL_SRC_DIR)/io

build_kernel_net:
	@$(MAKE) -C $(KERNEL_SRC_DIR)/net

build_kernel_fs:
	@$(MAKE) -C $(KERNEL_SRC_DIR)/fs

build_kernel_user:
	@$(MAKE) -C $(KERNEL_SRC_DIR)/user

build_kernel_tests: | init build_modules_start
	@$(MAKE) -C $(KERNEL_SRC_DIR)/tests target=$(target)

build_modules:
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Generated kernel modules for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

####################################
# Build Kernel and integrated initrd
####################################

build_user_modules: | init
	@echo "\e[1m\e[34m\n#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Building user modules for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

	@$(MAKE) -C $(USER_SRC_DIR)/libs target_cpu=$(target)

	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Generated user modules for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"


build_initrd: build_user_modules
	@echo "\e[1m\e[34m\n#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Building kernel integrated initrd for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

	@$(MAKE) -C $(USER_SRC_DIR)/initrd target_cpu=$(target)

	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Generated kernel integrated initrd for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

build_kernel: build_initrd build_modules
	@echo "\e[1m\e[34m\n#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Building kernel for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

	@cp -r $(USER_SRC_DIR)/ARTIFACTS/initrd/* $(KERNEL_SRC_DIR)/ARTIFACTS
	@$(MAKE) -C $(KERNEL_SRC_DIR)/ARTIFACTS KERNEL_NAME=$(KERNEL) BUILD_DIR=$(KERNEL_BUILD_DIR)

	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Generated kernel for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

####################################
# Build rootfs and user apps
####################################

clean:

# Dummy settings
	@mkdir -p $(KERNEL_SRC_DIR)/ARTIFACTS
	@touch $(KERNEL_SRC_DIR)/ARTIFACTS/settings.mk
	@mkdir -p $(USER_SRC_DIR)/ARTIFACTS
	@touch $(USER_SRC_DIR)/ARTIFACTS/settings.mk

# Clean modules
ifeq ($(target), x86_64)
	@$(MAKE) -C $(KERNEL_SRC_DIR)/arch target_board=x86 target_cpu=x86_64 clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/tests target=x86_64 clean
else
	@$(MAKE) -C $(KERNEL_SRC_DIR)/arch target_board=x86 target_cpu=x86_64 clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/tests target=x86_64 clean
endif

	@$(MAKE) -C $(KERNEL_SRC_DIR)/libs clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/core clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/time clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/io clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/net clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/fs clean
	@$(MAKE) -C $(KERNEL_SRC_DIR)/user clean

	@$(MAKE) -C $(USER_SRC_DIR)/initrd clean
	@$(MAKE) -C $(USER_SRC_DIR)/libs clean

	@rm -rf Kernel/ARTIFACTS
	@rm -rf User/ARTIFACTS

	@echo "\e[1m\e[34m\n#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Cleaned kernel \e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"

run:
	@$(MAKE) run -f $(CONFIG_DIR)/arch/$(target)/makerun.mk KERNEL_BUILD_DIR=$(KERNEL_ARTIFACTS_DIR)/$(KERNEL_BUILD_DIR) KERNEL=$(KERNEL)

debug:
	@$(MAKE) debug -f $(CONFIG_DIR)/arch/$(target)/makerun.mk KERNEL_BUILD_DIR=$(KERNEL_ARTIFACTS_DIR)/$(KERNEL_BUILD_DIR) KERNEL=$(KERNEL)

qemu-test-mode:
	@$(MAKE) qemu-test-mode -f $(CONFIG_DIR)/arch/$(target)/makerun.mk KERNEL_BUILD_DIR=$(KERNEL_ARTIFACTS_DIR)/$(KERNEL_BUILD_DIR) KERNEL=$(KERNEL)