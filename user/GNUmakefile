# Every program that runs outside the kernel.
#
# Your apps need no changes here: every folder in apps/ with an app.json is found
# automatically, by ../tools/apps.cpp. The system's own programs are listed by hand,
# here and in ../limine.conf.
#
# An app that can't be built is left out, and everything else carries on without it.
SYSTEM := init console ps2 serial disk fat32 shell python

ifneq ($(MAKECMDGOALS),clean)
ifeq ($(ready),)
# These run before anything else, as what there is to build depends on them.
TOOL := $(shell mkdir -p obj; [ obj/apps.tool -nt ../tools/apps.cpp ] || g++ -std=gnu++20 -O1 -Wall -Wextra ../tools/apps.cpp -o obj/apps.tool 1>&2)
ifneq ($(.SHELLSTATUS),0)
$(error Couldn't build tools/apps.cpp)
endif
APPS := $(shell ./obj/apps.tool $(SYSTEM) 1>&2)
ifneq ($(.SHELLSTATUS),0)
$(error tools/apps.cpp stopped)
endif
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

LIB := $(patsubst %.cpp,obj/%.o,$(wildcard lib/*.cpp)) obj/klib.o obj/apps.o obj/icons.o obj/fontfiles.o
# printf, fopen and so on, for apps that use them. Being an archive, only what's used goes in.
LIBC := $(patsubst %.cpp,obj/%.o,$(wildcard libc/*.cpp))

FLAGS := -g -O2 -pipe -Wall -Wextra -ffreestanding -fno-stack-protector -fno-PIC \
    -ffunction-sections -fdata-sections -march=x86-64 -MMD -MP
CXXFLAGS := $(FLAGS) -std=gnu++20 -fno-exceptions -fno-rtti \
    -fno-threadsafe-statics -fno-use-cxa-atexit -Ilib -Ishell -I../shared
# C gets our headers and the compiler's own, but not Linux's.
CFLAGS := $(FLAGS) -std=gnu17 -nostdinc -Ilibc/include -isystem $(shell gcc -print-file-name=include)
comma := ,
LDFLAGS := -m elf_x86_64 -nostdlib -static -z max-page-size=0x1000 --gc-sections -T linker.ld

.PHONY: all programs try clean test FORCE
.SECONDARY:
# If anything goes wrong, or an app did last time, build the apps one by one to find out which can't be. What the
# compiler said about those is kept in obj/failed/, and then ../tools/apps.cpp leaves them out of the lists.
all:
	@if [ -z "$(FAILED)" ] && $(MAKE) ready=1 programs > obj/build.log 2>&1; then cat obj/build.log >&2; \
	else $(MAKE) ready=1 try && $(MAKE) ready= programs; fi
	@cat obj/left_out.txt >&2

programs: $(PROGRAMS:%=bin/%)

# If it's one of these that can't be built, that's not the apps' fault.
try: $(LIB) obj/libc.a
	@mkdir -p obj/failed
	@$(if $(ALL_CPP_APPS),$(MAKE) $(ALL_CPP_APPS:%=try-%))

try-%:
	@if LC_ALL=C $(MAKE) -k bin/$* > obj/try-$*.log 2>&1; then rm -f obj/failed/$*; cat obj/try-$*.log >&2; \
	else grep -v '^make' obj/try-$*.log >&2; cp obj/try-$*.log obj/failed/$*; rm -f bin/$*; fi
	@rm -f obj/try-$*.log

# obj/NAME.list only changes when a program gains or loses a file, which is what
# makes deleting a command take effect.
define program
obj/$(1).list: FORCE
	@mkdir -p obj
	@echo '$($(1)_SRC)' | cmp -s - $$@ || echo '$($(1)_SRC)' > $$@

# So that files in subfolders can include the app's own headers.
obj/apps/$(1)/%.o: CXXFLAGS += -Ilibc/include -Iapps/$(1) $($(1)_FLAGS)
obj/apps/$(1)/%.o: CFLAGS += -Iapps/$(1) $($(1)_FLAGS)
$(if $($(1)_FLAGS),$(patsubst %,obj/%.o,$(basename $($(1)_SRC))): apps/$(1)/app.json)

bin/$(1): linker.ld obj/$(1).list $(LIB) obj/libc.a $(patsubst %,obj/%.o,$(basename $($(1)_SRC))) $($(1)_OBJ)
	@mkdir -p bin
	ld $(LDFLAGS) $$(filter %.o,$$^) obj/libc.a -o $$@
endef
$(foreach p,$(SYSTEM) $(ALL_CPP_APPS),$(eval $(call program,$(p))))

obj/%.o: %.cpp
	@mkdir -p $(dir $@)
	g++ $(CXXFLAGS) -c $< -o $@

obj/%.o: %.c
	@mkdir -p $(dir $@)
	gcc $(CFLAGS) -c $< -o $@

obj/libc/%.o: CXXFLAGS += -Ilibc/include
obj/libc.a: $(LIBC)
	ar rcs $@ $^

obj/klib.o: ../shared/klib.cpp
	@mkdir -p $(dir $@)
	g++ $(CXXFLAGS) -c $< -o $@

# The list of apps, for installed_apps in lib/scone.h.
obj/apps.o: obj/apps.cpp
	g++ $(CXXFLAGS) -c $< -o $@

obj/python.o: obj/python.S $(PYTHON_FILES)
	g++ -c $< -o $@

obj/icons.o: obj/icons.S $(ICON_FILES)
	g++ -c $< -o $@

obj/apps/%.files.o: obj/apps/%.S
	g++ -c $< -o $@

# Copies the programs to a boot folder, and adds the C++ apps to its limine.conf. Run `all` first.
.PHONY: install
install:
	cp $(PROGRAMS:%=bin/%) $(DEST)/boot/
	cp ../limine.conf $(DEST)/
	for p in $(CPP_APPS); do echo "    module_path: boot():/boot/$$p"; done >> $(DEST)/limine.conf

obj/fontfiles.o: lib/fontfiles.S $(wildcard fonts/*.ttf)
	@mkdir -p obj
	g++ -c $< -o $@

# Runs the Python interpreter on Linux and compares it with real Python.
TEST_SRC := tests/host.cpp lib/images.cpp $(filter-out python/main.cpp,$(python_SRC))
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
