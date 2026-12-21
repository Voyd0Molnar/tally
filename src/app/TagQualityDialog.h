// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "TagModel.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

// How good the guesses are for each tag, and the ones not worth having
// marked as never to be suggested.
class TagQualityDialog : public QDialog
{
    Q_OBJECT
public:
    TagQualityDialog(const QVector<TagModel::TagQuality> &tags, int pictures, int threshold, QWidget *parent = nullptr);

    // The tags the user asked never to suggest again.
    QStringList refused() const { return m_refused; }

private:
    void filter();
    void refuse();
    void selectionChanged();

    QTableWidget *m_table;
    QLineEdit *m_filter;
    QPushButton *m_never;
    QLabel *m_note;
    QStringList m_refused;
};
