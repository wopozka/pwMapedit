// Wyszukiwanie: odpowiedzi ULDK (dzialki) i ulice w mapie.
#include <clocale>
#include <string>

#include "../core/map_data.hpp"
#include "../core/misc.hpp"
#include "../core/search.hpp"
#include "test_framework.hpp"

using namespace pwm::search;
using pwm::GeoPoint;

TEST(search_parse_wkt_polygon) {
    auto rings = parse_wkt_rings("SRID=4326;POLYGON((19.63 50.14,19.64 50.14,19.64 50.15,19.63 50.14))");
    CHECK_EQ(rings.size(), size_t(1));
    CHECK_EQ(rings[0].size(), size_t(4));
    CHECK_NEAR(rings[0][1].longitude, 19.64, 1e-12);
    CHECK_NEAR(rings[0][1].latitude, 50.14, 1e-12);
}

TEST(search_parse_wkt_multipolygon_with_hole) {
    auto rings = parse_wkt_rings(
        "MULTIPOLYGON(((0 0,10 0,10 10,0 0),(1 1,2 1,2 2,1 1)),((20 20,21 20,21 21,20 20)))");
    CHECK_EQ(rings.size(), size_t(3));
    CHECK_NEAR(rings[2][0].longitude, 20.0, 1e-12);
}

TEST(search_parse_wkt_locale_independent) {
    // w polskim locale strtod oczekuje przecinka - parsowanie nie moze od tego zalezec
    const char* old = std::setlocale(LC_NUMERIC, nullptr);
    const std::string saved = old ? old : "C";
    std::setlocale(LC_NUMERIC, "pl_PL.UTF-8");
    auto rings = parse_wkt_rings("POLYGON((19.5 50.25,19.75 50.5,19.5 50.25))");
    std::setlocale(LC_NUMERIC, saved.c_str());
    CHECK_EQ(rings.size(), size_t(1));
    CHECK_NEAR(rings[0][0].latitude, 50.25, 1e-12);
}

TEST(search_parse_uldk_response) {
    auto r = parse_uldk_response(
        "2\n"
        "060203_2.0028.100|lubelskie|powiat biłgorajski|Biłgoraj|Wola|SRID=4326;POLYGON((22.7 50.5,22.8 50.5,22.7 50.5))\n"
        "280805_5.0024.100|warmińsko-mazurskie|powiat kętrzyński|Reszel|Wola|SRID=4326;POLYGON((21.1 54.0,21.2 54.0,21.1 54.0))\n");
    CHECK(r.ok);
    CHECK_EQ(r.parcels.size(), size_t(2));
    CHECK_EQ(r.parcels[1].id, std::string("280805_5.0024.100"));
    CHECK_EQ(r.parcels[1].commune, std::string("Reszel"));
    CHECK_EQ(parcel_description(r.parcels[0]),
             std::string("060203_2.0028.100 - Wola, Biłgoraj, powiat biłgorajski, lubelskie"));

    auto err = parse_uldk_response("-1 brak wyników\n");
    CHECK(!err.ok);
    CHECK_EQ(err.error, std::string("brak wyników"));
    CHECK(!parse_uldk_response("").ok);
}

TEST(search_fold_and_strip) {
    using pwm::encoding::utf8_to_cp1250;
    CHECK_EQ(fold_cp1250(utf8_to_cp1250("  Żółć  GĘŚLĄ   Jaźń ")), std::string("zolc gesla jazn"));
    CHECK_EQ(strip_label_codes("~[0x05]12 Piotrkowska"), std::string("12 Piotrkowska"));
    CHECK_EQ(strip_label_codes("\x1e" "Al. Kościuszki "), std::string("Al. Kościuszki"));
}

