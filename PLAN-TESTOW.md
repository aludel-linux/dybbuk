# Plan testów DYBBUKA

Statusy: **[x]** sprawdzone i przechodzi, **[~]** sprawdzone częściowo (napisane, czego brakuje), **[ ]** do zrobienia.
Status zmienia tylko wynik uruchomionego testu, nigdy samo napisanie kodu.

## Zasady

1. Każdy punkt ma warunek zaliczenia. „Wygląda dobrze” nim nie jest.
2. Punkt oblany zatrzymuje swój etap. Najpierw poprawka i test, który ten błąd łapie, potem cały etap od początku.
3. Menu ma prawo odmówić albo zapytać jeszcze raz. Nie ma prawa zawisnąć, zgubić danych ani uruchomić czegoś innego, niż wybrano.
4. Dopóki nikt nie potwierdził zapisu, suma SHA-256 całego dysku ma być po menu taka sama jak przed nim.
5. Testy w maszynie pracują na własnych kopiach dysków. Na laptopie wykonuje je człowiek, etapami z części H.
6. Próg wydania: części A-G bez ani jednego oblanego punktu, trzy pełne przebiegi z rzędu. Dopiero potem etap H4 i dalsze.

## A. Kod (`tests/check.sh`, przy każdej zmianie)

- [x] A1. Zero ostrzeżeń kompilatora i clang-tidy, jednolity układ kodu
- [x] A2. Testy jednostkowe w wydaniu zwykłym i pod sanitizerami pamięci oraz niezdefiniowanych zachowań
- [x] A3. Uszkodzone dane, stałe ziarno, co najmniej 20 000 odmian na każdy czytany format: ani jednego błędu sanitizera
- [ ] A4. Fuzzer sterowany pokryciem (`clang -fsanitize=fuzzer`), po 1 godzinie na: nagłówek LUKS, JSON, drzewo btrfs, nagłówek
      kernela, `fstab`. Warunek: zero awarii, znalezione wejścia trafiają do A3 na stałe
- [ ] A5. Pokrycie linii: co najmniej 90% w plikach, które czytają obce dane albo planują zapis
- [ ] A6. Mutacje: 50 celowych błędów w `rollback`, `luks`, `choice`. Testy mają wykryć co najmniej 45, każdy niewykryty opisany
- [ ] A7. Dwa budowania z tych samych źródeł dają ten sam plik `BOOT.EFI`, bajt w bajt
- [x] A8. Brak pamięci: każda z 1810 próśb po kolei dostaje odmowę, a zmiana na dysku przy każdej ilości pamięci jest cała albo żadna
      (`tests/memory.cpp`)
- [x] A9. Clang nie znajduje w `src/` żadnego nowego miejsca z pamięcią bez znanego końca, stos ma policzoną górną granicę, wątki idą przez
      sanitizer (`tests/check.sh`)
- [x] A10. Menu psuje się na dziesięć sposobów i za każdym razem wraca, a proces 1 żyje (`tests/guard.cpp`)

## B. Szyfrowanie

- [x] B1. Skróty, PBKDF2, Argon2 i AES-XTS: przykłady ze standardów
- [x] B2. Pliki z prawdziwego `cryptsetup`: LUKS1 (sha1, sha256), LUKS2 (Argon2id, Argon2i, PBKDF2), klucze 256 i 512 bitów,
      sektory 512 i 4096. Warunek: klucz dysku równy co do bajtu temu, który podaje `cryptsetup`
- [ ] B3. 200 losowych plików LUKS2: losowe hasła o długości 1-512 bajtów, losowy koszt, 1-8 haseł w losowych miejscach.
      Warunek: 200 z 200
- [~] B4. Złe hasło, puste hasło, hasło o jeden znak dłuższe i krótsze: nigdy nie otwiera, zawsze można spróbować ponownie
      Jest złe hasło, a pustego menu nie próbuje. Brakuje: hasła o znak dłuższego i krótszego
