// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "ReviewModel.h"

#include "Preprocess.h"
#include "Sidecar.h"

#include <QtConcurrent/QtConcurrentMap>
#include <QApplication>
#include <QFileInfo>
#include <QPainter>

#include <algorithm>
#include <utility>

ReviewModel::ReviewModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int ReviewModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant ReviewModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item &it = m_items[index.row()];
    switch (role) {
    case Qt::DisplayRole:
        return QFileInfo(it.path).fileName();
    case Qt::DecorationRole:
        return it.thumb;
    case Qt::ToolTipRole:
        return it.error.isEmpty() ? it.path : it.path + QStringLiteral("\n") + it.error;
    case StatusRole:
        return it.status;
    case AcceptedCountRole:
        return int(it.accepted.size());
    default:
        return {};
    }
}

void ReviewModel::clear()
{
    beginResetModel();
    m_items.clear();
    m_rows.clear();
    // Another folder: only its own reviewed pictures vote.
    if (m_library && m_model->size() != m_library->size())
        m_model = std::make_shared<TagModel>(*m_library);
    endResetModel();
}

void ReviewModel::append(QVector<Item> items)
{
    if (items.isEmpty())
        return;
    const int first = int(m_items.size());
    // Pictures reviewed before (a folder opened again) vote first, for the
    // new ones and the ones already there.
    QVector<int> changed;
    for (const Item &it : std::as_const(items)) {
        const int i = sync(it);
        if (i >= 0)
            changed.append(i);
    }
    guessAll(items);
    beginInsertRows({}, first, first + int(items.size()) - 1);
    m_items += std::move(items);
    reindex();
    endInsertRows();
    guessAgain(changed, 0, first);
}

void ReviewModel::changed(int row)
{
    const QModelIndex i = index(row);
    emit dataChanged(i, i);
}

void ReviewModel::remove(int row)
{
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    reindex();
    endRemoveRows();
}

void ReviewModel::reindex()
{
    m_rows.clear();
    for (int i = 0; i < m_items.size(); ++i)
        m_rows.insert(m_items[i].path, i);
}

void ReviewModel::setWd14(int row, QVector<Wd14Tag> tags, float confident)
{
    Item &it = m_items[row];
    it.wd14 = std::move(tags);
    mixTags(it);   // what the library says stays
    if (it.started && !it.touched && it.status == TallyDb::Unseen) {
        for (const TagModel::Suggestion &s : it.tags) {
            if (s.confidence >= confident && !it.rejected.contains(s.tag))
                it.accepted.insert(s.tag);
        }
    }
    changed(row);
}

void ReviewModel::setTagModel(std::shared_ptr<const TagModel> model)
{
    m_library = std::move(model);
    m_model = m_library ? std::make_shared<TagModel>(*m_library) : nullptr;
    for (const Item &it : std::as_const(m_items))
        sync(it);
    guessAll(m_items);
    for (Item &it : m_items)
        tickAgain(it);
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(int(m_items.size()) - 1));
}

void ReviewModel::tickAgain(Item &item) const
{
    // Looked at but not changed: what is ticked follows the new guesses.
    if (item.status != TallyDb::Unseen || !item.started || item.touched)
        return;
    item.started = false;
    item.accepted.clear();
    item.rejected.clear();
    start(item, m_confident);
}

void ReviewModel::guessAll(QVector<Item> &items) const
{
    // A big library takes milliseconds a picture: on all the processor's
    // cores. Each writes to its own picture and only reads the model.
    QtConcurrent::blockingMap(items, [this](Item &it) { guess(it); });
}

void ReviewModel::guess(Item &item) const
{
    item.guess = {};
    item.inLibrary = -1;
    if (m_model && !item.vector.empty() && int(item.vector.size()) == m_model->dim()) {
        // Not guessed from itself, whether of the library or reviewed here.
        const int self = m_model->indexOf(item.path);
        item.inLibrary = self < m_model->librarySize() ? self : -1;
        item.guess = m_model->guess(item.vector.data(), item.md5, self);
    }
    mixTags(item);
}

void ReviewModel::mixTags(Item &item) const
{
    item.tags = TagModel::mix(item.guess, item.wd14, m_model ? m_model->filter() : TagFilter(), m_characterThreshold);
}

bool ReviewModel::teaches(const Item &item) const
{
    return (item.status == TallyDb::Reviewed || item.status == TallyDb::Written || item.status == TallyDb::Copied)
           && !item.accepted.isEmpty() && item.error.isEmpty()
           && int(item.vector.size()) == m_model->dim()
           // The same bytes in the library vote already.
           && m_model->duplicateOf(item.md5) < 0;
}

int ReviewModel::sync(const Item &item)
{
    if (!m_model)
        return -1;
    const int self = m_model->indexOf(item.path);
    if (self >= 0 && self < m_model->librarySize())
        return -1;   // the library's own: its tags are the library's
    if (!teaches(item)) {
        if (self < 0 || m_model->dropped(self))
            return -1;
        m_model->drop(self);
        return self;
    }
    // What its tags file has or will have: the tags there already and the
    // accepted ones. One taken back may still be in the file (TALLY only
    // adds there); it does not count.
    QStringList tags = Sidecar::read(item.path);
    tags.removeIf([&item](const QString &tag) { return item.rejected.contains(tag); });
    QStringList accepted(item.accepted.begin(), item.accepted.end());
    std::sort(accepted.begin(), accepted.end());
    for (const QString &tag : accepted) {
        if (!tags.contains(tag))
            tags.append(tag);
    }
    if (self < 0) {
        TaggedPicture picture;
        picture.path = item.path;
        picture.source = tr("Reviewed here");
        picture.tags = tags;
        return m_model->add(picture, item.vector.data());
    }
    const QStringList &had = m_model->picture(self).tags;
    if (!m_model->dropped(self) && QSet<QString>(had.begin(), had.end()) == QSet<QString>(tags.begin(), tags.end()))
        return -1;
    m_model->setTags(self, tags);
    return self;
}