TEST(search_street_name_skips_road_number) {
    // kazdy kod oznaczenia drogi, zapisany jako ~[0x..] i jako surowy bajt
    for (const char* code : {"0x01", "0x02", "0x03", "0x04", "0x05", "0x06", "0x1c", "0x1e", "0x1f", "0x1E"}) {
        CHECK_EQ(street_name(std::string("~[") + code + "]12 Piotrkowska"), std::string("Piotrkowska"));
        const char raw = static_cast<char>(std::stoi(code, nullptr, 16));
        CHECK_EQ(street_name(std::string(1, raw) + "DK12 Piotrkowska"), std::string("Piotrkowska"));
    }
    // kilka oznaczen z rzedu, numer z litera, spacja po kodzie
    CHECK_EQ(street_name("~[0x04]S8~[0x05]8 Krakowska"), std::string("Krakowska"));
    CHECK_EQ(street_name("~[0x04]S8 ~[0x05]8 Krakowska"), std::string("Krakowska"));
    CHECK_EQ(street_name("~[0x05] 12 Piotrkowska"), std::string("Piotrkowska"));
    // oznaczenie w srodku nazwy - bez podwojnej spacji
    CHECK_EQ(street_name("Al. ~[0x05]12 Kościuszki"), std::string("Al. Kościuszki"));
    // slowo bez cyfry to juz nazwa
    CHECK_EQ(street_name("~[0x1e]Piotrkowska"), std::string("Piotrkowska"));
    // sam numer drogi - zostaje numer
    CHECK_EQ(street_name("~[0x05]12"), std::string("12"));
    // inne kody tylko usuwane, numer zostaje
    CHECK_EQ(street_name("~[0x1d]12 Piotrkowska"), std::string("12 Piotrkowska"));
    CHECK_EQ(street_name(" Piotrkowska "), std::string("Piotrkowska"));
    CHECK_EQ(street_name("3 Maja"), std::string("3 Maja"));

    using Words = std::vector<std::string>;
    CHECK(street_words("marii sklodowskiej-curie") == (Words{"marii", "sklodowskiej", "curie"}));
    CHECK(street_words(" al. jana pawla ii (dk12)/ ") == (Words{"al", "jana", "pawla", "ii", "dk12"}));
    CHECK(street_words(" - ").empty());
}

