#include "street_list.hpp"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QStringDecoder>
#include <QTableWidget>
#include <QUndoStack>
#include <QVBoxLayout>
#include <algorithm>
#include <optional>
#include <map>
#include <set>

#include "bookmarks.hpp"
#include "map_data.hpp"
#include "map_items.hpp"
#include "map_scene.hpp"
#include "map_styles.hpp"
#include "misc.hpp"
#include "projection.hpp"

namespace pwm::gui {

namespace {

constexpr int PARALLEL_REQUESTS = 4;  // rownolegle zapytania do UUG (nie obciazamy uslugi GUGiK)
constexpr int NETWORK_TIMEOUT_MS = 30000;

enum Column { ColVoivodeship, ColCounty, ColCommune, ColCity, ColStreet, ColResult, ColumnCount };
constexpr int StateRole = Qt::UserRole;
constexpr int LatitudeRole = Qt::UserRole + 1;
constexpr int LongitudeRole = Qt::UserRole + 2;

// ---- naprawa kodowania ----

// Znaki cp1252 dla bajtow 0x80-0x9F (0 - bajt niezdefiniowany; Latin-1 ma tam znaki sterujace U+0080-U+009F).
constexpr char16_t CP1252_C1[32] = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};

// Tekst jako bajty cp1252 (znaki U+0080-U+009F jak w Latin-1); false, gdy jest znak spoza tych kodowan.
bool to_cp1252(const QString& text, std::string* out) {
    out->clear();
    for (QChar ch : text) {
        const char16_t u = ch.unicode();
        if (u < 0x100) {
            out->push_back(static_cast<char>(u));
            continue;
        }
        int byte = -1;
        for (int k = 0; k < 32; ++k)
            if (CP1252_C1[k] == u) byte = 0x80 + k;
        if (byte < 0) return false;
        out->push_back(static_cast<char>(byte));
    }
    return true;
}

// Bajty jako UTF-8; false, gdy nie sa poprawnym UTF-8.
bool from_utf8(const std::string& bytes, QString* out) {
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    *out = decoder(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
    return !decoder.hasError();
}

// Ocena tekstu: polskie litery na plus, znaki typowe dla zlego kodowania na minus.
int polish_score(const QString& text) {
    static const QString polish = QString::fromUtf8("ąćęłńóśźżĄĆĘŁŃÓŚŹŻ");
    static const QString neutral = QString::fromUtf8("–—„”“’‘«»°§×éüöá");
    int score = 0;
    for (QChar ch : text) {
        if (ch.unicode() < 0x80) continue;
        if (polish.contains(ch))
            score += 3;
        else if (ch == QChar(0xFFFD))
            score -= 10;
        else if (!neutral.contains(ch))
            score -= 4;
    }
    return score;
}

QString strip_markers(const QString& line) {
    qsizetype begin = 0, end = line.size();
    auto marker = [](QChar c) { return c == '-' || c == '+' || c.isSpace(); };
    while (begin < end && marker(line[begin])) ++begin;
    while (end > begin && marker(line[end - 1])) --end;
    return line.mid(begin, end - begin);
}

// Srodek obwiedni obiektow mapy.
std::optional<GeoPoint> objects_center(const MapData& map, const std::vector<size_t>& ids) {
    GeoBBox box;
    for (size_t id : ids) box.extend(map.objects()[id].bbox);
    if (!box.valid) return std::nullopt;
    return GeoPoint{(box.S + box.N) / 2, (box.W + box.E) / 2};
}

}  // namespace

QString repair_polish_text(const QString& text) {
    QString best = text;
    int best_score = polish_score(text);
    auto consider = [&](const QString& candidate) {
        const int score = polish_score(candidate);
        if (score > best_score) {
            best = candidate;
            best_score = score;
        }
    };
    std::string bytes;
    if (to_cp1252(text, &bytes)) {
        // cp1250 pokazany jako cp1252/Latin-1 ("Bia³a")
        consider(QString::fromStdString(encoding::cp1250_to_utf8(bytes)));
        // UTF-8 pokazany jako cp1252/Latin-1 ("BiaÅ‚a")
        QString utf8;
        if (from_utf8(bytes, &utf8)) consider(utf8);
    }
    // UTF-8 pokazany jako cp1250 ("BiaĹ‚a")
    bool ok = true;
    const std::string cp1250 = encoding::utf8_to_cp1250(text.toStdString(), &ok);
    QString utf8;
    if (ok && from_utf8(cp1250, &utf8)) consider(utf8);
    return best;
}

QString decode_text_file(const QByteArray& data) {
    QByteArray bytes = data;
    if (bytes.startsWith("\xEF\xBB\xBF")) bytes.remove(0, 3);
    QString text;
    if (from_utf8(bytes.toStdString(), &text)) return text;
    return QString::fromStdString(encoding::cp1250_to_utf8(bytes.toStdString()));
}

QList<StreetListRow> parse_street_list(const QString& input) {
    QList<StreetListRow> rows;
    const QString text = repair_polish_text(input);
    for (const QString& raw : text.split(QRegularExpression("[\r\n]+"), Qt::SkipEmptyParts)) {
        QString line = strip_markers(QString(raw).remove(QChar(0xFEFF)));
        if (line.isEmpty()) continue;
        const QChar sep = line.contains('\t') ? QChar('\t') : line.contains(',') ? QChar(',') : QChar(';');
        QStringList f = line.split(sep);
        for (QString& s : f) s = s.trimmed();
        if (f.size() < 2) continue;  // bez miejscowosci nie ma czego szukac
        if (fold_utf8(f[0]).rfind("wojewodztwo", 0) == 0) continue;
        StreetListRow r;
        if (f.size() >= 5) {
            r.voivodeship = f[0];
            r.county = f[1];
            r.commune = f[2];
            r.city = f[3];
            r.street = f.mid(4).join(", ");
        } else {
            r.street = f[f.size() - 1];
            r.city = f[f.size() - 2];
            if (f.size() >= 3) r.commune = f[f.size() - 3];
            if (f.size() >= 4) r.county = f[f.size() - 4];
        }
        if (r.city.isEmpty() && r.street.isEmpty()) continue;
        rows.append(r);
    }
    return rows;
}

// ================================================================ StreetListDialog

StreetListDialog::StreetListDialog(MapScene* scene, Bookmarks* bookmarks, std::function<void(const Bookmark&)> go_to,
                                   QWidget* parent)
    : QDialog(parent),
      scene_(scene),
      bookmarks_(bookmarks),
      go_to_(std::move(go_to)),
      address_url_provider_(&Search::uug_url) {
    setWindowTitle(tr("Dodaj/znajdź ulice z pliku"));
    auto* layout = new QVBoxLayout(this);
    auto* hint = new QLabel(tr("Wklej (Ctrl+V) albo wczytaj listę ulic, po jednej w linii: "
                               "<i>województwo,powiat,gmina,miejscowość,ulica</i>, np. "
                               "<i>POMORSKIE,kartuski,Chmielno,Borzestowo,Akacjowa</i>. "
                               "<b>Dodaj</b> szuka ulic w usłudze UUG GUGiK i dodaje je do mapy (Walkway 0x16), "
                               "<b>Znajdź</b> szuka ich w mapie. Oba tworzą bookmarki „miejscowość/ulica”. "
                               "Działają na zaznaczonych wierszach, a bez zaznaczenia na wszystkich. "
                               "Dwuklik na wierszu z wynikiem pokazuje to miejsce."),
                            this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    table_ = new QTableWidget(0, ColumnCount, this);
    table_->setHorizontalHeaderLabels(
        {tr("Województwo"), tr("Powiat"), tr("Gmina"), tr("Miejscowość"), tr("Ulica"), tr("Wynik")});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->setDefaultSectionSize(table_->fontMetrics().height() + 6);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int r, int) { row_activated(r); });
    layout->addWidget(table_, 1);

