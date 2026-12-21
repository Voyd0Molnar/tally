// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "Engine.h"

#include "ClipEncoder.h"
#include "Preprocess.h"
#include "Sources.h"
#include "TallyDb.h"
#include "Wd14Tagger.h"

#include <QDateTime>
#include <QFileInfo>
#include <QtConcurrent/QtConcurrentMap>

#include <stdexcept>

namespace {

constexpr int kChunk = 64;   // pictures read at once
constexpr int kBatch = 32;   // pictures CLIP takes at once
constexpr int kWd14Batch = 8;    // pictures WD14 takes at once (448x448 each)
constexpr int kWd14Samples = 60; // library pictures WD14 is measured on

} // namespace

Engine::Engine(QString databasePath, QString modelPath, QObject *parent)
    : QObject(parent)
    , m_databasePath(std::move(databasePath))
    , m_modelPath(std::move(modelPath))
{
    qRegisterMetaType<Engine::LearnOptions>();
    qRegisterMetaType<Engine::LearnReport>();
    qRegisterMetaType<Engine::Scanned>();
    qRegisterMetaType<QVector<Engine::Scanned>>();
    qRegisterMetaType<std::shared_ptr<const TagModel>>();
    qRegisterMetaType<QVector<TagModel::Trial>>();
    qRegisterMetaType<QVector<QPair<QString, QVector<Wd14Tag>>>>();
}

Engine::~Engine() = default;

void Engine::setClipModel(const QString &model)
{
    if (model != m_modelPath)
        m_encoder.reset();
    m_modelPath = model;
}

void Engine::setWd14(const QString &model, const QString &labels)
{
    if (model != m_wd14Model || labels != m_wd14Labels)
        m_wd14.reset();
    m_wd14Model = model;
    m_wd14Labels = labels;
}

bool Engine::ensureWd14(QString *error)
{
    if (m_wd14)
        return true;
    if (m_wd14Model.isEmpty())
        return false;
    try {
        m_wd14 = std::make_unique<Wd14Tagger>(m_wd14Model, m_wd14Labels);
    } catch (const std::exception &e) {
        if (error)
            *error = tr("Cannot load WD14 %1: %2").arg(m_wd14Model, QString::fromUtf8(e.what()));
        m_wd14Model.clear();   // not again on every chunk
        return false;
    }
    return true;
}

QVector<QVector<Wd14Tag>> Engine::wd14For(const QStringList &paths, QString *error, const QString &what,
                                          const Wd14Ready &ready)
{
    QVector<QVector<Wd14Tag>> out(paths.size());
    if (!ensureWd14(error))
        return out;
    const QString model = QString::fromLatin1(Wd14Tagger::kModelName);
    const QHash<QString, TallyDb::Wd14Row> cache = m_db->wd14(model);
    struct Job {
        int row;
        QString path;
        qint64 size;
        qint64 mtime;
    };
    QVector<Job> todo;
    for (int i = 0; i < paths.size(); ++i) {
        const QFileInfo fi(paths[i]);
        const qint64 size = fi.size();
        const qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
        const auto hit = cache.constFind(paths[i]);
        if (hit != cache.cend() && hit->size == size && hit->mtime == mtime)
            out[i] = hit->tags;
        else
            todo.append({i, paths[i], size, mtime});
    }
    if (ready) {
        QVector<int> cached;
        for (int i = 0; i < paths.size(); ++i) {
            if (!out[i].isEmpty())
                cached.append(i);
        }
        if (!cached.isEmpty())
            ready(cached, out);
    }
    const int side = m_wd14->side();
    const int already = int(paths.size() - todo.size());
    if (!what.isEmpty() && !todo.isEmpty())
        emit progress(what, already, int(paths.size()));
    for (int b = 0; b < todo.size() && !m_cancel; b += kWd14Batch) {
        const QVector<Job> batch = todo.mid(b, kWd14Batch);
        const QVector<std::vector<float>> pixels = QtConcurrent::blockingMapped(
            batch, [side](const Job &job) { return Preprocess::loadWd14(job.path, side); });
        std::vector<float> all;
        QVector<int> rows;
        for (int k = 0; k < batch.size(); ++k) {
            if (pixels[k].empty())
                continue;
            all.insert(all.end(), pixels[k].begin(), pixels[k].end());
            rows.append(k);
        }
        if (rows.isEmpty())
            continue;
        QVector<QVector<Wd14Tag>> tags;
        try {
            tags = m_wd14->tag(all, int(rows.size()));
        } catch (const std::exception &e) {
            if (error)
                *error = QString::fromUtf8(e.what());
            continue;
        }
        m_db->begin();
        QVector<int> done;
        for (int k = 0; k < rows.size(); ++k) {
            const Job &job = batch[rows[k]];
            out[job.row] = tags.value(k);
            m_db->putWd14(job.path, model, {job.size, job.mtime, out[job.row]});
            done.append(job.row);
        }
        m_db->commit();
        if (ready)
            ready(done, out);
        if (!what.isEmpty())
            emit progress(what, already + std::min(int(todo.size()), b + kWd14Batch), int(paths.size()));
    }
    return out;
}

