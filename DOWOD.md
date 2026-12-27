# Dowód, że program robi to, co obiecuje

Dotyczy programu `src/` (C++), który działa jako proces 1 nad małym Linuksem. Stan kodu: 2026-12-25.

To jest rozumowanie na papierze, zapisane przy kodzie, a nie dowód sprawdzony przez maszynę (Coq, Frama-C). Ma postać:
**jeśli** Linux, btrfs i sprzęt robią to, co w założeniach Z1–Z9, **to** zachodzą twierdzenia T1–T10. Gdzie przypadków jest skończenie
wiele i da się je policzyć, liczy je program `tests/exhaustive.cpp`; takie miejsca mają znak **[wyliczone]**. Czego dowód nie
obejmuje, mówi rozdział 5.

## 1. Założenia

| | Założenie | Skąd |
|---|---|---|
| Z1 | Wywołania systemowe robią to, co w ich opisie, i zwracają błąd, gdy tego nie zrobiły. Kompilator i biblioteka C++ są poprawne | podstawa wszystkiego |
| Z2 | Nikt inny nie zmienia dysków, gdy działa menu. Jest jedynym programem w pamięci | mały kernel nie uruchamia nic poza `/init` |
| Z3 | btrfs zamontowany z `ro,rescue=nologreplay` niczego nie zapisuje | `check_ro_option` w `fs/btrfs/super.c`; suma całego dysku w `tests/vm/` |
| Z4 | Jedna zamiana nazw (`RENAME_EXCHANGE`), jedno `rename`, jedno utworzenie i jedno usunięcie to za każdym razem jedna transakcja btrfs. Po zaniku prądu na dysku jest stan po pewnej liczbie **początkowych** operacji, nigdy połowa operacji | `btrfs_rename_exchange` w `fs/btrfs/inode.c`: jeden uchwyt transakcji |
| Z5 | Dysk nie kłamie: co potwierdził po opróżnieniu bufora, to ma | cecha sprzętu |
| Z6 | Gdy brakuje pamięci, Linux kończy zwykły proces, nigdy proces 1, a zakończonemu procesowi zabiera całą pamięć, pliki i montowania | `oom_unkillable_task` w `mm/oom_kill.c`, `do_exit` |
| Z7 | `kexec_file_load` ładuje dokładnie te bajty kernela, initramfs-u i argumentów, które dostał, a `reboot(KEXEC)` skacze do nich | interfejs Linuksa |
| Z8 | Kernel i initramfs wybranego systemu są sprawne i słuchają `root=` oraz `rootflags=` | to już nie nasz program |
| Z9 | Co ma być montowane w systemie, stoi w jego `/etc/fstab`, a o uśpieniu mówi swap, `resume=` albo zmienna `HibernateLocation` | zwyczaj dystrybucji |

## 2. Co program ma robić

| Funkcja | Twierdzenie |
|---|---|
| Znaleźć wszystkie systemy i migawki | T1 |
| Uruchomić dokładnie to, co wybrano | T2 |
| Uruchomić samo to, co ustawiono, a „raz” tylko raz | T3 |
| Nie zmienić dysku bez zgody | T4 |
| Nie zniszczyć uśpionego systemu | T5 |
| Cofnąć system do migawki: całość albo nic | T6 |
| Zrobić z migawki nowy system | T7 |
| Podać hasło dalej, a nie zostawić go na dysku | T8 |
| Zawsze wrócić do menu albo skoczyć | T9 |
| Nie psuć pamięci, nie gubić jej, nie zjadać całej i nie wywracać komputera | T10 |

## 3. Twierdzenia

### T1. Każdy system jest na liście dokładnie raz

Dla każdego zamontowanego btrfs każdy subwolumin, który ma `os-release` (niepusty, do 1 MiB), jest na liście dokładnie raz.
Wyjątki: warstwa kontenera, część migawki, obok której leży `boot-root` (na liście jest wtedy ten `boot-root`), subwolumin głębiej niż 64 poziomy
i ze ścieżką dłuższą niż około 4000 bajtów.

1. `search_tree` pyta btrfs o elementy w porządku kluczy. `advance_key` daje bezpośredni następnik klucza (obiekt, typ, offset):
   zwiększa najmniej znaczące pole, które nie jest największe, a niższe zeruje. Nie ma klucza pomiędzy, więc nic nie wypada