    auto* paste = new QShortcut(QKeySequence::Paste, table_, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(paste, &QShortcut::activated, this, [this] {
        if (!busy()) paste_clipboard();
    });
    auto* remove = new QShortcut(QKeySequence::Delete, table_, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(remove, &QShortcut::activated, this, [this] {
        if (busy()) return;
        QList<int> rows = target_rows();
        if (table_->selectionModel()->selectedRows().isEmpty()) return;
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        for (int r : rows) table_->removeRow(r);
        update_summary();
    });

    summary_ = new QLabel(this);
    layout->addWidget(summary_);

    auto* buttons = new QHBoxLayout;
    paste_button_ = new QPushButton(tr("&Wklej"), this);
    file_button_ = new QPushButton(tr("Wczytaj z &pliku…"), this);
    clear_button_ = new QPushButton(tr("Wy&czyść"), this);
    add_button_ = new QPushButton(tr("&Dodaj"), this);
    find_button_ = new QPushButton(tr("&Znajdź"), this);
    auto* cancel = new QPushButton(tr("&Anuluj"), this);
    add_button_->setToolTip(tr("Szukaj ulic w usłudze UUG GUGiK i dodaj znalezione do mapy jako Walkway (0x16)"));
    find_button_->setToolTip(tr("Szukaj ulic w mapie (jak Edit → Szukaj → Ulicy)"));
    cancel->setToolTip(tr("Przerwij wyszukiwanie i zamknij okno (lista zostaje do ponownego otwarcia)"));
    connect(paste_button_, &QPushButton::clicked, this, &StreetListDialog::paste_clipboard);
    connect(file_button_, &QPushButton::clicked, this, &StreetListDialog::load_file);
    connect(clear_button_, &QPushButton::clicked, this, &StreetListDialog::clear_rows);
    connect(add_button_, &QPushButton::clicked, this, &StreetListDialog::add_streets);
    connect(find_button_, &QPushButton::clicked, this, &StreetListDialog::find_streets);
    connect(cancel, &QPushButton::clicked, this, &StreetListDialog::reject);
    buttons->addWidget(paste_button_);
    buttons->addWidget(file_button_);
    buttons->addWidget(clear_button_);
    buttons->addStretch();
    buttons->addWidget(add_button_);
    buttons->addWidget(find_button_);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    resize(900, 520);
    update_buttons();
    update_summary();
}

StreetListDialog::~StreetListDialog() { cancel_requests(); }

int StreetListDialog::row_count() const { return table_->rowCount(); }

StreetListRow StreetListDialog::row(int index) const {
    auto text = [&](int column) {
        const QTableWidgetItem* item = table_->item(index, column);
        return item ? item->text().trimmed() : QString();
    };
    return {text(ColVoivodeship), text(ColCounty), text(ColCommune), text(ColCity), text(ColStreet)};
}

StreetListDialog::State StreetListDialog::state(int index) const {
    const QTableWidgetItem* item = table_->item(index, ColResult);
    return item ? static_cast<State>(item->data(StateRole).toInt()) : State::None;
}

QString StreetListDialog::result_text(int index) const {
    const QTableWidgetItem* item = table_->item(index, ColResult);
    return item ? item->text() : QString();
}

void StreetListDialog::set_row(int index, const StreetListRow& r) {
    const QString values[] = {r.voivodeship, r.county, r.commune, r.city, r.street};
    for (int c = 0; c < ColResult; ++c) table_->setItem(index, c, new QTableWidgetItem(values[c]));
    auto* result = new QTableWidgetItem;
    result->setFlags(result->flags() & ~Qt::ItemIsEditable);
    result->setData(StateRole, static_cast<int>(State::None));
    table_->setItem(index, ColResult, result);
}

int StreetListDialog::append_text(const QString& text) {
    const QList<StreetListRow> rows = parse_street_list(text);
    for (const StreetListRow& r : rows) {
        const int index = table_->rowCount();
        table_->insertRow(index);
        set_row(index, r);
    }
    if (!rows.isEmpty()) table_->resizeColumnsToContents();
    update_summary();
    return static_cast<int>(rows.size());
}

void StreetListDialog::paste_clipboard() {
    const QString text = QApplication::clipboard()->text();
    const int added = append_text(text);
    if (!added)
        QMessageBox::information(this, windowTitle(),
                                 tr("Schowek nie zawiera listy ulic w formacie "
                                    "„województwo,powiat,gmina,miejscowość,ulica”."));
}

void StreetListDialog::load_file() {
    const QString name = QFileDialog::getOpenFileName(this, tr("Wczytaj listę ulic"), QString(),
                                                      tr("Pliki tekstowe (*.txt *.csv *.diff *.patch);;Wszystkie pliki (*)"));
    if (name.isEmpty()) return;
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, windowTitle(), tr("Nie można otworzyć pliku %1: %2").arg(name, file.errorString()));
        return;
    }
    const int added = append_text(decode_text_file(file.readAll()));
    if (!added) QMessageBox::information(this, windowTitle(), tr("W pliku nie ma listy ulic."));
}

