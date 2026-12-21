# TALLY — specyfikacja

Wersja dokumentu: 2026-12-02 (pierwszy szkic).

## Jednym zdaniem

**TALLY** — Tagging Assistant for Local Libraries (Yours).

Osobny program Qt, który uczy się tagów z Twojej własnej biblioteki, proponuje
tagi dla nowych zdjęć, pozwala je przejrzeć i zaakceptować, a zaakceptowane
zapisuje tak, żeby import lokalny B.LAIR_QT wczytał je razem ze zdjęciami.

## Problem

Zdjęcia spoza booru (własne, zapisane z innych stron, z dysku) trafiają do
B.LAIR_QT bez tagów albo z kilkoma wpisanymi ręcznie przy imporcie. Bez tagów
nie da się ich wyszukać ani zablokować, a ręczne tagowanie setek plików nikomu
się nie chce. Biblioteka ma już tysiące otagowanych obrazków: z nich da się
zgadnąć, jakie tagi pasują do nowych.

## Zasady

- **Niezależność.** Program nie używa kodu ani procesów HOARD i B.LAIR_QT, nie
  wymaga, żeby którykolwiek był zainstalowany ani uruchomiony, i nie wymaga w
  nich żadnych zmian. Jedyne punkty styku to pliki na dysku (niżej, *Kontrakt*).
- **Cudze dane tylko na życzenie.** Bazę B.LAIR_QT czyta tylko do odczytu.
  Pisze do niej wyłącznie wtedy, gdy przy przenoszeniu do folderu B.LAIR_QT
  zaznaczysz „Also add them to B.LAIR_QT's library” (od 0.3.0), i tylko to,
  co zapisałby jego własny import.
- **Nic bez akceptacji.** Propozycje to propozycje: na dysk trafia tylko to, co
  użytkownik przyjął.
- **Nie niszczy istniejących tagów.** Plik z tagami, który już jest, nie zostaje
  nadpisany: nowe tagi są dopisywane, a przy konflikcie program pyta.
- **Jawna jakość.** Program mierzy, jak dobrze zgaduje na Twojej bibliotece, i
  pokazuje to przed przeglądem, a nie obiecuje.
- **Lokalność.** Sieć tylko do jednorazowego pobrania modelu (sprawdzanego sumą
  SHA-256). Zdjęcia nigdzie nie wychodzą.

## Kontrakt z B.LAIR_QT (sprawdzony w kodzie 1.2.2)

- **Plik z tagami** leży obok obrazka jako ukryty `.<nazwa pliku>.txt`, np.
  `kot.jpg` → `.kot.jpg.txt`. Tagi są rozdzielone spacjami, w UTF-8
  (`DownloadManager::sidecarPathFor`, `writeSidecar`). W Windows plik ma atrybut
  ukryty.
- **B.LAIR_QT pisze takie pliki przy każdym pobraniu z tagami.** Foldery
  pobrań są więc gotowym materiałem do nauki nawet bez czytania bazy.
- **Import lokalny** (`LibraryImport::importPaths`) kopiuje plik do wybranego
  folderu, wczytuje tagi z jego pliku z tagami, dopisuje tagi podane w oknie
  importu i zapisuje plik z tagami przy kopii. Źródło to `Local`, a id posta to
  MD5 zawartości.
- **Import pomija** plik, którego MD5 jest już w bibliotece jako `Local`, oraz
  plik leżący w folderach biblioteki, który jest już zindeksowany. Tagów takich
  plików import nie zmieni.
- **Baza:** `$XDG_DATA_HOME/blairqt/blairqt/library.sqlite3`, tabela `posts`
  (`source`, `post_id`, `file_path`, `tags` rozdzielone spacjami).

## Przepływ

1. **Nauka.** Program zbiera otagowane obrazki ze źródeł, które wskażesz,
   liczy dla każdego wektor CLIP i trzyma go w swoim cache'u. Przy kolejnym
   uruchomieniu dolicza tylko nowe i zmienione pliki.
2. **Pomiar.** Na próbce otagowanych obrazków zgaduje tagi, udając, że ich
   nie zna, i pokazuje trafność (precision) i kompletność (recall).
