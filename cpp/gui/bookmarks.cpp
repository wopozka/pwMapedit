#include "bookmarks.hpp"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

namespace pwm::gui {

void Bookmarks::add(const Bookmark& bookmark) {
    auto same = std::find_if(items_.begin(), items_.end(), [&](const Bookmark& b) {
        return b.name.compare(bookmark.name, Qt::CaseInsensitive) == 0;
    });
    if (same != items_.end())
        *same = bookmark;
    else
        items_.append(bookmark);
    emit changed();
}

int Bookmarks::remove(const QList<int>& indices) {
    QList<int> sorted = indices;
    std::sort(sorted.begin(), sorted.end(), std::greater<int>());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    int removed = 0;
    for (int i : sorted) {
        if (i < 0 || i >= items_.size()) continue;
        items_.removeAt(i);
        ++removed;
    }
    if (removed) {
        emit changed();
    }
    return removed;
}

void Bookmarks::clear() {
    if (items_.isEmpty()) return;
    items_.clear();
    emit changed();
}

RemoveBookmarksDialog::RemoveBookmarksDialog(const QList<Bookmark>& bookmarks, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Usuń bookmarki"));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Zaznacz bookmarki do usunięcia:"), this));
    list_ = new QListWidget(this);
    for (const Bookmark& b : bookmarks) {
        auto* item = new QListWidgetItem(b.name, list_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        item->setToolTip(QString("%1, %2").arg(b.latitude, 0, 'f', 6).arg(b.longitude, 0, 'f', 6));
    }
    // dwuklik / Enter na nazwie zmienia zaznaczenie (pojedyncze klikniecie w pole wyboru robi to samo)
    connect(list_, &QListWidget::itemActivated, this, [](QListWidgetItem* item) {
        item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    layout->addWidget(list_);

    auto* row = new QHBoxLayout;
    auto set_all = [this](Qt::CheckState state) {
        for (int i = 0; i < list_->count(); ++i) list_->item(i)->setCheckState(state);
    };
    auto* all = new QPushButton(tr("Zaznacz wszystkie"), this);
    auto* none = new QPushButton(tr("Odznacz wszystkie"), this);
    connect(all, &QPushButton::clicked, this, [set_all] { set_all(Qt::Checked); });
    connect(none, &QPushButton::clicked, this, [set_all] { set_all(Qt::Unchecked); });
    row->addWidget(all);
    row->addWidget(none);
    row->addStretch();
    layout->addLayout(row);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Usuń"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    resize(360, 420);
}

QList<int> RemoveBookmarksDialog::selected_indices() const {
    QList<int> out;
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->checkState() == Qt::Checked) out.append(i);
    return out;
}

}  // namespace pwm::gui