2. Kończy się, gdy odpowiedź jest pusta albo następnika nie ma. Limit 100 000 pytań daje **błąd**, nie krótszą listę
3. `full_path` idzie od subwoluminu do góry po dowiązaniach wstecznych. Każdy istniejący ma dokładnie jedno, więc ścieżka jest jedna
4. `find_installations` bierze każdy subwolumin raz i wstawia go w dokładnie jedno miejsce: do systemów albo do migawek. Każda
   migawka trafia potem albo pod jeden system (`find_origin` zwraca jeden), albo do sierot, które stoją same. ∎

### T2. Startuje dokładnie to, co wybrano

Jeśli wybrano system S i kernel K, to albo skok następuje do obrazu K z `/boot` systemu S, z jego initramfs-em i z argumentami,
które kernel czyta jako „korzeń to S”, albo jest komunikat i nic nie skacze.

1. *Wybór jest poprawny.* `chosen_kernel()` daje kernel tylko, gdy system nie ma `problem`, a numer jest mniejszy od liczby
   kerneli. `start()` bez kernela zwraca `None` **[wyliczone]**
2. *Pliki są właściwe.* Są otwierane względem katalogu S przez `openat2` z `RESOLVE_IN_ROOT`, więc dowiązanie nie wyprowadzi poza S.
   Od przeglądu do otwarcia nic się nie zmieniło (Z2, montowanie tylko do odczytu)
3. *Są całe.* `append` czyta do końca pliku, a każdy błąd odczytu, zapisu i plik pusty kończy się błędem. Części dzieli dopełnienie
   do 4 bajtów i 4 zera, które rozpakowujący kernel pomija
4. *Argumenty.* Lemat A
5. Za długie argumenty (ponad 2047 znaków) kernel odrzuca sam. Każdy krok zwraca `Result`, a `jump()` jest osiągalny tylko, gdy
   `load_kernel` się powiódł. Reszta z Z7. ∎

**Lemat A.** W wyniku `arguments_for_root` kernel widzi dokładnie jedno `root=`, jedno `rootfstype=`, jedno `rootflags=` z jednym
subwoluminem i jedno z `ro`/`rw`; wskazują one S.

- Nasze cztery stoją na początku. Z argumentów systemu wypadają wszystkie, które po zdjęciu cudzysłowów zaczynają się od tych nazw.
  Zostaje więc po jednym
- `split_arguments` dzieli tam, gdzie kernel: poza cudzysłowem, na białych znakach. Kernel uznaje za nie także `\v`, `\f` i bajt 0xA0.
  Dodatkowy podział w reszcie nie rusza naszych czterech, bo stoją przed nią, i nie zlepia niczego
- Ścieżka jest pisana po nazwie tylko z liter ASCII, cyfr i `_@/.-+:`. Żaden z tych znaków nic nie znaczy dla kernela ani dla skryptów
  initramfs-u. Każda inna jest pisana numerem, same cyfry
- **[wyliczone]** 54 241 układów do 4 argumentów z 15 trudnych (także w cudzysłowach) i 65 025 nazw, czyli każda para bajtów;
  czytane tak, jak `next_arg` z `lib/cmdline.c`

Uwaga: gdyby któryś z argumentów systemu zawierał 0xA0 tuż przed `root=`, kernel zobaczyłby drugie. To samo zobaczyłby bez DYBBUKA.
Argumenty zmienione ręcznie klawiszem `e` idą tak, jak je wpisano.

### T3. Start bez człowieka

Gdy nic nie jest uśpione (o tym mówi T5):

(a) Bez klawisza startuje tylko ustawione „raz”, a bez niego domyślne, a bez niego jedyny system. (b) „Raz” działa najwyżej raz.
(c) Zawsze można to zatrzymać. (d) Po nieudanym starcie i po menu, które się zepsuło, nic nie startuje samo.

- (a) `ask` zwraca `Start` bez klawisza tylko przy odliczaniu, a odliczanie jest tylko, gdy `begin` dał liczbę sekund. Daje ją tylko,
  gdy `menu.choose` znalazł wybrany system z kernelem, a wybór pochodzi z `automatic_choice`, czyli z tej listy w tej kolejności
