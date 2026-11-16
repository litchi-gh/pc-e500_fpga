OUT ?= /tmp/pce500-fwmenu
VERILATOR ?= verilator
TOOLS ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
ROM ?= $(TOOLS)/Emulator/app/rom/PC-E500.rom
FATIMG := /tmp/pce500-fatimg/fatimg
CARD := $(OUT)/card.img
RTL := fwmenu_test_top.v ../sd/sd_model.v ../../rtl/fw/fw_soc.v \
       ../../rtl/fw/vendor/picorv32.v ../../rtl/kbd/hid_to_matrix.v \
       ../../rtl/io/rp_link.v ../../rtl/io/uart_rx.v ../../rtl/io/uart_tx.v

.PHONY: run
run: $(CARD)
	$(VERILATOR) --cc --exe --build --public-flat-rw -Wno-fatal \
	    --top-module fwmenu_test_top --Mdir $(OUT)/vl $(RTL) $(abspath tb_fwmenu.cpp)
	OUT=$(OUT) CARD_IMG=$(CARD) $(OUT)/vl/Vfwmenu_test_top

$(CARD): $(ROM)
	@mkdir -p $(OUT)/vl
	$(MAKE) -C ../../tools/fatimg
	sh ../hw/mkcard.sh $(FATIMG) "$(ROM)" $@
