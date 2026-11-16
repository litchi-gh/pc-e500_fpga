OUT ?= /tmp/pce500-uart
VERILATOR ?= verilator

.PHONY: run run-link run-console
run: run-link run-console

run-link:
	@mkdir -p $(OUT)/link
	$(VERILATOR) --cc --exe --build --top-module uart_rx \
	    -GCLK_HZ=24000000 -GBAUD=1000000 -CFLAGS -DTEST_BAUD=1000000 \
	    --Mdir $(OUT)/link ../../rtl/io/uart_rx.v $(abspath tb_uart.cpp)
	$(OUT)/link/Vuart_rx

run-console:
	@mkdir -p $(OUT)/console
	$(VERILATOR) --cc --exe --build --top-module uart_rx \
	    -GCLK_HZ=24000000 -GBAUD=115200 -CFLAGS -DTEST_BAUD=115200 \
	    --Mdir $(OUT)/console ../../rtl/io/uart_rx.v $(abspath tb_uart.cpp)
	$(OUT)/console/Vuart_rx