void StreetListDialog::clear_rows() {
    if (busy()) return;
    table_->setRowCount(0);
    update_summary();
}

QList<int> StreetListDialog::target_rows() const {
    QList<int> rows;
    for (const QModelIndex& index : table_->selectionModel()->selectedRows()) rows.append(index.row());
    if (rows.isEmpty())
        for (int r = 0; r < table_->rowCount(); ++r) rows.append(r);
    std::sort(rows.begin(), rows.end());
    return rows;
}

void StreetListDialog::set_result(int index, State state, const QString& text, const Bookmark* bookmark) {
    QTableWidgetItem* result = table_->item(index, ColResult);
    if (!result) return;
    result->setText(text);
    result->setToolTip(text);
    result->setData(StateRole, static_cast<int>(state));
    if (bookmark) {
        result->setData(LatitudeRole, bookmark->latitude);
        result->setData(LongitudeRole, bookmark->longitude);
    } else if (state != State::Pending) {
        result->setData(LatitudeRole, QVariant());
        result->setData(LongitudeRole, QVariant());
    }
    // polprzezroczyste tla - czytelne w jasnym i ciemnym motywie
    QBrush brush;
    switch (state) {
        case State::Found:
        case State::Added: brush = QColor(67, 160, 71, 110); break;
        case State::Conflict: brush = QColor(251, 140, 0, 130); break;
        case State::NotFound: brush = QColor(229, 57, 53, 110); break;
        default: break;
    }
    for (int c = 0; c < ColumnCount; ++c)
        if (QTableWidgetItem* item = table_->item(index, c)) item->setBackground(brush);
}

