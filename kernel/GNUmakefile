OUTPUT := bin/scone

CXX := g++
LD := ld

CXXFLAGS := -g -O2 -pipe -Wall -Wextra -std=gnu++20 \
    -ffreestanding \
    -fno-stack-protector \
    -fno-stack-check \
    -fno-lto \
    -fno-PIC \
    -fno-exceptions \
    -fno-rtti \
    -ffunction-sections \
    -fdata-sections \
    -m64 \
    -march=x86-64 \
    -mabi=sysv \
    -mno-80387 \
    -mno-mmx \
    -mno-sse \
    -mno-sse2 \
    -mno-red-zone \
    -mcmodel=kernel \
    -fno-threadsafe-statics \
    -MMD -MP \
    -Isrc -I../shared

LDFLAGS := -m elf_x86_64 \
    -nostdlib \
    -static \
    -z max-page-size=0x1000 \
    --gc-sections \
    -T linker.ld

CXXFILES := $(shell find src -type f -name '*.cpp')
OBJ := $(patsubst src/%.cpp,obj/%.cpp.o,$(CXXFILES)) obj/klib.o obj/entry.o

.PHONY: all clean
all: $(OUTPUT)

$(OUTPUT): linker.ld $(OBJ)
	mkdir -p $(dir $@)
	$(LD) $(LDFLAGS) $(OBJ) -o $@

obj/%.cpp.o: src/%.cpp
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

obj/klib.o: ../shared/klib.cpp
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

obj/entry.o: src/entry.S
	mkdir -p $(dir $@)
	$(CXX) -c $< -o $@

-include $(OBJ:.o=.d)

clean:
	rm -rf bin obj
