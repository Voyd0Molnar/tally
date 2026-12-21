// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "TagQualityDialog.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace {

enum Column { Tag, Pictures, Shown, Wrong, Right, Found, Columns };

// Sorted as a number, whatever it shows.
class NumberItem : public QTableWidgetItem
{
public:
    NumberItem(double value, const QString &text, const QString &tip = {})
        : QTableWidgetItem(text)
        , m_value(value)
    {
        setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        setToolTip(tip);
    }
    bool operator<(const QTableWidgetItem &other) const override
    {
        const auto *number = dynamic_cast<const NumberItem *>(&other);
        return number ? m_value < number->m_value : QTableWidgetItem::operator<(other);
    }

private:
    double m_value;
};

} // namespace

TagQualityDialog::TagQualityDialog(const QVector<TagModel::TagQuality> &tags, int pictures, int threshold,
                                   QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Tag by tag"));
    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("Tried on %1 pictures of your library at \"Show from\" %2%, each guessed without itself. "
                                "The library's guesses alone, without WD14. A tag few pictures have is measured on "
                                "those few only.")
                                 .arg(pictures)
                                 .arg(threshold),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(tr("Find a tag"));
    m_filter->setClearButtonEnabled(true);
    connect(m_filter, &QLineEdit::textChanged, this, &TagQualityDialog::filter);
    layout->addWidget(m_filter);

    m_table = new QTableWidget(int(tags.size()), Columns, this);
    m_table->setHorizontalHeaderLabels({tr("Tag"), tr("Pictures"), tr("Shown"), tr("Wrong"), tr("Right"), tr("Found")});
    const QStringList tips = {QString(), tr("The pictures tried that have the tag."), tr("How often it was shown."),
                              tr("How often it was shown for a picture that does not have it (or was never given it)."),
                              tr("Of the times it was shown, the share that is right."),
                              tr("Of the pictures that have it, the share it was shown for.")};
    for (int c = 0; c < Columns; ++c)
        m_table->horizontalHeaderItem(c)->setToolTip(tips[c]);
    const auto share = [](int part, int of) {
        // Never shown (or on no picture): no share, after every other one.
        return of == 0 ? new NumberItem(-1, QStringLiteral("–"))
                       : new NumberItem(double(part) / of, QStringLiteral("%1%").arg(std::lround(100.0 * part / of)),
                                        tr("%1 of %2").arg(part).arg(of));
    };
    for (int r = 0; r < tags.size(); ++r) {
        const TagModel::TagQuality &q = tags[r];
        m_table->setItem(r, Tag, new QTableWidgetItem(q.tag));
        m_table->setItem(r, Pictures, new NumberItem(q.real, QString::number(q.real)));
        m_table->setItem(r, Shown, new NumberItem(q.shown, QString::number(q.shown)));
        m_table->setItem(r, Wrong, new NumberItem(q.shown - q.right, QString::number(q.shown - q.right)));
        m_table->setItem(r, Right, share(q.right, q.shown));
        m_table->setItem(r, Found, share(q.right, q.real));
    }
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(Tag, QHeaderView::Stretch);
    // As they came: the ones most often wrong first.
    m_table->horizontalHeader()->setSortIndicator(Wrong, Qt::DescendingOrder);
    m_table->setSortingEnabled(true);
    layout->addWidget(m_table);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &TagQualityDialog::selectionChanged);

    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    m_note->hide();
    layout->addWidget(m_note);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    m_never = buttons->addButton(tr("Never suggest"), QDialogButtonBox::ActionRole);
    m_never->setToolTip(tr("Adds the selected tags to the patterns never suggested (Settings)."));
    m_never->setEnabled(false);
    m_never->setAutoDefault(false);
    connect(m_never, &QPushButton::clicked, this, &TagQualityDialog::refuse);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    resize(640, 600);
}

void TagQualityDialog::filter()
{
    const QString text = m_filter->text().trimmed().replace(QLatin1Char(' '), QLatin1Char('_'));
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const bool hidden = !m_table->item(r, Tag)->text().contains(text, Qt::CaseInsensitive);
        m_table->setRowHidden(r, hidden);
        // What is out of sight is not acted on.
        if (hidden)
            m_table->setRangeSelected({r, 0, r, Columns - 1}, false);
    }
}

void TagQualityDialog::selectionChanged()
{
    m_never->setEnabled(!m_table->selectedItems().isEmpty());
}

void TagQualityDialog::refuse()
{
    QList<int> rows;
    for (const QModelIndex &i : m_table->selectionModel()->selectedRows())
        rows.append(i.row());
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int r : std::as_const(rows)) {
        m_refused.append(m_table->item(r, Tag)->text());
        m_table->removeRow(r);
    }
    m_note->setText(tr("Never suggested once you close this: %1. To undo it, remove them from the patterns in Settings.")
                        .arg(m_refused.join(QStringLiteral(", "))));
    m_note->setVisible(!m_refused.isEmpty());
}
