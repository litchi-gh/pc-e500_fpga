# HID の用途コード → キー行列の対応を確かめる
#   cd sim/hid && make run
OUT    ?= /tmp/pce500-hid
VL_DIR := $(OUT)/vl
VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
RTL := ../../rtl/kbd/hid_to_matrix.v ../../rtl/kbd/key_matrix.v hid_test_top.v
TOOLS ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
ROM ?= $(TOOLS)/Emulator/app/rom/PC-E500.rom
GOLD := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp

.PHONY: all run clean
all: $(OUT)/tb_hid

$(OUT)/tb_hid: tb_hid.cpp $(RTL)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) --cc --build --public-flat-rw -Wno-UNUSEDSIGNAL -Wno-DECLFILENAME \
	    -Wno-UNUSEDPARAM --top-module hid_test_top --Mdir $(VL_DIR) $(RTL)
	$(CXX) -std=c++17 -O2 -I$(VL_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd tb_hid.cpp \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VL_DIR)/Vhid_test_top__ALL.a -pthread -o $@

run: $(OUT)/tb_hid
	$(OUT)/tb_hid

.PHONY: run-rom
run-rom: $(OUT)/tb_hid
	$(CXX) -std=c++17 -O2 -I$(VL_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd -I$(NATIVE) -I../cpu/golden/winshim \
	    -D__declspec\(a\)= -Wno-multichar tb_hid_rom.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VL_DIR)/Vhid_test_top__ALL.a -pthread -o $(OUT)/tb_hid_rom
	$(OUT)/tb_hid_rom "$(ROM)"

clean:
	rm -rf $(OUT)