3. **Folder do otagowania.** Wskazujesz folder (z podfolderami). Program
   liczy wektory i proponuje tagi z pewnością dla każdego.
4. **Przegląd.** Akceptujesz, odrzucasz, dopisujesz.
5. **Zapis.** Zaakceptowane tagi trafiają do plików z tagami obok zdjęć.
6. **Import.** W B.LAIR_QT robisz zwykły import lokalny tego folderu.

## Zakres wersji

### 0.1 — zgadywanie, przegląd, zapis

**Źródła nauki** (dowolna kombinacja, zapamiętana w ustawieniach):
- baza B.LAIR_QT, tylko do odczytu (domyślnie włączona, jeśli istnieje):
  `posts.file_path` i `posts.tags`, pliki, które jeszcze istnieją,
- foldery z plikami z tagami w formacie B.LAIR_QT, wskazane ręcznie: dla
  obrazków spoza biblioteki albo gdy B.LAIR_QT nie ma na tym komputerze.

Obrazki, które są w obu źródłach, liczą się raz (po ścieżce kanonicznej).
Tagi meta (`highres`, `absurdres`, `commentary_request`, rozmiary, źródła
i podobne) nie są proponowane. Ich listę można edytować.

**Zgadywanie:** najbliżsi sąsiedzi w przestrzeni CLIP, jak `guess_tags` w
HOARD 0.7.x, ale napisane od nowa. Bierze 10 najbliższych otagowanych obrazków
z wagą zależną od podobieństwa. Tag przechodzi, gdy jego udział ≥ progu
(domyślnie 0,35, suwak w oknie). Pewność tagu to ten udział.

**Duplikaty:** jeśli zdjęcie ma ten sam MD5 co obrazek z biblioteki, program
proponuje dokładnie jego tagi z pewnością 100% i ostrzega, że import pominie
ten plik albo utworzy kopię `Local`.

**Okno przeglądu:**
- siatka miniatur z liczbą przyjętych tagów i stanem: nieprzejrzane,
  przejrzane, zapisane, pominięte;
- panel zdjęcia: duży podgląd, tagi z paskiem pewności, klik przyjmuje lub
  odrzuca, tagi ponad progiem „pewne” (domyślnie 0,7) są przyjęte z góry;
- pole dopisania tagu z podpowiedziami ze słownika biblioteki, z liczbą
  obrazków, które go mają;
- operacje hurtowe na zaznaczonych: przyjmij tag, odrzuć tag, przyjmij
  wszystkie pewne;
- klawiatura: następne i poprzednie zdjęcie, przyjęcie wszystkich, pominięcie;
- podgląd zdjęć z biblioteki, z których wzięła się propozycja (dlaczego ten tag).

**Zapis:** tylko pliki z tagami obok zdjęć, w formacie B.LAIR_QT. Istniejący
plik z tagami jest łączony z nowymi tagami, bez duplikatów. Przed zapisem
podsumowanie: ile plików, ile nowych tagów, ile istniejących plików z tagami
zostanie zmienionych. Postęp przeglądu jest zapamiętany, więc można przerwać
i wrócić.

**Czego nie robi:** wideo (pomijane i wymienione w raporcie), zapis do bazy
B.LAIR_QT, zmiana tagów plików, które już są w bibliotece.

### 0.2 — lepsze zgadywanie

- **Zrobione:** klasyfikator dla każdego tagu (regresja grzbietowa na wektorach
  CLIP, wszystkie tagi naraz), łączony z sąsiadami regresją logistyczną; od
  150 obrazków. Trafność wyraźnie w górę, ale tagi z 2–4 obrazków dalej
  znajduje rzadko: na nie lepszy jest WD14.
- **Zrobione:** trafność tag po tagu, z „Nigdy nie podpowiadaj”.
- Opcjonalny drugi model: tagger WD14 (ONNX) ze słownikiem Danbooru, dla tagów,
  których biblioteka jeszcze nie ma. Wyłączony domyślnie, pobierany na żądanie.
- Wiersz poleceń: `tally suggest <folder> --json`, `tally accept
  --min <pewność>` do pracy bez okna.

### Później

- Klatka z wideo jako obraz do zgadywania.
- Inne formaty plików z tagami (np. `nazwa.txt` z przecinkami do zbiorów
  treningowych, XMP).
