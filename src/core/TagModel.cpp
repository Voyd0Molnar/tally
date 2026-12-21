// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "TagModel.h"

#include <QRandomGenerator>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

// The k most similar, nearest first; of equals the earlier picture.
void keepNearest(QVector<TagModel::Near> &near, int k)
{
    k = std::clamp(k, 0, int(near.size()));
    std::partial_sort(near.begin(), near.begin() + k, near.end(), [](const auto &a, const auto &b) {
        return a.similarity != b.similarity ? a.similarity > b.similarity : a.picture < b.picture;
    });
    near.resize(k);
}

// How much each of the nearest counts, 1 together.
std::vector<float> weightsOf(const QVector<TagModel::Near> &near, float sharpness)
{
    std::vector<float> weights;
    float total = 0;
    for (const TagModel::Near &n : near) {
        weights.push_back(std::exp(sharpness * (n.similarity - near.first().similarity)));
        total += weights.back();
    }
    for (float &w : weights)
        w /= total;
    return weights;
}

} // namespace

TagModel::TagModel(QVector<TaggedPicture> pictures, std::vector<float> vectors, int dim,
                   QVector<QByteArray> md5, const TagFilter &filter)
    : m_pictures(std::move(pictures))
    , m_vectors(std::move(vectors))
    , m_dim(dim)
    , m_filter(filter)
{
    Q_ASSERT(size_t(m_pictures.size()) * size_t(dim) == m_vectors.size());
    m_librarySize = int(m_pictures.size());
    m_dropped.assign(size_t(m_pictures.size()), false);
    QHash<QString, int> counts;
    m_usable.reserve(m_pictures.size());
    for (int i = 0; i < m_pictures.size(); ++i) {
        QStringList usable;
        QSet<QString> seen;
        for (const QString &tag : m_pictures[i].tags) {
            if (filter.usable(tag) && !seen.contains(tag)) {
                seen.insert(tag);
                usable.append(tag);
                ++counts[tag];
            }
        }
        m_usable.append(usable);
        m_byPath.insert(m_pictures[i].path, i);
        if (i < md5.size() && !md5[i].isEmpty())
            m_byMd5.insert(md5[i], i);
    }
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        m_vocabulary.append({it.key(), it.value()});
    std::sort(m_vocabulary.begin(), m_vocabulary.end(), [](const auto &a, const auto &b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
}

QStringList TagModel::usable(const QStringList &tags) const
{
    QStringList out;
    QSet<QString> seen;
    for (const QString &tag : tags) {
        if (m_filter.usable(tag) && !seen.contains(tag)) {
            seen.insert(tag);
            out.append(tag);
        }
    }
    return out;
}

int TagModel::add(const TaggedPicture &picture, const float *vector)
{
    const int i = size();
    m_pictures.append(picture);
    m_usable.append(usable(picture.tags));
    m_vectors.insert(m_vectors.end(), vector, vector + m_dim);
    m_dropped.push_back(false);
    m_byPath.insert(picture.path, i);
    return i;
}

void TagModel::setTags(int i, const QStringList &tags)
{
    m_pictures[i].tags = tags;
    m_usable[i] = usable(tags);
    m_dropped[size_t(i)] = false;
}

void TagModel::drop(int i)
{
    m_dropped[size_t(i)] = true;
    m_usable[i].clear();
}

void TagModel::setPath(int i, const QString &path)
{
    if (m_byPath.value(m_pictures[i].path) == i)
        m_byPath.remove(m_pictures[i].path);
    m_pictures[i].path = path;
    m_byPath.insert(path, i);
}

TagModel::Guess TagModel::guess(const float *query, const QByteArray &md5, int exclude) const
{
    return guess(query, md5, exclude, m_params);
}

float TagModel::similarity(int i, const float *query) const
{
    // Cosine: the vectors are unit length. Eight sums side by side, which
    // the compiler turns into vector instructions.
    const float *row = vector(i);
    float sums[8] = {};
    int d = 0;
    for (; d + 8 <= m_dim; d += 8) {
        for (int l = 0; l < 8; ++l)
            sums[l] += row[d + l] * query[d + l];
    }
    float dot = 0;
    for (float s : sums)
        dot += s;
    for (; d < m_dim; ++d)
        dot += row[d] * query[d];
    return dot;
}

TagModel::Guess TagModel::guess(const float *query, const QByteArray &md5, int exclude, const Params &params) const
{
    QVector<Near> library = nearestOfLibrary(query, exclude, params.neighbours);
    QVector<TagClassifier::Estimate> likely;
    if (m_classifier && !library.isEmpty()) {
        const QVector<int> *own = exclude >= 0 && exclude < m_librarySize ? &m_tagIds[exclude] : nullptr;
        likely = m_classifier->estimate(query, votes(library, params), own, params.keep);
    }
    QVector<Near> near = library;
    for (int i = m_librarySize; i < size(); ++i) {
        if (i != exclude && !m_dropped[size_t(i)])
            near.append({i, similarity(i, query)});
    }
    Guess out = vote(std::move(near), likely, md5, exclude, params);
    out.library = std::move(library);
    out.likely = std::move(likely);
    return out;
}

TagModel::Guess TagModel::update(const Guess &old, const float *query, const QByteArray &md5, int exclude,
                                 int changed) const
{
    QVector<Near> near;
    if (m_dropped[size_t(changed)] && old.neighbours.contains(changed)) {
        // The next nearest takes its place: of the library's, known already,
        // or of the reviewed ones.
        near = old.library;
        for (int i = m_librarySize; i < size(); ++i) {
            if (i != exclude && !m_dropped[size_t(i)])
                near.append({i, similarity(i, query)});
        }
    } else {
        for (int j = 0; j < old.neighbours.size(); ++j)
            near.append({old.neighbours[j], old.similarity[j]});
        if (!m_dropped[size_t(changed)] && changed != exclude && !old.neighbours.contains(changed))
            near.append({changed, similarity(changed, query)});
    }
    Guess out = vote(std::move(near), old.likely, md5, exclude, m_params);
    out.library = old.library;
    out.likely = old.likely;
    return out;
}

QVector<TagModel::Near> TagModel::nearestOfLibrary(const float *query, int exclude, int k) const
{
    QVector<Near> near;
    near.reserve(m_librarySize);
    for (int i = 0; i < m_librarySize; ++i) {
        if (i != exclude && !m_dropped[size_t(i)])
            near.append({i, similarity(i, query)});
    }
    keepNearest(near, k);
    return near;
}

TagClassifier::Votes TagModel::votes(const QVector<Near> &library, const Params &params) const
{
    TagClassifier::Votes out;
    const std::vector<float> weights = weightsOf(library, params.sharpness);
    for (int j = 0; j < library.size(); ++j) {
        for (int t : m_tagIds[library[j].picture])
            out[t] += weights[size_t(j)];
    }
    return out;
}

void TagModel::learnTags(int enough)
{
    m_classifier.reset();
    m_tagIds.clear();
    if (m_librarySize < enough || m_vocabulary.isEmpty())
        return;
    QStringList names;
    QHash<QString, int> ids;
    for (const auto &[tag, count] : std::as_const(m_vocabulary)) {
        ids.insert(tag, int(names.size()));
        names.append(tag);
    }
    m_tagIds.resize(m_librarySize);
    for (int i = 0; i < m_librarySize; ++i) {
        for (const QString &tag : std::as_const(m_usable[i]))
            m_tagIds[i].append(ids.value(tag));
    }
    m_classifier = TagClassifier::learn(m_vectors.data(), m_dim, m_tagIds, names, [this](int i) {
        return votes(nearestOfLibrary(vector(i), i, m_params.neighbours), m_params);
    });
}

TagModel::Guess TagModel::vote(QVector<Near> near, const QVector<TagClassifier::Estimate> &likely, const QByteArray &md5,
                               int exclude, const Params &params) const
{
    Guess out;
    keepNearest(near, params.neighbours);
    const int k = int(near.size());
    if (k == 0)
        return out;
    const std::vector<float> weights = weightsOf(near, params.sharpness);

    for (const Near &n : std::as_const(near)) {
        out.neighbours.append(n.picture);
        out.similarity.append(n.similarity);
    }

    const int dupe = duplicateOf(md5);
    if (dupe >= 0 && dupe != exclude) {
        // The same file: its tags are the answer.
        out.duplicateOf = dupe;
        for (const QString &tag : m_usable[dupe])
            out.tags.append({tag, 1.0f, {dupe}, 1.0f, 0});
        return out;
    }

    QHash<QString, Suggestion> score;
    for (int j = 0; j < k; ++j) {
        const int i = near[j].picture;
        for (const QString &tag : m_usable[i]) {
            Suggestion &s = score[tag];
            s.tag = tag;
            // With the tags' looks learnt, the library's pictures speak
            // through those (below), the reviewed ones for themselves.
            if (!m_classifier || i >= m_librarySize)
                s.confidence += weights[size_t(j)];
            s.support.append(i);
        }
    }
    if (m_classifier) {
        // The reviewed pictures say as much as their weight among the
        // nearest; the rest is the library's.
        float library = 0;
        for (int j = 0; j < k; ++j) {
            if (near[j].picture < m_librarySize)
                library += weights[size_t(j)];
        }
        for (const TagClassifier::Estimate &e : likely) {
            const QString &tag = m_classifier->names()[e.tag];
            Suggestion &s = score[tag];
            s.tag = tag;
            s.confidence += library * e.probability;
        }
    }
    for (auto it = score.begin(); it != score.end(); ++it) {
        it->fromLibrary = it->confidence;
        if (it->confidence >= params.keep)
            out.tags.append(*it);
    }
    std::sort(out.tags.begin(), out.tags.end(), [](const Suggestion &a, const Suggestion &b) {
        return a.confidence != b.confidence ? a.confidence > b.confidence : a.tag < b.tag;
    });
    if (out.tags.size() > params.most)
        out.tags.resize(params.most);
    return out;
}

QVector<TagModel::Trial> TagModel::trials(int sample, quint32 seed) const
{
    QVector<int> rows;
    for (int i = 0; i < size(); ++i) {
        if (!m_usable[i].isEmpty())
            rows.append(i);
    }
    QVector<Trial> out;
    if (rows.size() < 5)
        return out;
    QRandomGenerator rng(seed);
    for (int i = rows.size() - 1; i > 0; --i)
        std::swap(rows[i], rows[int(rng.bounded(quint32(i + 1)))]);
    if (rows.size() > sample)
        rows.resize(sample);
    for (int i : rows) {
        Trial t;
        t.truth = QSet<QString>(m_usable[i].begin(), m_usable[i].end());
        // Without its md5: a copy of itself elsewhere would give it away.
        t.guess = guess(m_vectors.data() + size_t(i) * size_t(m_dim), {}, i).tags;
        out.append(t);
    }
    return out;
}

TagModel::Quality TagModel::quality(const QVector<Trial> &trials, float threshold)
{
    Quality q;
    long right = 0, guessed = 0, real = 0;
    for (const Trial &t : trials) {
        for (const Suggestion &s : t.guess) {
            if (s.confidence >= threshold) {
                ++guessed;
                if (t.truth.contains(s.tag))
                    ++right;
            }
        }
        real += t.truth.size();
    }
    q.pictures = int(trials.size());
    q.precision = guessed ? double(right) / guessed : 0;
    q.recall = real ? double(right) / real : 0;
    q.perPicture = trials.isEmpty() ? 0 : double(guessed) / trials.size();
    return q;
}

QVector<TagModel::TagQuality> TagModel::tagQuality(const QVector<Trial> &trials, float threshold)
{
    QHash<QString, TagQuality> tags;
    for (const Trial &t : trials) {
        for (const QString &tag : t.truth)
            ++tags[tag].real;
        for (const Suggestion &s : t.guess) {
            if (s.confidence < threshold)
                continue;
            TagQuality &q = tags[s.tag];
            ++q.shown;
            q.right += t.truth.contains(s.tag);
        }
    }
    QVector<TagQuality> out;
    for (auto it = tags.begin(); it != tags.end(); ++it) {
        it->tag = it.key();
        out.append(*it);
    }
    std::sort(out.begin(), out.end(), [](const TagQuality &a, const TagQuality &b) {
        const int wrongA = a.shown - a.right, wrongB = b.shown - b.right;
        if (wrongA != wrongB)
            return wrongA > wrongB;
        return a.real != b.real ? a.real > b.real : a.tag < b.tag;
    });
    return out;
}

QVector<TagModel::Suggestion> TagModel::mix(const Guess &library, const QVector<Wd14Tag> &wd14, const TagFilter &filter,
                                            float characterThreshold)
{
    QVector<Suggestion> out = library.tags;
    if (library.duplicateOf >= 0)
        return out;
    QHash<QString, int> at;
    for (int i = 0; i < out.size(); ++i)
        at.insert(out[i].tag, i);
    for (const Wd14Tag &w : wd14) {
        if (!filter.usable(w.tag) || (w.character && w.probability < characterThreshold))
            continue;
        const int i = at.value(w.tag, -1);
        if (i >= 0) {
            out[i].fromWd14 = w.probability;
            out[i].confidence = std::max(out[i].fromLibrary, w.probability);
        } else {
            Suggestion s;
            s.tag = w.tag;
            s.confidence = w.probability;
            s.fromWd14 = w.probability;
            at.insert(s.tag, int(out.size()));
            out.append(s);
        }
    }
    std::sort(out.begin(), out.end(), [](const Suggestion &a, const Suggestion &b) {
        return a.confidence != b.confidence ? a.confidence > b.confidence : a.tag < b.tag;
    });
    return out;
}
