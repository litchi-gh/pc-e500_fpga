# LCD コントローラの突き合わせ
#   cd sim/lcd && make run

TOOLS  ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
OUT    ?= /tmp/pce500-lcd
VL_DIR := $(OUT)/vl
SEED   ?= 1
COUNT  ?= 20000

VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
RTL            := ../../rtl/lcd/lcd_top.v ../../rtl/lcd/lcd_ctrl.v \
                  ../../rtl/lcd/lcd_vram.v ../../rtl/lcd/lcd_pixel.v

SRCS := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp tb_lcd.cpp
CXXFLAGS := -std=c++17 -O2 -I$(NATIVE) -I../cpu/golden/winshim -D__declspec\(a\)= \
            -Wno-multichar -I$(VL_DIR) -I$(VERILATOR_ROOT)/include -I$(VERILATOR_ROOT)/include/vltstd
VLLIB    := $(VL_DIR)/Vlcd_top__ALL.a

.PHONY: all run clean
all: $(OUT)/tb_lcd

$(VLLIB): $(RTL)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) --cc --build --public-flat-rw -Wno-UNUSEDSIGNAL -Wno-DECLFILENAME \
	    --top-module lcd_top --Mdir $(VL_DIR) $(RTL)

$(OUT)/tb_lcd: $(SRCS) $(VLLIB)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(SRCS) $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp $(VLLIB) -pthread -o $@

run: $(OUT)/tb_lcd
	$(OUT)/tb_lcd $(SEED) $(COUNT)

clean:
	rm -rf $(OUT)