- [x] B5. Uszkodzona pierwsza kopia nagłówka: otwiera z drugiej. Uszkodzone obie: czytelna odmowa
- [~] B6. Rzeczy nieobsługiwane (inny szyfr, przerwane szyfrowanie od nowa, integralność): odmowa z powodem, dysk nietknięty
      Jest inny szyfr i przerwane szyfrowanie. Brakuje: integralności, sumy dysku po odmowie
- [~] B7. Za mało pamięci na Argon2: odmowa z liczbą potrzebnych MiB, bez zabicia procesu
      Jest sama odmowa. Brakuje: próby w maszynie z małą pamięcią
- [x] B8. Cała droga w maszynie: hasło podane raz, system startuje i nie pyta drugi raz. Osobno dla initramfs-u z systemd,
      dla haka `encrypt` z mkinitcpio i dla dracuta bez systemd
- [~] B9. Initramfs, który nie zna naszego pliku z hasłem: pyta o nie sam. Brak startu jest oblaniem
      Widziane raz, przy błędzie w menu (już poprawionym): Arch zapytał sam. Brakuje: stałego testu
- [x] B10. Hasło nie trafia na dysk: po starcie z unikalnym hasłem szukanie go w surowych obrazach wszystkich dysków,
      w zmiennych UEFI, w `/proc/cmdline` i w dzienniku kernela. Warunek: zero trafień
- [ ] B11. Hasło w pamięci (program nadpisuje już każdą oddawaną pamięć, zrzutu całej maszyny jeszcze nie było): zrzut pamięci maszyny z menu, chwilę po otwarciu dysku. Znane i opisane miejsca, żadnych innych
- [~] B12. Dwa zaszyfrowane systemy z różnymi hasłami: wybrany system nie dostaje hasła drugiego
      Jest w testach jednostkowych. Brakuje: próby w maszynie
- [ ] B13. btrfs na dwóch zaszyfrowanych dyskach: jedno hasło otwiera oba; różne hasła: menu pyta o drugie
- [ ] B14. Cofanie, kopia i powłoka na zaszyfrowanym dysku: te same warunki co w części D

## C. Wybór i start

- [x] C1. Każdy system startuje z własnym kernelem, własnymi argumentami i swoim subwoluminem
- [x] C2. Domyślny, „tylko raz”, odliczanie. „Raz” znika przed startem, nie po nim
- [x] C3. Zmienione argumenty działają tylko w tym jednym starcie
- [x] C4. Start migawki
- [x] C5. Prawdziwy kernel dystrybucji ma po `kexec` zmienne UEFI. Prawdziwe initramfs-y Archa i dracuta też startują. Cały system
      aż po pulpit: Aludel w maszynie i na laptopie, 2026-12-26
- [ ] C6. 200 startów z rzędu w pętli, na zmianę dwa systemy. Warunek: 200 z 200, bez wyjątku
- [ ] C7. Kernel, który pada zaraz po starcie, i initramfs ucięty w połowie: po restarcie menu jest i nie próbuje go w kółko
- [ ] C8. Uszkodzone i zapełnione zmienne UEFI: menu działa, najwyżej niczego nie pamięta
- [x] C9. Ponad 1000 migawek, a osobno 102 systemy naraz: lista cała, przewijanie bez błędów, start najstarszej, cofanie do niej, trzy
      odcięcia prądu, także przy 300 MB pamięci (`tests/vm/many.py`). W maszynie 1000 migawek dodaje 2–3 sekundy do czasu do menu;
      na prawdziwym dysku jeszcze nie zmierzone
- [x] C11. Prawdziwe `/init` w maszynie: menu przerywa się przy oglądaniu dysków, pisze, gdzie nie wolno, i zjada całą pamięć.
      Po dwóch awariach otwiera się bez oglądania dysków, `u` je ogląda. Komputer działa dalej, dysk jest bez
      zmian, system startuje (`tests/vm/crash.py`)
