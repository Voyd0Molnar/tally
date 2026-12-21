// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The review's model: pictures reviewed in a folder help with the rest of it.

#include "ReviewModel.h"
#include "Sidecar.h"
#include "TagQualityDialog.h"

#include <QElapsedTimer>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

namespace {

std::vector<float> randomUnit(QRandomGenerator &rng, int dim, const std::vector<float> &towards = {}, float spread = 1.f)
{
    std::vector<float> v(static_cast<size_t>(dim));
    float n = 0;
    for (int d = 0; d < dim; ++d) {
        float x = float(rng.generateDouble() * 2 - 1) * spread;
        if (!towards.empty())
            x += towards[size_t(d)];
        v[size_t(d)] = x;
        n += x * x;
    }
    for (float &x : v)
        x /= std::sqrt(n);
    return v;
}

std::shared_ptr<const TagModel> randomLibrary(QRandomGenerator &rng, int pictures, int dim, int neighbours,
                                             bool learnTags = false)
{
    QVector<TaggedPicture> pics;
    std::vector<float> flat;
    QVector<QByteArray> md5;
    for (int i = 0; i < pictures; ++i) {
        QStringList tags;
        for (int t = 0; t < 4; ++t)
            tags.append(QStringLiteral("t%1").arg(rng.bounded(40)));
        pics.append({QStringLiteral("/library/%1.jpg").arg(i), QStringLiteral("Local"), tags});
        const auto v = randomUnit(rng, dim);
        flat.insert(flat.end(), v.begin(), v.end());
        md5.append(QByteArray::number(i));
    }
    TagModel model(pics, flat, dim, md5);
    TagModel::Params p;
    p.neighbours = neighbours;
    model.setParams(p);
    if (learnTags)
        model.learnTags();
    return std::make_shared<const TagModel>(std::move(model));
}

std::vector<float> near(int axis, float off)
{
    std::vector<float> v(4, off);
    v[size_t(axis)] = 1.f;
    float n = 0;
    for (float x : v)
        n += x * x;
    for (float &x : v)
        x /= std::sqrt(n);
    return v;
}

// A library of cats (axis 0) and dogs (axis 1); nothing near axis 2.
std::shared_ptr<const TagModel> library()
{
    QVector<TaggedPicture> pics;
    std::vector<float> flat;
    for (int i = 0; i < 4; ++i) {
        pics.append({QStringLiteral("/library/%1.jpg").arg(i), QStringLiteral("Local"), {i < 2 ? "cat" : "dog"}});
        const auto v = near(i < 2 ? 0 : 1, 0.1f + 0.05f * float(i));
        flat.insert(flat.end(), v.begin(), v.end());
    }
    TagModel model(pics, flat, 4, {"m0", "m1", "m2", "m3"});
    TagModel::Params p;
    p.neighbours = 3;
    model.setParams(p);
    return std::make_shared<const TagModel>(std::move(model));
}

QStringList tagsOf(const ReviewModel::Item &it)
{
    QStringList out;
    for (const auto &s : it.tags)
        out.append(s.tag);
    return out;
}

} // namespace

class TestReview : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    // Three pictures of foxes (near axis 2) in a folder under review.
    QVector<ReviewModel::Item> foxes() const
    {
        QVector<ReviewModel::Item> items;
        for (int i = 0; i < 3; ++i) {
            ReviewModel::Item it;
            it.path = m_dir.filePath(QStringLiteral("fox%1.jpg").arg(i));
            it.md5 = QByteArray::number(100 + i);
            it.vector = near(2, 0.1f + 0.02f * float(i));
            items.append(std::move(it));
        }
        return items;
    }