TEST(search_find_streets) {
    using pwm::encoding::utf8_to_cp1250;
    pwm::MapData map;
    map.load_from_string(utf8_to_cp1250(
        "[IMG ID]\nName=x\n[END-IMG ID]\n\n"
        "[POLYLINE]\nType=0x5\nLabel=Piotrkowska\nData0=(51.33,19.12),(51.34,19.13)\nMiasto=Szczerców\n[END]\n\n"
        "[POLYLINE]\nType=0x5\nLabel=Piotrkowska\nData0=(51.34,19.13),(51.35,19.14)\nMiasto=Szczerców\n[END]\n\n"
        "[POLYLINE]\nType=0x3\nLabel=~[0x05]12 Piotrkowska\nData0=(51.36,19.85),(51.36,19.86)\nMiasto=Sulejów\n[END]\n\n"
        "[POLYLINE]\nType=0x6\nLabel=Mała Piotrkowska\nData0=(51.7,19.4),(51.71,19.41)\nCityName=Łódź\n[END]\n\n"
        "[POLYLINE]\nType=0x6\nLabel=Piotrkowska\nData0=(51.8,19.3),(51.81,19.31)\nMiasto=Aleksandrów Łódzki\n[END]\n\n"
        "[POLYLINE]\nType=0x6\nLabel=Piotrkowska\nData0=(51.75,19.45),(51.76,19.46)\nMiasto=Łódź\n[END]\n\n"
        "[POLYLINE]\nType=0x18\nLabel=Piotrkowska\nData0=(51.0,19.0),(51.1,19.1)\nMiasto=Szczerców\n[END]\n\n"
        "[POLYLINE]\nType=0x6\nLabel=Piotrkowska\nData0=(51.36,19.86),(51.36,19.87)\nMiasto=Sulejów\n[END]\n\n"
        "[POLYLINE]\nType=0x3\nLabel=~[0x05]91 Marii Skłodowskiej-Curie\nData0=(51.7,19.5),(51.71,19.51)\n"
        "Miasto=Łódź\n[END]\n"));
    auto roads = [](const pwm::MapObject& o) { return o.type && *o.type != 0x18; };

    auto all = find_streets(map, utf8_to_cp1250("piotrkowska"), "", roads);
    CHECK_EQ(all.size(), size_t(5));
    // najpierw dokladne nazwy (Szczercow - dwa odcinki w jednej grupie), potem pozostale
    CHECK_EQ(all[0].label, std::string("Piotrkowska"));
    CHECK_EQ(all[0].city, utf8_to_cp1250("Aleksandrów Łódzki"));
    CHECK(all[0].exact);
    // Sulejow: odcinek z numerem drogi (~[0x05]12) i bez numeru to jedna, dokladna ulica
    CHECK_EQ(all[2].city, utf8_to_cp1250("Sulejów"));
    CHECK_EQ(all[2].label, std::string("Piotrkowska"));
    CHECK(all[2].objects == (std::vector<size_t>{2, 7}));
    CHECK(all[2].exact);
    CHECK_EQ(all[3].city, utf8_to_cp1250("Szczerców"));
    CHECK_EQ(all[3].objects.size(), size_t(2));
    CHECK_EQ(all[4].label, utf8_to_cp1250("Mała Piotrkowska"));
    CHECK(!all[4].exact);
    // limit - najlepsze grupy, nie pierwsze w pliku
    auto two = find_streets(map, "piotrkowska", "", roads, 2);
    CHECK_EQ(two.size(), size_t(2));
    CHECK_EQ(two[0].city, utf8_to_cp1250("Aleksandrów Łódzki"));
    CHECK_EQ(two[1].city, utf8_to_cp1250("Łódź"));
    // "Łódź" pasuje tez do "Aleksandrów Łódzki", ale dokladna miejscowosc jest pierwsza
    auto lodz_exact = find_streets(map, "Piotrkowska", utf8_to_cp1250("Łódź"), roads);
    CHECK_EQ(lodz_exact.size(), size_t(3));  // tez "Mała Piotrkowska" w Łodzi
    CHECK_EQ(lodz_exact[0].city, utf8_to_cp1250("Łódź"));
    CHECK_EQ(lodz_exact[0].label, std::string("Piotrkowska"));

    auto mala = find_streets(map, "mala piotrk", utf8_to_cp1250("lodz"), roads);
    CHECK_EQ(mala.size(), size_t(1));
    CHECK_EQ(mala[0].label, utf8_to_cp1250("Mała Piotrkowska"));

    // slowa w dowolnej kolejnosci; "mala piotrkowska" w innej kolejnosci to te same slowa
    auto mala_words = find_streets(map, "piotrkowska mala", "lodz", roads);
    CHECK_EQ(mala_words.size(), size_t(1));
    CHECK(mala_words[0].exact);

    // numer drogi pasuje tylko do odcinka z numerem
    auto sulejow = find_streets(map, "12 piotr", "sulej", roads);
    CHECK_EQ(sulejow.size(), size_t(1));
    CHECK_EQ(sulejow[0].objects.size(), size_t(1));
    CHECK(find_streets(map, "12 piotrkowska", "sulej", roads)[0].exact);

    // czesc nazwy: kazde slowo osobno, w dowolnej kolejnosci; numer drogi pominiety w nazwie
    for (const char* query : {"Marii", "Skłodowskiej", "Skłodowskiej Marii", "Marii Curie", "skłod mar"}) {
        auto found = find_streets(map, utf8_to_cp1250(query), utf8_to_cp1250("Łódź"), roads);
        CHECK_EQ(found.size(), size_t(1));
        CHECK_EQ(found[0].label, utf8_to_cp1250("Marii Skłodowskiej-Curie"));
        CHECK(!found[0].exact);
    }
    // te same slowa (kolejnosc TERYT, myslnik jak spacja) - exact
    for (const char* query : {"Skłodowskiej-Curie Marii", "Marii Skłodowskiej Curie", "91 Marii Skłodowskiej-Curie"})
        CHECK(find_streets(map, utf8_to_cp1250(query), "", roads).at(0).exact);
    CHECK(find_streets(map, utf8_to_cp1250("Marii Kopernika"), "", roads).empty());

    CHECK(find_streets(map, "", "", roads).empty());
    CHECK(find_streets(map, " - ", "", roads).empty());
    CHECK(find_streets(map, "Piotrkowska", "Warszawa", roads).empty());
}

