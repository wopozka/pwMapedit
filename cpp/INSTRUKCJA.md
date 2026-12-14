# pwMapEdit – krótka instrukcja

Edytor map w formacie MP (Polish Format, np. mapy UMP) dla Windows 10/11 64-bit.

## 1. Pierwsze uruchomienie

1. Pobierz zip ze strony [wydań](https://github.com/wopozka/pwMapedit/releases) i **rozpakuj cały folder** `pwMapEdit`
   (program potrzebuje plików DLL i folderu `icons` obok siebie).
2. Uruchom `pwmapedit.exe` – nie trzeba niczego instalować.
3. Otwórz mapę: **File → Open**, przeciągnij plik `.mp` na okno albo na ikonę programu,
   albo **File → Open recent** (ostatnio otwierane pliki).

> ⚠️ **Pracuj na kopii mapy.** Zapis nie zachowuje jeszcze części danych (szczegóły w punkcie 8).

## 2. Oglądanie mapy

| Co chcesz zrobić | Jak |
|---|---|
| przesunąć mapę | przeciągnij **prawym** przyciskiem myszy |
| powiększyć / pomniejszyć | **Ctrl + kółko** myszy albo klawisze **=** lub **+** (także na klawiaturze numerycznej) i **-** |
| zmienić poziom szczegółów | klawisze **0–4** (View → Levels) |
| poziom szczegółów według skali | klawisz **.** (kropka) albo **View → Levels → Automatycznie**: powyżej 1:10 000 – Level 0, do 1:50 000 – 1, do 1:200 000 – 2, do 1:1 000 000 – 3, dalej – 4; włączony po uruchomieniu programu, wyłącza się po wybraniu konkretnego poziomu; bieżący poziom widać na pasku stanu („map level”) |
| ukryć POI, polilinie, polygony albo szlaki, żeby mapa była czytelniejsza | **View → Warstwy → POI / Polilinie / Polygony / Szlaki** – wyłączona warstwa znika razem z etykietami, ikonami, obwódkami i ikonami szlaków/routingu; jej obiektów nie można kliknąć, zaznaczyć ramką ani przyciągnąć do nich węzła (zaznaczenie z nich jest zdejmowane). Szlaki piesze i rowerowe (typy 0x10e00–0x10e0f) mają własną warstwę: wyłączenie polilinii ich nie ukrywa i odwrotnie (chodnik 0x16 i droga dla rowerów 0xd należą do polilinii). Gdy rysujesz, wklejasz albo dodajesz (np. bojki, zamiana polygon↔polilinia) obiekt z wyłączonej warstwy albo zmieniasz typ linii na taki z wyłączonej warstwy, warstwa włącza się sama. Wybór jest zapamiętywany |
| widzieć, co jest pod polygonami | **View → Wypełnienie polygonów → Transparentne** albo **Tylko kontury** – polygony bez wypełnienia, sam obrys w (przyciemnionym) kolorze polygonu; zaznaczony polygon wygląda tak samo w każdym trybie (wybór jest zapamiętywany) |
| lepiej widzieć jasne drogi (np. żółte) i kolej | **View → Obwódki dróg** – ciemniejsza obwódka pod każdą drogą, kolej z czarnym brzegiem i białymi przerwami, kolej podziemna/rozebrana tak samo, tylko szara (wybór jest zapamiętywany) |
| widzieć szlaki piesze i rowerowe | **View → Ikony szlaków** (domyślnie włączone) – wzdłuż szlaków pieszych i chodników ikona pieszego, wzdłuż szlaków rowerowych i dróg dla rowerów ikona roweru, w krążku w kolorze szlaku (chodnik i droga dla rowerów – biały krążek, szlak wielokolorowy – krążek w czterech kolorach); ikony widać od skali ok. 1:25 000 |
| widzieć zakazy ruchu i drogi płatne | **View → Ikony routingu** (domyślnie włączone) – na drogach 0x1–0xf według RouteParam: znak zakazu ruchu (pusty biały krążek w czerwonym pierścieniu) przy zakazach No emergency, No delivery, No car/motorcycle, No bus, No taxi, No truck; znak zakazu z pieszym (No pedestrian), rowerem (No bicycle) albo oboma rysunkami (oba zakazy); żółty krążek z symbolem € przy „Route is toll”; ikony jednej drogi stoją obok siebie w środku drogi (na długiej drodze – w środkach jej równych odcinków), widać je od skali ok. 1:25 000 |
| znaleźć nałożone drogi (zdublowane odcinki) | **View → Ikony nałożonych dróg** (domyślnie włączone) – fioletowy romb z dwiema kreskami na każdym odcinku, który mają dwie widoczne drogi (te same węzły na obu końcach, kierunek bez znaczenia; sam wspólny węzeł, np. skrzyżowanie, się nie liczy). Sprawdzane są tylko drogi (0x0–0xf, chodnik 0x16) w widocznej części mapy; ikony widać od skali ok. 1:10 000 (wybór jest zapamiętywany) |
| pracować w ciemnym albo jasnym oknie | **View → Motyw**: *Systemowy* (domyślnie, według ustawienia Windows lub pulpitu, zmienia się razem z nim), *Jasny* albo *Ciemny*. Zmienia się okno, panele i pasek narzędzi; sama mapa zostaje jasna. Wybór jest zapamiętywany |
| włączyć podkład z internetu | menu **Weblayers** (OSM, Geoportal, Google); **E** włącza/wyłącza |
| widzieć granice i numery działek ewidencyjnych | **Weblayers → Działki (Geoportal)** – nakładka z Krajowej Integracji Ewidencji Gruntów, niezależna od podkładu (można ją włączyć np. na ortofotomapie); leży pod obiektami mapy (polygony najlepiej ustawić na *Transparentne* albo *Tylko kontury*); serwer rysuje działki dopiero od skali ok. 1:15 000 |
| przejść do współrzędnych | **Ctrl+G** i wpisz np. `52.123456, 21.123456` |
| zapamiętać miejsce i wracać do niego | **Bookmarki → Dodaj bookmark…** zapamiętuje środek widoku pod podaną nazwą (domyślnie współrzędne). Wybór bookmarka z listy w menu **Bookmarki** centruje widok w tym miejscu bez zmiany skali. **Bookmarki → Usuń bookmarki…** pokazuje listę z polami wyboru: zaznacz te do usunięcia i kliknij **Usuń**. Bookmarki działają tylko dla bieżącej mapy: nie są zapisywane i znikają po otwarciu innej mapy albo zamknięciu programu. Bookmark o istniejącej nazwie zastępuje stary. Mapy w układzie UTM nie pozwalają dodać bookmarka |
| znaleźć ulicę w mapie | **Ctrl+F** (**Edit → Szukaj → Ulicy…**): nazwa ulicy i (opcjonalnie) miejscowość; wystarczą fragmenty słów w dowolnej kolejności (np. `Skłodowskiej Marii` albo `Marii Curie` znajdzie „Marii Skłodowskiej-Curie”), wielkość liter i polskie znaki nie mają znaczenia. Szukane są drogi (typy 0x0–0xf, chodnik 0x16) po Label/Label2/Label3, a miejscowość po polu `Miasto=`, `CityName` i miastach z numeracji. Numer drogi zapisany po kodzie oznaczenia (`~[0x01]`–`~[0x06]`, `~[0x1c]`, `~[0x1e]`, `~[0x1f]`, np. `~[0x05]12 Piotrkowska`) nie jest częścią nazwy – odcinki z numerem i bez numeru to jedna ulica (numer też można wpisać, np. `12 piotr`). Kilka wyników – lista do wyboru (najpierw te same słowa co zapytanie, potem zapytanie jako ciągły fragment nazwy, potem pozostałe; w każdej grupie najpierw dokładna miejscowość); wybrana ulica (wszystkie jej odcinki) jest podświetlona na niebiesko i pokazana na środku |
| znaleźć działkę ewidencyjną | **Ctrl+Shift+F** (**Edit → Szukaj → Działki…**): pełny identyfikator (np. `141201_1.0001.6509`) albo nazwa obrębu i numer (np. `Krzeszowice 100`); szuka usługa ULDK GUGiK (wymaga internetu). Kilka działek – lista do wyboru; wybrana działka jest podświetlona na niebiesko i pokazana na środku (nie bliżej niż 1:500). Działka spoza obszaru otwartej mapy nie jest pokazywana – okno podaje, jak daleko i w którą stronę od krawędzi mapy leży (np. „ok. 12,3 km na południowy zachód”), widok zostaje na miejscu; działka częściowo poza mapą jest pokazana z dopiskiem na pasku stanu |
| znaleźć adres | **Ctrl+Shift+A** (**Edit → Szukaj → Adresu…**): `miejscowość, ulica numer` (np. `Zgierz, Kościuszki 1`), `miejscowość numer` (miejscowości bez ulic), `miejscowość, ulica` albo sama `miejscowość`; szuka usługa UUG GUGiK (wymaga internetu, dane z rejestru punktów adresowych). Adres i miejscowość są pokazane niebieskim znacznikiem (adres nie bliżej niż 1:1000, miejscowość 1:20 000), ulica – podświetlonym przebiegiem. Kilka wyników albo wynik tylko podobny do zapytania (np. inna ulica) – lista do wyboru. Adres spoza otwartej mapy – okno z odległością i kierunkiem, jak przy działkach |
| dodać albo sprawdzić brakujące ulice z listy | **Tools → Dodaj/znajdź ulice z pliku…**: wklej (**Ctrl+V** albo **Wklej**) albo wczytaj z pliku listę ulic, po jednej w linii: `województwo,powiat,gmina,miejscowość,ulica`, np. `POMORSKIE,kartuski,Chmielno,Borzestowo,Akacjowa`. Znaki `-` i `+` na początku i końcu linii (np. z wyniku diff) oraz nagłówek są pomijane; polskie znaki zepsute przez złe kodowanie (np. `Bia³a`, `DĹuga`) są poprawiane; komórki można też poprawić ręcznie (dwuklik, **F2** albo pisanie – wynik wiersza się wtedy kasuje), a **Nowy wiersz** dodaje pusty wiersz do wpisania. **Dodaj** szuka każdej ulicy w usłudze UUG GUGiK (jak **Szukaj → Adresu**) i dodaje znalezioną do mapy jako Walkway (0x16) z bookmarkiem `miejscowość/ulica`; jeśli droga o tej nazwie w tej miejscowości już jest w mapie, ulica też jest dodawana, a bookmark dostaje dopisek ` - konflikt`. Wszystkie dodane ulice to jedna komenda undo. **Znajdź** szuka ulic w mapie (jak **Szukaj → Ulicy**) i tworzy bookmarki znalezionych. „Ta sama nazwa” (przy **Znajdź** i przy konflikcie) to te same słowa w dowolnej kolejności, myślnik liczy się jak spacja, a numer drogi przed nazwą jest pomijany: `Skłodowskiej-Curie Marii` z listy = `~[0x05]91 Marii Skłodowskiej-Curie` w mapie; ulica, w której pasuje tylko część słów (`Skłodowskiej`), jest tylko wypisana jako podobna. Wiersz zielony – znaleziona/dodana, pomarańczowy – konflikt, czerwony – nie znaleziono (powód i podobne nazwy w kolumnie *Wynik*). Przyciski działają na zaznaczonych wierszach, a bez zaznaczenia na wszystkich; wiersze już dodane i powtórzone nie są dodawane drugi raz. Dwuklik w kolumnie *Wynik* pokazuje znalezione miejsce, **Delete** usuwa zaznaczone wiersze. **Anuluj** przerywa wyszukiwanie i zamyka okno – lista zostaje do ponownego otwarcia |
| zrobić polilinię z ulicy znalezionej w UUG | po **Szukaj adresu** dla `miejscowość, ulica` (bez numeru), dopóki ulica jest podświetlona: **Edit → Szukaj → Utwórz polilinię z ulicy** – okno wyboru typu (domyślnie ostatnio używany typ drogi, inaczej 0x6); odcinki z UUG są łączone w ciągłe linie (rozgałęzienia i osobne części – osobne polilinie), polilinie dostają `Label=` z nazwą ulicy i `Miasto=` z miejscowością, powstają na bieżącym poziomie mapy (na poziomie > 0 ostrzeżenie) i są zaznaczone; jedno **Ctrl+Z** usuwa wszystkie. Pojedynczy adres ani miejscowość nie dają się zamienić. Program nie sprawdza, czy ulica już jest w mapie |
| zdjąć podświetlenie wyniku wyszukiwania | **Esc** (znika też przy kolejnym wyszukiwaniu i po otwarciu innej mapy); podświetlenie nie jest obiektem mapy – nie trafia do pliku ani do historii cofania |

## 3. Zaznaczanie i podstawowa edycja (narzędzie Select, klawisz **s**)

| Co chcesz zrobić | Jak |
|---|---|
| zaznaczyć obiekt | kliknij go; kolejne kliknięcia przełączają między obiektami leżącymi jeden na drugim |
| zaznaczyć kilka | **Ctrl+klik** (dodaje także mniejszy obiekt leżący na zaznaczonym) |
| odznaczyć | **Esc** |
| przesunąć obiekt | przeciągnij go lewym przyciskiem |
| usunąć | **Delete** |
| kopiować / wyciąć / wkleić | **Ctrl+C / Ctrl+X / Ctrl+V** – wklejone obiekty trafiają pod kursor |
| skopiować całą tabelę Extras zaznaczonego obiektu | **Ctrl+Alt+C** (szczegóły niżej) |
| cofnąć / ponowić | **Ctrl+Z / Ctrl+Y** (działa dla każdej zmiany) |
| zmienić typ, nazwę, adres, routing… | panel **Właściwości** po prawej (zaznacz jeden obiekt) |
| odwrócić kierunek linii | **Edit → Modyfikuj właściwości zaznaczenia → Odwróć polilinię**, klawisze **d**, potem **r**, albo przycisk w panelu Właściwości |
| zmienić Type, Label, EndLevel albo kierunek wielu obiektom naraz | **Edit → Modyfikuj właściwości zaznaczenia** albo skróty z klawiszem **d** (opis niżej) |

### Modyfikowanie właściwości zaznaczenia z klawiatury

Zaznacz obiekty (także kilka, **Ctrl+klik**) i naciśnij **d**, a potem drugi klawisz. Zmiana obejmuje wszystkie
zaznaczone obiekty, których dotyczy (pozostałe są pomijane), i cofa się jednym **Ctrl+Z**; wynik widać na pasku
stanu.

| Klawisze | Co robi |
|---|---|
| **d t** | **Type**: okienko z przeszukiwaną listą typów (zaznaczone obiekty muszą być jednego rodzaju – szczegóły w rozdziale 7) |
| **d f** | zamienia zaznaczone **polilinie na polygony** (f jak rysowanie polygonu) |
| **d b** | zamienia zaznaczone **polygony na polilinie** (b jak rysowanie polilinii) |
| **d e** | **Label** POI, polilinii i polygonów: okienko przy kursorze. Gdy obiekty mają różne Label, pole jest puste z napisem „(różne)”. Lista podpowiada ostatnio wpisane nazwy (fragment w dowolnym miejscu, np. `wir` → `Żwirki`) – wybierz strzałką i **Enter**. Puste pole usuwa Label; Label2 i Label3 zostają bez zmian |
| **d 0** … **d 5** | **EndLevel** = podana cyfra, od razu, bez okienka. Obiekt z danymi na wyższym poziomie (np. `Data3`) dostaje EndLevel równy temu poziomowi, żeby nie zniknął – pasek stanu to podaje. **d 0** usuwa EndLevel |
| **d d** | **kierunek** polilinii (DirIndicator): gdy choć jedna zaznaczona go nie ma – dostają go wszystkie, w przeciwnym razie wszystkie go tracą |
| **d r** | **odwraca** zaznaczone polilinie (wszystkie poziomy Data) |

### Wybór typu obiektu

Pole **Type** w panelu Właściwości można przeszukiwać: kliknij w nie i zacznij pisać. Lista podpowiedzi pokazuje
typy, które zawierają wpisany tekst w **dowolnym miejscu** opisu (wielkość liter nie ma znaczenia) – można więc
wpisać kod (`0x2f00`, `2f0`), kategorię albo fragment nazwy po polsku lub angielsku (`stacja`, `fuel`, `las`,
`residential`). Wybierz typ z listy strzałkami i **Enter** albo kliknięciem – zmiana trafia od razu do obiektu
(i do historii **Ctrl+Z**), a nowo rysowane obiekty tego rodzaju dostaną ten sam typ.

### Schowek: obiekty jako tekst MP

- **Ctrl+C** na zaznaczonych obiektach zapisuje w schowku także ich **zapis w formacie MP** – po wklejeniu do
  Notatnika albo innego pliku `.txt` widać dokładnie te rekordy, które trafiłyby do pliku mapy, np.:

  ```
  [POLYLINE]
  Type=0x6
  Label=Ulica
  Data0=(52.10000,21.00000),(52.10100,21.00100)
  [END]
  ```

- Działa to też w drugą stronę: zaznacz w edytorze tekstu jeden lub kilka rekordów (od `[POI]`/`[POLYLINE]`/
  `[POLYGON]` do `[END]`), skopiuj je i naciśnij **Ctrl+V** w oknie mapy – obiekty zostaną dodane do mapy
  (jedna operacja do cofnięcia **Ctrl+Z**) i zaznaczone. Można w ten sposób przenosić obiekty między mapami,
  poprawiać je ręcznie w tekście albo wklejać fragmenty innych plików `.mp`.
- Obiekty wklejone **z tekstu** trafiają w miejsce zapisane we współrzędnych `Data`. Obiekty skopiowane
  **w pwMapEdit** i wklejone od razu z powrotem trafiają **pod kursor**.

### Schowek: tabela Extras

Tabela **Extras** (dodatkowe pola rekordu, np. `Miasto=…`) ma własny schowek, gdy kursor jest w tabeli:

- zaznacz komórki i **Ctrl+C / Ctrl+X / Ctrl+V** (albo prawy przycisk → Kopiuj / Wklej); wklejanie zaczyna się
  od bieżącego wiersza i w razie potrzeby dopisuje nowe wiersze; **Delete** czyści zaznaczone komórki,
- **Ctrl+Alt+C** kopiuje **całą** tabelę Extras zaznaczonego obiektu bez zaznaczania komórek (kursor może być
  gdziekolwiek) – potem zaznacz inny obiekt, kliknij w jego tabelę Extras i **Ctrl+V**,
- w edytorze tekstu skopiowane Extras wyglądają jak wiersze `klucz<TAB>wartość`; wkleić do tabeli można też
  tekst w postaci `klucz=wartość` (np. linie skopiowane z pliku `.mp`) albo dwie kolumny z arkusza.

## 4. Edycja węzłów (klawisz **m**)

Kliknij linię albo polygon – na węzłach pojawią się kwadraty (pierwszy węzeł jest czerwony).
Na drodze z numeracją adresową pojawiają się też numery interpolowane między węzłami z numeracją
(jaśniejsze, rozłożone równo wzdłuż drogi). Nad edytowaną linią albo krawędzią edytowanego obszaru kursor
zmienia się w krzyżyk.

| Co chcesz zrobić | Jak |
|---|---|
| przesunąć węzeł | przeciągnij kwadrat |
| dociągnąć węzeł do węzła innego obiektu | przeciągaj z wciśniętym **Ctrl** (niebieskie kółko pokazuje miejsce) |
| usunąć węzeł | **Ctrl+klik** na kwadracie |
| dodać węzeł | **Shift+klik** na krawędzi albo **Insert** pod kursorem (za końcem linii – przedłuża ją) |
| dodać węzeł i od razu go przesunąć | przy kursorze-krzyżyku naciśnij krawędź i przeciągnij (z **Ctrl** – dociąga do węzła) |
| podzielić linię w węźle | najedź na kwadrat i naciśnij **s** |
| obrócić obiekt wokół jego środka ciężkości | kursor nad obiektem (polygon i zamknięta linia, np. rondo – także w środku), **Shift + kółko**: 1° na ząbek, z **Ctrl** 0,1°; kółko od siebie – w lewo. Obraca wszystkie poziomy Data; czerwony krzyżyk pokazuje środek, kąt widać na pasku stanu; cały obrót cofa jedno **Ctrl+Z** |
| ustawić numerację adresową / HLevel węzła | kliknij kwadrat → karta **Węzły** w panelu Właściwości |
| przejść do następnego / poprzedniego węzła | przy otwartej karcie **Węzły**: klawisz **n** / **p** (albo przyciski Następny / Poprzedni) |
| połączyć linie | zaznacz je (Ctrl+klik, w kolejności) → **Edit → Połącz polilinie** |

## 5. Rysowanie nowych obiektów

| Obiekt | Jak |
|---|---|
| punkt (POI) | klawisz **a**, kliknij na mapie |
| polilinia | klawisz **b**, klikaj kolejne węzły, **Enter** kończy |
| polygon | klawisz **f**, klikaj kolejne węzły, **Enter** kończy |
| okrąg (polilinia) | Tools → Polyline: circle; klik na okręgu, potem klik w środku |

- **Backspace** usuwa ostatni węzeł, **Esc** porzuca rysowany obiekt.
- Z wciśniętym **Ctrl** węzły przyciągają się do węzłów innych obiektów i punktów śladów GPS.
- Nowy obiekt dostaje typ ostatnio wybrany w panelu Właściwości – ustaw go od razu po narysowaniu.
- Obiekt powstaje na poziomie mapy, na którym rysujesz (na poziomie 1 dostaje Data1 zamiast Data0). Na poziomie
  wyższym niż 0 pierwsze kliknięcie pokazuje ostrzeżenie z numerem bieżącego poziomu, np. „Uwaga, rysujesz na poziomie 1, a nie na 0” – **OK**
  rysuje dalej, **Anuluj** rezygnuje. Zmiana poziomu w trakcie rysowania (też automatyczna przy powiększaniu)
  nie zmienia poziomu rysowanego obiektu. Zamiana śladów i waypointów GPS na polilinie i POI działa tak samo:
  obiekty trafiają na bieżący poziom, a na poziomie wyższym niż 0 pojawia się to samo ostrzeżenie (raz na całą zamianę).

## 6. Rysowanie po śladach GPS

1. Otwórz mapę, potem **File → Wczytaj ślady GPS** (pliki `.gpx` oraz `.gdb` z Garmin MapSource/BaseCamp)
   albo przeciągnij pliki na okno. Widok przesunie się na ślad.
2. Ślady i punkty są tylko podkładem – **nie zapisują się w mapie**. Lista jest w panelu **Ślady GPS**.
3. Rysuj drogę po śladzie: **b** i klikanie z **Ctrl** (węzły trafiają w punkty GPS),
   albo w panelu Ślady GPS prawy przycisk na śladzie → **Utwórz polilinię**
   (pole „Uproszczenie śladu” – im więcej metrów, tym mniej węzłów).
4. Waypoint → POI: prawy przycisk na waypoincie → **Utwórz POI** (nazwa trafia do Label).

## 7. Polygony i poziomy Data

- **Odejmowanie:** zaznacz duży polygon, potem **Ctrl+klik** mniejszy → **Tools → Odejmij polygony**
  (mniejszy wewnątrz → dziura; częściowo → wycięcie). Wariant „i usuń drugi” usuwa też odejmowany.
- **Zamiana:** zaznacz polygon albo polilinię → **Edit → Modyfikuj właściwości zaznaczenia → Zamień polygon na polilinię / polilinię na polygon**
  albo klawisze **d b** (na polilinię) / **d f** (na polygon).
- **Zmiana typu wielu obiektów:** zaznacz obiekty jednego rodzaju (same POI, same polilinie albo same polygony)
  → **Edit → Modyfikuj właściwości zaznaczenia → Zamień type** albo klawisze **d**, potem **t**. W okienku wpisz fragment nazwy
  albo numeru typu i naciśnij **Enter** (bierze pierwszy pasujący) albo wybierz typ z listy. Jedno **Ctrl+Z**
  cofa zmianę wszystkich obiektów. Przy zaznaczonych obiektach różnych rodzajów pojawia się ostrzeżenie
  i nic się nie zmienia.
- **Bojki wiadukt:** zaznacz co najmniej dwie drogi (**Ctrl+klik**) → **Tools → Dodaj bojki wiadukt** albo klawisze **d**, potem **w** – w każdym
  miejscu, gdzie drogi się przecinają, powstaje POI WIADUKT (0x1709). Wspólny węzeł (zwykłe skrzyżowanie)
  i droga kończąca się na drugiej nie są przecięciem; tam, gdzie POI wiadukt już stoi, nowy nie jest dodawany.
- **Bojki ślepy:** zaznacz drogi → **Tools → Dodaj bojki ślepy** albo klawisze **d**, potem **s** – POI SLEPY (0x1708) na każdym końcu zaznaczonej
  drogi, który nie ma wspólnego węzła z żadną inną drogą na mapie (kolej, rzeka itp. się nie liczą). Zamknięta
  linia (rondo) nie ma końców; tam, gdzie POI ślepy już stoi, nowy nie jest dodawany.
- **Części i poziomy:** panel Właściwości → karta **Elements**, prawy przycisk:
  - na „Poly: N” – **Usuń element**, **Ekstrahuj element** (część staje się osobnym obiektem),
    **Edytuj węzły** (także dla POI) – okno z węzłami, po jednym w linii: `szerokość długość`, np.
    `50.951950 18.251240`. Można zmieniać, dopisywać i usuwać linie; niezmienione węzły zachowują dokładną
    pozycję, numerację i Hlevel. W polygonie żadna część nie może zmienić charakteru (Outer zostaje Outer,
    Inner zostaje Inner tej samej części) – inaczej zmiana jest odrzucona z opisem w oknie. Część przecinająca
    samą siebie jest zapisywana z ostrzeżeniem na pasku stanu. Niedostępne w projekcji UTM,
  - kolumna **Inner/Outer** dotyczy tylko polygonów (polilinia i POI: N/A); kolumna **Pole/Długość** – pole
    polygonu (przy Outer netto, bez dziur) w m², od 1 km² w km², długość polilinii w m, od 1 km w km; liczba
    węzłów w podpowiedzi po najechaniu na tę kolumnę,
  - na „DataN” – **Przenieś na poziom** / **Skopiuj na poziom**.

## 8. Zapis

- **Ctrl+S** zapisuje, **File → Save map as** zapisuje pod nową nazwą. Przy zamykaniu z niezapisanymi zmianami
  program pyta: Zapisz / Nie zapisuj / Anuluj.
- Zapis **nie zachowuje jeszcze**: rekordów `[RESTRICT]` i `[SIGN]`, pól `CityName`, `CountryName`, `RegionName`,
  `CountryCode`, `ZipCode`, `DistrictName`, `RoadID`, linii `Nod*`, załączników z końca pliku (`;@File`, `;@WEBMAP`)
  oraz kodów pocztowych zapisanych samymi cyframi w `Numbers`.
- Program trzyma listę ostatnich plików w `.pwmapedit.ini` w katalogu użytkownika, a pobrane kafelki podkładu
  w `%LOCALAPPDATA%\pwMapEdit\cache\weblayers` (można je usunąć w dowolnej chwili).

## 9. Agent AI (serwer MCP)

Agent AI, np. Claude Code, może czytać i zmieniać otwartą mapę na polecenie („dodaj POI bankomat w…”,
„nadaj wszystkim drogom 0x6 w widocznym obszarze EndLevel=1”). Komunikuje się z programem przez protokół MCP.

- **Tools → Serwer MCP dla agenta AI** włącza serwer. Na pasku stanu pojawia się jego adres, domyślnie
  `http://127.0.0.1:8765/mcp`. Serwer przyjmuje połączenia tylko z tego komputera. Włączenie nie jest
  zapamiętywane. Z linii poleceń: `pwmapedit mapa.mp --mcp` albo `--mcp-port N`. Inny stały port ustawia klucz
  `mcp_port` w `.pwmapedit.ini`.
- Podłączenie w Claude Code (raz): `claude mcp add --transport http pwmapedit http://127.0.0.1:8765/mcp`.
- Agent może: odczytać informacje o mapie i listę typów, wyszukać obiekty w obszarze, odczytać ich rekordy MP,
  dodawać, zmieniać i usuwać obiekty, cofać i ponawiać, pokazać obiekty w widoku i zrobić zrzut widoku.
- **Brakujące ulice**: podaj agentowi listę „miejscowość, ulica” (do 50 naraz). Każda ulica jest szukana
  w usłudze UUG GUGiK (jak Edit → Szukaj → Adresu) i dodawana tak jak przez Edit → Szukaj → Utwórz polilinię
  z ulicy. Label to urzędowa nazwa, Miasto to miejscowość, a typ to 0x16 (Walkway), chyba że podasz inny.
  Dodawane są tylko dokładne trafienia w podanej miejscowości, leżące w obszarze mapy. Ulice, które już są
  w mapie (droga o tej nazwie w tej miejscowości: te same słowa w dowolnej kolejności, bez numeru drogi przed
  nazwą – jak przy Tools → Dodaj/znajdź ulice z pliku), są pomijane. Agent wypisuje ulice, których nie znalazł, z powodem
  i podobnymi nazwami z UUG (np. „Leśna” → „Podleśna”). W miejscu każdej dodanej ulicy powstaje bookmark
  „miejscowość, ulica” (menu **Bookmarki**), więc łatwo sprawdzić każdą z nich. Cofnięcie dodania ulic
  bookmarków nie usuwa – służy do tego **Bookmarki → Usuń bookmarki…**.
- Zmiany widać od razu. Każde polecenie agenta to **jedna komenda undo** z opisem „AI: …”, więc **Ctrl+Z**
  cofa całą jego operację. Pliku agent nie zapisuje – zapis zostaje w Twoich rękach.
- Pola, których program jeszcze nie zapisuje (`CityName`, `RoadID` itd. – rozdział 8), są przez serwer
  odrzucane, żeby zmiana nie przepadła po cichu.

Nowe wersje: https://github.com/wopozka/pwMapedit/releases
