# VibeMach QEMU 0.6.1 — imagine completă cu VibeWeb

`VibeMach-QEMU-0.6.1-Browser.img` este o imagine EXT4 curată de 128 MiB cu VibeWeb actualizat instalat la `/vibeweb`, pagina de pornire `/start.html` și certificatul `/ca.pem`. `kernel.img` este kernelul QEMU VibeBIOS 0.6.1 potrivit.

Pornire recomandată: extrage `VibeMach-QEMU-0.6.1.zip` și rulează:

```sh
python3 vibemach-cssfix/start.py --accel tcg --cores 2 --audio off
```

Pe gazdă ARM64 cu KVM funcțional se poate folosi `--accel kvm`. Launcherul creează discul de lucru `VibeMach-CSSFix-data.ext4` din template-ul curat și verifică sumele SHA256. Imaginea separată poate fi decomprimată ca `vibemach-cssfix/browser.ext4` lângă `kernel.img` dacă lucrezi manual. Verificarea HTTPS pe host: `python3 vibemach-cssfix/start.py --web-check`.

În desktop, deschide meniul **Start** și alege **VibeWeb**. Browserul se deschide ca fereastră redimensionabilă cu bară de titlu și butoane minimize/maximize/close; la maximize redesenează nativ până la 1920x1080, iar pagina se afișează progresiv. Fișierul de lucru poate fi copiat înainte de utilizare; nu porni două instanțe pe același fișier.
