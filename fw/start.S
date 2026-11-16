# リセット後に最初に走るところ。スタックを置き、.bss を 0 にして main を呼ぶ。
# プログラムとデータは RAM の初期値としてビットストリームに焼き込むので、
# .data を写す必要はない。
    .section .text.start
    .globl _start
_start:
    la   sp, _stack_top
    la   a0, _bss_start
    la   a1, _bss_end
1:  bgeu a0, a1, 2f
    sw   zero, 0(a0)
    addi a0, a0, 4
    j    1b
2:  call main
3:  j    3b
