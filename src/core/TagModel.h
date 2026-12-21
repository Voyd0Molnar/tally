// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "Sources.h"
#include "TagClassifier.h"
#include "TagFilter.h"
#include "Wd14Labels.h"

#include <QByteArray>
#include <QHash>
#include <QPair>
#include <QSet>
#include <QVector>

#include <memory>
#include <vector>

// What TALLY has learnt: the tagged pictures of the library with their CLIP
// vectors. A picture's tags are guessed from its nearest neighbours there and,
// in a library big enough, from how well it fits the pictures of each tag.
class TagModel
{
public:
    struct Params {
        int neighbours = 10;     // how many of the nearest pictures vote
        float sharpness = 20.f;  // how much more a nearer one counts
        int most = 30;           // at most this many tags per picture
        float keep = 0.1f;       // tags below this share are not returned at all
    };

    struct Suggestion {
        QString tag;
        float confidence = 0;    // the higher of the two below
        QVector<int> support;    // the library's neighbours that have it
        float fromLibrary = 0;   // the share of the (weighted) neighbours that have it,
                                 // or how likely it is (learnTags())
        float fromWd14 = 0;      // WD14's probability, when the add-on is on
    };

    struct Near {
        int picture = -1;
        float similarity = 0;    // cosine
    };

    struct Guess {
        QVector<Suggestion> tags;   // most confident first
        QVector<int> neighbours;    // nearest first
        QVector<float> similarity;  // of each neighbour, cosine
        int duplicateOf = -1;       // a library picture with the same bytes
        QVector<Near> library;      // the nearest of the library alone, for update()
        QVector<TagClassifier::Estimate> likely;   // the library's tags for it (learnTags()), for update()
    };

    // A guess for a picture whose tags are known, without itself: to see
    // how good the guesses are.
    struct Trial {
        QSet<QString> truth;
        QVector<Suggestion> guess;
    };

    // How one tag fares in the trials.
    struct TagQuality {
        QString tag;
        int real = 0;            // the pictures tried that have it
        int shown = 0;           // those it was guessed for
        int right = 0;           // ...rightly
    };

    struct Quality {
        int pictures = 0;
        double precision = 0;    // of the tags guessed, the share that is right
        double recall = 0;       // of the real tags, the share guessed
        double perPicture = 0;   // tags guessed per picture
    };

    TagModel() = default;
    // vectors: pictures.size() rows of dim floats, L2-normalised.
    TagModel(QVector<TaggedPicture> pictures, std::vector<float> vectors, int dim,
             QVector<QByteArray> md5, const TagFilter &filter = TagFilter());

    void setParams(const Params &params) { m_params = params; }
    const Params &params() const { return m_params; }

    // Learns each tag's look too (TagClassifier), after setParams(). Without
    // it, or in a library too small for it, the neighbours alone say.
    void learnTags(int enough = TagClassifier::kEnough);
    bool knowsTags() const { return m_classifier != nullptr; }

    int size() const { return int(m_pictures.size()); }
    // The pictures it was made with (the library); those after are the ones
    // reviewed meanwhile (add()).
    int librarySize() const { return m_librarySize; }
    const float *vector(int i) const { return m_vectors.data() + size_t(i) * size_t(m_dim); }
    const TagFilter &filter() const { return m_filter; }
    int dim() const { return m_dim; }
    const TaggedPicture &picture(int i) const { return m_pictures[i]; }
    const QStringList &usableTags(int i) const { return m_usable[i]; }
    int indexOf(const QString &path) const { return m_byPath.value(path, -1); }

    // A picture reviewed and accepted since: it votes like the library's own
    // from now on. Not looked up as a duplicate by its bytes: the same file
    // is not in the library. Returns its index.
    int add(const TaggedPicture &picture, const float *vector);
    // Its tags changed (the review again).
    void setTags(int i, const QStringList &tags);
    // No longer voting (its tags taken back).
    void drop(int i);
    void setPath(int i, const QString &path);
    bool dropped(int i) const { return m_dropped[size_t(i)]; }

    // Every usable tag of the library with the number of pictures carrying
    // it, most used first.
    const QVector<QPair<QString, int>> &vocabulary() const { return m_vocabulary; }

    // exclude: a picture of the library not to learn from (the query itself).
    // Without params, those of setParams().
    Guess guess(const float *query, const QByteArray &md5 = {}, int exclude = -1) const;
    Guess guess(const float *query, const QByteArray &md5, int exclude, const Params &params) const;

    // The guess after one reviewed picture was added, retagged or dropped:
    // what guess() would give, without going through the library again. (For
    // several pictures: one after another.)
    Guess update(const Guess &old, const float *query, const QByteArray &md5, int exclude, int changed) const;
    // A library picture with these bytes, or -1.
    int duplicateOf(const QByteArray &md5) const { return md5.isEmpty() ? -1 : m_byMd5.value(md5, -1); }

    // Guesses for up to `sample` tagged pictures, each without itself.
    QVector<Trial> trials(int sample = 1000, quint32 seed = 1) const;
    static Quality quality(const QVector<Trial> &trials, float threshold);
    // The same tag by tag, the ones most often wrong first.
    static QVector<TagQuality> tagQuality(const QVector<Trial> &trials, float threshold);

    // The library's guesses and WD14's together: a tag both give is at the
    // higher of its two confidences. WD14's characters count only from
    // characterThreshold (they are names: a near miss is a wrong one); tags
    // the filter refuses are dropped. A duplicate keeps the library's tags.
    static QVector<Suggestion> mix(const Guess &library, const QVector<Wd14Tag> &wd14, const TagFilter &filter,
                                   float characterThreshold);

private:
    QStringList usable(const QStringList &tags) const;
    float similarity(int i, const float *query) const;
    // What the nearest `neighbours` of these pictures say.
    Guess vote(QVector<Near> near, const QVector<TagClassifier::Estimate> &likely, const QByteArray &md5, int exclude,
               const Params &params) const;
    // The shares of the library's nearest, by the classifier's tags.
    TagClassifier::Votes votes(const QVector<Near> &library, const Params &params) const;
    QVector<Near> nearestOfLibrary(const float *query, int exclude, int k) const;

    QVector<TaggedPicture> m_pictures;
    QVector<QStringList> m_usable;
    std::vector<bool> m_dropped;
    int m_librarySize = 0;
    std::vector<float> m_vectors;
    int m_dim = 0;
    QHash<QByteArray, int> m_byMd5;
    QHash<QString, int> m_byPath;
    QVector<QPair<QString, int>> m_vocabulary;
    QVector<QVector<int>> m_tagIds;   // of the library's pictures, in m_vocabulary (learnTags())
    std::shared_ptr<const TagClassifier> m_classifier;
    Params m_params;
    TagFilter m_filter;
};