- (b) `take_once` najpierw usuwa zmienną, potem **czyta ją jeszcze raz**. Zwraca wybór tylko, gdy już jej nie ma. Wszystko, co dzieje
  się później, także zanik prądu i kernel, który pada, zastaje zmienną usuniętą
- (c) Między pokazaniem menu a startem jest co najmniej 0,7 s, także przy czekaniu równym 0. Każdy klawisz kasuje odliczanie
  **[wyliczone]**
- (d) `may_start_by_itself` jest fałszem przed każdym `finish` i w każdym menu, które nie jest pierwsze. ∎

### T4. Dysk nie zmienia się bez zgody

Zanim człowiek naciśnie `y` na pytanie o tę właśnie zmianę, na żadnym dysku nic nie jest zapisywane.

1. Wszystkie miejsca w `src/`, które otwierają coś do zapisu, montują, tworzą lub usuwają, to cztery grupy: (i) `/run`, `/dev`, terminale
   i device mapper, czyli pamięć; (ii) zmienne UEFI; (iii) montowanie tylko do odczytu z `nologreplay` (Z3); (iv) `mount_for_writing`
   i powłoka z zapisem. Urządzenia blokowe są otwierane wyłącznie `O_RDONLY`
2. Grupa (iv) jest osiągalna tylko z `carry_out`, a ono tylko, gdy akcja to `Confirmed` i jest propozycja. `ConfirmedOnlyLook` daje
   dostęp `ReadOnly`, czyli znów grupę (iii)
3. Menu zwraca `Confirmed` tylko, gdy poprzednio stało pytanie i ostatni klawisz to `y` **[wyliczone]**: 69 905 ciągów do 4 klawiszy
   z 16, osobno dla jednego i dwóch systemów. Ogólnie: `press` zdejmuje pytanie przy każdym klawiszu, a `Confirmed` jest tylko w polu `yes`
   pytania
4. Odpowiedź dotyczy tego pytania, które widać: propozycja jest zastępowana przy każdym nowym pytaniu, klawisze sprzed pokazania pytania
   są wyrzucane, a reszta paczki klawiszy przepada (`break`). ∎

Zmienne UEFI zmienia klawisz `d` i samo „raz” (T3). To jest w opisie i nie dotyczy dysków.

### T5. Uśpiony system

Jeśli uśpienie jest widoczne (Z9), to bez pytania można tylko obudzić jedyny system, a na dysk nie da się nic zapisać z menu.

- Swap: `recognize` sprawdza podpis na każdym urządzeniu. Plik: `resume_offset=` z argumentów systemu; urządzenie nazwane w nieznany
  sposób oznacza sprawdzenie wszystkich. systemd: zmienna UEFI
- `propose` zwraca wtedy błąd dla cofania i kopii, a powłoka ma `yes = ConfirmedOnlyLook`
- `start()` pomija pytanie tylko dla jedynego systemu, nigdy dla jego migawki **[wyliczone]**. Bez człowieka działa `choice_to_wake`,
  który przy kilku systemach nie wybiera żadnego
- Nieznany, zamknięty swap: tego nie da się stwierdzić, więc pytanie zawiera ostrzeżenie. ∎

### T6. Cofanie: całość albo nic

Plan ma części i = 1..n; część to (źródło sᵢ, miejsce pᵢ, przechowanie kᵢ). Stan to funkcja ścieżka → zawartość. Na początku pᵢ ma
zawartość Oᵢ (obecny system), a sᵢ ma Mᵢ (migawka).

**Warunki, które sprawdza plan** (`check_places`, `plan_going_back`):

- W1. Miejsca są parami różne, źródła też, i żadne miejsce nie jest źródłem
- W2. Żadne miejsce nie leży w innym; p₁ to wybrany system, a s₁ to część `root`
- W3. Wszystkie kᵢ leżą w nowym katalogu D, który jeszcze nie istnieje (`make_new_directory` inaczej zawodzi), poza każdym pⱼ (plan
  odmawia, gdy tak nie jest), i są parami różne, bo mają nazwy źródeł, a te są różne

**(a) Gdy nic nie zawodzi**, na końcu pᵢ ma kopię Mᵢ, a kᵢ ma Oᵢ.