void StreetListDialog::row_activated(int index) {
    const QTableWidgetItem* result = table_->item(index, ColResult);
    if (!result || !result->data(LatitudeRole).isValid() || !go_to_) return;
    const StreetListRow r = row(index);
    go_to_({r.city + "/" + r.street, result->data(LatitudeRole).toDouble(), result->data(LongitudeRole).toDouble()});
}

void StreetListDialog::update_buttons() {
    const bool idle = !busy();
    for (QPushButton* b : {paste_button_, file_button_, clear_button_, add_button_, find_button_}) b->setEnabled(idle);
    table_->setEditTriggers(idle ? QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed
                                 : QAbstractItemView::NoEditTriggers);
}

void StreetListDialog::update_summary() {
    int found = 0, added = 0, conflicts = 0, missing = 0, pending = 0;
    for (int r = 0; r < table_->rowCount(); ++r) {
        switch (state(r)) {
            case State::Found: ++found; break;
            case State::Added: ++added; break;
            case State::Conflict: ++conflicts; break;
            case State::NotFound: ++missing; break;
            case State::Pending: ++pending; break;
            default: break;
        }
    }
    QString text = tr("Wierszy: %1").arg(table_->rowCount());
    if (pending) text += tr(", w trakcie: %1").arg(pending);
    if (found) text += tr(", w mapie: %1").arg(found);
    if (added) text += tr(", dodano: %1").arg(added);
    if (conflicts) text += tr(", dodano z konfliktem: %1").arg(conflicts);
    if (missing) text += tr(", nie znaleziono: %1").arg(missing);
    summary_->setText(text);
}

