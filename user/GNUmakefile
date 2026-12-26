# Every program that runs outside the kernel.
#
# Your programs need no changes here: programs/NAME.cpp, or a folder programs/NAME/
# of .cpp files, is found automatically. The system's own are listed by hand, here
# and in ../limine.conf.
SYSTEM := init console ps2 serial disk fat32 shell python
# A file you've only just created, with nothing in it, is left out.
EMPTY := $(shell find programs -maxdepth 1 -name '*.cpp' -empty)
$(foreach f,$(EMPTY),$(info Skipping user/$(f): it's empty))
YOURS := $(sort $(patsubst programs/%.cpp,%,$(filter-out $(EMPTY),$(wildcard programs/*.cpp))) \
    $(patsubst programs/%/,%,$(filter %/,$(wildcard programs/*/))))
PROGRAMS := $(SYSTEM) $(YOURS)

$(foreach p,$(YOURS),$(if $(filter $(p),$(SYSTEM)),$(error programs/$(p): that name is taken by the system)))
$(foreach p,$(YOURS),$(if $(shell expr length "$(p)" \> 15 | grep 1),$(error programs/$(p): names can be at most 15 letters)))
$(foreach p,$(YOURS),$(eval $(p)_SRC := $(wildcard programs/$(p).cpp programs/$(p)/*.cpp)))

init_SRC    := servers/init.cpp
console_SRC := servers/console.cpp
ps2_SRC     := servers/ps2.cpp
serial_SRC  := servers/serial.cpp
disk_SRC    := servers/disk.cpp
fat32_SRC   := $(wildcard servers/fat32/*.cpp)
shell_SRC   := $(wildcard shell/*.cpp commands/*.cpp)
python_SRC  := $(wildcard python/*.cpp)

shell_OBJ := obj/program_list.o

LIB := $(patsubst %.cpp,obj/%.o,$(wildcard lib/*.cpp)) obj/klib.o obj/scripts.o obj/fontfiles.o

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

# Tells the shell which of your programs exist.
obj/program_list.cpp: FORCE
	@mkdir -p obj
	@{ echo 'extern const char *const program_list[];'; \
	  echo 'const char *const program_list[] = {$(patsubst %,"%"$(comma),$(filter-out _%,$(YOURS))) nullptr};'; } > $@.new
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@

obj/program_list.o: obj/program_list.cpp
	g++ $(CXXFLAGS) -c $< -o $@

# Copies the programs to a boot folder, and adds yours to its limine.conf.
.PHONY: install
install: all
	cp $(PROGRAMS:%=bin/%) $(DEST)/boot/
	cp ../limine.conf $(DEST)/
	for p in $(YOURS); do echo "    module_path: boot():/boot/$$p"; done >> $(DEST)/limine.conf

obj/fontfiles.o: lib/fontfiles.S $(wildcard fonts/*.ttf)
	@mkdir -p obj
	g++ -c $< -o $@

# Every scripts/*.py becomes an entry in the .scripts table (struct Script).
# scripts.S is only rewritten when the list of scripts changes.
SCRIPTS := $(sort $(wildcard scripts/*.py))
obj/scripts.S: FORCE
	@mkdir -p obj
	@{ for f in $(SCRIPTS); do n=$$(basename $$f .py); \
	  printf '.section .rodata\nn_%s: .asciz "%s"\ns_%s: .incbin "%s"\ne_%s: .byte 0\n' $$n $$n $$n $$f $$n; \
	  printf '.section .scripts,"a"\n.quad n_%s, s_%s, e_%s\n' $$n $$n $$n; done; \
	  echo '.section .note.GNU-stack,"",@progbits'; } > $@.new
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@

obj/scripts.o: obj/scripts.S $(SCRIPTS)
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