Wszystkie kopie są przed pierwszą zamianą, więc sᵢ ma jeszcze Mᵢ i po kopiowaniu kᵢ = kopia Mᵢ. Zamiana i-ta dotyka tylko pᵢ i kᵢ.
Z W1 i W3 żadna inna ich nie dotyka, więc po niej pᵢ = kopia Mᵢ, kᵢ = Oᵢ i tak zostaje. Subwoluminy z wnętrza pᵢ poszły razem
z nim do kᵢ, a `move` przenosi je pod starą ścieżkę; który nie może, zostaje w kᵢ i jest wymieniony w komunikacie. ∎
**[wyliczone]** 9724 opisy migawki, każdy układ do trzech części z trzech nazw i siedmiu miejsc: wynik jest taki jak wyżej albo
odmowa.

**(b) Gdy zawodzi jeden krok**, stan wraca do początkowego.

Po każdym udanym kroku `WayBack` dostaje jego odwrotność (kopia ↔ usunięcie, zamiana ↔ ta sama zamiana, `move` ↔ `move` z powrotem).
Odwrotności idą od ostatniej, więc każda zastaje dokładnie stan po swoim kroku. Przez indukcję po liczbie kroków wynik to stan
początkowy. Zostać może tylko pusty katalog `.alm-snapshots`. Sprawdzone dla każdego kroku w `tests/rollback.cpp`. ∎

**(c) Gdy zawodzi też cofanie zmian**, obecny system nie ginie.

Jedyny krok, który usuwa zawartość, to `remove_subvolume(kᵢ)`; pozostałe usuwają puste katalogi i nasz własny plik
`info`. Jest zapisany **przed** zamianami, więc wykonuje się po cofnięciu wszystkich. `go` zatrzymuje się na pierwszej porażce, więc gdy choć jedna zamiana nie wróciła, żadnego usunięcia nie ma. Gdy
wróciły wszystkie, kᵢ zawiera kopię, nie Oᵢ. Sprawdzone dla każdej pary kroków. ∎

**(d) Gdy zniknie prąd.** Na dysku jest stan po pewnej liczbie początkowych operacji (Z4).

- *Jedna część:* p₁ zmienia się w jednej operacji, więc w każdym takim stanie jest całym starym albo całym nowym systemem. Obecny system
  jest w p₁ albo w k₁. **To zachodzi bez dalszych założeń**
- *Kilka części, subwoluminy z wnętrza i domyślny subwolumin:* stan między dwiema zamianami byłby
  mieszany. Trafi na dysk tylko, gdy btrfs zapisze transakcję dokładnie pomiędzy nimi. Ostatnia kopia zawsze kończy transakcję, nowa ma więc ułamek sekundy, a zegar btrfs
  czeka 30 s. Zapisać wcześniej może jednak brak miejsca albo wznowiony `balance`. **Tu dowodu nie ma, jest tylko małe
  prawdopodobieństwo.** Nic wtedy nie ginie: wszystko jest pod D
- Po komunikacie o sukcesie nowy stan jest na dysku: `syncfs` jest przed nim (Z5)

**(e) System po cofnięciu jest w jednym wieku.** Plan odmawia, gdy cały `/usr`, `/etc`, `/opt` albo jedyna lista pakietów jest poza migawką: na
innym dysku, w innym subwoluminie z `fstab` (`check_mounts`) albo w subwoluminie wewnątrz systemu (`check_inside`).
**[wyliczone]** dla 14 katalogów. Montowanie zapisane gdzie indziej niż w `fstab` wyklucza Z9.

### T7. Kopia

`make_copy` tworzy tylko nową ścieżkę: `plan_copy` odmawia, gdy jest zajęta, a btrfs nie nadpisze istniejącej. Zmienia tylko plik
`fstab` w tej kopii. Gdy krok zawiedzie, usuwa właśnie ją. Żadna inna ścieżka nie jest celem zapisu, więc istniejące systemy zostają
nietknięte. Kopia nie dzieli części z oryginałem, bo plan odmawia przy więcej niż jednej części. ∎

### T8. Hasła

Hasło nie trafia na dysk, do zmiennych UEFI ani do argumentów kernela.

- Hasło czytają tylko: wyliczenie klucza, `Vault` i `make_handover`. Wynik ostatniego idzie jedynie do `/run/initramfs` (pamięć)
  i stamtąd do `kexec`. Dysk jest wtedy zamontowany tylko do odczytu, a swapu nikt nie włącza
