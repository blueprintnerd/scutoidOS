LIMINE_VERSION := v9.6.7-binary

.PHONY: all kernel user esp test clean
all: esp

kernel user:
	$(MAKE) -C $@ all

# A folder laid out like a boot drive. Copied to a FAT32 USB stick, it boots a UEFI PC.
esp: kernel user limine/BOOTX64.EFI
	rm -rf esp/boot
	mkdir -p esp/EFI/BOOT esp/boot
	cp limine/BOOTX64.EFI esp/EFI/BOOT/
	cp kernel/bin/scone esp/boot/
	$(MAKE) -C user install DEST=../esp

limine/BOOTX64.EFI:
	git clone --depth=1 --branch=$(LIMINE_VERSION) https://github.com/limine-bootloader/limine.git limine

test:
	$(MAKE) -C user test

clean:
	$(MAKE) -C kernel clean
	$(MAKE) -C user clean
	rm -rf esp