private slots:
    void reviewedPictureVotesForTheRest()
    {
        ReviewModel model;
        model.setConfident(0.7f);
        model.setTagModel(library());
        model.append(foxes());
        QVERIFY(!tagsOf(model.item(1)).contains(QStringLiteral("fox")));
        QCOMPARE(model.item(0).inLibrary, -1);

        // fox1 was looked at, not changed; fox2 the user changed.
        model.start(model.item(1), 0.7f);
        model.item(2).started = true;
        model.item(2).touched = true;
        model.item(2).accepted = {QStringLiteral("snow")};

        QSignalSpy again(&model, &ReviewModel::rowsGuessedAgain);
        model.item(0).accepted = {QStringLiteral("fox"), QStringLiteral("orange")};
        model.item(0).status = TallyDb::Reviewed;
        model.learnFrom(0);

        QCOMPARE(again.size(), 1);
        const QList<int> rows = again.first().first().value<QList<int>>();
        QVERIFY(!rows.contains(0));   // reviewed: its own tags stay as they are
        QVERIFY(rows.contains(1));
        QVERIFY(tagsOf(model.item(1)).contains(QStringLiteral("fox")));
        // Looked at, not changed: the new sure tags are ticked.
        QVERIFY(model.item(1).accepted.contains(QStringLiteral("fox")));
        // Changed by the user: what they ticked stays.
        QCOMPARE(model.item(2).accepted, QSet<QString>{QStringLiteral("snow")});
        // Reviewed here, not in the library: no warning about B.LAIR_QT.
        QCOMPARE(model.item(1).guess.duplicateOf, -1);
        QCOMPARE(model.item(1).inLibrary, -1);
        const TagModel *m = model.tagModel();
        QCOMPARE(m->size(), 5);
        QCOMPARE(m->librarySize(), 4);

        // Learnt again from the same: nothing to guess again.
        model.learnFrom(0);
        QCOMPARE(again.size(), 1);

        // fox0 guessed without itself.
        model.guess(model.item(0));
        QVERIFY(!model.item(0).guess.neighbours.contains(m->indexOf(model.item(0).path)));
        QCOMPARE(model.item(0).inLibrary, -1);

        // Skipped after all: it no longer votes.
        model.item(0).status = TallyDb::Skipped;
        model.learnFrom(0);
        QVERIFY(!tagsOf(model.item(1)).contains(QStringLiteral("fox")));
        QVERIFY(!model.item(1).accepted.contains(QStringLiteral("fox")));
    }

    void tagsFileCountsToo()
    {
        ReviewModel model;
        model.setTagModel(library());
        model.append(foxes());
        // fox0 has a tags file already; its review adds one tag.
        QVERIFY(Sidecar::merge(model.item(0).path, {QStringLiteral("vulpes")}).ok);
        model.item(0).accepted = {QStringLiteral("fox")};
        model.item(0).status = TallyDb::Reviewed;
        model.learnFrom(0);
        const TagModel *m = model.tagModel();
        const int i = m->indexOf(model.item(0).path);
        QVERIFY(i >= m->librarySize());
        QCOMPARE(m->picture(i).tags, (QStringList{"vulpes", "fox"}));
        QFile::remove(Sidecar::pathFor(model.item(0).path));
    }

    void folderOpenedAgainVotesAtOnce()
    {
        // Reviewed in an earlier session: in the folder again, it votes from
        // the start, and after learning again too.
        QVector<ReviewModel::Item> items = foxes();
        items[0].status = TallyDb::Written;
        items[0].accepted = {QStringLiteral("fox")};
        ReviewModel model;
        model.setTagModel(library());
        model.append(items);
        QVERIFY(tagsOf(model.item(2)).contains(QStringLiteral("fox")));

        model.setTagModel(library());
        QVERIFY(tagsOf(model.item(2)).contains(QStringLiteral("fox")));
        QCOMPARE(model.tagModel()->size(), 5);

        // Moved away: it votes from where it is now.
        const QString to = QStringLiteral("/blairqt/fox0.jpg");
        model.learntMoved(model.item(0).path, to);
        model.remove(0);
        QVERIFY(model.tagModel()->indexOf(to) >= 4);
        QVERIFY(tagsOf(model.item(1)).contains(QStringLiteral("fox")));

        // Another folder: the reviewed pictures of this one no longer vote.
        model.clear();
        QCOMPARE(model.tagModel()->size(), 4);
    }

    void libraryPicturesAreNotLearntTwice()
    {
        ReviewModel model;
        model.setTagModel(library());
        ReviewModel::Item it;
        it.path = QStringLiteral("/library/0.jpg");
        it.vector = near(0, 0.1f);
        it.status = TallyDb::Reviewed;
        it.accepted = {QStringLiteral("cat"), QStringLiteral("ears")};
        model.append({it});
        QCOMPARE(model.item(0).inLibrary, 0);
        model.learnFrom(0);
        QCOMPARE(model.tagModel()->size(), 4);
    }

    // A tag taken back after the tags file was written stays in the file
    // (TALLY only adds there), but no longer votes.
    void tagTakenBackNoLongerVotes()
    {
        ReviewModel model;
        model.setTagModel(library());
        model.append(foxes());
        QVERIFY(Sidecar::merge(model.item(0).path, {QStringLiteral("fox"), QStringLiteral("wolf")}).ok);
        model.item(0).accepted = {QStringLiteral("fox"), QStringLiteral("wolf")};
        model.item(0).status = TallyDb::Written;
        model.learnFrom(0);
        QVERIFY(tagsOf(model.item(1)).contains(QStringLiteral("wolf")));
        model.item(0).accepted.remove(QStringLiteral("wolf"));
        model.item(0).rejected.insert(QStringLiteral("wolf"));
        model.item(0).status = TallyDb::Reviewed;
        model.learnFrom(0);
        QVERIFY(tagsOf(model.item(1)).contains(QStringLiteral("fox")));
        QVERIFY(!tagsOf(model.item(1)).contains(QStringLiteral("wolf")));
        QFile::remove(Sidecar::pathFor(model.item(0).path));
    }

    // The same bytes as a library picture: that one votes already.
    void copyOfALibraryPictureVotesOnce()
    {
        ReviewModel model;
        model.setTagModel(library());
        QVector<ReviewModel::Item> items = foxes();
        items[0].md5 = "m0";
        model.append(items);
        QCOMPARE(model.item(0).guess.duplicateOf, 0);
        model.item(0).accepted = {QStringLiteral("cat")};
        model.item(0).status = TallyDb::Reviewed;
        model.learnFrom(0);
        QCOMPARE(model.tagModel()->size(), 4);
    }

    // Several accepted at once: each with what was ticked for it, not with
    // what the ones accepted just before it would suggest.
    void acceptingSeveralKeepsWhatWasTicked()
    {
        ReviewModel model;
        model.setConfident(0.3f);
        model.setTagModel(library());
        model.append(foxes());
        model.item(0).started = model.item(0).touched = true;
        model.item(0).accepted = {QStringLiteral("fox")};
        ReviewModel::Item before = model.item(1);
        model.start(before, 0.3f);
        QCOMPARE(model.accept({0, 1}, 0.3f), (QList<int>{0, 1}));
        for (int row : {0, 1})
            model.learnFrom(row);
        QCOMPARE(model.item(1).accepted, before.accepted);
        QVERIFY(!model.item(1).accepted.contains(QStringLiteral("fox")));
        QVERIFY(tagsOf(model.item(2)).contains(QStringLiteral("fox")));
    }

    // "Never suggest" and learning again: a picture opened but not changed
    // does not keep the refused tag ticked; one the user changed does.
    void learntAgainTicksAgain()
    {
        ReviewModel model;
        model.setConfident(0.3f);
        model.setTagModel(library());
        auto cats = foxes();
        for (auto &it : cats)
            it.vector = near(0, 0.1f);
        model.append(cats);
        model.start(model.item(0), 0.3f);
        model.start(model.item(1), 0.3f);
        model.item(1).touched = true;
        QVERIFY(model.item(0).accepted.contains(QStringLiteral("cat")));

        const auto old = library();
        QVector<TaggedPicture> pics;
        std::vector<float> flat;
        for (int i = 0; i < old->size(); ++i) {
            pics.append(old->picture(i));
            flat.insert(flat.end(), old->vector(i), old->vector(i) + old->dim());
        }
        model.setTagModel(std::make_shared<const TagModel>(pics, flat, 4, QVector<QByteArray>(),
                                                           TagFilter({QStringLiteral("cat")})));
        QVERIFY(!tagsOf(model.item(0)).contains(QStringLiteral("cat")));
        QVERIFY(!model.item(0).accepted.contains(QStringLiteral("cat")));
        QVERIFY(model.item(1).accepted.contains(QStringLiteral("cat")));
    }

    void tagByTagDialogRefusesTheOnesChosen()
    {
        const auto row = [](const char *tag, int real, int shown, int right) {
            return TagModel::TagQuality{QString::fromLatin1(tag), real, shown, right};
        };
        TagQualityDialog dialog({row("often_wrong", 9, 10, 1), row("good", 9, 10, 10), row("rare", 100, 0, 0)}, 200, 35);
        auto *table = dialog.findChild<QTableWidget *>();
        QPushButton *never = nullptr;
        for (auto *b : dialog.findChildren<QPushButton *>()) {
            if (b->text().contains(QStringLiteral("Never")))
                never = b;
        }
        QVERIFY(table && never);
        QCOMPARE(table->rowCount(), 3);
        QCOMPARE(table->item(0, 0)->text(), QStringLiteral("often_wrong"));   // most wrong first
        QVERIFY(!never->isEnabled());
        // Sorted as numbers: 100 after 9.
        table->sortItems(1, Qt::DescendingOrder);
        QCOMPARE(table->item(0, 0)->text(), QStringLiteral("rare"));
        // Never shown: no share of right ones, the last.
        table->sortItems(4, Qt::DescendingOrder);
        QCOMPARE(table->item(0, 0)->text(), QStringLiteral("good"));
        QCOMPARE(table->item(2, 0)->text(), QStringLiteral("rare"));
        // Selected and then filtered out of sight: not refused with the rest.
        table->selectAll();
        dialog.findChild<QLineEdit *>()->setText(QStringLiteral("often wrong"));
        never->click();
        QCOMPARE(dialog.refused(), QStringList{QStringLiteral("often_wrong")});
        QCOMPARE(table->rowCount(), 2);
        QVERIFY(!never->isEnabled());
    }

    // Random reviews, retags, skips and moves: every picture still to review
    // must end up guessed exactly as from scratch.
    void randomReviewsMatchAFreshGuess()
    {
        for (quint32 seed = 1; seed <= 20; ++seed) {
            QRandomGenerator rng(seed);
            const int dim = 8;
            // Every other library big enough to learn what the tags look like.
            const bool big = seed % 2 == 0;
            const auto lib = randomLibrary(rng, int(big ? rng.bounded(160, 220) : rng.bounded(0, 30)), dim,
                                           int(rng.bounded(1, 8)), true);
            QCOMPARE(lib->knowsTags(), big);
            const auto centre = randomUnit(rng, dim);
            QVector<ReviewModel::Item> items;
            for (int i = 0; i < 40; ++i) {
                ReviewModel::Item it;
                it.path = m_dir.filePath(QStringLiteral("r%1/%2.jpg").arg(seed).arg(i));
                it.md5 = QByteArray("f") + QByteArray::number(i);
                it.vector = randomUnit(rng, dim, centre, 0.6f);
                items.append(std::move(it));
            }
            ReviewModel model;
            model.setConfident(0.5f);
            model.setTagModel(lib);
            model.append(items);
            for (int step = 0; step < 120; ++step) {
                const int row = int(rng.bounded(model.size()));
                ReviewModel::Item &it = model.item(row);
                switch (rng.bounded(5)) {
                case 0:
                case 1:
                    it.status = TallyDb::Reviewed;
                    it.accepted = {QStringLiteral("t%1").arg(rng.bounded(40)), QStringLiteral("x%1").arg(rng.bounded(5))};
                    break;
                case 2:
                    it.status = TallyDb::Skipped;
                    break;
                case 3:
                    it.accepted.clear();
                    break;
                case 4:
                    if (rng.bounded(2))
                        model.start(it, 0.5f);
                    break;
                }
                model.learnFrom(row);
                if (step % 30 == 29 && model.size() > 5) {
                    const int gone = int(rng.bounded(model.size()));
                    model.learntMoved(model.item(gone).path, model.item(gone).path + QStringLiteral(".moved"));
                    model.remove(gone);
                }
                for (int r = 0; r < model.size(); ++r) {
                    const ReviewModel::Item &now = model.item(r);
                    if (now.status != TallyDb::Unseen)
                        continue;
                    ReviewModel::Item fresh = now;
                    model.guess(fresh);
                    if (fresh.guess.neighbours != now.guess.neighbours || tagsOf(fresh) != tagsOf(now)) {
                        qWarning() << "seed" << seed << "step" << step << "row" << r << "neighbours" << now.guess.neighbours
                                   << "fresh" << fresh.guess.neighbours << tagsOf(now) << tagsOf(fresh);
                        QFAIL("a picture to review kept a stale guess");
                    }
                }
            }
        }
    }

    // A big library and a folder of one evening's pictures: marking pictures
    // done must stay quick.
    void manyPicturesStayQuick()
    {
        QRandomGenerator rng(7);
        const int dim = 512;
        QElapsedTimer learning;
        learning.start();
        const auto lib = randomLibrary(rng, 5000, dim, 10, true);
        QVERIFY(lib->knowsTags());
        qInfo() << "5000 pictures learnt in" << learning.elapsed() << "ms";
        const auto evening = randomUnit(rng, dim);
        QVector<ReviewModel::Item> items;
        for (int i = 0; i < 500; ++i) {
            ReviewModel::Item it;
            it.path = m_dir.filePath(QStringLiteral("evening/%1.jpg").arg(i));
            it.vector = randomUnit(rng, dim, evening, 0.02f);
            items.append(std::move(it));
        }
        ReviewModel model;
        model.setTagModel(lib);
        QElapsedTimer opened;
        opened.start();
        model.append(items);
        qInfo() << "500 pictures guessed in" << opened.elapsed() << "ms";
        QElapsedTimer timer;
        timer.start();
        for (int row = 0; row < 10; ++row) {
            model.item(row).status = TallyDb::Reviewed;
            model.item(row).accepted = {QStringLiteral("evening")};
            model.learnFrom(row);
        }
        qInfo() << "10 pictures marked done in" << timer.elapsed() << "ms";
        QVERIFY(tagsOf(model.item(400)).contains(QStringLiteral("evening")));
        timer.restart();
        model.item(0).status = TallyDb::Skipped;
        model.learnFrom(0);
        qInfo() << "one taken back in" << timer.elapsed() << "ms";
    }
};

QTEST_MAIN(TestReview)
#include "test_review.moc"