- Do systemu idą hasła tylko tych dysków, na których leży albo które sam nazywa (`make_handover`, pierwszy warunek w pętli)
- Plik w `/run` jest nadpisywany i usuwany po załadowaniu, także przy błędzie. Klucze w device mapperze są zamykane przed skokiem

Dowód dotyczy dróg, którymi program przekazuje hasło. Nie mówi, że w pamięci nie zostaje żaden ślad: stosu, rejestrów i bufora terminala
nikt tu nie wyczerpał (punkt B11 w [PLAN-TESTOW.md](PLAN-TESTOW.md)). ∎

### T9. Program się nie zatrzymuje

- Każda pętla ma limit albo w każdym obrocie skraca skończony tekst. Bez końca czekają trzy: menu na klawisz, powłoka na człowieka
  i pętla procesu 1. Rekurencji nie ma
- `run_menu` wychodzi tylko z komunikatem albo skokiem i jest wtedy wołane od nowa. Gdy rzuci wyjątkiem albo się zepsuje, menu
  przywraca T10

Poza tym jest sterownik, który sam się zawiesi (na przykład na chorym dysku); wtedy czeka i program. ∎

### T10. Pamięć

**(a) Program nie czyta ani nie pisze poza swoją pamięcią.**

1. Clang wypisuje każde miejsce, w którym pamięć jest używana przez wskaźnik bez znanego końca. W całym `src/` jest **jedno**: argumenty,
   które kernel daje funkcji `main`. Przy drugim `tests/check.sh` zgłasza błąd
2. Cała reszta idzie przez pojemniki, a te także w gotowym programie porównują numer z rozmiarem (`_GLIBCXX_ASSERTIONS`). Zły numer kończy
   menu, zamiast ruszyć cudzą pamięć; wtedy działa (e)
3. Do bufora o stałym rozmiarze kopiuje tylko `copy_into`, które tak samo porównuje rozmiary
4. Wywołania systemowe dostają adres i rozmiar z tego samego obiektu
5. Obce dane czytają `slice` i `read_little`, które znają koniec; setki tysięcy uszkodzonych próbek idą przez sanitizery
6. Kilka wątków ma tylko Argon2. Każdy pisze własny pas, a z cudzych czyta tylko ćwiartki skończone przez wszystkich

Jednego rodzaju błędu te kroki same nie wykluczają: użycia widoku albo iteratora, gdy jego tekstu czy listy już nie ma. Przeciw temu są ostrzeżenia
Clanga (`-Wdangling`), przegląd i wszystkie testy pod sanitizerem adresów, który nic nie znalazł. To mocna przesłanka, nie dowód; dowodem jest wtedy (e). ∎

**(b) Oddaje wszystko, i to raz.** W programie nie ma `new` ani `delete`: każdy kawałek ma jednego właściciela, który oddaje go na końcu, także przy
błędzie. **[wyliczone]** Sześć rodzajów pracy prosi o pamięć 1810 razy. Każda prośba po kolei dostała odmowę: za każdym razem wróciło wszystko, a ta
sama praca potem się udała. Po 300 powtórzeniach zajęte jest tyle, co po jednym. ∎

**(c) Nie zjada całej.** `limit_memory` pozwala menu na 7/8 wolnej pamięci i pilnuje tego Linux. Prośba ponad to jest błędem, który program widzi.
Hasło, które potrzebuje więcej, i kernel z initramfs-em, które nie zmieszczą się trzy razy, dostają odmowę z liczbą MiB. Stos: nic nie woła
samego siebie, więc wszystkie funkcje programu razem, każda raz, to jego górna granica: 274 KiB z 8 MiB, a w wątkach 12 z 256 KiB. ∎

**(d) Brak pamięci nie zostawi zmiany na dysku w połowie.** Przed pierwszym krokiem `has_room_for` naprawdę bierze więcej, niż potrzebują wszystkie
kroki, i oddaje. Nikt inny w tym procesie nie bierze pamięci w międzyczasie. **[wyliczone]** 2676 prób z każdą ilością pamięci, małymi krokami:
albo nic się nie zmieniło, albo wszystko. ∎

