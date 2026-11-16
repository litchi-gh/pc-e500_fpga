# 実 ROM ブートの突き合わせ。
#   cd sim/cpu/boot && make run

TOOLS  ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
ROM    ?= $(TOOLS)/Emulator/app/rom/PC-E500.rom
OUT    ?= /tmp/pce500-boot
VL_DIR := $(OUT)/vl
STEPS  ?= 2000000

VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
RTL            := ../../../rtl/cpu/sc62015_cpu.v

SRCS := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp tb_boot.cpp
CXXFLAGS := -std=c++17 -O2 -I$(NATIVE) -I../golden/winshim -D__declspec\(a\)= \
            -Wno-multichar -I$(VL_DIR) -I$(VERILATOR_ROOT)/include -I$(VERILATOR_ROOT)/include/vltstd
VLLIB    := $(VL_DIR)/Vsc62015_cpu__ALL.a

.PHONY: all run clean
all: $(OUT)/tb_boot

$(VLLIB): $(RTL)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) --cc --build --public-flat-rw -Wno-UNUSEDSIGNAL -Wno-DECLFILENAME \
	    --top-module sc62015_cpu --Mdir $(VL_DIR) $(RTL)

$(OUT)/tb_boot: $(SRCS) $(VLLIB)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(SRCS) $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp $(VLLIB) -pthread -o $@

run: $(OUT)/tb_boot
	$(OUT)/tb_boot "$(ROM)" $(STEPS)

clean:
	rm -rf $(OUT)
