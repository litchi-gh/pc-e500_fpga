OUT ?= /tmp/pce500-indicators
VERILATOR ?= verilator
.PHONY: run
run:
	$(VERILATOR) --cc --exe --build --top-module lcd_indicators --Mdir $(OUT) \
	    ../../rtl/lcd/lcd_indicators.v $(abspath tb_indicators.cpp)
	$(OUT)/Vlcd_indicators
