// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDateTime>

// Asking for support (Buy Me a Coffee), as B.LAIR_QT and HOARD do. TALLY
// counts its starts: the first time after 50, then 40 starts after "Later"
// and 100 after "Sure"; after "Never", never. And never twice within 30 days.
namespace Support {

inline constexpr char kUrl[] = "https://buymeacoffee.com/voyd0molnar";
enum class Answer { Sure, Later, Never };

// Counts this start of the program; true when it is time to ask.
bool countStartAndAsk(const QDateTime &now = QDateTime::currentDateTimeUtc());
void answer(Answer answer, const QDateTime &now = QDateTime::currentDateTimeUtc());

} // namespace Support
