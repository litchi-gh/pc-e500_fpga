# OLED（SSD1322）へ送る内容の確認
#   cd sim/oled && make run
OUT    ?= /tmp/pce500-oled
VL_DIR := $(OUT)/vl
VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
RTL := oled_test_top.v ssd1322_model.v ../../rtl/lcd/ssd1322_drv.v ../../rtl/lcd/lcd_indicators.v

.PHONY: all run clean
all: $(OUT)/tb_oled

$(OUT)/tb_oled: tb_oled.cpp $(RTL)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) --cc --build --public-flat-rw -Wno-fatal \
	    --top-module oled_test_top --Mdir $(VL_DIR) $(RTL)
	$(CXX) -std=c++17 -O2 -I$(VL_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd tb_oled.cpp \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VL_DIR)/Voled_test_top__ALL.a -pthread -o $@

run: $(OUT)/tb_oled
	$(OUT)/tb_oled

clean:
	rm -rf $(OUT)
