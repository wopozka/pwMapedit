// Wyszukiwanie (menu Edit -> Szukaj), czesc niezalezna od Qt:
//  * dzialki ewidencyjne - odpowiedz uslugi ULDK GUGiK (https://uldk.gugik.gov.pl), zapytanie GetParcelByIdOrNr;
//  * ulice we wczytanej mapie - po nazwie (Label) i miejscowosci (Miasto=, CityName, miasto w numeracji).
// Nie ma odpowiednika w wersji Python.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "geometry.hpp"

namespace pwm {
class MapData;
class MapObject;
}  // namespace pwm

namespace pwm::search {

// ---- dzialki (ULDK) ----

// Pola zamawiane w zapytaniu (parametr result=) - kolejnosc kolumn odpowiedzi czytanej przez parse_uldk_response.
constexpr const char* ULDK_RESULT_FIELDS = "id,voivodeship,county,commune,region,geom_wkt";

struct Parcel {
    std::string id;  // TERYT dzialki, np. 141201_1.0001.6509
    std::string voivodeship, county, commune, region;
    std::vector<std::vector<GeoPoint>> rings;  // pierscienie granicy (zewnetrzne i dziury, takze z MULTIPOLYGON)
};

struct UldkResponse {
    bool ok = false;
    std::string error;  // komunikat uslugi (ok == false), np. "brak wyników"
    std::vector<Parcel> parcels;
};

// Odpowiedz tekstowa ULDK (UTF-8): pierwsza linia - liczba wynikow albo "-1 komunikat", dalej po linii na dzialke:
// pola ULDK_RESULT_FIELDS rozdzielone '|', geometria jako "SRID=4326;POLYGON((lon lat,...))".
UldkResponse parse_uldk_response(std::string_view text);
// Pierscienie z WKT (POLYGON, MULTIPOLYGON; ewentualny przedrostek "SRID=...;"). Pary "x y" = (lon, lat).
std::vector<std::vector<GeoPoint>> parse_wkt_rings(std::string_view wkt);
// Polozenie dzialki wzgledem obszaru mapy (prostokat map_bounding_box).
enum class Placement { Inside, Partial, Outside };
// geometry - lista ciagow punktow (pierscienie dzialki, linie ulicy, pojedynczy punkt adresu).
Placement placement(const std::vector<std::vector<GeoPoint>>& geometry, const GeoBBox& map_bbox);
// Srodek prostokata obejmujacego geometrie.
GeoPoint center(const std::vector<std::vector<GeoPoint>>& geometry);
inline Placement parcel_placement(const Parcel& parcel, const GeoBBox& map_bbox) {
    return placement(parcel.rings, map_bbox);
}
inline GeoPoint parcel_center(const Parcel& parcel) { return center(parcel.rings); }
// Gdzie lezy punkt poza prostokatem: odleglosc w metrach od najblizszego punktu prostokata i kierunek
// ("północ", "północny wschód", ... - forma do "na ... od"). Punkt w prostokacie: 0 i pusty kierunek.
struct Offset {
    double distance_m = 0;
    std::string direction;  // UTF-8
};
Offset offset_from_bbox(GeoPoint point, const GeoBBox& bbox);

// Opis do listy wynikow: "id - obreb, gmina, powiat, wojewodztwo" (puste pola pomijane).
std::string parcel_description(const Parcel& parcel);

// ---- adresy (UUG GUGiK) ----
// Odpowiedz JSON uslugi https://services.gugik.gov.pl/uug (GetAddress, srid=4326) czyta warstwa GUI (Qt JSON).

struct Address {
    enum class Kind { Address, Street, City } kind = Kind::Address;
    std::string city, citypart, street, number, code;  // UTF-8, puste - brak
    std::string units;  // pole "jednostka", np. "{Polska,łódzkie,zgierski,Zgierz}"
    double accuracy = 1;  // dopasowanie zapytania do wyniku (0-1)
    // Geometria: punkt adresu/miejscowosci (jeden ciag z jednym punktem) albo odcinki ulicy.
    std::vector<std::vector<GeoPoint>> geometry;
};

// "Zgierz, zgierski, łódzkie" z pola "jednostka" (bez "Polska" i kodow TERYT).
std::string address_units(std::string_view jednostka);
// Opis do listy wynikow: "Zgierz, Tadeusza Kościuszki 1, 95-100 - zgierski, łódzkie".
std::string address_description(const Address& address);

// Laczy odcinki (np. MULTILINESTRING ulicy z UUG, odcinki w dowolnej kolejnosci i kierunku) w ciagle linie:
// odcinek dolaczany jest do konca linii, gdy maja wspolny punkt koncowy (roznica wspolrzednych <= tolerance).
// W rozgalezieniu (punkt wspolny dla wiecej niz dwoch odcinkow) linia sie konczy - kazda galaz to osobna linia.
// Odcinki krotsze niz 2 punkty sa pomijane.
std::vector<std::vector<GeoPoint>> merge_line_parts(const std::vector<std::vector<GeoPoint>>& parts,
                                                    double tolerance = 1e-9);

// ---- ulice w mapie ----

// Tekst cp1250 sprowadzony do porownan: male litery, bez polskich znakow diakrytycznych, pojedyncze spacje.
std::string fold_cp1250(std::string_view cp1250);
// Label bez kodow Garmina (~[0x05] itd., tez znaki sterujace 0x01-0x1f) i bialych znakow na koncach (cp1250).
std::string strip_label_codes(std::string_view cp1250);
// Nazwa ulicy z Label (cp1250): jak strip_label_codes, a dodatkowo bez numeru drogi po kodzie oznaczenia
// (~[0x01]-~[0x06], ~[0x1c], ~[0x1e], ~[0x1f], tez jako surowy bajt) - pomijane jest slowo zaraz po kodzie, jesli
// zawiera cyfre: "~[0x05]12 Piotrkowska" -> "Piotrkowska", "~[0x04]S8~[0x05]8 Krakowska" -> "Krakowska".
// Sam numer ("~[0x05]12") - wynik strip_label_codes ("12").
std::string street_name(std::string_view cp1250);
// Slowa tekstu po fold_cp1250; separatory: spacja, - . , / ( ) " '.
std::vector<std::string> street_words(std::string_view folded);

struct StreetMatch {
    std::string label;  // nazwa ulicy (cp1250, street_name - bez kodow i numeru drogi)
    std::string city;   // miejscowosc (cp1250), pusta - obiekt bez miejscowosci
    std::vector<size_t> objects;  // indeksy obiektow w MapData
    bool exact = false;  // te same slowa co zapytanie, w dowolnej kolejnosci (z numerem drogi albo bez)
};

// Obiekty (accept - np. tylko drogi), ktorych nazwa (Label, Label2, Label3, bez kodow) zawiera kazde slowo
// zapytania street (jako fragment, w dowolnej kolejnosci), a miejscowosc (Miasto=, CityName, miasta z numeracji)
// zawiera city; porownanie przez fold_cp1250, pusty city - dowolna miejscowosc. Wyniki zgrupowane po
// (street_name, miejscowosc) - odcinki z numerem drogi i bez niego to jedna ulica. Kolejnosc: najpierw te same
// slowa co zapytanie (exact), potem zapytanie jako ciagly fragment nazwy, potem slowa rozrzucone; dalej dokladna
// miejscowosc, miejscowosc i nazwa alfabetycznie.
// Zapytanie w cp1250. Najwyzej limit grup (pierwsze w tej kolejnosci).
std::vector<StreetMatch> find_streets(const MapData& map, std::string_view street, std::string_view city,
                                      const std::function<bool(const MapObject&)>& accept, size_t limit = 500);

}  // namespace pwm::search
