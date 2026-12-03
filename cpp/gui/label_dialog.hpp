// Okienko wpisania Label dla zaznaczonych obiektow (Edit -> Modyfikuj właściwości zaznaczenia -> Label, skrot d e):
// jedno pole z podpowiedziami ostatnio wpisanych nazw.
#pragma once

#include <QDialog>
#include <QStringList>

class QLineEdit;
class QSettings;

namespace pwm::gui {

class LabelDialog : public QDialog {
    Q_OBJECT
public:
    // text - wspolny Label zaznaczonych obiektow; mixed - obiekty maja rozne Label (pole puste z napisem
    // "(różne)"); count - liczba obiektow; history - ostatnio wpisane nazwy (najnowsza pierwsza).
    LabelDialog(const QString& text, bool mixed, int count, const QStringList& history, QWidget* parent = nullptr);

    QLineEdit* line_edit() const { return edit_; }
    QString label() const;

    // Historia podpowiedzi w ustawieniach (klucz label_history, najwyzej MAX_HISTORY pozycji).
    static constexpr int MAX_HISTORY = 100;
    static QStringList load_history(const QSettings& settings);
    static void remember(QSettings& settings, const QString& label);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QLineEdit* edit_ = nullptr;
};

}  // namespace pwm::gui
