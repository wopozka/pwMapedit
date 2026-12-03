#include "label_dialog.hpp"

#include <QAbstractItemView>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QVBoxLayout>

namespace pwm::gui {

namespace {
const char* HISTORY_KEY = "label_history";
}

LabelDialog::LabelDialog(const QString& text, bool mixed, int count, const QStringList& history, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Label"));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Label dla zaznaczonych obiektów: %1 (puste pole usuwa Label)").arg(count), this));
    edit_ = new QLineEdit(text, this);
    if (mixed) edit_->setPlaceholderText(tr("(różne)"));
    edit_->selectAll();
    edit_->setMinimumWidth(320);
    // podpowiedzi: dowolny fragment, bez wielkosci liter (jak lista typow)
    auto* completer = new QCompleter(history, this);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setCompletionMode(QCompleter::PopupCompletion);
    edit_->setCompleter(completer);
    // przy MatchContains QLineEdit nie zawsze wstawia wybrana podpowiedz - wstawiamy sami
    connect(completer, qOverload<const QString&>(&QCompleter::activated), edit_, &QLineEdit::setText);
    // Enter na liscie podpowiedzi zjada QCompleter (wstawia nazwe, ale okno zostaje) - zamykamy okno po nim
    completer->popup()->installEventFilter(this);
    layout->addWidget(edit_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QString LabelDialog::label() const { return edit_->text().trimmed(); }

bool LabelDialog::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter)
            QMetaObject::invokeMethod(this, &QDialog::accept, Qt::QueuedConnection);
    }
    return QDialog::eventFilter(watched, event);
}

QStringList LabelDialog::load_history(const QSettings& settings) {
    return settings.value(QLatin1String(HISTORY_KEY)).toStringList();
}

void LabelDialog::remember(QSettings& settings, const QString& label) {
    if (label.isEmpty()) return;
    QStringList history = load_history(settings);
    history.removeAll(label);
    history.prepend(label);
    while (history.size() > MAX_HISTORY) history.removeLast();
    settings.setValue(QLatin1String(HISTORY_KEY), history);
}

}  // namespace pwm::gui
