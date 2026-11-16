# 差分テスト。
#   make run       golden 対 golden（枠組みの検証）
#   make rtl       golden 対 RTL（実装済みオペコードのみ）
#
# Verilator の生成物は /mnt/c が遅いので WSL ローカルへ出す。

TOOLS  ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
OUT    ?= /tmp/pce500-diff
VL_DIR := $(OUT)/vl
SEED   ?= 1
COUNT  ?= 20000

VERILATOR      ?= verilator
VERILATOR_ROOT := $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
RTL            := ../../../rtl/cpu/sc62015_cpu.v

SRCS := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp \
        dut.cpp golden_dut.cpp rtl_dut.cpp tb_diff.cpp
HDRS := dut.h golden_dut.h mutant_dut.h rtl_dut.h testcase.h

CXXFLAGS := -std=c++17 -O2 -I$(NATIVE) -I../golden/winshim -D__declspec\(a\)= \
            -Wno-multichar -I$(VL_DIR) -I$(VERILATOR_ROOT)/include -I$(VERILATOR_ROOT)/include/vltstd
VLLIB    := $(VL_DIR)/Vsc62015_cpu__ALL.a

.PHONY: all run rtl clean
all: $(OUT)/tb_diff

# --public-flat-rw でテストベンチから内部レジスタを直接読み書きする。
# 合成には影響しないシミュレーション専用の指定。
$(VLLIB): $(RTL)
	@mkdir -p $(VL_DIR)
	$(VERILATOR) --cc --build --public-flat-rw -Wno-UNUSEDSIGNAL -Wno-DECLFILENAME \
	    --top-module sc62015_cpu --Mdir $(VL_DIR) $(RTL)

$(OUT)/tb_diff: $(SRCS) $(HDRS) $(VLLIB)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(SRCS) $(VERILATOR_ROOT)/include/verilated.cpp \
	    $(VERILATOR_ROOT)/include/verilated_threads.cpp $(VLLIB) -pthread -o $@

run: $(OUT)/tb_diff
	$(OUT)/tb_diff --selftest --seed $(SEED)
	$(OUT)/tb_diff --seed $(SEED) --count $(COUNT)

rtl: $(OUT)/tb_diff
	$(OUT)/tb_diff --negative --seed $(SEED) --count 200
	$(OUT)/tb_diff --rtl --seed $(SEED) --count $(COUNT)

clean:
	rm -rf $(OUT)