**(e) A gdyby mimo to się zepsuł, komputer działa dalej.**

1. Menu jest zwykłym procesem. Proces 1 to tylko `keep_running`: `fork`, `waitpid` i `nanosleep` w pętli. Nie bierze pamięci, nie czyta obcych
   danych i nie ma wyjścia z pętli, więc sam się nie kończy ani nie psuje
2. Proces nie może pisać do pamięci innego, więc błąd w menu nie sięga procesu 1
3. Gdy zabraknie pamięci, Linux kończy menu, a nie proces 1 (Z6)
4. Z menu znika jego pamięć, pliki, montowania i powłoka. Otwarte zaszyfrowane dyski zamyka następne menu
5. Nowe menu nic samo nie uruchamia i mówi, co się stało
6. Gdy skończyły się już dwa, następne nie oglądają dysków, dopóki nie naciśniesz `u` (`run_menus`). Coś na dysku, co za każdym razem psuje
   menu, nie może więc zabrać go z ekranu: czyta ono wtedy już tylko zmienne UEFI i nazwy
   otwartych dysków i rysuje pustą listę ∎

Czego to nie da: z dysku, który za każdym razem psuje menu, nie da się z niego uruchomić systemu. Menu może wtedy zrestartować albo wyłączyć komputer,
a system trzeba uruchomić inaczej, na przykład GRUB-em obok.

Menu, które padnie w środku zmiany, jest jak zanik prądu: działa T6 (d), z jego jednym wyjątkiem.

## 4. Co znalazło pisanie dowodu

Miejsca, w których kod nie spełniał własnego opisu. Każde najpierw pokazał test, potem zostało poprawione.

| Krok dowodu | Co było | Skutek |
|---|---|---|
| T10e | całe menu było procesem 1 | każdy jego błąd albo brak pamięci zatrzymałby cały komputer |
| T10b | klamry w klamrach, błąd GCC od 12 do 16 (PR c++/125771) | podwójne zwolnienie pamięci, gdy jej zabraknie |
| T10d | przed zmianą na dysku nikt nie sprawdzał pamięci | system zmieniony w połowie |
| W1 | opis migawki mógł podać to samo miejsce dwa razy | po cofnięciu na miejscu systemu byłaby kopia `/usr`; obecny system zostałby w D |
| W2 | opis mógł nie mieć części `root` | jak wyżej |
| W3 | częścią systemu mogło być samo `.alm-snapshots` | btrfs odmówiłby w połowie i wszystko by wróciło; teraz jest odmowa przed pytaniem |
| T6e | subwolumin wewnątrz systemu (`@/var`) nie był sprawdzany | stare programy z nową listą pakietów |
| T6e | `/usr/` z ukośnikiem albo wiersz `fstab` bez opcji omijał kontrolę | części systemu w różnym wieku |
| Lemat A | `"root=/x"` w cudzysłowach zostawało | kernel wziąłby cudzy korzeń |
| Lemat A | nazwa z bajtem 0xA0 (na przykład `à`) była pisana wprost | kernel bez initramfs-u uciąłby ją w połowie |

## 5. Czego dowód nie obejmuje

- Linuksa, btrfs, UEFI, GRUB-a i sprzętu (Z1–Z9), a więc także tego, czy karta graficzna przeżyje `kexec`
- Tego, czy uruchomiony system dojdzie do pulpitu (Z8)
- Tego, co człowiek sam zrobi w powłoce: jest tam rootem, także w tej tylko do oglądania
- Kilku części przy zaniku prądu (T6d) i śladów haseł w pamięci (T8)
- Użycia pamięci po jej oddaniu: przetestowane, nie udowodnione (T10a). Gdyby się zdarzyło, komputer działałby
  dalej, ale menu mogłoby paść, pokazać coś złego albo, w samym środku zmiany, na którą się zgodziłeś, zrobić złą
- Błędów pamięci w samym Linuksie i zepsutych kości
- Poprawności szyfrów: tę sprawdzają znane wzorce i prawdziwe `cryptsetup` w testach
- Zgodności tego tekstu z kodem po zmianach. Kto zmienia `rollback.cpp`, `menu.cpp`, `settings.cpp` albo `init.cpp`, czyta odpowiedni punkt
  jeszcze raz; `tests/check.sh` powtarza części **[wyliczone]**
