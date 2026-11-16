# 実機の中身をまるごと動かす確認
#   cd sim/hw && make run
#   cd sim/hw && make run ROM=.../PC-E650.rom
# SD カードは ROM から作った FAT32 イメージ（mkcard.sh）。ファームウェアは ../../fw の hex。
TOOLS  ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
ROM    ?= $(TOOLS)/Emulator/app/rom/PC-E500.rom
GOLD   := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp
GOLDFL := -I$(NATIVE) -I../cpu/golden/winshim -D__declspec\(a\)= -Wno-multichar
INSTR  ?= 400000
TEXT   ?= 111
OUT    ?= /tmp/pce500-hw
KEY_EXE ?= $(OUT)/tb_key
BEEP_EXE ?= $(OUT)/tb_beep
CE_EXE ?= $(OUT)/tb_ce140f
BEEP_TEXT ?= BEEP 1,100,20
VL_DIR := $(OUT)/vl
VK_DIR := $(OUT)/vlkey
FATIMG := /tmp/pce500-fatimg/fatimg
CARD   := $(OUT)/card-$(notdir $(ROM)).img
FWHEX  := ../../fw/fw_ram_b0.hex ../../fw/fw_ram_b1.hex ../../fw/fw_ram_b2.hex ../../fw/fw_ram_b3.hex
VLFLAGS := --cc --build --public-flat-rw -Wno-UNUSEDSIGNAL -Wno-DECLFILENAME \
           -Wno-UNUSEDPARAM -Wno-MULTIDRIVEN -Wno-WIDTHEXPAND -Wno-WIDTHTRUNC -Wno-CASEINCOMPLETE \
           -Wno-PINMISSING -Wno-SYNCASYNCNET -Wno-TIMESCALEMOD

VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)

RTL := hw_test_top.v ../sd/sd_model.v ../sdram/sdram_model.v \
       ../../rtl/soc/pce500_core.v ../../rtl/soc/pce500_soc.v \
       ../../rtl/cpu/sc62015_cpu.v ../../rtl/bus/membus.v ../../rtl/mem/iram.v \
       ../../rtl/bus/irq_timer.v ../../rtl/kbd/key_matrix.v \
       ../../rtl/kbd/serial_keys.v ../../rtl/kbd/kbd_scan.v ../../rtl/kbd/hid_to_matrix.v ../../rtl/lcd/oled_overlay.v \
       ../../rtl/io/uart_rx.v ../../rtl/io/uart_tx.v ../../rtl/io/sio.v ../../rtl/io/rp_link.v \
       ../../rtl/mem/sdram_ctrl.v ../../rtl/mem/ext_port.v \
       ../../rtl/fw/fw_soc.v ../../rtl/fw/vendor/picorv32.v \
       ../../rtl/lcd/lcd_top.v ../../rtl/lcd/lcd_ctrl.v \
       ../../rtl/lcd/lcd_vram.v ../../rtl/lcd/lcd_pixel.v \
       ../../rtl/snd/beep.v

.PHONY: all run run-key run-beep run-ce140f run-script run-apo run-ramsave run-load run-mem run-com clean
all: $(OUT)/tb_hw $(KEY_EXE) $(BEEP_EXE) $(CE_EXE)

$(OUT)/tb_hw: tb_hw.cpp card.h $(RTL) $(FWHEX)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) $(VLFLAGS) --top-module hw_test_top --Mdir $(VL_DIR) $(RTL)
	$(CXX) -std=c++17 -O2 -I$(VL_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd tb_hw.cpp \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VL_DIR)/Vhw_test_top__ALL.a -pthread -o $@

# キー入力の試験は実機と同じテンポで回す（-G でパラメータを差し替える）
$(KEY_EXE): tb_key.cpp card.h $(RTL) $(FWHEX) $(GOLD)
	@mkdir -p $(VK_DIR)
	$(VERILATOR) $(VLFLAGS) -GTICK_INC=768 -GTICK_MOD=24000 \
	    --top-module hw_test_top --Mdir $(VK_DIR) $(RTL)
	$(CXX) -std=c++17 -O2 -I$(VK_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_key.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VK_DIR)/Vhw_test_top__ALL.a -pthread -o $@

# BEEP の試験もキー入力と同じテンポ・同じ Verilator 出力を使う
$(BEEP_EXE): tb_beep.cpp card.h $(KEY_EXE) $(GOLD)
	$(CXX) -std=c++17 -O2 -I$(VK_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_beep.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VK_DIR)/Vhw_test_top__ALL.a -pthread -o $@

# CE-140F の試験もキー入力と同じテンポ・同じ Verilator 出力を使う
$(CE_EXE): tb_ce140f.cpp card.h $(KEY_EXE) $(GOLD)
	$(CXX) -std=c++17 -O2 -I$(VK_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_ce140f.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VK_DIR)/Vhw_test_top__ALL.a -pthread -o $@

# 手順を与えて RTL と参照を同じように操作し、画面を比べる（症状の再現用）
#   make run-script SCRIPT='K86 W1000 S K84 W1000 S K89 W1000 S'
$(OUT)/tb_script: tb_script.cpp card.h $(KEY_EXE) $(GOLD)
	$(CXX) -std=c++17 -O2 -I$(VK_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_script.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VK_DIR)/Vhw_test_top__ALL.a -pthread -o $@

$(FATIMG):
	$(MAKE) -C ../../tools/fatimg

$(CARD): $(ROM) mkcard.sh $(FATIMG)
	@mkdir -p $(OUT)
	sh mkcard.sh $(FATIMG) "$(ROM)" $@

