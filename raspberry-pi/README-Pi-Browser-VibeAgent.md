# VibeMach Raspberry Pi Zero 2 W — VibeWeb + VibeAgent

Imagine completă de card SD (256 MiB: MBR + FAT32 firmware 64 MiB + EXT4 128 MiB + spațiu liber), construită din:
- kernel VibeMach 0.6.1 (`0.16.7-browser-gc`) cu VibeBIOS Pi modular (platformă, net, stocare, audio, display, input, entropie ca module ARM64 relocabile) și driverele Pi 0.4.8: SDHOST read/write, EXT4, framebuffer mailbox double-buffer nativ până la 1920x1080, present blit accelerat V3D TMU cu fallback CPU, consolă HDMI, USB HID (tastatură/mouse Report Protocol cu wheel și axe late), CYW43 cu firmware/NVRAM/CLM incluse în kernel, rețea/DHCP, RNG hardware, audio HDMI, restart/shutdown prin PM watchdog;
- VibeWeb (`/disk/vibeweb`, ~19.0 MB) — browserul nativ litehtml + LibJS + libcurl/OpenSSL cu suprafață nativă până la 1920x1080, încărcare progresivă plain/gzip, scripturi externe paralele, sincronizare DOM/geometrie în loturi, cache RAM controlat pentru resurse publice HTTPS, CSS/redirecționare robustă și click-uri aliniate;
- VibeAgent 0.1.0 (`/disk/vibeagent`, pachet VPKG3 și copie instalată în `/disk/apps/vibeagent/0.1.0/main`);
- utilitarul `/disk/chmod` pentru permisiunile fișierelor obișnuite create de utilizator pe EXT4;
- VibeTerm interactiv în desktop: PTY real, stdin/stdout/stderr moștenite de copii, ANSI/VT100, scrollback, redimensionare, compatibil cu Dash, Nano și VibeAgent;
- Notepad/VibeStudio dinamic: fișiere până la 4 MiB, memorie alocată dinamic, citire/scriere eficientă pe bucăți, suport UTF-8 (inclusiv diacritice românești), evidențierea sintaxei pentru C, Shell, Makefile și JSON;
- comenzi Unix uzuale în PATH prin `/bin/vibeutils`: `ls`, `cat`, `echo`, `pwd`, `touch`, `mkdir`, `rmdir`, `rm`, `cp`, `mv`, `chmod`, `grep`, `head`, `tail`, `wc`, `sort`, `uniq`, `cut`, `tr`, `tee`, `date`, `sleep`, `seq`, `basename`, `dirname`, `printf`, `env`, `printenv`, `which`, `stat`, `free`, `df`, `ps`, `sync`, `uname`, `uptime`, `true`, `false`, `clear`, `reset`, `id`, `whoami`, `hostname`, `find`, `sha256sum`, `cmp`;
- executabilele VibePkg active (`dash`, `nano`, `make`, `vibeagent`) sunt expuse automat în `/bin` prin nume, deci funcționează din orice shell prin PATH;
- `/disk/start.html` (pagină offline de test), `/disk/ca.pem`, `/disk/agent.conf.example`, `/disk/agent-openai.conf.example`.

Fișier imagine:

```
raspberry-pi/VibeMach-Raspberry-Pi-Zero-2-W-0.6.1-Browser-VibeAgent-Terminal-Notepad.img.xz
```

SHA-256 este în fișierul `.img.xz.sha256` alăturat.

## 1. Scriere pe card SD

Cu Raspberry Pi Imager: *Use custom* → fișierul `.img.xz` (sau decomprimat `.img`).
Sau pe Linux, atenție la dispozitivul cardului (`/dev/sdX`, NU o partiție):

```bash
xz -dc raspberry-pi/VibeMach-Raspberry-Pi-Zero-2-W-0.6.1-Browser-VibeAgent-Terminal-Notepad.img.xz | sudo dd of=/dev/sdX bs=4M conv=fsync status=progress
```

