################################################################################
# roOs Makefile
#
# Created: 29/03/2023
#
# Author: Alexy Torres Aurora Dugo
#
# Run make file, used to build the final kernel image and run it on QEMU or
# virtualbox.
################################################################################

QEMUOPTS = -cpu host,+invtsc,migratable=no,vmware-cpuid-freq=on --enable-kvm -rtc base=localtime -m 1024M  \
			-smp 4 -serial stdio -machine q35 \
			-drive if=none,format=raw,file=../Peripherals/hddmbr.img,id=disk0 \
			-drive if=none,format=raw,file=../Peripherals/hddgpt.img,id=disk1 \
			-device ahci,id=ahci0 \
			-device ide-hd,bus=ahci0.0,drive=disk0 \
			-device ide-hd,bus=ahci0.1,drive=disk1 \
			-drive if=none,id=stick,format=raw,file=../Peripherals/usb.img \
			-device nec-usb-xhci,id=xhci \
			-device usb-storage,bus=xhci.0,drive=stick \
			-netdev tap,id=net0,ifname=tap0,script=no,downscript=no \
			-device e1000e,netdev=net0,id=nic0 \
			-mem-prealloc \
			-object memory-backend-ram,id=mem,size=1G,prealloc=on \
			-vga std -display gtk,gl=on -global VGA.vgamem_mb=64


QEMUOPTSTEST = -cpu EPYC -rtc base=localtime -m 1024M \
			-smp 4 -serial stdio -machine q35 \
			-drive if=none,format=raw,file=../Peripherals/hddmbr.img,id=disk0 \
			-drive if=none,format=raw,file=../Peripherals/hddgpt.img,id=disk1 \
			-device ahci,id=ahci0 \
			-device ide-hd,bus=ahci0.0,drive=disk0 \
			-device ide-hd,bus=ahci0.1,drive=disk1 \
			-drive if=none,id=stick,format=raw,file=../Peripherals/usb.img \
			-device nec-usb-xhci,id=xhci \
			-device usb-storage,bus=xhci.0,drive=stick

#-d int,cpu_reset,guest_errors,unimp,invalid_mem,tid -D outlog%d.txt

QEMU = qemu-system-x86_64

######################### Qemu options
pre-run:
	@echo "\e[1m\e[34m\n#-------------------------------------------------------------------------------\e[22m\e[39m"
	@echo "\e[1m\e[34m| Preparing run for target $(target)\e[22m\e[39m"
	@echo "\e[1m\e[34m#-------------------------------------------------------------------------------\n\e[22m\e[39m"
	@rm -rf ./$(KERNEL_BUILD_DIR)/GRUB
	@$(RM) -f ./$(KERNEL_BUILD_DIR)/$(KERNEL)_boot.iso
	@cp -R Config/arch/x86_64/GRUB ./$(KERNEL_BUILD_DIR)/
	@cp ./$(KERNEL_BUILD_DIR)/$(KERNEL).elf ./$(KERNEL_BUILD_DIR)/GRUB/boot/
	@grub-mkrescue -d ../Tools/i386-pc -o ./$(KERNEL_BUILD_DIR)/$(KERNEL)_boot.iso ./$(KERNEL_BUILD_DIR)/GRUB 2>&1 /dev/null

run: pre-run
	@echo "\e[1m\e[94m=== Running on Qemu\e[22m\e[39m"
	$(QEMU) $(QEMUOPTS) -boot d -cdrom ./$(KERNEL_BUILD_DIR)/$(KERNEL)_boot.iso -monitor telnet:127.0.0.1:55550,server,nowait

qemu-test-mode: pre-run
	@echo "\e[1m\e[94m=== Running on Qemu TEST MODE\e[22m\e[39m"
	@$(QEMU) $(QEMUOPTSTEST) -boot d -cdrom ./$(KERNEL_BUILD_DIR)/$(KERNEL)_boot.iso -nographic -monitor none

debug: pre-run
	@echo "\e[1m\e[94m=== Running on Qemu DEBUG MODE\e[22m\e[39m"
	@$(QEMU) $(QEMUOPTS) -boot d -cdrom ./$(KERNEL_BUILD_DIR)/$(KERNEL)_boot.iso -S -monitor telnet:127.0.0.1:55550,server,nowait -gdb tcp::1234
