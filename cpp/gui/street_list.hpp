// Tools -> Dodaj/znajdź ulice z pliku: tabela brakujacych ulic (wklejona ze schowka albo wczytana z pliku) w formacie
// "województwo,powiat,gmina,miejscowość,ulica", np. "POMORSKIE,kartuski,Chmielno,Borzestowo,Akacjowa".
//  * Dodaj - ulica szukana w usludze UUG GUGiK (jak Edit -> Szukaj -> Adresu) i dodawana do mapy jak przez
//    Edit -> Szukaj -> Utwórz polilinię z ulicy, typ 0x16 (Walkway), z bookmarkiem "miejscowość/ulica". Ulica, ktora
//    juz jest w mapie (droga o tej nazwie w tej miejscowosci), jest dodawana mimo to, a bookmark dostaje dopisek
//    " - konflikt". Wszystkie dodane ulice to jedna komenda undo.
//  * Znajdź - ulica szukana w mapie (jak Edit -> Szukaj -> Ulicy), bookmark w miejscu znalezionej.
// Komorki mozna poprawic recznie (edycja kasuje wynik wiersza).
// Wiersz znaleziony/dodany - zielony, konflikt - pomaranczowy, nieznaleziony - czerwony (powod w kolumnie Wynik).
// Nie ma odpowiednika w wersji Python.
#pragma once

#include <QDialog>
#include <QList>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <functional>
#include <vector>

#include "search_dialogs.hpp"

class QLabel;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QTableWidget;
class QTableWidgetItem;

namespace pwm {
class MapData;
}

namespace pwm::gui {

class MapScene;
class Bookmarks;
struct Bookmark;

struct StreetListRow {
    QString voivodeship, county, commune, city, street;
};

// Tekst z polskimi znakami zepsutymi przez zle kodowanie - naprawiony; poprawny bez zmian. Kazda para kodowan
// zapisu (UTF-8, cp1250, Latin-2) i odczytu (cp1252/Latin-1, cp1250, Latin-2), np. "Bia³a", "Œwiêtego" (cp1250 jako
// cp1252), "BiaĹ‚a" (UTF-8 jako cp1250), "BiaÅ‚a" (UTF-8 jako Latin-1), "DĹ\u0082uga" (UTF-8 jako Latin-2).
// Kazdy ciag znakow spoza ASCII naprawiany osobno.
QString repair_polish_text(const QString& text);
// Zawartosc pliku tekstowego: UTF-8 (tez z BOM), a gdy nie jest poprawnym UTF-8 - cp1250.
QString decode_text_file(const QByteArray& data);
// Wiersze listy: pola rozdzielone przecinkiem (albo tabulatorem, srednikiem); linie moga byc poprzedzone i
// zakonczone znakami '-' i '+' (np. wynik diff). Puste linie i naglowek (pierwsze pole "województwo") pomijane.
// Mniej niz 5 pol: ostatnie to ulica, przedostatnie miejscowosc, wczesniejsze to gmina, powiat (od konca).
// Tekst jest najpierw naprawiany przez repair_polish_text.
QList<StreetListRow> parse_street_list(const QString& text);

class StreetListDialog : public QDialog {
    Q_OBJECT
public:
    enum class State { None, Pending, Found, Added, Conflict, NotFound };
    // Typ dodawanych ulic.
    static constexpr long long STREET_TYPE = 0x16;  // Walkway

    // go_to - przejscie do miejsca (dwuklik na wierszu z wynikiem).
    StreetListDialog(MapScene* scene, Bookmarks* bookmarks, std::function<void(const Bookmark&)> go_to,
                     QWidget* parent = nullptr);
    ~StreetListDialog() override;

    // Dopisuje wiersze z tekstu (parse_street_list); zwraca liczbe dopisanych.
    int append_text(const QString& text);
    void paste_clipboard();
    void load_file();
    void clear_rows();

    // Dodaj / Znajdź - zaznaczone wiersze, a bez zaznaczenia wszystkie. Dodaj pomija wiersze juz dodane.
    void add_streets();
    void find_streets();
    // Przerywa zapytania do UUG (wiersze w trakcie - "przerwano").
    void cancel_requests();
    bool busy() const { return !jobs_.empty(); }

    int row_count() const;
    StreetListRow row(int index) const;
    State state(int index) const;
    QString result_text(int index) const;

    // Adres zapytania UUG (domyslnie Search::uug_url); testy podstawiaja odpowiedzi lokalne.
    void set_address_url_provider(std::function<QUrl(const QString&)> provider) {
        address_url_provider_ = std::move(provider);
    }

signals:
    void message(const QString& text);
    // Dodaj albo Znajdź zakonczone (tez przerwane).
    void work_finished();

protected:
    void reject() override;

private:
    struct Job {
        int row;
        QString city, street;
        StreetOutcome outcome;
        bool done = false;
    };
    QList<int> target_rows() const;
    void set_row(int index, const StreetListRow& r);
    void set_result(int index, State state, const QString& text, const Bookmark* bookmark = nullptr);
    void start_request(size_t job);
    void finish_add();
    void update_buttons();
    void update_summary();
    void row_activated(int index);
    // Komorka zmieniona przez uzytkownika.
    void cell_edited(QTableWidgetItem* item);

    MapScene* scene_;
    QPointer<Bookmarks> bookmarks_;
    std::function<void(const Bookmark&)> go_to_;
    std::function<QUrl(const QString&)> address_url_provider_;
    QNetworkAccessManager* network_ = nullptr;
    QTableWidget* table_;
    QLabel* summary_;
    QPushButton* paste_button_;
    QPushButton* file_button_;
    QPushButton* clear_button_;
    QPushButton* new_row_button_;
    QPushButton* add_button_;
    QPushButton* find_button_;
    std::vector<Job> jobs_;
    QList<QPointer<QNetworkReply>> replies_;
    size_t next_job_ = 0;
    size_t finished_jobs_ = 0;
    int generation_ = 0;  // zmieniany przy przerwaniu - odpowiedzi starszych zapytan sa pomijane
    const MapData* job_map_ = nullptr;
};

}  // namespace pwm::gui
