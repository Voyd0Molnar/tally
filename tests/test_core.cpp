// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "BlairqtLibrary.h"
#include "Mover.h"
#include "Paths.h"
#include "Preprocess.h"
#include "Sidecar.h"
#include "Support.h"
#include "Sources.h"
#include "TagFilter.h"
#include "TagModel.h"
#include "TallyDb.h"
#include "Wd14Labels.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTest>
#include <QTimeZone>

#include <cmath>

namespace {

void writeFile(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}

QString picture(const QString &path, QColor colour = Qt::red)
{
    QImage image(40, 30, QImage::Format_RGB32);
    image.fill(colour);
    image.save(path);
    return QFileInfo(path).canonicalFilePath();
}

// Unit vectors in 4 dimensions, near the axis `axis`.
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

} // namespace

static int s_trashed = 0;
static QTemporaryDir s_settings;

class TestCore : public QObject
{
    Q_OBJECT
private slots:
    void sidecarPathIsBlairqts()
    {
        // Absolute as QFileInfo makes it: "C:/a/b/..." on Windows.
        QCOMPARE(Sidecar::pathFor(QStringLiteral("/a/b/kot.jpg")),
                 QFileInfo(QStringLiteral("/a/b")).absoluteFilePath() + QStringLiteral("/.kot.jpg.txt"));
    }

    void sidecarMergeKeepsWhatIsThere()
    {
        QTemporaryDir dir;
        const QString image = dir.filePath(QStringLiteral("kot.jpg"));
        writeFile(Sidecar::pathFor(image), "b a");

        const auto r = Sidecar::merge(image, {QStringLiteral("a"), QStringLiteral("c"), QStringLiteral("c"),
                                              QStringLiteral(" "), QStringLiteral("two words")});
        QVERIFY(r.ok);
        QVERIFY(r.existed);
        QCOMPARE(r.added, 1);
        QCOMPARE(Sidecar::read(image), (QStringList{"b", "a", "c"}));
    }

