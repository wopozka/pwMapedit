// Bookmarki: nazwane miejsca na mapie (srodek widoku we wspolrzednych geograficznych). Menu Bookmarki w oknie
// glownym; serwer MCP dodaje bookmark w miejscu kazdej ulicy dodanej przez add_streets.
// Tylko w pamieci, dla biezacej mapy: nie sa zapisywane, okno czysci liste po otwarciu innej mapy.
#pragma once

#include <QDialog>
#include <QList>
#include <QObject>
#include <QString>

class QListWidget;

namespace pwm::gui {

struct Bookmark {
    QString name;
    double latitude = 0.0;
    double longitude = 0.0;
};

class Bookmarks : public QObject {
    Q_OBJECT
public:
    explicit Bookmarks(QObject* parent = nullptr) : QObject(parent) {}

    const QList<Bookmark>& items() const { return items_; }
    // Dodaje bookmark na koncu listy; bookmark o tej samej nazwie (bez wielkosci liter) dostaje nowe miejsce
    // i zostaje na swojej pozycji.
    void add(const Bookmark& bookmark);
    // Usuwa bookmarki o podanych pozycjach (bledne pozycje sa pomijane). Zwraca liczbe usunietych.
    int remove(const QList<int>& indices);
    void clear();

signals:
    void changed();

private:
    QList<Bookmark> items_;
};

// Bookmarki -> Usuń bookmarki: lista z polami wyboru; po OK selected_indices() to zaznaczone pozycje.
class RemoveBookmarksDialog : public QDialog {
    Q_OBJECT
public:
    explicit RemoveBookmarksDialog(const QList<Bookmark>& bookmarks, QWidget* parent = nullptr);
    QList<int> selected_indices() const;

private:
    QListWidget* list_;
};

}  // namespace pwm::gui