void StreetListDialog::reject() {
    cancel_requests();
    QDialog::reject();
}

// ---- Znajdź ----

void StreetListDialog::find_streets() {
    if (busy()) return;
    const MapData* map = scene_->map();
    if (!map) {
        QMessageBox::information(this, windowTitle(), tr("Najpierw otwórz mapę."));
        return;
    }
    int found = 0, missing = 0;
    for (int index : target_rows()) {
        const StreetListRow r = row(index);
        if (r.street.isEmpty()) {
            set_result(index, State::NotFound, tr("brak nazwy ulicy"));
            ++missing;
            continue;
        }
        const std::vector<size_t> ids = existing_street_objects(*map, r.street, r.city, STREET_TYPE);
        const std::optional<GeoPoint> center = objects_center(*map, ids);
        if (center) {
            const Bookmark bookmark{r.city + "/" + r.street, center->latitude, center->longitude};
            if (bookmarks_) bookmarks_->add(bookmark);
            set_result(index, State::Found, tr("jest w mapie (odcinków: %1)").arg(ids.size()), &bookmark);
            ++found;
            continue;
        }
        // podpowiedz: nazwy zawierajace szukana (jak lista wynikow Edit -> Szukaj -> Ulicy)
        QString text = tr("nie ma w mapie");
        auto roads = [](const MapObject& o) {
            return o.kind() == ObjectKind::Polyline && o.type && (MapStyles::is_road(*o.type) || *o.type == STREET_TYPE);
        };
        QStringList similar;
        for (const search::StreetMatch& m : search::find_streets(*map, encoding::utf8_to_cp1250(r.street.toStdString()),
                                                                 encoding::utf8_to_cp1250(r.city.toStdString()), roads, 3)) {
            QString s = mp_to_qstring(m.label);
            if (!m.city.empty()) s += " (" + mp_to_qstring(m.city) + ")";
            similar << s;
        }
        if (!similar.isEmpty()) text += tr("; podobne: %1").arg(similar.join(", "));
        set_result(index, State::NotFound, text);
        ++missing;
    }
    update_summary();
    emit message(tr("Ulice z listy w mapie: znaleziono %1, nie znaleziono %2").arg(found).arg(missing));
    emit work_finished();
}

// ---- Dodaj ----