void ReviewModel::learnFrom(int row)
{
    const int changed = sync(m_items[row]);
    if (changed >= 0)
        guessAgain({changed}, 0, int(m_items.size()));
}

void ReviewModel::learntMoved(const QString &from, const QString &to)
{
    if (!m_model)
        return;
    const int i = m_model->indexOf(from);
    if (i >= m_model->librarySize())
        m_model->setPath(i, to);
}

void ReviewModel::guessAgain(const QVector<int> &learnt, int from, int to)
{
    if (learnt.isEmpty() || !m_model)
        return;
    QList<int> rows;
    for (int r = from; r < to; ++r) {
        Item &it = m_items[r];
        // Only the ones still to review: the others' tags are the user's.
        if (it.status != TallyDb::Unseen || int(it.vector.size()) != m_model->dim())
            continue;
        const int self = m_model->indexOf(it.path);
        bool affected = false;
        for (int c : learnt) {
            TagModel::Guess now = m_model->update(it.guess, it.vector.data(), it.md5, self, c);
            // Among the voters before or now; else nothing is different.
            if (it.guess.neighbours.contains(c) || now.neighbours.contains(c)) {
                it.guess = std::move(now);
                affected = true;
            }
        }
        if (!affected)
            continue;
        mixTags(it);
        tickAgain(it);
        rows.append(r);
    }
    for (int r : rows)
        changed(r);
    if (!rows.isEmpty())
        emit rowsGuessedAgain(rows);
}

void ReviewModel::setCharacterThreshold(float threshold)
{
    m_characterThreshold = threshold;
    for (Item &it : m_items)
        mixTags(it);
}

void ReviewModel::dropWd14()
{
    for (Item &it : m_items) {
        it.wd14.clear();
        mixTags(it);
    }
}

QList<int> ReviewModel::accept(const QList<int> &rows, float confident)
{
    QList<int> marked;
    for (int row : rows) {
        Item &it = m_items[row];
        if (!it.error.isEmpty() || it.status == TallyDb::Written)
            continue;
        start(it, confident);
        it.status = TallyDb::Reviewed;
        marked.append(row);
    }
    return marked;
}

void ReviewModel::start(Item &item, float confident) const
{
    if (item.started)
        return;
    item.started = true;
    for (const TagModel::Suggestion &s : item.tags) {
        if (s.confidence >= confident && !item.rejected.contains(s.tag))
            item.accepted.insert(s.tag);
    }
}

void ReviewDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    painter->save();
    const QPalette &pal = opt.palette;
    if (opt.state & QStyle::State_Selected)
        painter->fillRect(opt.rect, pal.highlight());

    const QRect area = opt.rect.adjusted(4, 4, -4, -4);
    const int textHeight = opt.fontMetrics.height() + 2;
    const QRect imageRect(area.left(), area.top(), area.width(), area.height() - textHeight - 6);
    const QPixmap pix = index.data(Qt::DecorationRole).value<QPixmap>();
    if (!pix.isNull()) {
        const QPixmap scaled = pix.size().width() > imageRect.width() || pix.size().height() > imageRect.height()
                                   ? pix.scaled(imageRect.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                   : pix;
        const QPoint at(imageRect.center().x() - scaled.width() / 2 + 1, imageRect.center().y() - scaled.height() / 2 + 1);
        painter->drawPixmap(at, scaled);
    }

    // The stripe: how far the review of this picture got.
    QColor stripe;
    switch (index.data(ReviewModel::StatusRole).toInt()) {
    case TallyDb::Reviewed: stripe = QColor(0x3d, 0xa8, 0x5a); break;
    case TallyDb::Written:  stripe = QColor(0x3a, 0x7b, 0xd5); break;
    case TallyDb::Skipped:  stripe = pal.color(QPalette::Mid); break;
    case TallyDb::Copied:   stripe = QColor(0x9b, 0x59, 0xb6); break;
    default: break;
    }
    if (stripe.isValid())
        painter->fillRect(QRect(area.left(), imageRect.bottom() + 2, area.width(), 4), stripe);

    const QRect textRect(area.left(), area.bottom() - textHeight + 1, area.width(), textHeight);
    painter->setPen(opt.state & QStyle::State_Selected ? pal.color(QPalette::HighlightedText)
                                                        : pal.color(QPalette::Text));
    const int count = index.data(ReviewModel::AcceptedCountRole).toInt();
    const QString name = index.data(Qt::DisplayRole).toString();
    const QString text = count > 0 ? QStringLiteral("%1 · %2").arg(count).arg(name) : name;
    painter->drawText(textRect, Qt::AlignHCenter | Qt::AlignVCenter,
                      opt.fontMetrics.elidedText(text, Qt::ElideMiddle, textRect.width()));
    painter->restore();
}

QSize ReviewDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return QSize(Preprocess::kThumb * 3 / 4 + 8, Preprocess::kThumb * 3 / 4 + option.fontMetrics.height() + 18);
}