run: $(OUT)/tb_hw $(CARD)
	CARD_IMG=$(CARD) $(OUT)/tb_hw "$(ROM)" $(INSTR)

run-key: $(KEY_EXE) $(CARD)
	CARD_IMG=$(CARD) $(KEY_EXE) "$(ROM)" "$(TEXT)"

run-beep: $(BEEP_EXE) $(CARD)
	CARD_IMG=$(CARD) $(BEEP_EXE) "$(ROM)" "$(BEEP_TEXT)"

run-ce140f: $(CE_EXE) $(CARD)
	CARD_IMG=$(CARD) $(CE_EXE) "$(ROM)" $(FATIMG)

run-script: $(OUT)/tb_script $(CARD)
	CARD_IMG=$(CARD) $(OUT)/tb_script "$(ROM)" "$(SCRIPT)"

# 内蔵 RAM・RAM カードの容量を変えて比べる。SD に CONFIG.TXT を置き、参照も同じ容量にする
#   make run-mem MEM='128 64' SCRIPT='K86 W6000 K86 W6000 K4 W1000 S R'
MEM    ?= 32 0
MEMTAG  = $(word 1,$(MEM))-$(word 2,$(MEM))
run-mem: $(OUT)/tb_script $(CARD)
	cp $(CARD) $(OUT)/card-mem-$(MEMTAG).img
	set -- $(MEM); { echo "# メモリの設定"; echo "RAM=$$1"; echo "card = $$2  # 小文字・空白も可"; } > $(OUT)/config-$(MEMTAG).txt
	$(FATIMG) put $(OUT)/card-mem-$(MEMTAG).img $(OUT)/config-$(MEMTAG).txt CONFIG.TXT
	MEM='$(MEM)' CARD_IMG=$(OUT)/card-mem-$(MEMTAG).img $(OUT)/tb_script "$(ROM)" "$(SCRIPT)"

# 内蔵 RAM の保存と復元（OFF で保存 → 電源断 → 起動で復元 → LIST）
$(OUT)/tb_ramsave: tb_ramsave.cpp card.h $(KEY_EXE) $(GOLD)
	$(CXX) -std=c++17 -O2 -I$(VK_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_ramsave.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VK_DIR)/Vhw_test_top__ALL.a -pthread -o $@

run-ramsave: $(OUT)/tb_ramsave $(CARD)
	cp $(CARD) $(OUT)/card-ramsave.img
	CARD_IMG=$(OUT)/card-ramsave.img $(OUT)/tb_ramsave "$(ROM)"

# CE-140F の LOAD（ASCII / バイナリ）。FILE を SD イメージの CE140F/NAME に、
# GOLD_FILE（参照が読める形。省略時は FILE）を参照のフォルダに入れて、LOAD → LIST を比べる
#   make run-load FILE=/tmp/hmm/HMM.BAS NAME=HMM.BAS GOLD_FILE=/tmp/hmm/C.BAS
NAME      ?= $(notdir $(FILE))
GOLD_FILE ?= $(FILE)
$(OUT)/tb_load: tb_load.cpp card.h $(KEY_EXE) $(GOLD)
	$(CXX) -std=c++17 -O2 -I$(VK_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_load.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VK_DIR)/Vhw_test_top__ALL.a -pthread -o $@

run-load: $(OUT)/tb_load $(CARD)
	cp $(CARD) $(OUT)/card-load.img
	$(FATIMG) put $(OUT)/card-load.img "$(FILE)" "CE140F/$(NAME)"
	rm -rf $(OUT)/load-gold && mkdir -p $(OUT)/load-gold && cp "$(GOLD_FILE)" "$(OUT)/load-gold/$(NAME)"
	CARD_IMG=$(OUT)/card-load.img $(OUT)/tb_load "$(ROM)" "$(NAME)" $(OUT)/load-gold

# SIO（COM:）と RP2040 とのつなぎ。テストベンチが RP2040 の代わりをする
$(OUT)/tb_com: tb_com.cpp card.h $(KEY_EXE) $(GOLD)
	$(CXX) -std=c++17 -O2 -I$(VK_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_com.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VK_DIR)/Vhw_test_top__ALL.a -pthread -o $@

run-com: $(OUT)/tb_com $(CARD)
	CARD_IMG=$(CARD) $(OUT)/tb_com "$(ROM)"

# 自動電源断の試験用。メインタイマを 64 倍速（128Hz）にして約 10 秒で OFF にする
VA_DIR := $(OUT)/vlapo
$(OUT)/tb_apo: tb_script.cpp card.h $(RTL) $(FWHEX) $(GOLD)
	@mkdir -p $(VA_DIR)
	$(VERILATOR) $(VLFLAGS) -GTICK_INC=768 -GTICK_MOD=24000 -GTIMER_MAIN_HZ=128 \
	    --top-module hw_test_top --Mdir $(VA_DIR) $(RTL)
	$(CXX) -std=c++17 -O2 -I$(VA_DIR) -I$(VERILATOR_ROOT)/include \
	    -I$(VERILATOR_ROOT)/include/vltstd $(GOLDFL) tb_script.cpp $(GOLD) \
	    $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp \
	    $(VA_DIR)/Vhw_test_top__ALL.a -pthread -o $@

#   make run-apo SCRIPT='K86 W1000 K4 W1000 O S K89 W2000 S T|12| W800 S'
run-apo: $(OUT)/tb_apo $(CARD)
	CARD_IMG=$(CARD) $(OUT)/tb_apo "$(ROM)" "$(SCRIPT)"

clean:
	rm -rf $(OUT)
