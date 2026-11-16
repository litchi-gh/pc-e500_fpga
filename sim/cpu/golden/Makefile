# ゴールデンモデル（既存 C++ コア）を WSL でビルドして実 ROM を走らせる。
#   cd sim/cpu/golden && make run
#
# 既存リポジトリのソースは読むだけで変更しない。
# <windows.h> は winshim/ のスタブを拾わせる（ce140f.cpp の 1 箇所だけのため）。

TOOLS  ?= /mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500
NATIVE := $(TOOLS)/Emulator/src/native
ROM    ?= $(TOOLS)/Emulator/app/rom/PC-E500.rom
CYCLES ?= 4000000
OUT    ?= /tmp/pce500-golden

SRCS := $(NATIVE)/sc62015.cpp $(NATIVE)/machine.cpp $(NATIVE)/ce140f.cpp tb_golden.cpp
CXXFLAGS := -std=c++17 -O2 -I$(NATIVE) -Iwinshim -D__declspec\(a\)= -Wno-multichar

.PHONY: all run clean
all: $(OUT)/tb_golden

$(OUT)/tb_golden: $(SRCS) winshim/windows.h
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@

run: $(OUT)/tb_golden
	@mkdir -p ../../out
	$(OUT)/tb_golden "$(ROM)" $(CYCLES)

clean:
	rm -rf $(OUT)