void StreetListDialog::add_streets() {
    if (busy()) return;
    if (!scene_->map() || !scene_->undo_stack()) {
        QMessageBox::information(this, windowTitle(), tr("Najpierw otwórz mapę."));
        return;
    }
    // ulice juz dodane z tej listy (cala tabela) i wybrane do dodania - powtorzony wiersz nie jest dodawany drugi raz
    std::map<std::pair<std::string, std::string>, int> taken;
    auto key = [](const StreetListRow& r) { return std::make_pair(fold_utf8(r.city), fold_utf8(r.street)); };
    for (int r = 0; r < table_->rowCount(); ++r)
        if (state(r) == State::Added || state(r) == State::Conflict) taken.emplace(key(row(r)), r);
    int skipped = 0;
    for (int index : target_rows()) {
        const State s = state(index);
        if (s == State::Added || s == State::Conflict) {
            ++skipped;  // juz dodana z tej listy - drugi raz bylby duplikat
            continue;
        }
        const StreetListRow r = row(index);
        if (r.city.isEmpty() || r.street.isEmpty()) {
            set_result(index, State::NotFound, tr("brak miejscowości albo ulicy"));
            continue;
        }
        const auto [it, inserted] = taken.emplace(key(r), index);
        if (!inserted) {
            set_result(index, State::NotFound, tr("powtórzony wiersz (jak wiersz %1)").arg(it->second + 1));
            continue;
        }
        jobs_.push_back({index, r.city, r.street, {}, false});
    }
    if (jobs_.empty()) {
        update_summary();
        emit message(skipped ? tr("Wszystkie wybrane ulice są już dodane") : tr("Brak ulic do dodania"));
        emit work_finished();
        return;
    }
    job_map_ = scene_->map();
    next_job_ = finished_jobs_ = 0;
    for (const Job& job : jobs_) set_result(job.row, State::Pending, tr("szukam w UUG…"));
    update_buttons();
    update_summary();
    if (!network_) network_ = new QNetworkAccessManager(this);
    while (next_job_ < jobs_.size() && next_job_ < static_cast<size_t>(PARALLEL_REQUESTS)) start_request(next_job_++);
}

void StreetListDialog::start_request(size_t i) {
    QNetworkRequest request(address_url_provider_(jobs_[i].city + ", " + jobs_[i].street));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("pwMapedit"));
    request.setTransferTimeout(NETWORK_TIMEOUT_MS);
    QNetworkReply* reply = network_->get(request);
    replies_.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, i, generation = generation_] {
        reply->deleteLater();
        replies_.removeAll(reply);
        if (generation != generation_ || i >= jobs_.size()) return;  // przerwane
        Job& job = jobs_[i];
        if (reply->error() != QNetworkReply::NoError) {
            job.outcome.reason = tr("błąd połączenia z usługą UUG: %1").arg(reply->errorString());
        } else {
            QString notice;
            const std::vector<search::Address> addresses = Search::parse_uug_response(reply->readAll(), &notice);
            const GeoBBox bbox = scene_->map() ? scene_->map()->map_bounding_box() : GeoBBox{};
            job.outcome = evaluate_street(job.city, addresses, notice, bbox);
        }
        job.done = true;
        if (!job.outcome.found) {
            QString text = job.outcome.reason;
            if (!job.outcome.similar.isEmpty()) text += tr("; podobne: %1").arg(job.outcome.similar.join("; "));
            set_result(job.row, State::NotFound, text);
        } else {
            set_result(job.row, State::Pending, tr("znaleziono w UUG, czekam na pozostałe…"));
        }
        update_summary();
        ++finished_jobs_;
        if (next_job_ < jobs_.size())
            start_request(next_job_++);
        else if (finished_jobs_ == jobs_.size())
            finish_add();
    });
}

void StreetListDialog::cancel_requests() {
    if (jobs_.empty()) return;
    const std::vector<Job> jobs = std::move(jobs_);
    jobs_.clear();
    ++generation_;
    for (const QPointer<QNetworkReply>& reply : QList<QPointer<QNetworkReply>>(replies_))
        if (reply) reply->abort();
    replies_.clear();
    for (const Job& job : jobs)
        if (job.row < table_->rowCount() && state(job.row) == State::Pending)
            set_result(job.row, State::None, tr("przerwano"));
    update_buttons();
    update_summary();
    emit work_finished();
}