    void sidecarMergeWritesNothingWhenNothingIsNew()
    {
        QTemporaryDir dir;
        const QString image = dir.filePath(QStringLiteral("kot.jpg"));
        const auto r = Sidecar::merge(image, {});
        QVERIFY(r.ok);
        QVERIFY(!r.existed);
        QVERIFY(!QFile::exists(Sidecar::pathFor(image)));

        const auto w = Sidecar::merge(image, {QStringLiteral("cat")});
        QVERIFY(w.ok);
        QCOMPARE(w.added, 1);
        QFile f(Sidecar::pathFor(image));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("cat"));
    }

    void initTestCase()
    {
        // Settings of the tests' own, in a folder that goes away: as INI
        // files, also on Windows, where they would be the registry's.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, s_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("tally-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tally-tests"));

        // Originals "sent to the trash" are only counted, not put into the
        // user's real trash.
        Mover::setTrash([](const QString &path) {
            ++s_trashed;
            return QFile::remove(path);
        });
    }

    void supportIsAskedForRarely()
    {
        QSettings().remove(QStringLiteral("support"));
        const QDateTime t0(QDate(2026, 1, 1), QTime(12, 0), QTimeZone::utc());
        for (int i = 1; i < 50; ++i)
            QVERIFY(!Support::countStartAndAsk(t0));
        QVERIFY(Support::countStartAndAsk(t0));          // the 50th start
        Support::answer(Support::Answer::Later, t0);
        for (int i = 0; i < 39; ++i)
            QVERIFY(!Support::countStartAndAsk(t0.addDays(40)));
        QVERIFY(!Support::countStartAndAsk(t0.addDays(29)));   // 40 starts on, but within 30 days
        QVERIFY(Support::countStartAndAsk(t0.addDays(31)));
        Support::answer(Support::Answer::Sure, t0.addDays(31));
        for (int i = 0; i < 99; ++i)
            QVERIFY(!Support::countStartAndAsk(t0.addDays(400)));
        QVERIFY(Support::countStartAndAsk(t0.addDays(400)));
        Support::answer(Support::Answer::Never, t0.addDays(400));
        for (int i = 0; i < 300; ++i)
            QVERIFY(!Support::countStartAndAsk(t0.addDays(1000)));
    }

    void movingTakesTheTagsAlong()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath(QStringLiteral("from"));
        QDir(dir.path()).mkpath(QStringLiteral("library"));
        const QString from = picture(dir.filePath(QStringLiteral("from/kot.png")));
        writeFile(Sidecar::pathFor(from), "old");
        const QByteArray md5 = Preprocess::md5Of(from);
        // The name is taken in the library, and so is " (2)" by a tags file alone.
        picture(dir.filePath(QStringLiteral("library/kot.png")), Qt::green);
        writeFile(Sidecar::pathFor(dir.filePath(QStringLiteral("library/kot (2).png"))), "stale");

        const QString library = dir.filePath(QStringLiteral("library"));
        const Mover::Result r = Mover::move(from, library, {QStringLiteral("cat"), QStringLiteral("old")});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!r.originalLeft);
        QCOMPARE(QFileInfo(r.newPath).fileName(), QStringLiteral("kot (3).png"));
        QCOMPARE(Preprocess::md5Of(r.newPath), md5);
        QCOMPARE(Sidecar::read(r.newPath), (QStringList{"old", "cat"}));
        QVERIFY(!QFile::exists(from));
        QVERIFY(!QFile::exists(Sidecar::pathFor(from)));

        // The same bytes under the same name: tags to that file, no second copy.
        const QString again = picture(dir.filePath(QStringLiteral("from/kot (3).png")));
        QCOMPARE(Preprocess::md5Of(again), md5);
        const Mover::Result s = Mover::move(again, library, {QStringLiteral("more")});
        QVERIFY2(s.ok, qPrintable(s.error));
        QCOMPARE(s.newPath, r.newPath);
        QCOMPARE(Sidecar::read(r.newPath), (QStringList{"old", "cat", "more"}));
        // The pictures, not their tags files: on Windows a file whose name
        // starts with a dot is listed unless it also has the hidden
        // attribute, and the test's own "stale" one has not.
        QCOMPARE(QDir(library).entryList(QDir::Files).filter(QRegularExpression(QStringLiteral("^[^.]"))).size(), 2);
        QCOMPARE(s_trashed, 1);
        QVERIFY(!QFile::exists(again));

        // Keeping the original: a checked copy with the tags; the original and
        // its own tags file stay.
        const QString kept = picture(dir.filePath(QStringLiteral("from/pies.png")), Qt::blue);
        writeFile(Sidecar::pathFor(kept), "mine");
        const Mover::Result c = Mover::move(kept, library, {QStringLiteral("dog")}, Mover::Mode::Copy);
        QVERIFY2(c.ok, qPrintable(c.error));
        QVERIFY(QFile::exists(kept));
        QCOMPARE(Sidecar::read(kept), QStringList{"mine"});
        QCOMPARE(Preprocess::md5Of(c.newPath), Preprocess::md5Of(kept));
        QCOMPARE(Sidecar::read(c.newPath), (QStringList{"mine", "dog"}));
        // Copied again: the very same file there gets the tags, no second copy.
        const Mover::Result c2 = Mover::move(kept, library, {QStringLiteral("brown")}, Mover::Mode::Copy);
        QVERIFY(c2.ok);
        QCOMPARE(c2.newPath, c.newPath);
        QVERIFY(QFile::exists(kept));
        QCOMPARE(Sidecar::read(c.newPath), (QStringList{"mine", "dog", "brown"}));

        // Into its own folder, or a file that is not there: nothing happens.
        QVERIFY(!Mover::move(r.newPath, library, {}).ok);
        QVERIFY(QFile::exists(r.newPath));
        QVERIFY(!Mover::move(from, library, {}).ok);
    }

    void movingToAnotherDiskChecksAndTrashes()
    {
        // Needs two filesystems: the temporary folder (often tmpfs) and the
        // home folder's cache. Where they are one, there is nothing to see.
        QTemporaryDir here;
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
        QDir().mkpath(cache);
        QTemporaryDir there(cache + QStringLiteral("/tally-test-XXXXXX"));
        QVERIFY(here.isValid() && there.isValid());
        if (QStorageInfo(here.path()).device() == QStorageInfo(there.path()).device())
            QSKIP("the temporary folder and the cache are on the same filesystem");

        const QString from = picture(here.filePath(QStringLiteral("kot.png")));
        writeFile(Sidecar::pathFor(from), "old");
        const QByteArray md5 = Preprocess::md5Of(from);
        const int trashedBefore = s_trashed;
        const Mover::Result r = Mover::move(from, there.path(), {QStringLiteral("cat")});
        QVERIFY2(r.ok, qPrintable(r.error));
        // Not deleted by a rename's fallback: copied, checked, to the trash.
        QCOMPARE(s_trashed, trashedBefore + 1);
        QVERIFY(!QFile::exists(from));
        QVERIFY(!QFile::exists(Sidecar::pathFor(from)));
        QCOMPARE(Preprocess::md5Of(r.newPath), md5);
        QCOMPARE(Sidecar::read(r.newPath), (QStringList{"old", "cat"}));
    }

    void addingToBlairqtsLibraryIsItsImport()
    {
        QTemporaryDir dir;
        const QString database = dir.filePath(QStringLiteral("library.sqlite3"));
        // No library there: none is made.
        QVERIFY(!BlairqtLibrary(database).isOpen());
        QVERIFY(!QFile::exists(database));

        // B.LAIR_QT's schema 2, as its LibraryDatabase makes it.
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("blairqt-make"));
            db.setDatabaseName(database);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral(
                "CREATE TABLE posts (id INTEGER PRIMARY KEY AUTOINCREMENT, source TEXT NOT NULL,"
                " post_id TEXT NOT NULL, file_path TEXT NOT NULL UNIQUE, file_url TEXT, preview_url TEXT,"
                " rating TEXT, score INTEGER, width INTEGER, height INTEGER, source_url TEXT,"
                " post_page_url TEXT, tags TEXT, downloaded_at TEXT NOT NULL)")));
            QVERIFY(q.exec(QStringLiteral("CREATE TABLE post_tags (post_id INTEGER NOT NULL,"
                                          " tag TEXT NOT NULL COLLATE NOCASE, PRIMARY KEY (tag, post_id)) WITHOUT ROWID")));
            QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 1")));
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("blairqt-make"));
        {
            // A schema TALLY does not know is not written to.
            BlairqtLibrary old(database);
            QVERIFY(!old.isOpen());
            QVERIFY(old.error().contains(QStringLiteral("schema 1")));
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("blairqt-make"));
            db.setDatabaseName(database);
            QVERIFY(db.open());
            QSqlQuery(db).exec(QStringLiteral("PRAGMA user_version = 2"));
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("blairqt-make"));

        const QString kot = picture(dir.filePath(QStringLiteral("kot.png")));
        writeFile(Sidecar::pathFor(kot), "cat orange_fur cat");
        const QString again = picture(dir.filePath(QStringLiteral("kot (2).png")));   // the same bytes
        {
            BlairqtLibrary library(database);
            QVERIFY2(library.isOpen(), qPrintable(library.error()));
            QString why;
            QCOMPARE(library.add(kot, &why), BlairqtLibrary::Outcome::Added);
            QCOMPARE(library.add(kot), BlairqtLibrary::Outcome::AlreadyThere);
            writeFile(Sidecar::pathFor(kot), "cat orange_fur Cat sleeping");
            QCOMPARE(library.add(kot), BlairqtLibrary::Outcome::TagsAdded);
            // The very same bytes as a file from disk already there: skipped,
            // as B.LAIR_QT's import skips it.
            QCOMPARE(library.add(again), BlairqtLibrary::Outcome::AlreadyThere);
            QCOMPARE(library.add(dir.filePath(QStringLiteral("none.png")), &why), BlairqtLibrary::Outcome::Failed);
        }

        // What B.LAIR_QT reads back.
        const QVector<TaggedPicture> read = Sources::fromBlairqt(database);
        QCOMPARE(read.size(), 1);
        QCOMPARE(read[0].path, kot);
        QCOMPARE(read[0].source, QStringLiteral("Local"));
        QCOMPARE(read[0].tags, (QStringList{"cat", "orange_fur", "sleeping"}));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("blairqt-check"));
            db.setDatabaseName(database);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral("SELECT post_id, width, height, score, rating IS NULL, file_url IS NULL"
                                          " FROM posts")));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toByteArray(), Preprocess::md5Of(kot));
            QCOMPARE(q.value(1).toInt(), 40);
            QCOMPARE(q.value(2).toInt(), 30);
            QCOMPARE(q.value(3).toInt(), 0);
            QVERIFY(q.value(4).toBool() && q.value(5).toBool());
            QVERIFY(q.exec(QStringLiteral("SELECT tag FROM post_tags ORDER BY tag")));
            QStringList tags;
            while (q.next())
                tags.append(q.value(0).toString());
            QCOMPARE(tags, (QStringList{"cat", "orange_fur", "sleeping"}));
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("blairqt-check"));
    }

    void pathsInsideFolders()
    {
        QVERIFY(Paths::isInside(QStringLiteral("/a/b/c.png"), QStringLiteral("/a/b")));
        QVERIFY(Paths::isInside(QStringLiteral("/a/b/c.png"), QStringLiteral("/a/b/")));
        QVERIFY(Paths::isInside(QStringLiteral("/a/b"), QStringLiteral("/")));
        QVERIFY(!Paths::isInside(QStringLiteral("/a/bc.png"), QStringLiteral("/a/b")));
        QVERIFY(!Paths::isInside(QStringLiteral("/a/b"), QStringLiteral("/a/b")));
        QVERIFY(!Paths::isInside(QStringLiteral("/a/b"), QString()));
#ifdef Q_OS_WIN
        // Windows' paths do not care about case; B.LAIR_QT's folder in its
        // settings may be written otherwise than Windows lists it.
        QVERIFY(Paths::isInside(QStringLiteral("C:/Pictures/Blair/x.png"), QStringLiteral("c:/pictures/blair")));
        QVERIFY(Paths::samePath(QStringLiteral("C:/Pictures"), QStringLiteral("c:/PICTURES")));
        QCOMPARE(BlairqtLibrary::pathUnder(QStringLiteral("c:/pictures/blair"), QStringLiteral("C:/Pictures/Blair/sub/x.png")),
                 QStringLiteral("c:/pictures/blair/sub/x.png"));
#else
        QVERIFY(!Paths::isInside(QStringLiteral("/A/b/x.png"), QStringLiteral("/a/b")));
        QVERIFY(!Paths::samePath(QStringLiteral("/a"), QStringLiteral("/A")));
#endif
    }

    void blairqtPathsAreWrittenFromItsFolder()
    {
#ifdef Q_OS_WIN
        QSKIP("QFile::link makes a shortcut (.lnk) on Windows, not a link the file system follows");
#endif
        QTemporaryDir dir;
        const QString real = QFileInfo(dir.path()).canonicalFilePath() + QStringLiteral("/real");
        QVERIFY(QDir().mkpath(real + QStringLiteral("/sub")));
        const QString link = QFileInfo(dir.path()).canonicalFilePath() + QStringLiteral("/link");
        QVERIFY(QFile::link(real, link));
        const QString file = picture(real + QStringLiteral("/sub/kot.png"));   // canonical, as a move returns it

        // B.LAIR_QT's folder set through a link, with a slash at its end.
        QCOMPARE(BlairqtLibrary::pathUnder(link + QLatin1Char('/'), file), link + QStringLiteral("/sub/kot.png"));
        QCOMPARE(BlairqtLibrary::pathUnder(link, link + QStringLiteral("//sub/kot.png")),
                 link + QStringLiteral("/sub/kot.png"));
        QCOMPARE(BlairqtLibrary::pathUnder(real, file), file);
        // Not inside it, or no folder: the file as it is.
        QCOMPARE(BlairqtLibrary::pathUnder(real + QStringLiteral("/sub/other"), file), file);
        QCOMPARE(BlairqtLibrary::pathUnder(QString(), file), file);
        QCOMPARE(BlairqtLibrary::pathUnder(dir.filePath(QStringLiteral("gone")), file), file);
    }

    void metaTagsAreNotUsable()
    {
        const TagFilter filter;
        QVERIFY(filter.usable(QStringLiteral("cat_ears")));
        QVERIFY(!filter.usable(QStringLiteral("highres")));
        QVERIFY(!filter.usable(QStringLiteral("translation_request")));
        QVERIFY(!filter.usable(QStringLiteral("english_commentary")));
        QVERIFY(!filter.usable(QStringLiteral("pixiv_id")));
        QVERIFY(!filter.usable(QString()));
        // Patterns match whole tags only.
        QVERIFY(filter.usable(QStringLiteral("highres_cat")));
        // A broken pattern is left out, not everything.
        const TagFilter custom({QStringLiteral("("), QStringLiteral("foo")});
        QVERIFY(!custom.usable(QStringLiteral("foo")));
        QVERIFY(custom.usable(QStringLiteral("bar")));
    }

    void foldersGivePicturesWithTagsFiles()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath(QStringLiteral("sub"));
        const QString tagged = picture(dir.filePath(QStringLiteral("sub/a.png")));
        picture(dir.filePath(QStringLiteral("b.png")));
        writeFile(Sidecar::pathFor(tagged), "cat  dog\n");
        writeFile(dir.filePath(QStringLiteral("notes.txt")), "x");
        picture(dir.filePath(QStringLiteral(".hidden.png")));

        QCOMPARE(Sources::picturesIn(dir.path()).size(), 2);
        const auto pics = Sources::fromFolder(dir.path());
        QCOMPARE(pics.size(), 1);
        QCOMPARE(pics[0].path, tagged);
        QCOMPARE(pics[0].tags, (QStringList{"cat", "dog"}));
        QCOMPARE(pics[0].source, QStringLiteral("folder"));
    }

    void blairqtLibraryIsReadOnly()
    {
        QTemporaryDir dir;
        const QString a = picture(dir.filePath(QStringLiteral("a.png")));
        const QString b = picture(dir.filePath(QStringLiteral("b.png")));
        const QString dbPath = dir.filePath(QStringLiteral("library.sqlite3"));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("make"));
            db.setDatabaseName(dbPath);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral("CREATE TABLE posts (id INTEGER PRIMARY KEY, source TEXT, post_id TEXT,"
                                          " file_path TEXT, tags TEXT)")));
            const QStringList rows = {
                QStringLiteral("('Danbooru', '1', '%1', 'cat dog')").arg(a),
                QStringLiteral("('Local', 'abc', '%1', '')").arg(b),
                QStringLiteral("('Danbooru', '2', '%1', 'gone')").arg(dir.filePath(QStringLiteral("gone.png"))),
                QStringLiteral("('Danbooru', '3', '%1', 'video')").arg(dir.filePath(QStringLiteral("v.mp4"))),
            };
            for (const QString &row : rows)
                QVERIFY(q.exec(QStringLiteral("INSERT INTO posts (source, post_id, file_path, tags) VALUES ") + row));
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("make"));
        const QByteArray before = Preprocess::md5Of(dbPath);

        QString error;
        const auto pics = Sources::fromBlairqt(dbPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(pics.size(), 1);
        QCOMPARE(pics[0].path, a);
        QCOMPARE(pics[0].source, QStringLiteral("Danbooru"));
        QCOMPARE(Preprocess::md5Of(dbPath), before);

        Sources::fromBlairqt(dir.filePath(QStringLiteral("none.sqlite3")), &error);
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("none.sqlite3"))));
    }

    void cleanTagsDropsRepeatsAndEmpties()
    {
        QCOMPARE(Sources::cleanTags({QStringLiteral("x'"), QString(), QStringLiteral("y"), QStringLiteral("x'")}),
                 (QStringList{"x'", "y"}));
    }

    void combineKeepsTheFirst()
    {
        const QVector<TaggedPicture> a{{QStringLiteral("/x"), QStringLiteral("Danbooru"), {QStringLiteral("t")}}};
        const QVector<TaggedPicture> b{{QStringLiteral("/x"), QStringLiteral("folder"), {QStringLiteral("u")}},
                                       {QStringLiteral("/y"), QStringLiteral("folder"), {QStringLiteral("v")}}};
        const auto all = Sources::combine({a, b});
        QCOMPARE(all.size(), 2);
        QCOMPARE(all[0].source, QStringLiteral("Danbooru"));
    }

    void tensorIsClipsPreprocessing()
    {
        QImage image(448, 300, QImage::Format_RGB32);
        image.fill(QColor(255, 0, 0));
        const auto t = Preprocess::toTensor(image);
        QCOMPARE(t.size(), size_t(3 * 224 * 224));
        const int plane = 224 * 224;
        QVERIFY(std::abs(t[0] - (1.0f - 0.48145466f) / 0.26862954f) < 1e-4f);
        QVERIFY(std::abs(t[plane] - (0.0f - 0.4578275f) / 0.26130258f) < 1e-4f);
        QVERIFY(std::abs(t[2 * plane + plane - 1] - (0.0f - 0.40821073f) / 0.27577711f) < 1e-4f);

        QTemporaryDir dir;
        const QString path = picture(dir.filePath(QStringLiteral("p.png")), Qt::blue);
        const auto loaded = Preprocess::load(path, true);
        QVERIFY(loaded.ok);
        QCOMPARE(loaded.md5, Preprocess::md5Of(path));
        QCOMPARE(loaded.thumb.size(), QSize(40, 30).scaled(Preprocess::kThumb, Preprocess::kThumb, Qt::KeepAspectRatio));
        QVERIFY(!Preprocess::load(dir.filePath(QStringLiteral("none.png")), false).ok);
    }

    void neighboursVote()
    {
        // Three pictures near axis 0 with "cat", one also "highres"; two near axis 1 with "dog".
        QVector<TaggedPicture> pics;
        std::vector<float> flat;
        auto add = [&](const QString &path, QStringList tags, int axis, float off) {
            pics.append({path, QStringLiteral("folder"), tags});
            const auto v = near(axis, off);
            flat.insert(flat.end(), v.begin(), v.end());
        };
        add(QStringLiteral("/a"), {"cat", "highres"}, 0, 0.1f);
        add(QStringLiteral("/b"), {"cat", "cat"}, 0, 0.2f);
        add(QStringLiteral("/c"), {"cat", "ears"}, 0, 0.15f);
        add(QStringLiteral("/d"), {"dog"}, 1, 0.1f);
        add(QStringLiteral("/e"), {"dog"}, 1, 0.2f);
        const TagModel model(pics, flat, 4, {"m1", "m2", "m3", "m4", "m5"});

        QCOMPARE(model.vocabulary().first(), (QPair<QString, int>(QStringLiteral("cat"), 3)));
        QCOMPARE(model.usableTags(1), (QStringList{"cat"}));

        TagModel::Params p;
        p.neighbours = 3;
        const auto q = near(0, 0.12f);
        const auto g = model.guess(q.data(), {}, -1, p);
        QCOMPARE(g.neighbours.size(), 3);
        QCOMPARE(g.duplicateOf, -1);
        QVERIFY(!g.tags.isEmpty());
        QCOMPARE(g.tags.first().tag, QStringLiteral("cat"));
        QVERIFY(std::abs(g.tags.first().confidence - 1.f) < 1e-5f);
        QCOMPARE(g.tags.first().support.size(), 3);
        for (const auto &s : g.tags) {
            QVERIFY(s.tag != QStringLiteral("highres"));
            QVERIFY(s.tag != QStringLiteral("dog"));
        }

        // Without itself.
        const auto self = model.guess(flat.data(), {}, 0, p);
        QVERIFY(!self.neighbours.contains(0));

        // The same bytes as a library picture: its tags, certain.
        const auto dupe = model.guess(q.data(), "m4", -1, p);
        QCOMPARE(dupe.duplicateOf, 3);
        QCOMPARE(dupe.tags.size(), 1);
        QCOMPARE(dupe.tags[0].tag, QStringLiteral("dog"));
        QCOMPARE(dupe.tags[0].confidence, 1.f);
        // ...unless it is that picture itself.
        QCOMPARE(model.guess(flat.data() + 12, "m4", 3, p).duplicateOf, -1);

        const auto trials = model.trials(200);
        QCOMPARE(trials.size(), 5);
        const auto quality = TagModel::quality(trials, 0.5f);
        QCOMPARE(quality.pictures, 5);
        QVERIFY(quality.precision > 0.5);
        QVERIFY(quality.recall > 0.5);
    }

    void wd14LabelsAreRead()
    {
        QTemporaryDir dir;
        const QString csv = dir.filePath(QStringLiteral("tags.csv"));
        writeFile(csv, "tag_id,name,category,count\n9999999,general,9,1\n470575,1girl,0,5\n"
                       "1,\"a,b\",0,1\n2,mina_(deadlock),4,9\n");
        Wd14Labels labels;
        QString error;
        QVERIFY2(labels.load(csv, &error), qPrintable(error));
        QCOMPARE(labels.names, (QStringList{"general", "1girl", "a,b", "mina_(deadlock)"}));
        QCOMPARE(labels.categories, (QVector<int>{9, 0, 0, 4}));
        writeFile(csv, "id,tag\n1,x\n");
        QVERIFY(!labels.load(csv, &error));
    }

    void wd14TensorIsTheDemos()
    {
        // A red picture twice as wide as high, half of it transparent: white
        // padding above and below, white where it is transparent, BGR, 0-255.
        QImage image(64, 32, QImage::Format_ARGB32);
        image.fill(QColor(255, 0, 0));
        for (int y = 0; y < 32; ++y)
            for (int x = 32; x < 64; ++x)
                image.setPixelColor(x, y, QColor(0, 0, 0, 0));
        const auto t = Preprocess::toWd14(image, 64);
        QCOMPARE(t.size(), size_t(64 * 64 * 3));
        auto at = [&](int x, int y, int c) { return t[(size_t(y) * 64 + x) * 3 + c]; };
        QCOMPARE(at(10, 2, 0), 255.f);    // padding: white
        QCOMPARE(at(10, 32, 0), 0.f);     // red: B = 0
        QCOMPARE(at(10, 32, 2), 255.f);   //      R = 255
        QCOMPARE(at(50, 32, 1), 255.f);   // transparent: white
        QVERIFY(Preprocess::toWd14(QImage(), 64).empty());
    }

    void suggestionsMixLibraryAndWd14()
    {
        TagModel::Guess library;
        library.tags = {{QStringLiteral("cat"), 0.6f, {1, 2}, 0.6f, 0}, {QStringLiteral("dog"), 0.4f, {3}, 0.4f, 0}};
        const QVector<Wd14Tag> wd14{{QStringLiteral("dog"), 0.9f, false},
                                    {QStringLiteral("hat"), 0.5f, false},
                                    {QStringLiteral("highres"), 0.99f, false},
                                    {QStringLiteral("mina_(deadlock)"), 0.8f, true},
                                    {QStringLiteral("rin"), 0.9f, true}};
        const auto mixed = TagModel::mix(library, wd14, TagFilter(), 0.85f);
        QStringList order;
        for (const auto &s : mixed)
            order.append(s.tag);
        // highres is a meta tag; mina is a character below 85%.
        QCOMPARE(order, (QStringList{"dog", "rin", "cat", "hat"}));
        QCOMPARE(mixed[0].fromLibrary, 0.4f);
        QCOMPARE(mixed[0].fromWd14, 0.9f);
        QCOMPARE(mixed[0].confidence, 0.9f);
        QCOMPARE(mixed[0].support, (QVector<int>{3}));
        QCOMPARE(mixed[3].fromLibrary, 0.f);

        // A duplicate keeps the library's tags only; no library: WD14 alone.
        library.duplicateOf = 1;
        QCOMPARE(TagModel::mix(library, wd14, TagFilter(), 0.85f).size(), 2);
        QCOMPARE(TagModel::mix({}, wd14, TagFilter(), 0.5f).size(), 4);
    }

    void reviewedPicturesVote()
    {
        QVector<TaggedPicture> pics;
        std::vector<float> flat;
        for (int i = 0; i < 4; ++i) {
            pics.append({QStringLiteral("/l%1").arg(i), QStringLiteral("folder"), {i < 2 ? "cat" : "dog"}});
            const auto v = near(i < 2 ? 0 : 1, 0.1f + 0.05f * float(i));
            flat.insert(flat.end(), v.begin(), v.end());
        }
        TagModel model(pics, flat, 4, {"m0", "m1", "m2", "m3"});
        TagModel::Params p;
        p.neighbours = 3;
        model.setParams(p);
        QCOMPARE(model.librarySize(), 4);

        const auto fox = near(2, 0.1f);
        const auto query = near(2, 0.12f);
        const auto tagsOf = [&] {
            QStringList out;
            for (const auto &s : model.guess(query.data()).tags)
                out.append(s.tag);
            return out;
        };
        QVERIFY(!tagsOf().contains(QStringLiteral("fox")));

        const int i = model.add({QStringLiteral("/new/fox.jpg"), QStringLiteral("reviewed"), {"fox", "highres"}},
                                fox.data());
        QCOMPARE(i, 4);
        QCOMPARE(model.size(), 5);
        QCOMPARE(model.librarySize(), 4);
        QCOMPARE(model.indexOf(QStringLiteral("/new/fox.jpg")), 4);
        QCOMPARE(model.usableTags(4), (QStringList{"fox"}));   // the filter applies
        QCOMPARE(tagsOf().first(), QStringLiteral("fox"));
        // Not guessed from itself.
        QVERIFY(!model.guess(fox.data(), {}, 4).neighbours.contains(4));

        model.setTags(4, {"wolf"});
        QCOMPARE(tagsOf().first(), QStringLiteral("wolf"));
        QVERIFY(!tagsOf().contains(QStringLiteral("fox")));

        model.drop(4);
        QVERIFY(model.dropped(4));
        QVERIFY(!model.guess(query.data()).neighbours.contains(4));
        QVERIFY(!tagsOf().contains(QStringLiteral("wolf")));
        QCOMPARE(model.trials(200).size(), 0);   // fewer than 5 with tags: none

        model.setTags(4, {"fox"});
        QVERIFY(!model.dropped(4));
        model.setPath(4, QStringLiteral("/moved/fox.jpg"));
        QCOMPARE(model.indexOf(QStringLiteral("/new/fox.jpg")), -1);
        QCOMPARE(model.indexOf(QStringLiteral("/moved/fox.jpg")), 4);
        QCOMPARE(model.picture(4).path, QStringLiteral("/moved/fox.jpg"));
    }

    // Pictures of a tag share a direction, too faint for the nearest
    // neighbours alone; the classifier finds it.
    void tagsAreLearntByTheirLook()
    {
        QRandomGenerator rng(11);
        const int dim = 32, n = 400;
        const auto library = [&](bool random) {
            QVector<TaggedPicture> pics;
            std::vector<float> flat;
            for (int i = 0; i < n; ++i) {
                std::vector<float> v(static_cast<size_t>(dim));
                QStringList tags;
                float norm = 0;
                for (float &x : v)
                    x = float(rng.generateDouble() * 2 - 1);
                for (int t = 0; t < 6; ++t) {
                    if (random ? rng.bounded(6) == 0 : v[size_t(t)] > 0.7f)
                        tags.append(QStringLiteral("tag%1").arg(t));
                }
                for (float x : v)
                    norm += x * x;
                for (float &x : v)
                    x /= std::sqrt(norm);
                flat.insert(flat.end(), v.begin(), v.end());
                pics.append({QStringLiteral("/l%1").arg(i), QStringLiteral("folder"), tags});
            }
            return TagModel(pics, flat, dim, {});
        };
        TagModel model = library(false);
        const auto before = TagModel::quality(model.trials(), 0.5f);
        model.learnTags();
        QVERIFY(model.knowsTags());
        const auto after = TagModel::quality(model.trials(), 0.5f);
        QVERIFY2(after.recall > before.recall + 0.2 && after.precision > 0.75,
                 qPrintable(QStringLiteral("%1/%2 -> %3/%4").arg(before.precision).arg(before.recall)
                                .arg(after.precision).arg(after.recall)));

        // Tags given at random cannot be guessed: a picture measured with
        // its own tags known would seem to.
        TagModel noise = library(true);
        noise.learnTags();
        QVERIFY(noise.knowsTags());
        QVERIFY(TagModel::quality(noise.trials(), 0.5f).recall < 0.05);

        // Too small a library: the neighbours alone, as before.
        noise.learnTags(n + 1);
        QVERIFY(!noise.knowsTags());

        // A picture reviewed meanwhile, right next to the one asked about,
        // outweighs what the library says; far from it, it changes nothing.
        int asked = 0;
        while (asked < n - 1 && model.guess(model.vector(asked), {}, asked).tags.isEmpty())
            ++asked;
        const std::vector<float> query(model.vector(asked), model.vector(asked) + dim);
        std::vector<float> opposite = query;
        for (float &x : opposite)
            x = -x;
        const auto alone = model.guess(query.data(), {}, asked);
        model.add({QStringLiteral("/far"), QStringLiteral("reviewed"), {"far"}}, opposite.data());
        const auto still = model.guess(query.data(), {}, asked);
        QCOMPARE(still.tags.size(), alone.tags.size());
        const int i = model.add({QStringLiteral("/new"), QStringLiteral("reviewed"), {"new"}}, query.data());
        const auto now = model.guess(query.data(), {}, asked);
        QCOMPARE(now.tags.first().tag, QStringLiteral("new"));
        QVERIFY(now.tags.first().confidence > 0.8f);
        QCOMPARE(now.tags.first().support, QVector<int>{i});
        for (const auto &s : now.tags)
            QVERIFY(s.confidence <= 1.0001f);
        // The library's word shrinks to its part of the vote.
        QVERIFY(!alone.tags.isEmpty());
        for (const auto &s : alone.tags) {
            for (const auto &t : now.tags) {
                if (t.tag == s.tag)
                    QVERIFY(t.confidence < 0.5f * s.confidence);
            }
        }
    }

    // A tag no other picture has cannot be guessed, however little is asked.
    void classifierLeavesThePictureOut()
    {
        QRandomGenerator rng(5);
        const int dim = 16, n = 80;
        std::vector<float> flat;
        QVector<QVector<int>> tags;
        for (int i = 0; i < n; ++i) {
            std::vector<float> v(static_cast<size_t>(dim));
            float norm = 0;
            for (float &x : v) {
                x = float(rng.generateDouble() * 2 - 1);
                norm += x * x;
            }
            tags.append(v[0] > 0 ? QVector<int>{0} : QVector<int>{1});
            for (float x : v)
                flat.push_back(x / std::sqrt(norm));
        }
        tags[7].append(2);
        const auto none = [](int) { return TagClassifier::Votes(); };
        const auto c = TagClassifier::learn(flat.data(), dim, tags, {"right", "left", "only"}, none);
        QVERIFY(c);
        const auto names = [&](const QVector<int> *own) {
            QStringList out;
            for (const auto &e : c->estimate(flat.data() + 7 * dim, {}, own, 1e-9f))
                out.append(c->names()[e.tag]);
            return out;
        };
        QVERIFY(names(nullptr).contains(QStringLiteral("only")));
        QCOMPARE(names(&tags[7]).size(), 2);
        QVERIFY(!names(&tags[7]).contains(QStringLiteral("only")));

        // Nothing to learn from: no classifier, not a senseless one.
        QVERIFY(!TagClassifier::learn(flat.data(), dim, QVector<QVector<int>>(n), {"right"}, none));
        QVERIFY(!TagClassifier::learn(flat.data(), dim, QVector<QVector<int>>(n, {0}), {"all"}, none));
        QVERIFY(!TagClassifier::learn(flat.data(), dim, {}, {}, none));
    }

    // Tags easy to tell apart, few of them: the fit once swung back and
    // forth between two answers here and nothing was suggested.
    void fitSettlesOnEasyTags()
    {
        for (int kinds : {2, 3, 4, 6, 10}) {
            QRandomGenerator rng{quint32(kinds)};
            const int dim = 24, n = 200;
            QVector<TaggedPicture> pics;
            std::vector<float> flat;
            for (int i = 0; i < n; ++i) {
                std::vector<float> v(static_cast<size_t>(dim), 0.6f);
                const int k = int(rng.bounded(kinds));
                v[size_t(k)] += 1;
                float norm = 0;
                for (float &x : v) {
                    x += float(rng.generateDouble() * 0.6 - 0.3);
                    norm += x * x;
                }
                for (float x : v)
                    flat.push_back(x / std::sqrt(norm));
                pics.append({QStringLiteral("/e%1").arg(i), QStringLiteral("folder"),
                             {QStringLiteral("kind%1").arg(k), QStringLiteral("rare%1").arg(rng.bounded(60))}});
            }
            TagModel model(pics, flat, dim, {});
            model.learnTags();
            QVERIFY(model.knowsTags());
            const auto q = TagModel::quality(model.trials(), 0.5f);
            QVERIFY2(q.precision > 0.95 && q.recall > 0.45,
                     qPrintable(QStringLiteral("%1 kinds: %2/%3").arg(kinds).arg(q.precision).arg(q.recall)));
        }
    }

    // Libraries of every kind: groups tight and loose, tags dependable or
    // not, few or many. Learnt tags may not do clearly worse than the
    // neighbours alone (a fit that went astray once showed nothing at all).
    void tagsLearntAreNoWorseThanNeighbours()
    {
        const int dim = 32, n = 200;
        for (int seed = 0; seed < 24; ++seed) {
            QRandomGenerator rng(quint32(seed) + 100);
            const int groups = 2 + seed % 8 * 3;
            const double loose = (seed % 3 + 1) * 0.25, kept = seed % 2 ? 1.0 : 0.7;
            std::vector<std::vector<double>> centre(static_cast<size_t>(groups), std::vector<double>(static_cast<size_t>(dim)));
            for (auto &c : centre) {
                for (double &x : c)
                    x = rng.generateDouble() * 2 - 1 + 1;   // all to one side, as CLIP's are
            }
            QVector<TaggedPicture> pics;
            std::vector<float> flat;
            for (int i = 0; i < n; ++i) {
                const int g = int(rng.bounded(groups));
                std::vector<float> v(static_cast<size_t>(dim));
                float norm = 0;
                for (int d = 0; d < dim; ++d) {
                    v[size_t(d)] = float(centre[size_t(g)][size_t(d)] + loose * (rng.generateDouble() * 2 - 1));
                    norm += v[size_t(d)] * v[size_t(d)];
                }
                for (float x : v)
                    flat.push_back(x / std::sqrt(norm));
                QStringList tags{QStringLiteral("any%1").arg(rng.bounded(50))};
                for (int t = 0; t < 3; ++t) {
                    if (rng.generateDouble() < kept)
                        tags.append(QStringLiteral("group%1_%2").arg(g).arg(t));
                }
                pics.append({QStringLiteral("/l%1").arg(i), QStringLiteral("folder"), tags});
            }
            TagModel model(pics, flat, dim, {});
            const auto alone = model.trials();
            model.learnTags();
            QVERIFY2(model.knowsTags(), qPrintable(QString::number(seed)));
            const auto learnt = model.trials();
            // Precision and recall in one, at a threshold and at its best:
            // here the neighbours are as good as can be (the groups are
            // apart, the tags missing at random), so the best stays the same.
            const auto at = [](const QVector<TagModel::Trial> &t, float threshold) {
                const auto q = TagModel::quality(t, threshold);
                return 2 * q.precision * q.recall / (q.precision + q.recall + 1e-9);
            };
            const auto best = [&](const QVector<TagModel::Trial> &t) {
                double most = 0;
                for (int percent = 10; percent <= 95; percent += 5)
                    most = std::max(most, at(t, float(percent) / 100));
                return most;
            };
            QVERIFY2(best(learnt) > best(alone) - 0.02 && at(learnt, 0.35f) > at(alone, 0.35f) - 0.08,
                     qPrintable(QStringLiteral("%1: best %2 -> %3, at 35% %4 -> %5").arg(seed).arg(best(alone))
                                    .arg(best(learnt)).arg(at(alone, 0.35f)).arg(at(learnt, 0.35f))));
        }
    }

    void qualityTagByTag()
    {
        TagModel::Trial a, b;
        a.truth = {"cat", "ears"};
        a.guess = {{"cat", 0.9f, {}, 0.9f, 0}, {"dog", 0.6f, {}, 0.6f, 0}, {"ears", 0.2f, {}, 0.2f, 0}};
        b.truth = {"cat"};
        b.guess = {{"dog", 0.5f, {}, 0.5f, 0}, {"ears", 0.4f, {}, 0.4f, 0}};
        const auto q = TagModel::tagQuality({a, b}, 0.35f);
        QCOMPARE(q.size(), 3);
        QCOMPARE(q[0].tag, QStringLiteral("dog"));   // wrong twice
        QCOMPARE(q[0].real, 0);
        QCOMPARE(q[0].shown, 2);
        QCOMPARE(q[0].right, 0);
        QCOMPARE(q[1].tag, QStringLiteral("ears"));
        QCOMPARE(q[1].real, 1);
        QCOMPARE(q[1].shown, 1);
        QCOMPARE(q[2].tag, QStringLiteral("cat"));
        QCOMPARE(q[2].real, 2);
        QCOMPARE(q[2].shown, 1);
        QCOMPARE(q[2].right, 1);
        QVERIFY(TagModel::tagQuality({}, 0.35f).isEmpty());
    }

    void cacheKeepsVectorsAndReviews()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("t.sqlite3"));
        {
            TallyDb db(path);
            QVERIFY2(db.isOpen(), qPrintable(db.error()));
            TallyDb::Vector v;
            v.size = 10;
            v.mtime = 20;
            v.md5 = "abc";
            v.values = {1.f, 2.f, 3.f};
            db.begin();
            db.putVector(QStringLiteral("/p"), QStringLiteral("m"), v);
            db.commit();
            db.putReview(QStringLiteral("/p"), {TallyDb::Reviewed, {"a", "b"}, {"c"}});
        }
        {
            // Reading the reviews of several pictures, then writing.
            TallyDb db(path);
            QCOMPARE(db.reviews({QStringLiteral("/x"), QStringLiteral("/y"), QStringLiteral("/p")}).size(), 1);
            // Nothing accepted or rejected: still kept.
            db.putReview(QStringLiteral("/x"), {TallyDb::Skipped, {}, {}});
            db.putReview(QStringLiteral("/y"), {TallyDb::Written, {"t"}, {}});
        }
        TallyDb db(path);
        QCOMPARE(db.reviews({QStringLiteral("/x"), QStringLiteral("/y")}).size(), 2);
        db.putWd14(QStringLiteral("/w"), QStringLiteral("wd"), {1, 2, {{QStringLiteral("a b"), 0.5f, false},
                                                                      {QStringLiteral("mina_(deadlock)"), 0.25f, true}}});
        db.putWd14(QStringLiteral("/v"), QStringLiteral("wd"), {3, 4, {}});
        const auto wd = db.wd14(QStringLiteral("wd"));
        QCOMPARE(wd.size(), 2);
        QCOMPARE(wd[QStringLiteral("/w")].tags.size(), 2);
        QCOMPARE(wd[QStringLiteral("/w")].tags[1].tag, QStringLiteral("mina_(deadlock)"));
        QVERIFY(wd[QStringLiteral("/w")].tags[1].character);
        QCOMPARE(wd[QStringLiteral("/w")].tags[0].probability, 0.5f);
        QVERIFY(wd[QStringLiteral("/v")].tags.isEmpty());
        db.copied(QStringLiteral("/w"), QStringLiteral("/w2"), 7, 8);
        QCOMPARE(db.wd14(QStringLiteral("wd"))[QStringLiteral("/w2")].tags.size(), 2);
        QCOMPARE(db.wd14(QStringLiteral("wd"))[QStringLiteral("/w2")].size, qint64(7));
        QVERIFY(db.wd14(QStringLiteral("wd")).contains(QStringLiteral("/w")));
        const auto vectors = db.vectors(QStringLiteral("m"));
        QCOMPARE(vectors.size(), 1);
        QCOMPARE(vectors[QStringLiteral("/p")].values, (std::vector<float>{1.f, 2.f, 3.f}));
        QCOMPARE(vectors[QStringLiteral("/p")].md5, QByteArray("abc"));
        QVERIFY(db.vectors(QStringLiteral("other")).isEmpty());
        const auto reviews = db.reviews({QStringLiteral("/q"), QStringLiteral("/p")});
        QCOMPARE(reviews.size(), 1);
        QCOMPARE(reviews[QStringLiteral("/p")].status, int(TallyDb::Reviewed));
        QCOMPARE(reviews[QStringLiteral("/p")].accepted, (QStringList{"a", "b"}));
        QCOMPARE(reviews[QStringLiteral("/p")].rejected, (QStringList{"c"}));
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