TEST(search_parcel_placement_and_offset) {
    pwm::GeoBBox map;
    map.valid = true;
    map.S = 52.0;
    map.N = 52.2;
    map.W = 21.0;
    map.E = 21.2;
    auto parcel = [](double s, double w, double n, double e) {
        Parcel p;
        p.rings = {{{s, w}, {s, e}, {n, e}, {n, w}, {s, w}}};
        return p;
    };
    CHECK(parcel_placement(parcel(52.1, 21.1, 52.101, 21.101), map) == Placement::Inside);
    CHECK(parcel_placement(parcel(52.199, 21.1, 52.201, 21.101), map) == Placement::Partial);
    CHECK(parcel_placement(parcel(52.3, 21.3, 52.301, 21.301), map) == Placement::Outside);
    CHECK(parcel_placement(parcel(52.1, 21.1, 52.101, 21.101), pwm::GeoBBox{}) == Placement::Outside);

    const GeoPoint c = parcel_center(parcel(52.3, 21.3, 52.302, 21.304));
    CHECK_NEAR(c.latitude, 52.301, 1e-12);
    CHECK_NEAR(c.longitude, 21.302, 1e-12);

    // 0,1 stopnia na polnoc od rogu - ok. 11,1 km
    Offset north = offset_from_bbox(GeoPoint{52.3, 21.1}, map);
    CHECK_NEAR(north.distance_m, 11130, 30);
    CHECK_EQ(north.direction, std::string("północ"));
    CHECK_EQ(offset_from_bbox(GeoPoint{52.3, 21.35}, map).direction, std::string("północny wschód"));
    CHECK_EQ(offset_from_bbox(GeoPoint{52.1, 20.5}, map).direction, std::string("zachód"));
    CHECK_EQ(offset_from_bbox(GeoPoint{51.9, 20.85}, map).direction, std::string("południowy zachód"));
    CHECK_EQ(offset_from_bbox(GeoPoint{51.5, 21.1}, map).direction, std::string("południe"));
    Offset inside = offset_from_bbox(GeoPoint{52.1, 21.1}, map);
    CHECK_EQ(inside.distance_m, 0.0);
    CHECK(inside.direction.empty());
}

TEST(search_address_description) {
    CHECK_EQ(address_units("{Polska,łódzkie,zgierski,Zgierz}"), std::string("Zgierz, zgierski, łódzkie"));
    CHECK_EQ(address_units("{Łódź,106101}"), std::string("Łódź"));
    CHECK_EQ(address_units(""), std::string(""));
    Address a;
    a.city = "Zgierz";
    a.street = "Tadeusza Kościuszki";
    a.number = "1";
    a.code = "95-100";
    a.units = "{Polska,łódzkie,zgierski,Zgierz}";
    // gmina o nazwie miejscowosci nie jest powtarzana
    CHECK_EQ(address_description(a), std::string("Zgierz, Tadeusza Kościuszki 1, 95-100 - zgierski, łódzkie"));
    Address b;
    b.city = "Wola";
    b.units = "{Polska,małopolskie,bocheński,Łapanów}";
    CHECK_EQ(address_description(b), std::string("Wola - Łapanów, bocheński, małopolskie"));
    Address d;
    d.city = "Łódź";
    d.street = "Piotrkowska";
    d.number = "100";
    d.units = "{Polska,łódzkie,Łódź,Łódź}";  // powiat miejski o nazwie miasta
    CHECK_EQ(address_description(d), std::string("Łódź, Piotrkowska 100 - łódzkie"));
    Address c;
    c.city = "Łódź";
    c.street = "Piotrkowska";
    c.units = "{Łódź,106101}";
    CHECK_EQ(address_description(c), std::string("Łódź, Piotrkowska"));
}

TEST(search_merge_line_parts) {
    auto pt = [](double x) { return GeoPoint{52.0, x}; };
    // odcinki pomieszane i odwrocone: 0-1, 2-1, 2-3, 4-3 -> jedna linia 0..4
    auto merged = merge_line_parts({{pt(2), pt(3)}, {pt(0), pt(1)}, {pt(4), pt(3)}, {pt(2), pt(1)}});
    CHECK_EQ(merged.size(), size_t(1));
    CHECK_EQ(merged[0].size(), size_t(5));
    const bool forward = merged[0].front().longitude == 0;
    for (size_t i = 0; i < 5; ++i)
        CHECK_NEAR(merged[0][i].longitude, forward ? double(i) : 4.0 - i, 1e-12);

    // rozgalezienie w 1: trzy galezie 0-1, 1-2, 1-5 -> trzy linie (bez laczenia przez wezel)
    auto branches = merge_line_parts({{pt(0), pt(1)}, {pt(1), pt(2)}, {pt(1), pt(5)}});
    CHECK_EQ(branches.size(), size_t(3));

    // dwie rozlaczne czesci i petla
    auto two = merge_line_parts({{pt(0), pt(1)}, {pt(10), pt(11)}, {pt(11), pt(12)}});
    CHECK_EQ(two.size(), size_t(2));
    auto loop = merge_line_parts({{pt(0), pt(1)}, {pt(1), pt(2)}, {pt(2), pt(0)}});
    CHECK_EQ(loop.size(), size_t(1));
    CHECK_EQ(loop[0].size(), size_t(4));

    // pojedyncze punkty pomijane
    CHECK(merge_line_parts({{pt(0)}}).empty());
}
