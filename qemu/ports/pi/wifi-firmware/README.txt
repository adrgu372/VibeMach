Raspberry Pi Zero 2 W Wi-Fi: BCM43436F / 43430 rev 2
Unmodified vendor binaries, for the matching Broadcom radio only.
Source: RPi-Distro/firmware-nonfree, commit 28bad1e
fw.bin = brcmfmac43436f-sdio.bin
nvram.txt = brcmfmac43436f-sdio.txt
clm.bin = brcmfmac43436-sdio.clm_blob
See COPYRIGHT for license. This matched set is built into the Pi image so
radio startup does not rely on FAT32 short names or cluster-chain reads.
The CLM upload and regulatory checks remain mandatory.