bool Engine::ensureEncoder()
{
    if (!m_db) {
        m_db = std::make_unique<TallyDb>(m_databasePath);
        if (!m_db->isOpen()) {
            emit failed(tr("Cannot open TALLY's database %1: %2").arg(m_databasePath, m_db->error()));
            m_db.reset();
            return false;
        }
    }
    if (m_encoder)
        return true;
    if (m_modelPath.isEmpty()) {
        emit failed(tr("The CLIP model is missing."));
        return false;
    }
    try {
        m_encoder = std::make_unique<ClipEncoder>(m_modelPath);
    } catch (const std::exception &e) {
        emit failed(tr("Cannot load the CLIP model %1: %2").arg(m_modelPath, QString::fromUtf8(e.what())));
        return false;
    }
    return true;
}

Engine::Made Engine::vectorsFor(const QStringList &paths, bool wantThumbs, const QString &what,
                                const std::function<void(int, const Made &)> &chunkDone)
{
    const QString model = QString::fromLatin1(ClipEncoder::kModelName);
    const QHash<QString, TallyDb::Vector> cache = m_db->vectors(model);
    Made all;
    const int n = int(paths.size());
    all.vectors.resize(size_t(n));
    all.md5.resize(n);
    if (wantThumbs)
        all.thumbs.resize(n);

    emit progress(what, 0, n);
    for (int from = 0; from < n && !m_cancel; from += kChunk) {
        const int to = std::min(n, from + kChunk);
        Made chunk;
        chunk.vectors.resize(size_t(to - from));
        chunk.md5.resize(to - from);
        if (wantThumbs)
            chunk.thumbs.resize(to - from);

        struct Job {
            int row;
            QString path;
            qint64 size;
            qint64 mtime;
            bool cached;
        };
        QVector<Job> jobs;
        for (int i = from; i < to; ++i) {
            const QFileInfo fi(paths[i]);
            const qint64 size = fi.size();
            const qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
            const auto hit = cache.constFind(paths[i]);
            const bool cached = hit != cache.cend() && hit->size == size && hit->mtime == mtime
                                && int(hit->values.size()) == ClipEncoder::kDim;
            if (cached) {
                chunk.vectors[size_t(i - from)] = hit->values;
                chunk.md5[i - from] = hit->md5;
            }
            jobs.append({i - from, paths[i], size, mtime, cached});
        }

        // Read what is not cached (and thumbnails) on every core at once.
        const QVector<Preprocess::Loaded> loaded = QtConcurrent::blockingMapped(jobs, [wantThumbs](const Job &job) {
            if (job.cached) {
                Preprocess::Loaded l;
                l.ok = true;
                if (wantThumbs)
                    l.thumb = Preprocess::thumbnail(job.path);
                return l;
            }
            return Preprocess::load(job.path, wantThumbs);
        });

        QVector<int> todo;
        for (int j = 0; j < jobs.size(); ++j) {
            if (wantThumbs)
                chunk.thumbs[jobs[j].row] = loaded[j].thumb;
            if (jobs[j].cached)
                continue;
            if (!loaded[j].ok) {
                chunk.errors.append(QStringLiteral("%1: %2").arg(jobs[j].path, loaded[j].error));
                continue;
            }
            chunk.md5[jobs[j].row] = loaded[j].md5;
            todo.append(j);
        }

        m_db->begin();
        for (int b = 0; b < todo.size(); b += kBatch) {
            const int count = std::min<int>(kBatch, int(todo.size()) - b);
            std::vector<float> pixels;
            pixels.reserve(size_t(count) * loaded[todo[b]].pixels.size());
            for (int k = 0; k < count; ++k) {
                const auto &p = loaded[todo[b + k]].pixels;
                pixels.insert(pixels.end(), p.begin(), p.end());
            }
            std::vector<float> rows;
            try {
                rows = m_encoder->encode(pixels, count);
            } catch (const std::exception &e) {
                chunk.errors.append(QString::fromUtf8(e.what()));
                continue;
            }
            for (int k = 0; k < count; ++k) {
                const Job &job = jobs[todo[b + k]];
                TallyDb::Vector v;
                v.size = job.size;
                v.mtime = job.mtime;
                v.md5 = chunk.md5[job.row];
                v.values.assign(rows.begin() + size_t(k) * ClipEncoder::kDim,
                                rows.begin() + size_t(k + 1) * ClipEncoder::kDim);
                m_db->putVector(job.path, model, v);
                chunk.vectors[size_t(job.row)] = std::move(v.values);
                ++chunk.computed;
            }
        }
        m_db->commit();

        for (int i = from; i < to; ++i) {
            all.vectors[size_t(i)] = chunk.vectors[size_t(i - from)];
            all.md5[i] = chunk.md5[i - from];
            if (wantThumbs)
                all.thumbs[i] = chunk.thumbs[i - from];
        }
        all.errors += chunk.errors;
        all.computed += chunk.computed;
        if (chunkDone)
            chunkDone(from, chunk);
        emit progress(what, to, n);
    }
    return all;
}