Pentru GNOME Disks, decomprimă întâi:

```bash
xz -dc raspberry-pi/VibeMach-Raspberry-Pi-Zero-2-W-0.6.1-Browser-VibeAgent-Terminal-Notepad.img.xz > pi.img
# apoi GNOME Disks → Restore Disk Image → pi.img
```

## 2. Desktop, terminal și consolă HDMI

`cmdline.txt` pornește desktopul VibeMach. Deschide **Terminal** din dock sau cu **Ctrl+F3**. Fereastra Terminal este un PTY interactiv complet: poți rula direct `dash`, `nano`, `vibeagent`, `vibeweb`, comenzi Unix precum `ls -l`, `cp`, `mv`, `grep`, `find`, `chmod`, `date`, `which`, `seq` sau `printf`. Tasta **Ctrl+Alt+F1** iese din desktop și ajunge la consola HDMI (`vm>`); comanda `desktop` redeschide interfața grafică.

```
dash -i
nano /disk/test.txt
vibeagent --version
vibeagent --config /disk/agent.conf
exit
```

În Nano, **Ctrl+O** apoi **Enter** salvează fișierul, iar **Ctrl+X** revine la shell. Rotița mouse-ului derulează scrollback-ul terminalului, iar codurile ANSI (culori, cursor, ecran alternativ) sunt interpretate de VibeTerm.

Notepad-ul din desktop (fereastra Studio/Notes, deschisă și din Files) încarcă și salvează fișiere mari (până la 4 MiB) fără limita de 8 KiB, păstrează textul UTF-8, afișează diacriticele și evidențiază sintaxa pentru fișierele `.c/.h`, Shell, Makefile și JSON.

Pentru a schimba modul de pornire, copiază pe partiția FAT conținutul profilului ales în `cmdline.txt`.

- `cmdline-console.txt` pornește direct consola HDMI la 1080p.
- `cmdline-desktop.txt` restabilește pornirea în desktop la 1080p.
- `cmdline-safe.txt` pornește consola cu Wi-Fi și dezactivează probele audio și V3D.
- `cmdline-diagnostics.txt` pornește consola cu driverele opționale dezactivate.

## 3. Wi-Fi + DHCP + DNS

Firmware-ul CYW43 (BCM43436F) este inclus în kernel; nu depinde de fișiere pe FAT. După primul frame / pornirea consolei, logul serial/HDMI arată:

```
[PI-WIFI] SDIO init (built-in firmware set)
[WIFI] Built-in firmware ready: fw=416101 nvram=1613 clm=11209
```

În consola VibeMach (HDMI + tastatură USB sau UART):

```
wifi scan
wifi join "SSID-ul-tau" "PAROLA"
wifi status
ip
```

Când `wifi status` arată `associated`, DHCP pornește automat și `ip` afișează IPv4, mască, gateway și DNS. Folosește ghilimele pentru SSID-uri și parole care conțin spații. Dacă pornești cu `cmdline-diagnostics.txt`, folosește `wifi init` sau `sdio` pentru a porni radioul.

## 4. VibeWeb pe Pi

În desktop, meniul **Start** conține aplicația **VibeWeb**. Se deschide ca fereastră normală VibeDesktop, cu bară de titlu, minimize/maximize/close și redimensionare; browserul rulează într-un proces separat și desenează prin suprafață partajată, iar desktopul rămâne responsiv în timpul lansării. La maximize fereastra se redesenează nativ (fără scalare blurată), iar pagina se afișează progresiv în timpul descărcării (inclusiv gzip). Pagina implicită este `/disk/start.html`; butonul close din bara de titlu închide fereastra, iar **Esc** scoate focusul din bară sau oprește încărcarea.

Test offline din consolă (fără rețea):

```
run /disk/vibeweb /disk/start.html display
```