- [x] C10. Złośliwe nazwy (spacja, przecinek, cudzysłów, koniec wiersza, sekwencje terminala, zepsuty UTF-8, japońskie, 250 liter)
      i opisy (pusty, 2 MB, losowe bajty, dowiązanie, katalog, czas ujemny i za duży): ramka stoi, każda migawka startuje,
      a czego zmienne UEFI nie pomieszczą, o tym menu mówi (`tests/vm/many.py`)

## D. Zapis na dysk

- [x] D1. Bez zgody nic się nie zmienia, także przy dzienniku btrfs do odtworzenia (suma całego dysku)
- [x] D2. Przy uśpionym systemie nic się nie zmienia; cofanie i kopia odmawiają. Także gdy o uśpieniu wie tylko systemd (zmienna
      `HibernateLocation`)
- [x] D3a. Migawki w `@snapshots`, montowanym w `/.snapshots`: obecny system trafia tam, `alm snapshots` go widzi, na szczycie dysku nic nie powstaje; także po odcięciu prądu (`tests/vm/place.py`)
- [x] D3. Cofanie: każdy krok po kolei zawodzi, za każdym razem wszystko wraca do stanu sprzed (w pamięci). Także gdy zawodzą dwa kroki naraz, każda para: obecny system nigdy nie znika
- [~] D4. Ucięte zasilanie w trakcie cofania: system cały, stary albo nowy, `btrfs check` czysty. Jest 6 chwil.
      Brakuje: 100 losowych chwil, z zapisem kolejności operacji (`blkreplay` albo `dm-log-writes`), 100 ze 100
- [~] D5. Pełny dysk (zero wolnego miejsca) przed cofaniem: odmowa albo całość, nigdy połowa (`tests/vm/many.py`). Brakuje: kopii
- [x] D5a. Wszystkie opisy migawki do trzech części (9724): cofnięcie właściwe albo odmowa (`tests/exhaustive.cpp`, [DOWOD.md](DOWOD.md))
- [~] D6. System w kilku subwoluminach. Jest w pamięci, brakuje na prawdziwym btrfs, razem z D4
- [x] D7. `alm` widzi migawkę zrobioną przez menu i umie z niej wrócić
- [ ] D8. Zgodność ze Snapperem i Timeshiftem: ich własne narzędzia widzą po cofnięciu te same migawki co przedtem
- [ ] D9. btrfs na dwóch dyskach (RAID1); jeden odłączony: odmowa z powodem, zero zapisu
- [ ] D10. Dysk tylko do odczytu i dysk z błędami odczytu (`dm-flakey`): komunikat, menu żyje dalej

## E. Powłoka

- [x] E1. Tylko do oglądania: zapis się nie udaje, suma dysku bez zmian
- [x] E2. Z zapisem: zmiana zostaje, po `exit` wraca menu, procesy z powłoki znikają
- [ ] E3. System bez powłoki, z uszkodzoną biblioteką C, z dowiązaniem `/bin` poza system: komunikat, powrót do menu
- [ ] E4. `kill -9`, Ctrl+C, Ctrl+D, `reboot` w powłoce: zawsze powrót do menu albo restart, nigdy zawieszenie

## F. Start z GRUB-a

- [x] F1. GRUB uruchamia DYBBUKA (`chainloader`), a DYBBUK system. Prawdziwy obraz GRUB-a, UEFI w maszynie
- [x] F2. Brak pliku na partycji EFI i plik ucięty w połowie: GRUB zgłasza błąd i wraca do swojego menu, zwykły wpis działa
- [~] F3. Skrypt instalujący: drugie uruchomienie niczego nie dubluje; cudza treść `custom.cfg` zostaje; usunięcie
      przywraca stan sprzed co do bajtu; brak miejsca lub partycji EFI: odmowa przed pierwszym zapisem
      Jest wszystko poza brakiem miejsca na partycji EFI