void Engine::learn(const Engine::LearnOptions &options)
{
    m_cancel = false;
    if (!ensureEncoder())
        return;
    LearnReport report;
    QVector<QVector<TaggedPicture>> lists;
    if (options.useBlairqt && !options.blairqtDatabase.isEmpty()) {
        lists.append(Sources::fromBlairqt(options.blairqtDatabase, &report.blairqtError));
        report.fromBlairqt = int(lists.last().size());
    }
    for (const QString &folder : options.folders) {
        emit progress(tr("Looking through %1").arg(folder), 0, 0);
        lists.append(Sources::fromFolder(folder));
        report.fromFolders += int(lists.last().size());
    }
    const QVector<TaggedPicture> pictures = Sources::combine(lists);
    QStringList paths;
    for (const TaggedPicture &p : pictures)
        paths.append(p.path);

    const Made made = vectorsFor(paths, false, tr("Learning from the library"));
    if (m_cancel) {
        emit failed(tr("Stopped."));
        return;
    }
    QVector<TaggedPicture> kept;
    QVector<QByteArray> md5;
    std::vector<float> flat;
    for (int i = 0; i < pictures.size(); ++i) {
        const auto &v = made.vectors[size_t(i)];
        if (v.empty()) {
            ++report.unreadable;
            continue;
        }
        kept.append(pictures[i]);
        md5.append(made.md5[i]);
        flat.insert(flat.end(), v.begin(), v.end());
    }
    report.pictures = int(kept.size());
    report.computed = made.computed;
    const TagFilter filter = options.metaPatterns.isEmpty() ? TagFilter() : TagFilter(options.metaPatterns);
    TagModel built(kept, std::move(flat), ClipEncoder::kDim, md5, filter);
    TagModel::Params params;
    params.neighbours = options.neighbours;
    built.setParams(params);
    emit progress(tr("Learning what the tags look like"), 0, 0);
    built.learnTags();
    auto model = std::make_shared<const TagModel>(std::move(built));
    emit progress(tr("Measuring the guesses"), 0, 0);
    const QVector<TagModel::Trial> trials = model->trials();
    if (options.wd14 && model->size() > 0) {
        QVector<int> sample;
        for (int i = 0; i < model->size(); ++i) {
            if (!model->usableTags(i).isEmpty())
                sample.append(i);
        }
        // Spread over the library, the same pictures each time.
        if (sample.size() > kWd14Samples) {
            QVector<int> spread;
            for (int k = 0; k < kWd14Samples; ++k)
                spread.append(sample[int(qint64(k) * sample.size() / kWd14Samples)]);
            sample = spread;
        }
        QStringList samplePaths;
        for (int i : sample)
            samplePaths.append(model->picture(i).path);
        const QVector<QVector<Wd14Tag>> tags = wd14For(samplePaths, &report.wd14Error,
                                                       tr("Measuring WD14 on your library"));
        if (m_cancel) {
            emit failed(tr("Stopped."));
            return;
        }
        for (int k = 0; k < sample.size(); ++k) {
            if (!tags[k].isEmpty())
                report.wd14Samples.append({sample[k], tags[k]});
        }
    }
    emit learnt(model, trials, report);
}

void Engine::scan(const QString &folder)
{
    m_cancel = false;
    if (!ensureEncoder())
        return;
    emit progress(tr("Looking through %1").arg(folder), 0, 0);
    const QStringList paths = Sources::picturesIn(folder);
    vectorsFor(paths, true, tr("Reading the pictures"), [&](int from, const Made &chunk) {
        QVector<Scanned> batch;
        for (int i = 0; i < int(chunk.md5.size()); ++i) {
            Scanned s;
            s.path = paths[from + i];
            s.thumb = chunk.thumbs.value(i);
            s.md5 = chunk.md5[i];
            s.vector = chunk.vectors[size_t(i)];
            if (s.vector.empty())
                s.error = tr("Cannot read this picture.");
            batch.append(std::move(s));
        }
        emit scanned(batch);
    });
    // WD14 is slow on a CPU: the pictures are there to review meanwhile, and
    // its tags join them as they come.
    emit picturesRead(folder, int(paths.size()));
    wd14Pass(paths);
    emit scanFinished(folder, m_cancel ? -1 : int(paths.size()));
}

void Engine::lookWithWd14(const QString &folder, const QStringList &paths)
{
    m_cancel = false;
    if (!ensureEncoder())
        return;
    emit picturesRead(folder, int(paths.size()));
    wd14Pass(paths);
    emit scanFinished(folder, m_cancel ? -1 : int(paths.size()));
}

void Engine::wd14Pass(const QStringList &paths)
{
    if (m_cancel || (m_wd14Model.isEmpty() && !m_wd14))
        return;
    QString error;
    wd14For(paths, &error, tr("WD14 is looking at the pictures"),
            [&](const QVector<int> &rows, const QVector<QVector<Wd14Tag>> &all) {
                QVector<QPair<QString, QVector<Wd14Tag>>> tags;
                for (int row : rows)
                    tags.append({paths[row], all[row]});
                emit wd14Ready(tags);
            });
    if (!error.isEmpty())
        emit notice(error);
}
