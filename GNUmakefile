LIMINE_VERSION := v9.6.7-binary

.PHONY: all kernel user esp iso test clean
all: esp

kernel user:
	$(MAKE) -C $@ all

# A folder laid out like a boot drive. Copied to a FAT32 USB stick, it boots a UEFI PC.
esp: kernel user limine/BOOTX64.EFI disk.img
	rm -rf esp/boot
	mkdir -p esp/EFI/BOOT esp/boot
	cp limine/BOOTX64.EFI esp/EFI/BOOT/
	cp kernel/bin/scone esp/boot/
	$(MAKE) -C user install DEST=../esp

# The same thing as one file, scone.iso, for a CD, a USB stick or a virtual machine. Your disk.img isn't in it.
# If something has the old one open, that one stays and the build carries on.
iso: esp user/obj/mkiso user/obj/limine
	./user/obj/mkiso scone.iso.new limine esp/boot esp/EFI esp/limine.conf limine/limine-bios.sys
	./user/obj/limine bios-install --quiet scone.iso.new
	mv -f scone.iso.new scone.iso 2>/dev/null || \
		{ rm -f scone.iso.new; echo "scone.iso is open in another program, so it wasn't updated."; }

user/obj/mkiso: tools/mkiso.cpp
	@mkdir -p user/obj
	g++ -std=gnu++20 -O1 -Wall -Wextra $< -o $@

# Limine's own tool, which lets the ISO start from a USB stick on older PCs.
user/obj/limine: limine/BOOTX64.EFI
	@mkdir -p user/obj
	gcc -O1 -w limine/limine.c -o $@

# Your files in scone. Only made when it's missing, and `make clean` leaves it alone.
disk.img:
	@mkdir -p user/obj
	g++ -std=gnu++20 -O1 -Wall -Wextra tools/mkdisk.cpp -o user/obj/mkdisk
	./user/obj/mkdisk disk.img.new
	mv disk.img.new disk.img

limine/BOOTX64.EFI:
	git clone --depth=1 --branch=$(LIMINE_VERSION) https://github.com/limine-bootloader/limine.git limine

test:
	$(MAKE) -C user test

clean:
	$(MAKE) -C kernel clean
	$(MAKE) -C user clean
	rm -rf esp scone.iso
