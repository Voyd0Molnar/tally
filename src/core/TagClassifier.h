// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QHash>
#include <QString>
#include <QVector>

#include <memory>
#include <vector>

// How well a picture fits the library's pictures of each tag: a linear
// classifier for every tag (ridge regression on the CLIP vectors, all tags
// at once), put together with the neighbours' vote and the number of
// pictures that have the tag. How much each of the three counts is learnt
// from the library itself, on pictures left out of their own guess, so that
// the result reads as a probability.
class TagClassifier
{
public:
    // Fewer pictures than this and the neighbours alone find more.
    static constexpr int kEnough = 150;

    struct Estimate {
        int tag = 0;             // of names()
        float probability = 0;
    };

    // vectors: tags.size() rows of dim floats; tags: of each picture, as
    // indices into names. votes(i): the neighbours' vote for picture i
    // without itself, a share for each tag it names.
    using Votes = QHash<int, float>;
    template<typename VotesOf>
    static std::shared_ptr<const TagClassifier> learn(const float *vectors, int dim, const QVector<QVector<int>> &tags,
                                                      const QStringList &names, VotesOf votes)
    {
        auto c = std::shared_ptr<TagClassifier>(new TagClassifier);
        if (!c->fitTags(vectors, dim, tags, names))
            return nullptr;
        QVector<Sample> samples;
        for (int i : spread(tags.size(), kSamples))
            samples.append({i, votes(i)});
        return c->fitMix(vectors, tags, samples) ? c : nullptr;
    }

    // The tags at least this likely. own: the picture's tags when it is one
    // of the library's (else null): it is then judged as if never seen.
    QVector<Estimate> estimate(const float *query, const Votes &votes, const QVector<int> *own, float atLeast) const;

    const QStringList &names() const { return m_names; }
    int pictures(int tag) const { return m_counts[tag]; }

private:
    static constexpr int kSamples = 300;
    struct Sample {
        int picture;
        Votes votes;
    };

    TagClassifier() = default;
    static QVector<int> spread(qsizetype of, int most);
    bool fitTags(const float *vectors, int dim, const QVector<QVector<int>> &tags, const QStringList &names);
    bool fitMix(const float *vectors, const QVector<QVector<int>> &tags, const QVector<Sample> &samples);
    // For every tag, how well the picture fits it (scaled by how common the
    // tag is) and how many other pictures have it.
    void fit(const float *query, const QVector<int> *own, std::vector<float> &scores, std::vector<int> &others) const;

    int m_dim = 0;
    int m_pictures = 0;
    QStringList m_names;
    std::vector<int> m_counts;       // pictures with the tag
    std::vector<float> m_scale;      // by number of pictures: 1 / root of their share
    std::vector<float> m_log;        // by number of pictures: log(1 + n)
    std::vector<double> m_mean;      // of the vectors
    std::vector<double> m_inverse;   // of their scatter: how much a picture sways its own score
    std::vector<float> m_weights;    // a row of dim for each tag
    double m_mix[4] = {};            // constant, vote, fit, count
};