Browserul trebuie să afișeze pagina „VibeWeb pe Raspberry Pi” la 1920x1080; pe serial apar:

```
[PI] First desktop frame presented
VIBEWEB BROWSER LOADING
VIBEWEB BROWSER LOADED status=200 title=VibeMach Pi Browser ...
VIBEWEB BROWSER PRESENT
```

După ce Wi-Fi/DHCP/DNS sunt active:

```
run /disk/vibeweb --browse https://example.com display
run /disk/vibeweb --browse https://digi24.ro display
```

Pornește browserul din consola HDMI după ce ieși din desktop. Apasă **Esc** pentru a reveni la consolă. Dacă bara de adrese are focus, prima apăsare de **Esc** scoate focusul din bară.

## 5. VibeAgent pe Pi

Pornește de la exemplul HTTPS pentru OpenAI. Exemplul `agent.conf.example` este pentru un server local configurat explicit.

```
run /disk/vibeagent --help
cp /disk/agent-openai.conf.example /disk/agent.conf
nano /disk/agent.conf
```

Setează `base_url`, `model`, `key_file=/disk/api-key.txt`, `workspace=/disk/project` și `shell=/disk/apps/dash/0.5.12/main`. Pentru verificarea HTTPS, setează `ca=/disk/ca.pem`.

După ce ai creat fișierul cheii cu Nano pe Pi, poți seta permisiunile lui la `0600` din promptul `vm>`.

```
run /disk/chmod 600 /disk/api-key.txt
```

```
run /disk/vibeagent --config /disk/agent.conf
```

Pasează calea completă către fișierul de configurare. Pentru a verifica citirea fișierului înainte de conectare, rulează `run /disk/vibeagent --config /disk/agent.conf --help`. La pornirea normală, promptul `vibeagent>` apare după ce OpenSSL s-a inițializat cu entropie de la kernel.

Pachetul este disponibil și în `/disk/vibeagent-0.1.0.vpkg`; copia din `/disk/apps/vibeagent/0.1.0/main` poate fi rulată direct:

```
run /disk/apps/vibeagent/0.1.0/main --help
```

## 6. Verificări în QEMU (fără hardware fizic)

Testul QEMU `raspi3ap` pornește kernelul din imaginea SD, trece de la desktop la consolă cu tastatura USB, rulează Dash interactiv și verifică salvarea în Nano. Verifică aplicarea permisiunilor în EXT4, citirea configurației și inițializarea OpenSSL cu RNG-ul BCM2837 emulat. Confirmă și afișarea paginii locale în VibeWeb. Generatorul fizic, Wi-Fi și accesul la API rămân de verificat pe placă.

```bash
image=raspberry-pi/VibeMach-Raspberry-Pi-Zero-2-W-0.6.1-Browser-VibeAgent-Terminal-Notepad.img
# opțional: primul argument poate fi o imagine de bază 0.4.3; fără el se folosește developer-full/unix-ready.ext4
./build-pi-browser.sh "" "$image"
python3 source/qemu/ports/pi/test-browser-image.py "$image.xz"
```

Dacă imaginea de bază lipsește sau este omisă, scriptul folosește partiția EXT4 cu pachetele Unix preinstalate din `developer-full/unix-ready.ext4`. Sursa VibeAgent folosită implicit este directorul local `vibeagent/`.

## Note

- Etapa actuală: accelerare grafică = framebuffer mailbox + page-flip/damage + V3D TMU scale blit pentru prezentarea nativă; probele offscreen (clear/triangle/blit) rulează pe V3D, iar compositing-ul straturilor din pagină rămâne CPU. Starea/rezoluția/FPS se salvează în `/disk/.desktop.cfg` din Settings → Display.
- Probele fizice Wi-Fi (asociere + DHCP), V3D/HDMI și audio se confirmă pe Raspberry Pi Zero 2 W; în QEMU ele raportează firesc indisponibil.
