/* Bundle the complete, unmodified vendor firmware set for BCM43436F. */
.section .rodata.pi_wifi_fw,"a",%progbits
.balign 16
.global pi_wifi_fw_start, pi_wifi_fw_end
pi_wifi_fw_start:
.incbin "ports/pi/wifi-firmware/fw.bin"
pi_wifi_fw_end:
.balign 16
.global pi_wifi_nvram_start, pi_wifi_nvram_end
pi_wifi_nvram_start:
.incbin "ports/pi/wifi-firmware/nvram.txt"
pi_wifi_nvram_end:
.balign 16
.global pi_wifi_clm_start, pi_wifi_clm_end
pi_wifi_clm_start:
.incbin "ports/pi/wifi-firmware/clm.bin"
pi_wifi_clm_end:
.section .note.GNU-stack,"",%progbits