void StreetListDialog::finish_add() {
    std::vector<Job> jobs = std::move(jobs_);
    jobs_.clear();
    update_buttons();
    MapData* map = scene_->map();
    if (!map || map != job_map_ || !scene_->undo_stack()) {
        for (const Job& job : jobs)
            if (state(job.row) == State::Pending)
                set_result(job.row, State::None, tr("mapa zmieniła się w trakcie wyszukiwania - nie dodano"));
        update_summary();
        emit message(tr("Mapa zmieniła się w trakcie wyszukiwania ulic - nic nie dodano"));
        emit work_finished();
        return;
    }
    const Projection& projection = map->projection();
    QUndoStack* stack = scene_->undo_stack();
    const long long previous_type = scene_->last_used_type(ObjectKind::Polyline);
    scene_->set_last_used_type(ObjectKind::Polyline, STREET_TYPE);  // create_object nadaje ostatnio uzyty typ
    std::set<std::pair<std::string, std::string>> seen;  // ulice dodane w tym przebiegu (powtorzone wiersze)
    int added = 0, conflicts = 0, missing = 0, polylines = 0;
    bool macro = false;
    for (const Job& job : jobs) {
        if (!job.outcome.found) {
            ++missing;
            continue;
        }
        const search::Address& a = job.outcome.address;
        const QString street = QString::fromStdString(a.street), city = QString::fromStdString(a.city);
        if (!seen.insert({fold_utf8(city.isEmpty() ? job.city : city), fold_utf8(street)}).second) {
            set_result(job.row, State::NotFound, tr("powtórzony wiersz - ulica %1 już dodana z tej listy").arg(street));
            ++missing;
            continue;
        }
        // konflikt: droga o tej nazwie w tej miejscowosci juz jest (sprawdzane przed dodaniem tej ulicy)
        const std::vector<size_t> existing = existing_street_objects(*map, street, city.isEmpty() ? job.city : city,
                                                                     STREET_TYPE);
        std::vector<std::string> fields;
        if (!a.street.empty()) fields.push_back("Label=" + encoding::utf8_to_cp1250(a.street));
        if (!a.city.empty()) fields.push_back("Miasto=" + encoding::utf8_to_cp1250(a.city));
        if (!macro) {
            stack->beginMacro(tr("Dodaj ulice z listy"));
            macro = true;
        }
        int created = 0;
        for (const std::vector<GeoPoint>& line : search::merge_line_parts(a.geometry)) {
            std::vector<QPointF> nodes;
            for (const GeoPoint& g : line) {
                const PointF p = projection.geo_to_canvas(g.latitude, g.longitude);
                nodes.emplace_back(p.x, p.y);
            }
            if (nodes.size() < 2) continue;
            if (scene_->create_object(ObjectKind::Polyline, nodes, fields, {}, 0)) ++created;
        }
        if (!created) {
            set_result(job.row, State::NotFound, tr("nie udało się utworzyć polilinii"));
            ++missing;
            continue;
        }
        polylines += created;
        const GeoPoint center = search::center(a.geometry);
        const QString base = job.city + "/" + job.street;
        const bool conflict = !existing.empty();
        const Bookmark bookmark{conflict ? base + " - konflikt" : base, center.latitude, center.longitude};
        if (bookmarks_) bookmarks_->add(bookmark);
        QString text = conflict ? tr("dodano (polilinii: %1) - konflikt: ulica %2 już była w mapie (odcinków: %3)")
                                      .arg(created)
                                      .arg(street)
                                      .arg(existing.size())
                                : tr("dodano: %1 (polilinii: %2)").arg(street).arg(created);
        if (!job.outcome.note.isEmpty()) text += "; " + job.outcome.note;
        set_result(job.row, conflict ? State::Conflict : State::Added, text, &bookmark);
        ++(conflict ? conflicts : added);
    }
    if (macro) stack->endMacro();
    scene_->set_last_used_type(ObjectKind::Polyline, previous_type);
    update_summary();
    emit message(tr("Ulice z listy: dodano %1 (polilinii: %2), w tym z konfliktem %3; nie znaleziono %4")
                     .arg(added + conflicts)
                     .arg(polylines)
                     .arg(conflicts)
                     .arg(missing));
    emit work_finished();
}

}  // namespace pwm::gui