- **Port na Windows** (cel dodany 2026-12-03). Część już jest: ukryty plik z
  tagami (`Sidecar`), ścieżki modeli ONNX jako `wchar_t` (`ClipEncoder`,
  `Wd14Tagger`), przenoszenie bez kopiowania przez `rename` (`Mover`, między
  dyskami też odmawia), kosz przez `QFile::moveToTrash` (Kosz systemu). Do
  zrobienia:
  - **Gdzie B.LAIR_QT trzyma dane.** Jego `QSettings` w Windows to rejestr
    (`HKCU\Software\blairqt\blairqt`), nie plik `blairqt.conf`: `downloadDir`
    i język trzeba czytać stamtąd (`Paths::blairqtSettings`,
    `blairqtDownloadDir`, `Appearance`). Baza: jego `AppDataLocation`
    (`%APPDATA%/blairqt/blairqt/library.sqlite3`), nie
    `GenericDataLocation` jak teraz w `Paths::blairqtLibrary`. Sprawdzić na
    zainstalowanym B.LAIR_QT dla Windows.
  - **Ścieżki bez wielkości liter.** Porównania „czy folder jest w folderze
    B.LAIR_QT” (`BlairqtLibrary::pathUnder`, okno przenoszenia) i ścieżki w
    bazie B.LAIR_QT muszą iść za tym, jak B.LAIR_QT je zapisuje w Windows
    (litera dysku, `/`), inaczej jego drzewo folderów ich nie znajdzie.
  - **ONNX Runtime** z tej samej paczki NuGet co dla Ubuntu 24.04
    (`packaging/fetch-onnxruntime.sh`, wariant `win-x64`), DLL obok programu.
  - **Wydanie:** zadanie Windows w `build.yml`/`release.yml` (MSVC, Qt 6,
    `windeployqt`), instalator albo ZIP; test w maszynie Windows (WinBoat).

## Technika

- **C++20, Qt 6** (Widgets, jak B.LAIR_QT i HOARD), CMake.
- **ONNX Runtime** do CLIP: jeden program bez Pythona i PyTorcha. Domyślnie CPU,
  GPU (CUDA, ROCm, MIGraphX) jako opcja, jeśli paczka ONNX Runtime je ma.
- **Model:** CLIP ViT-B/32 od OpenAI (MIT), ten sam co w dodatku CLIP HOARD-a,
  wyeksportowany raz do ONNX skryptem z `tools/` i wydany jako plik do
  pobrania z sumą SHA-256. Przygotowanie obrazu jak w CLIP: 224 px, środek,
  normalizacja CLIP.
- **Cache:** SQLite w `$XDG_CACHE_HOME/tally/`: ścieżka, rozmiar, mtime,
  MD5, wektor float32 znormalizowany. Wyszukiwanie sąsiadów to mnożenie macierzy
  (Eigen albo pętla z SIMD). Dziesiątki tysięcy wektorów 512-wymiarowych
  mieszczą się w pamięci.
- **Stan przeglądu:** ta sama baza, tabela na folder i plik.
- **Wygląd:** motywy B.LAIR_QT (te same pliki `curated_themes.json`, czytane,
  jeśli są), języki en/pl/de/da/ru jak w obu programach.
- **Licencja:** MPL-2.0, jak pozostałe.

## Ryzyka

- **Mała, „wsobna” biblioteka:** częste tagi wyjdą dobrze, rzadkie słabo albo
  wcale. Pomiar w kroku 2 ma to pokazać wprost, zanim ktoś zaufa wynikom.
- **Czas pierwszej nauki:** wektory dla całej biblioteki na CPU. Do
  zmierzenia na prawdziwej bibliotece. Potem tylko przyrostowo.
- **Kontrakt może się zmienić:** jeśli B.LAIR_QT zmieni format pliku z tagami,
  ten program musi pójść za nim. Format jest opisany wyżej z odnośnikami do kodu.

## Decyzje



Ustalone 2026-12-02: nazwa TALLY (Tagging Assistant for Local Libraries (Yours)); licencja MPL-2.0; 0.1 czyta bazę B.LAIR_QT (tylko do odczytu).
