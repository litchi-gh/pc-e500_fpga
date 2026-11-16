# SoC 全体で実 ROM をブートさせ、ゴールデンモデルと突き合わせる。
#   cd sim/soc && make run

TOOLS  ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
ROM    ?= $(TOOLS)/Emulator/app/rom/PC-E500.rom
OUT    ?= /tmp/pce500-soc
VL_DIR := $(OUT)/vl
STEPS  ?= 1000000

VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
RTL := ../../rtl/soc/pce500_soc.v ../../rtl/cpu/sc62015_cpu.v \
       ../../rtl/bus/membus.v ../../rtl/mem/iram.v \
       ../../rtl/lcd/lcd_top.v ../../rtl/lcd/lcd_ctrl.v \
       ../../rtl/lcd/lcd_vram.v ../../rtl/lcd/lcd_pixel.v

SRCS := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp tb_soc.cpp
CXXFLAGS := -std=c++17 -O2 -I$(NATIVE) -I../cpu/golden/winshim -D__declspec\(a\)= \
            -Wno-multichar -I$(VL_DIR) -I$(VERILATOR_ROOT)/include -I$(VERILATOR_ROOT)/include/vltstd
VLLIB    := $(VL_DIR)/Vpce500_soc__ALL.a

.PHONY: all run clean
all: $(OUT)/tb_soc

$(VLLIB): $(RTL)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) --cc --build --public-flat-rw -Wno-UNUSEDSIGNAL -Wno-DECLFILENAME \
	    -Wno-UNUSEDPARAM --top-module pce500_soc --Mdir $(VL_DIR) $(RTL)

$(OUT)/tb_soc: $(SRCS) $(VLLIB)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(SRCS) $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp $(VLLIB) -pthread -o $@

run: $(OUT)/tb_soc
	$(OUT)/tb_soc "$(ROM)" $(STEPS)

clean:
	rm -rf $(OUT)