- [~] F4. Domyślny wpis GRUB-a i kolejność startu w UEFI bez zmian po instalacji i po usunięciu
      Jest domyślny wpis. Brakuje: porównania kolejności startu w UEFI
- [x] F5. Restart z DYBBUKA prowadzi z powrotem do GRUB-a

## G. Sprzęt udawany

- [x] G1. Monitor i zwykła klawiatura, osobno port szeregowy
- [ ] G2. NVMe, SATA, USB i karta SD jako dysk systemu
- [ ] G3. 1, 2 i 16 procesorów; 1 GiB, 2 GiB i 16 GiB pamięci
- [ ] G4. Klawiatura USB podłączona dopiero w menu; dysk USB odłączony w menu
- [ ] G5. Ekrany 800x600 i 3840x2160: całe menu widoczne, pytanie i klawisze nieucięte

## H. Laptop, w tej kolejności

GRUB zostaje przez cały czas i pozostaje domyślny. Przed H2 mają być pod ręką: pendrive, który startuje, i kopia ważnych plików.
Do następnego etapu przechodzi się tylko po zaliczeniu poprzedniego.

- [x] H0. **Tylko odczyt, w działającym systemie.** `sudo dybbuk list`. Zaliczone: widać wszystkie systemy i kernele, żaden zwykły
      system nie ma dopisku „cannot be started”. Wykonane 2026-12-25: 3 systemy, 40 migawek; wyszły zbędne kontenery na liście
      i migawki `@gentoo-snapshots` bez opisu, oba poprawione
- [x] H1. **Instalacja obok GRUB-a.** Plik na partycji EFI i jeden wpis w `custom.cfg`. Zaliczone: zwykły wpis GRUB-a startuje jak dotąd.
      Wykonane 2026-12-26
- [ ] H2. **Samo menu.** W GRUB-ie wybrać DYBBUKA, przejść po liście, wyłączyć klawiszem `p`. Zaliczone: obraz i klawiatura działają,
      lista jak w H0, potem zwykły start przez GRUB-a i `sudo btrfs device stats /` z samymi zerami
- [~] H3. **Start obecnego systemu.** 2026-12-26 wystartował Aludel: NVIDIA i AMD, Wi-Fi, sieć, karty dźwiękowe. Brakuje: CachyOS,
      dźwięku, Bluetooth i touchpada sprawdzonych ręką, porównania dziennika. Zaliczone: pulpit, grafika NVIDIA i AMD, Wi-Fi, dźwięk, Bluetooth, touchpad, `efibootmgr` i
      `journalctl -b -p err` bez nowych błędów wobec startu przez GRUB-a
- [ ] H4. **Pozostałe kernele i drugi system**, każdy po razie, z tą samą listą co H3
- [ ] H5. **„Raz” i domyślny.** Po trzy razy. Zaliczone: za każdym razem to, co wybrano
- [ ] H6. **Kopia migawki** (`c`) i start tej kopii. To pierwszy zapis na dysk laptopa. Zaliczone: kopia startuje, stary system nietknięty
- [ ] H7. **Cofnięcie kopii**, nie głównego systemu. Zaliczone: kopia cofnięta, główny system startuje przez GRUB-a i przez DYBBUKA
- [ ] H8. **Dwa tygodnie codziennego startu** przez wpis w GRUB-ie, w tym jedna aktualizacja kernela. Zaliczone: zero nieudanych startów
- [ ] H9. **DYBBUK pierwszy w UEFI, GRUB drugi.** Kolejne dwa tygodnie
- [ ] H10. **Usunięcie GRUB-a.** Dopiero teraz, i z pendrivem, z którego sprawdzono naprawę startu

**Kiedy przerwać:** nieudany start zwykłego wpisu GRUB-a, błąd w `btrfs device stats`, nowe błędy btrfs w dzienniku. Wtedy usunąć wpis
i plik z partycji EFI; niczego innego na laptopie instalacja nie zmienia.
