// Edit -> Szukaj: dzialki ewidencyjne (usluga ULDK GUGiK), adresy (usluga UUG GUGiK) - przez internet - i ulice
// we wczytanej mapie.
// Znaleziony obiekt jest podswietlany (MapScene::set_search_highlight), a widok pokazuje go na srodku.
// Nie ma odpowiednika w wersji Python.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QPainterPath>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>
#include <optional>

#include "search.hpp"

class QNetworkAccessManager;
class QNetworkReply;
class QWidget;

namespace pwm {
class Projection;
}

namespace pwm::gui {

class MapScene;
class MapView;

// ---- ulice z UUG dodawane do mapy (narzedzie MCP add_streets, Tools -> Dodaj/znajdź ulice z pliku) ----

// Tekst UTF-8 sprowadzony do porownan (male litery, bez polskich znakow) - jak w wyszukiwaniu ulic w mapie.
std::string fold_utf8(const QString& text);

struct StreetOutcome {
    bool found = false;
    search::Address address;  // found: ulica z UUG
    QString reason;           // !found: dlaczego nie
    QString note;             // found: uwaga (np. czesciowo poza mapa)
    QStringList similar;      // !found: podobne wyniki UUG
};

// Wybor ulicy z odpowiedzi UUG: tylko ulica (nie adres, nie miejscowosc), dokladne trafienie (accuracy 1)
// w podanej miejscowosci (albo jej czesci) i w obszarze mapy.
StreetOutcome evaluate_street(const QString& city, const std::vector<search::Address>& addresses, const QString& notice,
                              const GeoBBox& map_bbox);

// Drogi (typy drog i polilinie typu type) o nazwie street (dokladnie, po fold) w miejscowosci city - jak
// Edit -> Szukaj -> Ulicy. Indeksy obiektow w MapData.
std::vector<size_t> existing_street_objects(const MapData& map, const QString& street, const QString& city,
                                            long long type);

// Okno z lista wynikow; zwraca indeks wybranego albo -1 (Anuluj).
int choose_search_result(QWidget* parent, const QString& title, const QString& label, const QStringList& items);

class Search : public QObject {
    Q_OBJECT
public:
    Search(QWidget* parent_widget, MapScene* scene, MapView* view, std::function<const Projection*()> projection);
    ~Search() override;

    // Okno z numerem dzialki, zapytanie w tle; po odpowiedzi - wybor z listy (gdy kilka) i pokazanie dzialki.
    void search_parcel();
    // Zapytanie bez okna (tez dla testow); wynik jak w search_parcel.
    void find_parcel(const QString& query);
    // Okno z adresem (usluga UUG GUGiK), zapytanie w tle; po odpowiedzi - wybor z listy (gdy kilka albo trafienie
    // przyblizone) i pokazanie: adres/miejscowosc - znacznik w punkcie, ulica - podswietlony przebieg.
    void search_address();
    void find_address(const QString& query);
    bool show_address(const search::Address& address);
    // Odpowiedz JSON GetAddress (srid=4326); error - komunikat uslugi (notice), gdy jest.
    static std::vector<search::Address> parse_uug_response(const QByteArray& data, QString* error = nullptr);

    // Edit -> Szukaj -> Utwórz polilinię z ulicy: ulica pokazana ostatnio przez search_address (tylko ulica, nie
    // adres ani miejscowosc, i tylko dopoki jest podswietlona) staje sie poliliniami - odcinki z UUG polaczone w
    // ciagle linie (search::merge_line_parts), Label = nazwa ulicy, Miasto = miejscowosc, typ z okna (domyslnie
    // ostatnio uzyty typ drogi albo 0x6), biezacy poziom mapy; jedna komenda undo, nowe polilinie zaznaczone.
    void convert_street_to_polylines();
    // Wersja bez okien (testy): podany typ i poziom; zwraca liczbe utworzonych polilinii.
    int create_street_polylines(long long type, int level);
    bool can_convert_street() const;

    // Okno z nazwa ulicy i miejscowoscia, wyszukiwanie w mapie, wybor z listy i pokazanie ulicy.
    void search_street();
    // Wynik bez okien (testy): grupy ulic jak w oknie.
    std::vector<search::StreetMatch> find_streets(const QString& street, const QString& city) const;
    // Podswietla wszystkie odcinki ulicy i pokazuje je w widoku.
    void show_street(const search::StreetMatch& match);
    // Podswietla dzialke i pokazuje ja w widoku. Dzialka calkiem poza obszarem mapy (widoku nie da sie tam
    // przewinac): ostrzezenie z odlegloscia i kierunkiem od krawedzi mapy, widok bez zmian; zwraca false.
    bool show_parcel(const search::Parcel& parcel);

    // Adres zapytania ULDK (domyslnie usluga GUGiK); testy podstawiaja plik lokalny.
    void set_url_provider(std::function<QUrl(const QString&)> provider) { url_provider_ = std::move(provider); }
    static QUrl uldk_url(const QString& query);
    void set_address_url_provider(std::function<QUrl(const QString&)> provider) {
        address_url_provider_ = std::move(provider);
    }
    static QUrl uug_url(const QString& query);
    // Okna wyboru z listy wylaczone - bierzemy pierwszy wynik (testy).
    void set_interactive(bool interactive) { interactive_ = interactive; }
    bool busy() const { return !reply_.isNull(); }

signals:
    void message(const QString& text);
    // Zakonczone zapytanie o dzialke (ok - pokazano dzialke; false tez dla dzialki poza obszarem mapy).
    void parcel_search_finished(bool ok);
    // Zakonczone zapytanie o adres (ok - pokazano adres).
    void address_search_finished(bool ok);

private:
    void start_request(const QUrl& url, const QString& progress, std::function<void(QNetworkReply*)> on_finished);
    void parcel_reply_finished(QNetworkReply* reply);
    void address_reply_finished(QNetworkReply* reply);
    // Geometria calkiem poza obszarem mapy: ostrzezenie (odleglosc, kierunek), zdjecie podswietlenia, false.
    bool show_if_inside_map(const std::vector<std::vector<GeoPoint>>& geometry, const QString& title,
                            const QString& what, search::Placement* placement);
    // Geometria w ukladzie sceny: closed - wielokaty (dzialka), inaczej linie (ulica).
    QPainterPath canvas_path(const std::vector<std::vector<GeoPoint>>& geometry, bool closed) const;

    QWidget* parent_widget_;
    MapScene* scene_;
    MapView* view_;
    std::function<const Projection*()> projection_;
    std::function<QUrl(const QString&)> url_provider_;
    std::function<QUrl(const QString&)> address_url_provider_;
    QNetworkAccessManager* network_;
    QPointer<QNetworkReply> reply_;
    QString last_parcel_query_;
    QString last_address_query_;
    std::optional<search::Address> shown_street_;  // ulica z UUG pokazana ostatnio (do zamiany na polilinie)
    QString last_street_, last_city_;
    bool interactive_ = true;
};

}  // namespace pwm::gui
