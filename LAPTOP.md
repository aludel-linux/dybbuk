# DYBBUK na laptopie, krok po kroku

GRUB zostaje, jego domyślny wpis też. Instalacja dodaje jeden plik na partycji EFI i jeden oznaczony kawałek w `/boot/grub/custom.cfg`.
Menu samo z siebie nic nie zapisuje na dysku: każdy zapis wymaga klawisza `y` po pytaniu.

Kroki odpowiadają etapom H0-H10 z [PLAN-TESTOW.md](PLAN-TESTOW.md). Do następnego przechodź dopiero, gdy poprzedni się udał.

## 0. Tylko odczyt

W działającym systemie, niczego nie instalując:

```bash
sudo ~/Projects/dybbuk/dist/dybbuk list
```

Powinny być CachyOS i Gentoo, każdy ze swoimi kernelami. Jeśli przy którymś stoi „cannot be started”, zatrzymaj się tutaj.

Pod nazwą systemu jest wiersz `arguments`: to dostanie jego kernel. Menu bierze je z samego systemu (`/etc/kernel/cmdline`, a gdy go nie
ma, `/etc/default/grub`), nie z GRUB-a. Argumenty Gentoo są dziś wpisane po stronie CachyOS, w `/etc/grub.d/41_gentoo_nvme`:

```
nowatchdog zswap.enabled=0 usbcore.autosuspend=-1 nvidia_drm.modeset=1 mitigations=off ucsi_acpi.disable=1
```

Jeśli w wierszu `arguments` Gentoo ich brakuje, wpisz tę linię **w Gentoo** do `/etc/kernel/cmdline`. Na jeden start można je też dopisać
w menu klawiszem `e`.

## 1. Wpis w GRUB-ie

```bash
sudo ~/Projects/dybbuk/image/grub-entry.sh install ~/Projects/dybbuk/dist/BOOT.EFI
```

Skrypt najpierw wszystko sprawdza (miejsce, prawa, Secure Boot, czy GRUB czyta `custom.cfg`) i przy pierwszej wątpliwości kończy bez zmian.
Ta sama komenda wgrywa nowszą wersję na miejsce starszej; wpis się przy tym nie powtarza.
Potem zrestartuj i wejdź **zwykłym** wpisem GRUB-a. Ma działać jak zawsze.

## 2. Samo menu

Wybierz „DYBBUK” na liście GRUB-a. Pochodź strzałkami, rozwiń migawki strzałką w prawo, potem naciśnij `p` (wyłącz).

- Czarny ekran albo martwa klawiatura: przytrzymaj przycisk zasilania. Nic nie było zapisane, GRUB działa dalej
- Po powrocie przez GRUB-a: `sudo btrfs device stats /`, wszędzie mają być zera

## 3. Start systemu

DYBBUK, Enter na CachyOS. Sprawdź to, co po `kexec` może się różnić: obie karty graficzne, Wi-Fi, dźwięk, Bluetooth, touchpad, oraz:

```bash
journalctl -b -p err --no-pager
```

Potem pozostałe kernele (`k`) i Gentoo.

## 4. Zapis, dopiero gdy kroki 0-3 są pewne

1. `c` na migawce CachyOS: powstaje nowy system obok, na przykład `@-from-2074`, a stary zostaje nietknięty. Uruchom go raz.
2. Kopia nie ma jeszcze własnych migawek, więc `b` nie miałoby do czego wrócić. Zrób jej jedną ze zwykłego CachyOS, wpisując jej nazwę:

```bash
sudo sh -c 'mkdir -p /run/btrfs && mount -o subvolid=5 /dev/nvme0n1p2 /run/btrfs && btrfs subvolume snapshot -r /run/btrfs/@-from-2074 /run/btrfs/@-from-2074-proba; umount /run/btrfs'
```

3. W menu rozwiń tę **kopię**, wybierz jej migawkę i naciśnij `b`. Pytanie podaje w nawiasie, który system się zmieni: ma tam stać
   `[@-from-2074]`, nie `[@]`. Jeśli stoi `[@]`, odpowiedz czymkolwiek poza `y`.

`custom.cfg` leży w `@`. Po cofnięciu głównego systemu do migawki sprzed instalacji wpis DYBBUKA zniknie z GRUB-a (plik na partycji EFI
zostaje). Wtedy wystarczy powtórzyć krok 1.

## Usunięcie

```bash
sudo ~/Projects/dybbuk/image/grub-entry.sh remove
```

`custom.cfg` wraca do poprzedniej treści co do bajtu, plik z partycji EFI znika.

## Kiedy wyrzucić GRUB-a

Po dwóch tygodniach startów przez ten wpis bez wpadki i z jedną aktualizacją kernela po drodze. Potem dwa tygodnie z DYBBUKIEM pierwszym
w UEFI i GRUB-em drugim. Dopiero wtedy usunięcie, z pendrivem, z którego sprawdziłeś, że umie naprawić start.
