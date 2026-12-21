// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "TagClassifier.h"

#include <algorithm>
#include <cmath>

namespace {

// Measured on the author's library; anything from 0.2 to 1 does as well.
constexpr double kRidge = 0.3;

double dot(const double *a, const double *b, int n)
{
    double sums[4] = {};
    int d = 0;
    for (; d + 4 <= n; d += 4) {
        for (int l = 0; l < 4; ++l)
            sums[l] += a[d + l] * b[d + l];
    }
    double sum = sums[0] + sums[1] + sums[2] + sums[3];
    for (; d < n; ++d)
        sum += a[d] * b[d];
    return sum;
}

float dot(const float *a, const float *b, int n)
{
    float sums[8] = {};
    int d = 0;
    for (; d + 8 <= n; d += 8) {
        for (int l = 0; l < 8; ++l)
            sums[l] += a[d + l] * b[d + l];
    }
    float sum = 0;
    for (float s : sums)
        sum += s;
    for (; d < n; ++d)
        sum += a[d] * b[d];
    return sum;
}

// The inverse of a symmetric positive definite matrix (n rows of n), in
// place, by Cholesky. False if it is not one.
bool invert(std::vector<double> &m, int n)
{
    const size_t w = size_t(n);
    for (size_t j = 0; j < w; ++j) {
        for (size_t i = j; i < w; ++i) {
            const double v = m[i * w + j] - dot(&m[i * w], &m[j * w], int(j));
            if (i == j) {
                if (!(v > 0))
                    return false;
                m[j * w + j] = std::sqrt(v);
            } else {
                m[i * w + j] = v / m[j * w + j];
            }
        }
    }
    // The factor's inverse, kept by columns so that rows of the result are
    // sums over whole runs of memory.
    std::vector<double> inv(w * w, 0.0);
    for (size_t c = 0; c < w; ++c) {
        double *col = &inv[c * w];
        col[c] = 1 / m[c * w + c];
        for (size_t i = c + 1; i < w; ++i)
            col[i] = -dot(&m[i * w + c], &col[c], int(i - c)) / m[i * w + i];
    }
    for (size_t i = 0; i < w; ++i) {
        for (size_t j = i; j < w; ++j)
            m[i * w + j] = m[j * w + i] = dot(&inv[i * w + j], &inv[j * w + j], int(w - j));
    }
    return true;
}

double logit(double share)
{
    const double p = std::clamp(share, 0.01, 0.99);
    return std::log(p / (1 - p));
}

} // namespace

QVector<int> TagClassifier::spread(qsizetype of, int most)
{
    QVector<int> out;
    const int n = int(std::min<qsizetype>(of, most));
    for (int k = 0; k < n; ++k)
        out.append(int(qint64(k) * of / n));
    return out;
}

bool TagClassifier::fitTags(const float *vectors, int dim, const QVector<QVector<int>> &tags, const QStringList &names)
{
    const int n = int(tags.size());
    if (n < 2 || names.isEmpty() || dim <= 0)
        return false;
    const size_t w = size_t(dim);
    m_dim = dim;
    m_pictures = n;
    m_names = names;
    m_counts.assign(size_t(names.size()), 0);
    m_mean.assign(w, 0.0);
    for (int i = 0; i < n; ++i) {
        const float *row = vectors + size_t(i) * w;
        for (size_t d = 0; d < w; ++d)
            m_mean[d] += row[d];
    }
    for (double &m : m_mean)
        m /= n;

    // Ridge regression of "has the tag" on the centred vectors: one matrix
    // for all the tags.
    m_inverse.assign(w * w, 0.0);
    std::vector<double> sums(m_counts.size() * w, 0.0);
    std::vector<double> x(w);
    for (int i = 0; i < n; ++i) {
        const float *row = vectors + size_t(i) * w;
        for (size_t d = 0; d < w; ++d)
            x[d] = row[d] - m_mean[d];
        for (size_t a = 0; a < w; ++a) {
            const double v = x[a];
            double *out = &m_inverse[a * w];
            for (size_t b = 0; b <= a; ++b)
                out[b] += v * x[b];
        }
        for (int t : tags[i]) {
            ++m_counts[size_t(t)];
            double *sum = &sums[size_t(t) * w];
            for (size_t d = 0; d < w; ++d)
                sum[d] += x[d];
        }
    }
    for (size_t a = 0; a < w; ++a)
        m_inverse[a * w + a] += kRidge;
    if (!invert(m_inverse, dim))
        return false;
    const int most = *std::max_element(m_counts.begin(), m_counts.end());
    for (int c = 0; c <= most; ++c) {
        m_scale.push_back(float(1 / std::sqrt(double(std::max(c, 1)) / n)));
        m_log.push_back(float(std::log1p(c)));
    }
    m_weights.resize(sums.size());
    for (size_t t = 0; t < m_counts.size(); ++t) {
        for (size_t d = 0; d < w; ++d)
            m_weights[t * w + d] = float(dot(&m_inverse[d * w], &sums[t * w], dim));
    }
    return true;
}

