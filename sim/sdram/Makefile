# SDRAM コントローラの確認
#   cd sim/sdram && make run
OUT    ?= /tmp/pce500-sdram
VL_DIR := $(OUT)/vl
COUNT  ?= 2000
VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
RTL := sdram_test_top.v sdram_model.v ../../rtl/mem/sdram_ctrl.v

.PHONY: all run clean
all: $(OUT)/tb_sdram

$(OUT)/tb_sdram: tb_sdram.cpp $(RTL)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) --cc --build -Wno-UNUSEDSIGNAL -Wno-DECLFILENAME -Wno-UNUSEDPARAM \
	    --top-module sdram_test_top --Mdir $(VL_DIR) $(RTL)
	$(CXX) -std=c++17 -O2 -I$(VL_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd tb_sdram.cpp \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VL_DIR)/Vsdram_test_top__ALL.a -pthread -o $@

run: $(OUT)/tb_sdram
	$(OUT)/tb_sdram $(COUNT)

clean:
	rm -rf $(OUT)
