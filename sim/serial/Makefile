OUT ?= /tmp/pce500-serial
VERILATOR ?= verilator

.PHONY: run
run:
	$(VERILATOR) --cc --exe --build --public-flat-rw --top-module serial_keys \
	    -GCLK_HZ=1000 --Mdir $(OUT) ../../rtl/kbd/serial_keys.v $(abspath tb_serial.cpp)
	$(OUT)/Vserial_keys
