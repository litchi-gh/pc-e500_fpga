# BEEP
#   make run                      rtl/snd/beep.v の単体試験
#   make trace TEXT="BEEP 1,100,20" ROM の鳴らし方をゴールデンモデルで記録する
# 実 ROM で RTL と突き合わせる試験は sim/hw の make run-beep
TOOLS  ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
ROM    ?= $(TOOLS)/Emulator/app/rom/PC-E500.rom
GOLD   := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp
GOLDFL := -I$(NATIVE) -I../cpu/golden/winshim -D__declspec\(a\)= -Wno-multichar
OUT    ?= /tmp/pce500-beep
TEXT   ?= BEEP 1
SEC    ?= 2

.PHONY: run trace clean
VERILATOR ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)

# 単体試験は無音判定を 2ms（2000 クロック）にして短く回す
$(OUT)/Vbeep: beep_unit.cpp ../../rtl/snd/beep.v
	@mkdir -p $(OUT)/vl
	$(VERILATOR) --cc --build --exe -Wno-UNUSEDSIGNAL -GCLK_HZ=1000000 -GIDLE_MS=2 \
	    --top-module beep --Mdir $(OUT)/vl -o ../Vbeep ../../rtl/snd/beep.v beep_unit.cpp

run: $(OUT)/Vbeep
	$(OUT)/Vbeep

$(OUT)/trace_beep: trace_beep.cpp $(GOLD)
	@mkdir -p $(OUT)
	$(CXX) -std=c++17 -O2 $(GOLDFL) trace_beep.cpp $(GOLD) -o $@

trace: $(OUT)/trace_beep
	$(OUT)/trace_beep "$(ROM)" "$(TEXT)" $(SEC)

clean:
	rm -rf $(OUT)
