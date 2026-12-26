# Every program that runs outside the kernel.
#
# Your apps need no changes here: every folder in apps/ with an app.json is found
# automatically, by ../tools/apps.cpp. The system's own programs are listed by hand,
# here and in ../limine.conf.
SYSTEM := init console ps2 serial disk fat32 shell python

ifneq ($(MAKECMDGOALS),clean)
# These run before anything else, as what there is to build depends on them.
TOOL := $(shell mkdir -p obj; [ obj/apps.tool -nt ../tools/apps.cpp ] || g++ -std=gnu++20 -O1 -Wall -Wextra ../tools/apps.cpp -o obj/apps.tool 1>&2)
ifneq ($(.SHELLSTATUS),0)
$(error Couldn't build tools/apps.cpp)
endif
APPS := $(shell ./obj/apps.tool $(SYSTEM) 1>&2)
ifneq ($(.SHELLSTATUS),0)
$(error See the message above)
endif
include obj/apps.mk
endif
PROGRAMS := $(SYSTEM) $(CPP_APPS)

init_SRC    := servers/init.cpp
console_SRC := $(wildcard servers/console/*.cpp)
ps2_SRC     := servers/ps2.cpp
serial_SRC  := servers/serial.cpp
disk_SRC    := servers/disk.cpp
fat32_SRC   := $(wildcard servers/fat32/*.cpp)
shell_SRC   := $(wildcard shell/*.cpp commands/*.cpp)
python_SRC  := $(wildcard python/*.cpp)

python_OBJ  := obj/python.o

LIB := $(patsubst %.cpp,obj/%.o,$(wildcard lib/*.cpp)) obj/klib.o obj/apps.o obj/fontfiles.o

CXXFLAGS := -g -O2 -pipe -Wall -Wextra -std=gnu++20 -ffreestanding -fno-stack-protector \
    -fno-PIC -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -march=x86-64 \
    -fno-threadsafe-statics -fno-use-cxa-atexit -MMD -MP -Ilib -Ishell -I../shared
comma := ,
LDFLAGS := -m elf_x86_64 -nostdlib -static -z max-page-size=0x1000 --gc-sections -T linker.ld

.PHONY: all clean test FORCE
.SECONDARY:
all: $(PROGRAMS:%=bin/%)

# obj/NAME.list only changes when a program gains or loses a file, which is what
# makes deleting a command take effect.
define program
obj/$(1).list: FORCE
	@mkdir -p obj
	@echo '$($(1)_SRC)' | cmp -s - $$@ || echo '$($(1)_SRC)' > $$@

# So that files in subfolders can include the app's own headers.
obj/apps/$(1)/%.o: CXXFLAGS += -Iapps/$(1)

bin/$(1): linker.ld obj/$(1).list $(LIB) $(patsubst %.cpp,obj/%.o,$($(1)_SRC)) $($(1)_OBJ)
	@mkdir -p bin
	ld $(LDFLAGS) $$(filter %.o,$$^) -o $$@
endef
$(foreach p,$(PROGRAMS),$(eval $(call program,$(p))))

obj/%.o: %.cpp
	@mkdir -p $(dir $@)
	g++ $(CXXFLAGS) -c $< -o $@

obj/klib.o: ../shared/klib.cpp
	@mkdir -p $(dir $@)
	g++ $(CXXFLAGS) -c $< -o $@

# The list of apps, for installed_apps in lib/scone.h.
obj/apps.o: obj/apps.cpp
	g++ $(CXXFLAGS) -c $< -o $@

obj/python.o: obj/python.S $(PYTHON_FILES)
	g++ -c $< -o $@

obj/apps/%.files.o: obj/apps/%.S
	g++ -c $< -o $@

# Copies the programs to a boot folder, and adds the C++ apps to its limine.conf.
.PHONY: install
install: all
	cp $(PROGRAMS:%=bin/%) $(DEST)/boot/
	cp ../limine.conf $(DEST)/
	for p in $(CPP_APPS); do echo "    module_path: boot():/boot/$$p"; done >> $(DEST)/limine.conf

obj/fontfiles.o: lib/fontfiles.S $(wildcard fonts/*.ttf)
	@mkdir -p obj
	g++ -c $< -o $@

# Runs the Python interpreter on Linux and compares it with real Python.
TEST_SRC := tests/host.cpp $(filter-out python/main.cpp,$(python_SRC))
TEST_OBJ := $(patsubst %.cpp,obj/test/%.o,$(TEST_SRC)) obj/test/klib.o
TEST_FLAGS := -std=gnu++20 -g -O1 -Wall -Wextra -fsanitize=address,undefined -fno-exceptions -MMD -MP \
    -Ilib -Ipython -I../shared

obj/test/%.o: %.cpp
	@mkdir -p $(dir $@)
	g++ $(TEST_FLAGS) -c $< -o $@

obj/test/klib.o: ../shared/klib.cpp
	@mkdir -p $(dir $@)
	g++ $(TEST_FLAGS) -c $< -o $@

obj/test/host: $(TEST_OBJ)
	g++ $(TEST_FLAGS) $^ -o $@

# Random operations on a FAT32 disk, compared with what should have happened.
obj/test/fat32: tests/fat32.cpp servers/fat32/fat32.cpp servers/fat32/fat32.h ../shared/abi.h obj/test/klib.o
	g++ $(TEST_FLAGS) $(filter %.cpp %.o,$^) -o $@

obj/test/mkdisk: ../tools/mkdisk.cpp
	@mkdir -p obj/test
	g++ -std=gnu++20 -O1 -Wall -Wextra $< -o $@

test: obj/test/host obj/test/fat32 obj/test/mkdisk
	sh tests/run.sh

-include $(shell find obj -name '*.d' 2>/dev/null)

clean:
	rm -rf bin obj