void TagClassifier::fit(const float *query, const QVector<int> *own, std::vector<float> &scores,
                        std::vector<int> &others) const
{
    const size_t w = size_t(m_dim);
    std::vector<double> x(w);
    std::vector<float> xf(w);
    for (size_t d = 0; d < w; ++d) {
        x[d] = query[d] - m_mean[d];
        xf[d] = float(x[d]);
    }
    others = m_counts;
    // A picture of the library left out: what the regression without it
    // would say follows from how much it sways its own score.
    double sway = 0;
    std::vector<bool> has;
    if (own) {
        sway = 1.0 / m_pictures;
        for (size_t d = 0; d < w; ++d)
            sway += x[d] * dot(&m_inverse[d * w], x.data(), m_dim);
        sway = std::min(sway, 1 - 1e-6);
        has.assign(m_counts.size(), false);
        for (int t : *own) {
            has[size_t(t)] = true;
            --others[size_t(t)];
        }
    }
    scores.resize(m_counts.size());
    for (size_t t = 0; t < m_counts.size(); ++t) {
        double score = double(m_counts[t]) / m_pictures + dot(&m_weights[t * w], xf.data(), m_dim);
        if (own)
            score = (score - sway * (has[t] ? 1 : 0)) / (1 - sway);
        // A rare tag's scores are all small: brought to the size of others'.
        scores[t] = float(score) * m_scale[size_t(others[t])];
    }
}

bool TagClassifier::fitMix(const float *vectors, const QVector<QVector<int>> &tags, const QVector<Sample> &samples)
{
    // Logistic regression over every picture of the sample and every tag
    // some other picture has: four numbers, by Newton's method.
    struct Row {
        float x[3];
        bool has;
    };
    std::vector<Row> rows;
    std::vector<float> scores;
    std::vector<int> others;
    size_t positive = 0;
    for (const Sample &s : samples) {
        fit(vectors + size_t(s.picture) * size_t(m_dim), &tags[s.picture], scores, others);
        const QVector<int> &own = tags[s.picture];
        std::vector<bool> has(m_counts.size(), false);
        for (int t : own)
            has[size_t(t)] = true;
        for (size_t t = 0; t < m_counts.size(); ++t) {
            if (others[t] < 1)
                continue;
            rows.push_back({{float(logit(s.votes.value(int(t)))), scores[t], m_log[size_t(others[t])]}, bool(has[t])});
            positive += has[t];
        }
    }
    if (positive < 20 || positive == rows.size())
        return false;

    const auto z = [](const Row &r, const double *mix) {
        return mix[0] + mix[1] * r.x[0] + mix[2] * r.x[1] + mix[3] * r.x[2];
    };
    // What is made as small as it gets: how surprising the tags are.
    const auto surprise = [&](const double *mix) {
        double sum = 0;
        for (const Row &r : rows) {
            const double v = r.has ? -z(r, mix) : z(r, mix);
            sum += v > 0 ? v + std::log1p(std::exp(-v)) : std::log1p(std::exp(v));
        }
        for (int a = 0; a < 4; ++a)
            sum += 0.005 * mix[a] * mix[a];
        return sum;
    };

    double mix[4] = {};
    double now = surprise(mix);
    bool found = false;
    for (int step = 0; step < 50 && !found; ++step) {
        double gradient[4], hessian[4][4] = {};
        for (int a = 0; a < 4; ++a) {
            gradient[a] = 0.01 * mix[a];
            hessian[a][a] = 0.01;
        }
        for (const Row &r : rows) {
            const double x[4] = {1, r.x[0], r.x[1], r.x[2]};
            const double p = 1 / (1 + std::exp(-z(r, mix)));
            const double off = p - (r.has ? 1 : 0), v = p * (1 - p);
            for (int a = 0; a < 4; ++a) {
                gradient[a] += off * x[a];
                for (int b = 0; b < 4; ++b)
                    hessian[a][b] += v * x[a] * x[b];
            }
        }
        std::vector<double> h(16);
        for (int a = 0; a < 4; ++a)
            std::copy(hessian[a], hessian[a] + 4, h.begin() + a * 4);
        if (!invert(h, 4))
            return false;
        double by[4], gain = 0;
        for (int a = 0; a < 4; ++a) {
            by[a] = dot(&h[size_t(a) * 4], gradient, 4);
            gain += by[a] * gradient[a];
        }
        // As far as it can still gain, next to nothing: there.
        if (gain < 1e-9 * (1 + now)) {
            found = true;
            break;
        }
        // The whole step can overshoot: half of it, and again, until the
        // surprise is really less. There is one lowest point, so this gets
        // there from anywhere.
        double part = 1;
        for (; part > 1e-9; part /= 2) {
            double next[4];
            for (int a = 0; a < 4; ++a)
                next[a] = mix[a] - part * by[a];
            const double then = surprise(next);
            if (then <= now - 1e-4 * part * gain) {
                std::copy(next, next + 4, mix);
                now = then;
                break;
            }
        }
        if (!(part > 1e-9))
            return false;
    }
    if (!found)
        return false;
    std::copy(mix, mix + 4, m_mix);
    return true;
}

QVector<TagClassifier::Estimate> TagClassifier::estimate(const float *query, const Votes &votes, const QVector<int> *own,
                                                         float atLeast) const
{
    std::vector<float> scores;
    std::vector<int> others;
    fit(query, own, scores, others);
    // Few of the tags have a vote, and few are likely: the logarithms and
    // powers are for those alone.
    std::vector<float> vote(scores.size(), float(logit(0)));
    for (auto it = votes.begin(); it != votes.end(); ++it)
        vote[size_t(it.key())] = float(logit(it.value()));
    const double enough = std::log(double(atLeast) / (1 - double(atLeast))) - 1e-3;
    QVector<Estimate> out;
    for (size_t t = 0; t < scores.size(); ++t) {
        if (others[t] < 1)
            continue;
        const double z = m_mix[0] + m_mix[1] * vote[t] + m_mix[2] * scores[t] + m_mix[3] * m_log[size_t(others[t])];
        if (z < enough)
            continue;
        const float p = float(1 / (1 + std::exp(-z)));
        if (p >= atLeast)
            out.append({int(t), p});
    }
    return out;
}
