# 実機の最上位を合成する。
#   scripts\build.cmd pce500_hw
# 出力: build/impl/pnr/pce500_hw.fs
set root [file normalize [file join [file dirname [info script]] ..]]

set_device -name GW2AR-18C GW2AR-LV18QN88C8/I7

add_file -type verilog $root/rtl/pce500_hw.v
add_file -type verilog $root/rtl/sys/gowin_pll_sys.v
add_file -type verilog $root/rtl/soc/pce500_core.v
add_file -type verilog $root/rtl/soc/pce500_soc.v
add_file -type verilog $root/rtl/cpu/sc62015_cpu.v
add_file -type verilog $root/rtl/bus/membus.v
add_file -type verilog $root/rtl/bus/irq_timer.v
add_file -type verilog $root/rtl/kbd/key_matrix.v
add_file -type verilog $root/rtl/kbd/serial_keys.v
add_file -type verilog $root/rtl/kbd/kbd_scan.v
add_file -type verilog $root/rtl/kbd/hid_to_matrix.v
add_file -type verilog $root/rtl/io/uart_rx.v
add_file -type verilog $root/rtl/io/uart_tx.v
add_file -type verilog $root/rtl/io/sio.v
add_file -type verilog $root/rtl/io/rp_link.v
add_file -type verilog $root/rtl/mem/iram.v
add_file -type verilog $root/rtl/mem/sdram_ctrl.v
add_file -type verilog $root/rtl/fw/fw_soc.v
add_file -type verilog $root/rtl/fw/vendor/picorv32.v
add_file -type verilog $root/rtl/mem/ext_port.v
add_file -type verilog $root/rtl/lcd/ssd1322_drv.v
add_file -type verilog $root/rtl/lcd/oled_overlay.v
add_file -type verilog $root/rtl/lcd/lcd_indicators.v
add_file -type verilog $root/rtl/lcd/lcd_top.v
add_file -type verilog $root/rtl/lcd/lcd_ctrl.v
add_file -type verilog $root/rtl/lcd/lcd_vram.v
add_file -type verilog $root/rtl/lcd/lcd_pixel.v
add_file -type verilog $root/rtl/snd/beep.v
add_file -type cst     $root/constr/pce500_hw.cst
add_file -type sdc     $root/constr/pce500_hw.sdc

set_option -top_module pce500_hw
set_option -output_base_name pce500_hw
set_option -use_mspi_as_gpio 1

run all
