# VibeMach QEMU 0.6 — imagine completă cu VibeWeb

`VibeMach-QEMU-0.6-Browser.img` este o imagine EXT4 de 128 MiB cu VibeWeb instalat ca aplicație în desktop (`/vibeweb`), pagina de pornire `/start.html` și certificatul `/ca.pem`. `kernel.img` este kernelul QEMU potrivit.

Pornește direct din directorul părinte (sau din rădăcina surselor) cu:

```sh
python3 run-qemu.py --developer
```

sau manual, cu QEMU ARM64:

```sh
qemu-system-aarch64 -M virt,gic-version=2,secure=off,virtualization=off -cpu cortex-a53 \
  -smp 4 -m 512M -display gtk -serial mon:stdio -monitor none \
  -global virtio-mmio.force-legacy=false -device virtio-rng-device \
  -device virtio-gpu-device -device virtio-keyboard-device -device virtio-mouse-device \
  -netdev user,id=vn0 -device virtio-net-device,netdev=vn0 \
  -kernel kernel.img -drive file=VibeMach-QEMU-0.6-Browser.img,format=raw,if=none,id=disk0,cache=writeback \
  -device virtio-blk-device,drive=disk0 -append vibemach.desktop=1
```

În desktop, deschide meniul **Start** și alege **VibeWeb** (sau caută `vibeweb`). Browserul se deschide ca fereastră redimensionabilă cu bară de titlu și butoane minimize/maximize/close, pe pagina `/disk/start.html`; la maximize redesenează nativ până la 1920x1080. Fișierul `.img` poate fi copiat înainte de utilizare pentru a păstra datele; nu porni două instanțe pe același fișier.
