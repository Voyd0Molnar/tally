// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "MainWindow.h"

#include "Appearance.h"
#include "BlairqtLibrary.h"
#include "Download.h"
#include "Paths.h"
#include "Preprocess.h"
#include "SettingsDialog.h"
#include "Mover.h"
#include "Sidecar.h"
#include "Support.h"
#include "TagQualityDialog.h"
#include "TagFilter.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCompleter>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QRegularExpression>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QStringListModel>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

const QString kThreshold = QStringLiteral("guess/threshold");
const QString kConfident = QStringLiteral("guess/confident");
const QString kLastFolder = QStringLiteral("review/lastFolder");

QStringList sorted(const QSet<QString> &set)
{
    QStringList out(set.begin(), set.end());
    out.sort();
    return out;
}

// The accepted tags of a picture: the guessed ones by confidence, then the
// ones the user added.
QStringList ordered(const ReviewModel::Item &item)
{
    QStringList out;
    for (const TagModel::Suggestion &s : item.tags) {
        if (item.accepted.contains(s.tag))
            out.append(s.tag);
    }
    QStringList extra;
    for (const QString &tag : item.accepted) {
        if (!out.contains(tag))
            extra.append(tag);
    }
    extra.sort();
    return out + extra;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    m_db = std::make_unique<TallyDb>(Paths::cacheDatabase());
    m_model = new ReviewModel(this);
    m_model->setCharacterThreshold(QSettings().value(QStringLiteral("wd14/character"), 85).toInt() / 100.f);
    buildUi();

    m_thread = new QThread(this);
    m_engine = new Engine(Paths::cacheDatabase(), Paths::clipModel());
    m_engine->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_engine, &QObject::deleteLater);
    connect(m_engine, &Engine::progress, this, &MainWindow::onProgress);
    connect(m_engine, &Engine::learnt, this, &MainWindow::onLearnt);
    connect(m_engine, &Engine::scanned, this, &MainWindow::onScanned);
    connect(m_engine, &Engine::failed, this, &MainWindow::onFailed);
    connect(m_engine, &Engine::notice, this, [this](const QString &message) { m_status->setText(message); });
    connect(m_engine, &Engine::wd14Ready, this, &MainWindow::onWd14Ready);
    connect(m_engine, &Engine::picturesRead, this, [this](const QString &, int) {
        // WD14 may go on for a while: the pictures can be reviewed, written
        // and moved meanwhile.
        if (m_pending == 1) {
            m_background = true;
            setBusy(false);
        }
    });
    connect(m_engine, &Engine::scanFinished, this, [this](const QString &, int pictures) {
        const bool idle = jobDone();
        const bool quiet = std::exchange(m_quietStop, false) && pictures < 0;
        if (idle) {
            m_background = false;
            setBusy(false);
            if (!quiet)
                m_status->setText(pictures < 0 ? tr("Stopped.") : tr("Pictures in the folder: %1").arg(pictures));
        }
        updateCounts();
    });
    m_thread->start();

    QSettings s;
    restoreGeometry(s.value(QStringLiteral("window/geometry")).toByteArray());
    QTimer::singleShot(0, this, &MainWindow::startLearning);
}

MainWindow::~MainWindow()
{
    if (m_engine)
        m_engine->cancel();
    m_thread->quit();
    m_thread->wait();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    QSettings().setValue(QStringLiteral("window/geometry"), saveGeometry());
    m_engine->cancel();
    QMainWindow::closeEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    showPreview();
}

void MainWindow::buildUi()
{
    QSettings s;
    auto *bar = addToolBar(tr("Main"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_openAction = bar->addAction(tr("Open folder…"), this, &MainWindow::chooseFolder);
    m_openAction->setShortcut(QKeySequence::Open);
    m_learnAction = bar->addAction(tr("Learn again"), this, &MainWindow::startLearning);
    m_learnAction->setShortcut(QKeySequence::Refresh);
    m_learnAction->setToolTip(tr("Read the library again: for pictures added to it or tags changed (F5)"));
    bar->addAction(tr("Settings…"), this, &MainWindow::openSettings);
    m_wd14Action = bar->addAction(tr("WD14 add-on…"), this, &MainWindow::editWd14);

    // Theme and language: TALLY's own, the system's, or B.LAIR_QT's.
    auto *look = new QToolButton(this);
    look->setText(tr("Appearance"));
    look->setPopupMode(QToolButton::InstantPopup);
    auto *lookMenu = new QMenu(look);
    look->setMenu(lookMenu);
    bar->addWidget(look);
    QMenu *themes = lookMenu->addMenu(tr("Theme"));
    auto *themeGroup = new QActionGroup(themes);
    auto addTheme = [themes, themeGroup](const QString &code, const QString &name) {
        QAction *a = themes->addAction(name, [code] { Appearance::setTheme(code); });
        a->setCheckable(true);
        a->setChecked(code == Appearance::theme());
        themeGroup->addAction(a);
    };
    addTheme(QString(), tr("As the system"));
    addTheme(Appearance::kAsBlairqt, tr("As B.LAIR_QT"));
    themes->addSeparator();
    for (const QString &name : Appearance::themeNames())
        addTheme(name, name);
    QMenu *languages = lookMenu->addMenu(tr("Language"));
    auto *languageGroup = new QActionGroup(languages);
    auto addLanguage = [this, languages, languageGroup](const QString &code, const QString &name) {
        QAction *a = languages->addAction(name, this, [this, code] {
            Appearance::setLanguage(code);
            QMessageBox::information(this, tr("Language"), tr("The language changes when TALLY starts again."));
        });
        a->setCheckable(true);
        a->setChecked(code == Appearance::language());
        languageGroup->addAction(a);
    };
    addLanguage(QString(), tr("As the system"));
    addLanguage(Appearance::kAsBlairqt, tr("As B.LAIR_QT"));
    languages->addSeparator();
    for (const auto &[code, name] : Appearance::languages())
        addLanguage(code, name);
    bar->addSeparator();

    auto slider = [&](int value, QLabel *&label, const QString &tip) {
        auto *sl = new QSlider(Qt::Horizontal, this);
        sl->setRange(5, 100);
        sl->setSingleStep(5);
        sl->setPageStep(10);
        sl->setValue(value);
        sl->setFixedWidth(130);
        sl->setToolTip(tip);
        label = new QLabel(this);
        label->setMinimumWidth(label->fontMetrics().horizontalAdvance(QStringLiteral("Tick from 100% ")));
        bar->addWidget(label);
        bar->addWidget(sl);
        return sl;
    };
    m_threshold = slider(s.value(kThreshold, 35).toInt(), m_thresholdLabel,
                         tr("Tags are shown when at least this share of the similar pictures has them."));
    bar->addSeparator();
    m_confident = slider(s.value(kConfident, 70).toInt(), m_confidentLabel,
                         tr("Tags this sure are ticked already when you first look at a picture."));
    bar->addSeparator();
    m_saveAction = bar->addAction(tr("Write tags files…"), this, &MainWindow::saveTags);
    m_saveAction->setShortcut(QKeySequence::Save);
    m_saveAction->setToolTip(tr("Write the accepted tags of the reviewed pictures next to them, for B.LAIR_QT's import (Ctrl+S)"));
    m_moveAction = bar->addAction(tr("Move to B.LAIR_QT's folder…"), this, &MainWindow::addToBlairqt);
    m_moveAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
    m_moveAction->setToolTip(tr("Move the reviewed pictures with their tags into B.LAIR_QT's folder and take them out of "
                                "this one; B.LAIR_QT's import then indexes them where they are, without a copy"));

    auto onSlider = [this] {
        m_thresholdLabel->setText(tr("Show from %1%").arg(m_threshold->value()));
        m_confidentLabel->setText(tr("Tick from %1%").arg(m_confident->value()));
        QSettings st;
        st.setValue(kThreshold, m_threshold->value());
        st.setValue(kConfident, m_confident->value());
        m_model->setConfident(confident());
        updateQuality();
        fillTags();
    };
    connect(m_threshold, &QSlider::valueChanged, this, onSlider);
    connect(m_confident, &QSlider::valueChanged, this, onSlider);
    m_thresholdLabel->setText(tr("Show from %1%").arg(m_threshold->value()));
    m_confidentLabel->setText(tr("Tick from %1%").arg(m_confident->value()));

    m_model->setConfident(confident());
    // A picture reviewed changed the guesses of the one shown: show the new.
    connect(m_model, &ReviewModel::rowsGuessedAgain, this, [this](const QList<int> &rows) {
        if (!rows.contains(currentRow()))
            return;
        QTimer::singleShot(0, this, [this] {
            fillTags();
            fillNeighbours();
        });
    });

    auto *split = new QSplitter(Qt::Horizontal, this);

    // Left: the folder's pictures.
    auto *left = new QWidget(split);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    m_grid = new QListView(left);
    m_grid->setModel(m_model);
    m_grid->setItemDelegate(new ReviewDelegate(m_grid));
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setMovement(QListView::Static);
    m_grid->setUniformItemSizes(true);
    m_grid->setSpacing(4);
    m_grid->setSelectionMode(QAbstractItemView::ExtendedSelection);
    leftLayout->addWidget(m_grid);
    auto *bulk = new QPushButton(tr("Accept the ticked tags of the selected pictures"), left);
    bulk->setToolTip(tr("Marks every selected picture reviewed with the tags that are sure enough (Tick from)."));
    connect(bulk, &QPushButton::clicked, this, &MainWindow::acceptConfidentForSelected);
    leftLayout->addWidget(bulk);
    m_counts = new QLabel(left);
    leftLayout->addWidget(m_counts);
    connect(m_grid->selectionModel(), &QItemSelectionModel::currentChanged, this, &MainWindow::showCurrent);

    // Right: the picture under review.
    auto *right = new QWidget(split);
    auto *rl = new QVBoxLayout(right);
    m_quality = new QLabel(right);
    m_quality->setWordWrap(true);
    auto *quality = new QHBoxLayout;
    quality->addWidget(m_quality, 1);
    m_tagQuality = new QPushButton(tr("Tag by tag…"), right);
    m_tagQuality->setToolTip(tr("How good the guesses are for each tag; the ones not worth having can be turned off."));
    m_tagQuality->setEnabled(false);
    connect(m_tagQuality, &QPushButton::clicked, this, &MainWindow::openTagQuality);
    quality->addWidget(m_tagQuality, 0, Qt::AlignTop);
    rl->addLayout(quality);
    m_fileLabel = new QLabel(right);
    m_fileLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rl->addWidget(m_fileLabel);
    m_preview = new QLabel(right);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(280, 240);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    rl->addWidget(m_preview, 3);
    m_warning = new QLabel(right);
    m_warning->setWordWrap(true);
    m_warning->setStyleSheet(QStringLiteral("QLabel { padding: 4px; border-radius: 3px; background: rgba(230, 160, 40, 60); }"));
    m_warning->hide();
    rl->addWidget(m_warning);

    rl->addWidget(new QLabel(tr("Tags (ticked ones are written):"), right));
    m_tags = new QListWidget(right);
    m_tags->setToolTip(tr("Space ticks or unticks. Selecting a tag marks the similar pictures that have it."));
    rl->addWidget(m_tags, 2);
    connect(m_tags, &QListWidget::itemChanged, this, &MainWindow::onTagChanged);
    connect(m_tags, &QListWidget::itemSelectionChanged, this, &MainWindow::onTagSelected);

    auto *addRow = new QHBoxLayout;
    m_addTag = new QLineEdit(right);
    m_addTag->setPlaceholderText(tr("Add a tag (to every selected picture)…"));
    auto *completer = new QCompleter(new QStringListModel(m_addTag), m_addTag);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    completer->setModelSorting(QCompleter::UnsortedModel);
    m_addTag->setCompleter(completer);
    auto *addButton = new QPushButton(tr("Add"), right);
    addRow->addWidget(m_addTag);
    addRow->addWidget(addButton);
    rl->addLayout(addRow);
    connect(m_addTag, &QLineEdit::returnPressed, this, &MainWindow::addTag);
    connect(addButton, &QPushButton::clicked, this, &MainWindow::addTag);

    rl->addWidget(new QLabel(tr("The most similar pictures of your library:"), right));
    m_neighbours = new QListWidget(right);
    m_neighbours->setViewMode(QListView::IconMode);
    m_neighbours->setFlow(QListView::LeftToRight);
    m_neighbours->setWrapping(false);
    m_neighbours->setIconSize(QSize(80, 80));
    m_neighbours->setFixedHeight(112);
    m_neighbours->setSelectionMode(QAbstractItemView::MultiSelection);
    m_neighbours->setFocusPolicy(Qt::NoFocus);
    rl->addWidget(m_neighbours);

    auto *buttons = new QHBoxLayout;
    auto *prev = new QPushButton(tr("◀ Previous"), right);
    prev->setToolTip(tr("Alt+Left"));
    m_skipButton = new QPushButton(tr("Skip"), right);
    m_skipButton->setToolTip(tr("Leave this picture without tags (Ctrl+Shift+Enter)"));
    m_doneButton = new QPushButton(tr("Done ▶"), right);
    m_doneButton->setToolTip(tr("Accept the ticked tags and go on (Ctrl+Enter)"));
    m_doneButton->setDefault(true);
    buttons->addWidget(prev);
    buttons->addStretch();
    buttons->addWidget(m_skipButton);
    buttons->addWidget(m_doneButton);
    rl->addLayout(buttons);
    connect(prev, &QPushButton::clicked, this, [this] { step(-1); });
    connect(m_skipButton, &QPushButton::clicked, this, &MainWindow::markSkipped);
    connect(m_doneButton, &QPushButton::clicked, this, &MainWindow::markDone);

    auto shortcut = [this](const QKeySequence &keys, auto slot) {
        auto *sc = new QShortcut(keys, this);
        sc->setContext(Qt::WindowShortcut);
        connect(sc, &QShortcut::activated, this, slot);
    };
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), &MainWindow::markDone);
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), &MainWindow::markDone);
    shortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Return), &MainWindow::markSkipped);
    shortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Enter), &MainWindow::markSkipped);
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Right), [this] { step(1); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Left), [this] { step(-1); });

    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    setCentralWidget(split);

    m_status = new QLabel(this);
    m_progress = new QProgressBar(this);
    m_progress->setMaximumWidth(260);
    m_progress->hide();
    m_stop = new QPushButton(tr("Stop"), this);
    m_stop->hide();
    connect(m_stop, &QPushButton::clicked, this, [this] { m_engine->cancel(); });
    statusBar()->addWidget(m_status, 1);
    statusBar()->addPermanentWidget(m_progress);
    statusBar()->addPermanentWidget(m_stop);
    resize(1280, 820);
    showCurrent();
}

void MainWindow::setBusy(bool busy)
{
    m_busy = busy;
    m_openAction->setEnabled(!busy);
    m_learnAction->setEnabled(!busy);
    m_saveAction->setEnabled(!busy);
    m_moveAction->setEnabled(!busy);
    m_wd14Action->setEnabled(!busy);
    // It learns again when tags are refused there.
    m_tagQuality->setEnabled(!busy && !m_trials.isEmpty());
    m_progress->setVisible(busy || m_background);
    m_stop->setVisible(busy || m_background);
    if (!busy && !m_background)
        m_progress->setRange(0, 1);
}

void MainWindow::queued()
{
    // Work in the background (WD14) gives way to the new job; after learning
    // it is taken up again (resumeWd14).
    if (m_background) {
        m_engine->cancel();
        m_background = false;
        m_wd14Interrupted = true;
    }
    ++m_pending;
    setBusy(true);
}

bool MainWindow::jobDone()
{
    m_pending = std::max(0, m_pending - 1);
    return m_pending == 0;
}

void MainWindow::onWd14Ready(const QVector<QPair<QString, QVector<Wd14Tag>>> &tags)
{
    // Tags on their way when the add-on was turned off.
    if (!wd14On())
        return;
    const int current = currentRow();
    bool showCurrentAgain = false;
    for (const auto &[path, list] : tags) {
        const int row = m_model->rowOf(path);
        if (row < 0)
            continue;
        m_model->setWd14(row, list, confident());
        showCurrentAgain |= row == current;
    }
    if (showCurrentAgain)
        fillTags();
}

void MainWindow::startLearning()
{
    if (m_busy)
        return;
    if (Paths::clipModel().isEmpty()) {
        downloadClip();
        return;
    }
    QSettings s;
    Engine::LearnOptions options;
    options.useBlairqt = s.value(QStringLiteral("learn/useBlairqt"), true).toBool();
    options.blairqtDatabase = Paths::blairqtLibraryInUse();
    options.folders = s.value(QStringLiteral("learn/folders")).toStringList();
    options.metaPatterns = s.value(QStringLiteral("learn/metaPatterns"), TagFilter::defaultPatterns()).toStringList();
    options.neighbours = s.value(QStringLiteral("guess/neighbours"), 10).toInt();
    options.wd14 = wd14On();
    sendWd14ToEngine();
    queued();
    QMetaObject::invokeMethod(m_engine, [engine = m_engine, options] { engine->learn(options); }, Qt::QueuedConnection);
}

void MainWindow::onLearnt(std::shared_ptr<const TagModel> model, const QVector<TagModel::Trial> &trials,
                          const Engine::LearnReport &report)
{
    const bool idle = jobDone();
    if (idle)
        setBusy(false);
    m_tagModel = std::move(model);
    m_trials = trials;
    m_wd14Samples = report.wd14Samples;
    m_wd14Guesses.clear();
    for (const auto &sample : m_wd14Samples)
        m_wd14Guesses.append(m_tagModel->guess(m_tagModel->vector(sample.first), {}, sample.first));
    m_model->setTagModel(m_tagModel);

    QStringList vocabulary;
    for (const auto &[tag, count] : m_tagModel->vocabulary())
        vocabulary.append(tag);
    static_cast<QStringListModel *>(m_addTag->completer()->model())->setStringList(vocabulary);

    QString text = tr("Learnt from %1 tagged pictures (%2 of B.LAIR_QT, %3 from folders); %4 read now, the rest remembered.")
                       .arg(report.pictures)
                       .arg(report.fromBlairqt)
                       .arg(report.fromFolders)
                       .arg(report.computed);
    if (report.unreadable)
        text += QLatin1Char(' ') + tr("Unreadable: %1.").arg(report.unreadable);
    if (!report.blairqtError.isEmpty())
        text += QLatin1Char(' ') + tr("B.LAIR_QT's library could not be read: %1").arg(report.blairqtError);
    if (!report.wd14Error.isEmpty())
        text += QLatin1Char(' ') + report.wd14Error;
    m_status->setText(text);
    updateQuality();
    showCurrent();

    if (report.pictures == 0 && !wd14On()) {
        QMessageBox::information(this, tr("Nothing to learn from"),
                                 tr("No tagged pictures were found in B.LAIR_QT's library or the folders of the "
                                    "settings.\n\nWithout a library, the WD14 add-on can suggest Danbooru's tags "
                                    "on its own: WD14 add-on… in the toolbar."));
    } else if (report.pictures == 0) {
        m_status->setText(tr("No tagged library yet: the suggestions come from WD14 alone."));
    }
    if (!idle)
        return;
    const bool rescan = std::exchange(m_rescanAfterLearning, false);
    const bool resume = std::exchange(m_wd14Interrupted, false);
    if (rescan && !m_folder.isEmpty()) {
        openFolder(m_folder);
    } else if (m_folder.isEmpty()) {
        const QString last = QSettings().value(kLastFolder).toString();
        if (!last.isEmpty() && QFileInfo(last).isDir())
            openFolder(last);
    } else if (resume && wd14On()) {
        resumeWd14();
    }
}

void MainWindow::onScanned(const QVector<Engine::Scanned> &batch)
{
    QStringList paths;
    for (const auto &s : batch)
        paths.append(s.path);
    const QHash<QString, TallyDb::Review> reviews = m_db->reviews(paths);
    QVector<ReviewModel::Item> items;
    for (const auto &s : batch) {
        ReviewModel::Item it;
        it.path = s.path;
        it.thumb = QPixmap::fromImage(s.thumb);
        it.md5 = s.md5;
        it.vector = s.vector;
        it.error = s.error;
        const auto r = reviews.constFind(s.path);
        if (r != reviews.cend()) {
            it.status = r->status;
            it.accepted = QSet<QString>(r->accepted.begin(), r->accepted.end());
            it.rejected = QSet<QString>(r->rejected.begin(), r->rejected.end());
            it.started = true;
            it.touched = true;
        }
        items.append(std::move(it));
    }
    const bool first = m_model->size() == 0;
    m_model->append(std::move(items));
    if (first && m_model->size() > 0)
        m_grid->setCurrentIndex(m_model->index(0));
    updateCounts();
}

void MainWindow::onProgress(const QString &what, int done, int total)
{
    m_status->setText(what);
    m_progress->setRange(0, total);
    m_progress->setValue(done);
}

void MainWindow::onFailed(const QString &message)
{
    if (!jobDone())
        return;   // a newer job is under way
    m_background = false;
    m_wd14Interrupted = false;
    setBusy(false);
    m_status->setText(message);
    if (message != tr("Stopped."))
        QMessageBox::warning(this, QStringLiteral("TALLY"), message);
}

void MainWindow::chooseFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder with pictures to tag"),
                                                          m_folder.isEmpty() ? QDir::homePath() : m_folder);
    if (!dir.isEmpty())
        openFolder(dir);
}

void MainWindow::openFolder(const QString &folder)
{
    if (m_busy)
        return;
    m_folder = folder;
    QSettings().setValue(kLastFolder, folder);
    setWindowTitle(QDir::toNativeSeparators(folder));
    m_model->clear();
    showCurrent();
    sendWd14ToEngine();
    queued();
    m_wd14Interrupted = false;   // the scan looks with WD14 anew
    QMetaObject::invokeMethod(m_engine, [engine = m_engine, folder] { engine->scan(folder); }, Qt::QueuedConnection);
}

void MainWindow::resumeWd14()
{
    QStringList paths;
    for (int i = 0; i < m_model->size(); ++i) {
        if (m_model->item(i).error.isEmpty())
            paths.append(m_model->item(i).path);
    }
    if (paths.isEmpty() || m_folder.isEmpty())
        return;
    sendWd14ToEngine();
    queued();
    QMetaObject::invokeMethod(
        m_engine, [engine = m_engine, folder = m_folder, paths] { engine->lookWithWd14(folder, paths); },
        Qt::QueuedConnection);
}

void MainWindow::stopWd14InBackground()
{
    if (!m_background)
        return;
    m_quietStop = true;
    m_engine->cancel();
}

void MainWindow::openSettings()
{
    SettingsDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_model->setCharacterThreshold(QSettings().value(QStringLiteral("wd14/character"), 85).toInt() / 100.f);
    showCurrent();
    if (!m_busy)
        startLearning();
}

void MainWindow::openTagQuality()
{
    if (m_busy || m_trials.isEmpty())
        return;
    TagQualityDialog dialog(TagModel::tagQuality(m_trials, threshold()), int(m_trials.size()), m_threshold->value(), this);
    dialog.exec();
    if (dialog.refused().isEmpty())
        return;
    QSettings s;
    QStringList patterns = s.value(QStringLiteral("learn/metaPatterns"), TagFilter::defaultPatterns()).toStringList();
    for (const QString &tag : dialog.refused())
        patterns.append(QRegularExpression::escape(tag));
    patterns.removeDuplicates();
    s.setValue(QStringLiteral("learn/metaPatterns"), patterns);
    startLearning();
}

int MainWindow::currentRow() const
{
    const QModelIndex i = m_grid->currentIndex();
    return i.isValid() ? i.row() : -1;
}

QList<int> MainWindow::selectedRows() const
{
    QList<int> rows;
    for (const QModelIndex &i : m_grid->selectionModel()->selectedIndexes())
        rows.append(i.row());
    if (rows.isEmpty() && currentRow() >= 0)
        rows.append(currentRow());
    std::sort(rows.begin(), rows.end());
    return rows;
}

float MainWindow::threshold() const
{
    return m_threshold->value() / 100.f;
}

float MainWindow::confident() const
{
    return m_confident->value() / 100.f;
}

void MainWindow::store(int row)
{
    const ReviewModel::Item &it = m_model->item(row);
    m_db->putReview(it.path, {it.status, sorted(it.accepted), sorted(it.rejected)});
    // Reviewed, it helps with the rest of the folder at once.
    m_model->learnFrom(row);
    m_model->changed(row);
}

void MainWindow::showCurrent()
{
    const int row = currentRow();
    const bool has = row >= 0;
    m_doneButton->setEnabled(has);
    m_skipButton->setEnabled(has);
    m_addTag->setEnabled(has);
    if (has) {
        ReviewModel::Item &it = m_model->item(row);
        if (m_tagModel)
            m_model->start(it, confident());
        m_fileLabel->setText(QDir::toNativeSeparators(it.path));

        QString warning;
        if (!it.error.isEmpty()) {
            warning = tr("This picture cannot be read: %1").arg(it.error);
        } else if (!m_tagModel) {
            warning = tr("Still learning from the library…");
        } else if (it.inLibrary >= 0) {
            warning = tr("This file is already in B.LAIR_QT's library: importing it will not change its tags there.");
        } else if (it.guess.duplicateOf >= 0) {
            const TaggedPicture &dupe = m_model->tagModel()->picture(it.guess.duplicateOf);
            warning = dupe.source == QStringLiteral("Local")
                          ? tr("The same file is already in B.LAIR_QT's library (imported from disk): the import "
                               "will skip it. The tags below are that copy's.")
                          : tr("The same file is already in B.LAIR_QT's library, downloaded from %1: importing it "
                               "adds a second copy. The tags below are that copy's.")
                                .arg(dupe.source);
        }
        m_warning->setText(warning);
        m_warning->setVisible(!warning.isEmpty());
    } else {
        m_fileLabel->clear();
        m_warning->hide();
    }
    showPreview();
    fillTags();
    fillNeighbours();
}

void MainWindow::showPreview()
{
    const int row = currentRow();
    if (row < 0 || !m_preview) {
        if (m_preview)
            m_preview->clear();
        return;
    }
    QImageReader reader(m_model->item(row).path);
    reader.setAutoTransform(true);
    QSize size = reader.size();
    if (reader.transformation() & QImageIOHandler::TransformationRotate90)
        size.transpose();
    const QSize box = m_preview->size();
    if (size.isValid() && (size.width() > box.width() || size.height() > box.height())) {
        QSize target = size.scaled(box, Qt::KeepAspectRatio);
        if (reader.transformation() & QImageIOHandler::TransformationRotate90)
            target.transpose();
        reader.setScaledSize(target);
    }
    const QImage image = reader.read();
    m_preview->setPixmap(image.isNull() ? m_model->item(row).thumb : QPixmap::fromImage(image));
}

void MainWindow::fillTags()
{
    m_filling = true;
    m_tags->clear();
    const int row = currentRow();
    if (row >= 0) {
        const ReviewModel::Item &it = m_model->item(row);
        QSet<QString> shown;
        const int voters = int(it.guess.neighbours.size());
        const auto percent = [](float v) { return int(std::lround(v * 100)); };
        for (const TagModel::Suggestion &s : it.tags) {
            if (s.confidence < threshold() && !it.accepted.contains(s.tag))
                continue;
            shown.insert(s.tag);
            // Where it comes from: the library, WD14 or both.
            QString text = QStringLiteral("%1   %2%").arg(s.tag).arg(percent(s.confidence));
            QStringList tips;
            if (it.guess.duplicateOf >= 0)
                tips.append(tr("The same file in the library has it."));
            else if (s.fromLibrary > 0 && s.support.isEmpty())
                tips.append(tr("None of the %1 most similar pictures has it, but this one looks like those of your "
                               "library that do.").arg(voters));
            else if (s.fromLibrary > 0)
                tips.append(tr("%1 of the %2 most similar pictures have it.").arg(s.support.size()).arg(voters));
            if (s.fromWd14 > 0) {
                tips.append(tr("WD14: %1%").arg(percent(s.fromWd14)));
                text += s.fromLibrary > 0 ? tr("   (library %1% · WD14 %2%)").arg(percent(s.fromLibrary)).arg(percent(s.fromWd14))
                                          : tr("   WD14");
            }
            auto *item = new QListWidgetItem(text, m_tags);
            item->setData(Qt::UserRole, s.tag);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(it.accepted.contains(s.tag) ? Qt::Checked : Qt::Unchecked);
            item->setToolTip(tips.join(QLatin1Char('\n')));
        }
        for (const QString &tag : sorted(it.accepted)) {
            if (shown.contains(tag))
                continue;
            auto *item = new QListWidgetItem(tr("%1   (added)").arg(tag), m_tags);
            item->setData(Qt::UserRole, tag);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Checked);
        }
        if (m_tags->count() == 0 && m_tagModel && it.error.isEmpty() && (m_model->tagModel()->size() > 0 || wd14On())) {
            auto *item = new QListWidgetItem(tr("No tag is sure enough. Lower \"Show from\" or add tags by hand."), m_tags);
            item->setFlags(Qt::NoItemFlags);
        }
    }
    m_filling = false;
}

QPixmap MainWindow::libraryThumb(const QString &path)
{
    if (QPixmap *hit = m_thumbs.object(path))
        return *hit;
    const QPixmap pix = QPixmap::fromImage(Preprocess::thumbnail(path, 80));
    m_thumbs.insert(path, new QPixmap(pix));
    return pix;
}

void MainWindow::fillNeighbours()
{
    m_neighbours->clear();
    const int row = currentRow();
    if (row < 0 || !m_tagModel)
        return;
    const ReviewModel::Item &it = m_model->item(row);
    for (int j = 0; j < it.guess.neighbours.size(); ++j) {
        const int i = it.guess.neighbours[j];
        const TaggedPicture &p = m_model->tagModel()->picture(i);
        auto *item = new QListWidgetItem(QIcon(libraryThumb(p.path)), QString(), m_neighbours);
        item->setData(Qt::UserRole, i);
        item->setToolTip(QStringLiteral("%1\n%2 · %3%\n\n%4")
                             .arg(QDir::toNativeSeparators(p.path), p.source)
                             .arg(int(std::lround(it.guess.similarity[j] * 100)))
                             .arg(m_model->tagModel()->usableTags(i).join(QLatin1Char(' '))));
    }
}

void MainWindow::onTagSelected()
{
    const int row = currentRow();
    if (row < 0)
        return;
    const QList<QListWidgetItem *> selected = m_tags->selectedItems();
    QSet<int> support;
    if (!selected.isEmpty()) {
        const QString tag = selected.first()->data(Qt::UserRole).toString();
        for (const TagModel::Suggestion &s : m_model->item(row).tags) {
            if (s.tag == tag)
                support = QSet<int>(s.support.begin(), s.support.end());
        }
    }
    for (int k = 0; k < m_neighbours->count(); ++k) {
        QListWidgetItem *item = m_neighbours->item(k);
        item->setSelected(support.contains(item->data(Qt::UserRole).toInt()));
    }
}

void MainWindow::onTagChanged(QListWidgetItem *item)
{
    const int row = currentRow();
    if (m_filling || row < 0)
        return;
    ReviewModel::Item &it = m_model->item(row);
    const QString tag = item->data(Qt::UserRole).toString();
    it.started = true;
    it.touched = true;
    if (item->checkState() == Qt::Checked) {
        it.accepted.insert(tag);
        it.rejected.remove(tag);
    } else {
        it.accepted.remove(tag);
        it.rejected.insert(tag);
    }
    // Changed after writing or copying: to be written or moved again.
    if (it.status == TallyDb::Written || it.status == TallyDb::Copied || it.status == TallyDb::Skipped)
        it.status = TallyDb::Reviewed;
    store(row);
    updateCounts();
}

void MainWindow::addTag()
{
    QString tag = m_addTag->text().trimmed();
    tag.replace(QLatin1Char(' '), QLatin1Char('_'));
    if (tag.isEmpty())
        return;
    for (int row : selectedRows()) {
        ReviewModel::Item &it = m_model->item(row);
        m_model->start(it, confident());
        it.touched = true;
        it.accepted.insert(tag);
        it.rejected.remove(tag);
        if (it.status == TallyDb::Written || it.status == TallyDb::Copied || it.status == TallyDb::Skipped)
            it.status = TallyDb::Reviewed;
        store(row);
    }
    m_addTag->clear();
    fillTags();
    updateCounts();
}

void MainWindow::markDone()
{
    const int row = currentRow();
    if (row < 0)
        return;
    ReviewModel::Item &it = m_model->item(row);
    m_model->start(it, confident());
    if (it.status != TallyDb::Written && it.status != TallyDb::Copied)
        it.status = TallyDb::Reviewed;
    store(row);
    updateCounts();
    step(1);
}

void MainWindow::markSkipped()
{
    const int row = currentRow();
    if (row < 0)
        return;
    m_model->item(row).status = TallyDb::Skipped;
    store(row);
    updateCounts();
    step(1);
}

void MainWindow::acceptConfidentForSelected()
{
    if (!m_tagModel)
        return;
    const QList<int> marked = m_model->accept(selectedRows(), confident());
    for (int row : marked)
        store(row);
    fillTags();
    updateCounts();
    m_status->setText(tr("Marked reviewed: %1").arg(marked.size()));
}

void MainWindow::step(int delta)
{
    // Nothing to step through: std::clamp with an upper bound below its
    // lower one is undefined (and aborts with _GLIBCXX_ASSERTIONS).
    if (m_model->size() == 0)
        return;
    const int row = currentRow();
    const int next = std::clamp(row + delta, 0, m_model->size() - 1);
    if (next == row)
        return;
    m_grid->setCurrentIndex(m_model->index(next));
    m_grid->selectionModel()->select(m_model->index(next), QItemSelectionModel::ClearAndSelect);
}

void MainWindow::updateQuality()
{
    m_tagQuality->setEnabled(!m_busy && !m_trials.isEmpty());
    if (!m_tagModel) {
        m_quality->setText(tr("Learning from your library…"));
        return;
    }
    const auto pc = [](double v) { return int(std::lround(v * 100)); };
    QString text;
    if (m_tagModel->size() == 0 && wd14On()) {
        text = tr("No tagged library yet: the suggestions come from WD14 alone, not measured on your pictures.");
    } else if (m_trials.isEmpty()) {
        text = tr("Too few tagged pictures to measure how good the guesses are.");
    } else {
        const TagModel::Quality q = TagModel::quality(m_trials, threshold());
        text = tr("Tried on %1 pictures of your library at \"Show from\" %2%: %3% of the shown tags right, "
                  "%4% of their tags found, %5 tags per picture.")
                   .arg(q.pictures)
                   .arg(m_threshold->value())
                   .arg(pc(q.precision))
                   .arg(pc(q.recall))
                   .arg(QLocale().toString(q.perPicture, 'f', 1));
    }
    if (!m_wd14Samples.isEmpty() && wd14On()) {
        // The same pictures guessed three ways, each without itself.
        QVector<TagModel::Trial> library, wd14, both;
        const float characters = m_model->characterThreshold();
        for (int k = 0; k < m_wd14Samples.size(); ++k) {
            const auto &[i, tags] = m_wd14Samples[k];
            const QSet<QString> truth(m_tagModel->usableTags(i).begin(), m_tagModel->usableTags(i).end());
            const TagModel::Guess &g = m_wd14Guesses[k];
            library.append({truth, g.tags});
            wd14.append({truth, TagModel::mix({}, tags, m_tagModel->filter(), characters)});
            both.append({truth, TagModel::mix(g, tags, m_tagModel->filter(), characters)});
        }
        const auto line = [&](const QVector<TagModel::Trial> &t) {
            const TagModel::Quality q = TagModel::quality(t, threshold());
            return tr("%1% right, %2% found").arg(pc(q.precision)).arg(pc(q.recall));
        };
        text += QLatin1Char('\n') + tr("With WD14, on %1 of those pictures: library alone %2 · WD14 alone %3 · together %4.")
                                        .arg(m_wd14Samples.size())
                                        .arg(line(library), line(wd14), line(both));
    }
    m_quality->setText(text);
}

void MainWindow::updateCounts()
{
    int reviewed = 0, written = 0, skipped = 0;
    for (int i = 0; i < m_model->size(); ++i) {
        switch (m_model->item(i).status) {
        case TallyDb::Reviewed: ++reviewed; break;
        case TallyDb::Written: ++written; break;
        case TallyDb::Skipped: ++skipped; break;
        case TallyDb::Copied: ++written; break;
        default: break;
        }
    }
    m_counts->setText(tr("%1 pictures · %2 reviewed, not written · %3 written · %4 skipped")
                          .arg(m_model->size())
                          .arg(reviewed)
                          .arg(written)
                          .arg(skipped));
}

void MainWindow::saveTags()
{
    QList<int> rows;
    int existing = 0;
    for (int i = 0; i < m_model->size(); ++i) {
        const ReviewModel::Item &it = m_model->item(i);
        if (it.status != TallyDb::Reviewed || it.accepted.isEmpty())
            continue;
        rows.append(i);
        if (QFileInfo::exists(Sidecar::pathFor(it.path)))
            ++existing;
    }
    if (rows.isEmpty()) {
        QMessageBox::information(this, tr("Write tags files"),
                                 tr("No reviewed picture with tags waits to be written. Mark pictures done "
                                    "(Done ▶) first."));
        return;
    }
    QString question = tr("Write tags files for %1 reviewed pictures?").arg(rows.size());
    if (existing)
        question += QLatin1Char('\n') + tr("%1 of them have a tags file already: what is in it stays, the new tags are added.").arg(existing);
    if (QMessageBox::question(this, tr("Write tags files"), question) != QMessageBox::Yes)
        return;

    int written = 0, tags = 0;
    QStringList errors;
    for (int row : rows) {
        ReviewModel::Item &it = m_model->item(row);
        const Sidecar::WriteResult r = Sidecar::merge(it.path, ordered(it));
        if (!r.ok) {
            errors.append(QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(it.path), r.error));
            continue;
        }
        ++written;
        tags += r.added;
        it.status = TallyDb::Written;
        store(row);
    }
    updateCounts();
    m_status->setText(tr("Tags files written: %1 (new tags: %2). Now in B.LAIR_QT: Library → \"Import files...\".")
                          .arg(written)
                          .arg(tags));
    if (!errors.isEmpty())
        QMessageBox::warning(this, tr("Write tags files"),
                             tr("Not written:") + QLatin1Char('\n') + errors.mid(0, 20).join(QLatin1Char('\n')));
}

void MainWindow::addToBlairqt()
{
    if (m_busy)
        return;
    QList<int> rows;
    int inLibrary = 0;
    for (int i = 0; i < m_model->size(); ++i) {
        const ReviewModel::Item &it = m_model->item(i);
        if ((it.status != TallyDb::Reviewed && it.status != TallyDb::Written) || it.accepted.isEmpty()
            || !it.error.isEmpty())
            continue;
        // Moving these in would only make a second copy.
        if (it.inLibrary >= 0 || it.guess.duplicateOf >= 0) {
            ++inLibrary;
            continue;
        }
        rows.append(i);
    }
    if (rows.isEmpty()) {
        m_status->setText(inLibrary ? tr("The reviewed pictures are in B.LAIR_QT's library already.")
                                    : tr("No reviewed picture with tags to move. Mark pictures done (Done ▶) first."));
        return;
    }

    // The folder of the last time, else B.LAIR_QT's own: no folder dialog
    // unless asked for. A folder of the last time outside B.LAIR_QT's folder
    // (moved in B.LAIR_QT's settings since) gives way to the new one.
    const QString root = Paths::blairqtDownloadDir();
    const QString canonicalRoot = root.isEmpty() ? QString() : QFileInfo(root).canonicalFilePath();
    const auto inLibraryFolder = [&canonicalRoot](const QString &path) {
        const QString canonical = QFileInfo(path).canonicalFilePath();
        return !canonicalRoot.isEmpty()
               && (Paths::samePath(canonical, canonicalRoot) || Paths::isInside(canonical, canonicalRoot));
    };
    QSettings s;
    QString folder = s.value(QStringLiteral("move/lastFolder")).toString();
    if (folder.isEmpty() || !QFileInfo(folder).isDir() || (!root.isEmpty() && !inLibraryFolder(folder)))
        folder = root;
    const QString here = QFileInfo(m_folder).canonicalFilePath();
    const auto pick = [&] {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr("Folder in B.LAIR_QT's library"),
                                                                 folder.isEmpty() ? QDir::homePath() : folder);
        if (!chosen.isEmpty())
            folder = chosen;
        return !chosen.isEmpty();
    };
    if ((folder.isEmpty() || Paths::samePath(QFileInfo(folder).canonicalFilePath(), here)) && !pick())
        return;

    bool keep = s.value(QStringLiteral("move/keep"), false).toBool();
    // Into B.LAIR_QT's folder, the pictures can go into its library at once,
    // as its own import would index them there.
    const QString libraryDb = Paths::blairqtLibraryInUse();
    bool addToLibrary = false;
    for (;;) {
        const QString canonicalFolder = QFileInfo(folder).canonicalFilePath();
        if (Paths::samePath(canonicalFolder, here)) {
            QMessageBox::information(this, tr("Move to B.LAIR_QT's folder"),
                                     tr("That is the folder under review. Choose a folder of B.LAIR_QT's library."));
            if (!pick())
                return;
            continue;
        }
        const bool insideLibrary = inLibraryFolder(folder);
        QString text = tr("%1 reviewed pictures with their tags into:\n%2")
                           .arg(rows.size())
                           .arg(QDir::toNativeSeparators(folder));
        if (inLibrary)
            text += QStringLiteral("\n\n") + tr("Left here, already in B.LAIR_QT's library: %1.").arg(inLibrary);
        if (!insideLibrary)
            text += QStringLiteral("\n\n") + (root.isEmpty()
                ? tr("B.LAIR_QT's folder is unknown here (no download folder in its settings).")
                : tr("This folder is not inside B.LAIR_QT's folder (%1): its import will copy the pictures there instead of indexing them in place.")
                      .arg(QDir::toNativeSeparators(root)));
        QMessageBox box(QMessageBox::Question, tr("Move to B.LAIR_QT's folder"), text, QMessageBox::NoButton, this);
        box.setInformativeText(tr("Move: the pictures leave this folder (on another disk: copied, checked, the "
                                  "originals to the trash). Copy: the originals stay as they are."));
        QPushButton *move = box.addButton(tr("Move"), QMessageBox::AcceptRole);
        QPushButton *copy = box.addButton(tr("Copy, keep the originals"), QMessageBox::AcceptRole);
        QPushButton *other = box.addButton(tr("Another folder…"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(keep ? copy : move);
        QCheckBox *add = nullptr;
        if (insideLibrary && QFileInfo(libraryDb).isFile()) {
            add = new QCheckBox(tr("Also add them to B.LAIR_QT's library, with their tags (no import needed)"));
            add->setChecked(s.value(QStringLiteral("move/addToLibrary"), true).toBool());
            box.setCheckBox(add);   // the box owns it
        }
        box.exec();
        addToLibrary = add && add->isChecked();
        if (add && box.clickedButton() != other)
            s.setValue(QStringLiteral("move/addToLibrary"), add->isChecked());
        if (box.clickedButton() == other) {
            pick();
            continue;
        }
        if (box.clickedButton() != move && box.clickedButton() != copy)
            return;
        keep = box.clickedButton() == copy;
        break;
    }
    s.setValue(QStringLiteral("move/lastFolder"), folder);
    s.setValue(QStringLiteral("move/keep"), keep);

    std::unique_ptr<BlairqtLibrary> library;
    if (addToLibrary) {
        library = std::make_unique<BlairqtLibrary>(libraryDb);
        if (!library->isOpen()) {
            QMessageBox::warning(this, tr("Move to B.LAIR_QT's folder"),
                                 tr("B.LAIR_QT's library cannot be written to: %1\n\nNothing was moved. Without "
                                    "\"Also add them to B.LAIR_QT's library\" the pictures can still be moved, for "
                                    "its \"Import files...\".")
                                     .arg(library->error()));
            return;
        }
    }

    int done = 0, left = 0;
    int added = 0, tagsAdded = 0, already = 0;
    QStringList errors, notAdded;
    for (auto it = rows.crbegin(); it != rows.crend(); ++it) {
        const int row = *it;
        const ReviewModel::Item &item = m_model->item(row);
        const Mover::Result r = Mover::move(item.path, folder, ordered(item), keep ? Mover::Mode::Copy : Mover::Mode::Move);
        if (!r.ok) {
            errors.append(QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(item.path), r.error));
            continue;
        }
        ++done;
        const QFileInfo fi(r.newPath);
        if (library) {
            // Written from B.LAIR_QT's download folder as its settings have
            // it, not through symbolic links: B.LAIR_QT finds a folder's
            // files by that.
            const QString indexed = BlairqtLibrary::pathUnder(root, r.newPath);
            QString why;
            switch (library->add(indexed, &why)) {
            case BlairqtLibrary::Outcome::Added: ++added; break;
            case BlairqtLibrary::Outcome::TagsAdded: ++tagsAdded; break;
            case BlairqtLibrary::Outcome::AlreadyThere: ++already; break;
            case BlairqtLibrary::Outcome::Failed:
                notAdded.append(QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(indexed), why));
                break;
            }
        }
        if (keep) {
            m_db->copied(item.path, r.newPath, fi.size(), fi.lastModified().toMSecsSinceEpoch());
            m_model->item(row).status = TallyDb::Copied;
            store(row);
            continue;
        }
        if (r.originalLeft) {
            ++left;
            m_model->item(row).status = TallyDb::Copied;
            store(row);
            continue;
        }
        m_db->moved(item.path, r.newPath, fi.size(), fi.lastModified().toMSecsSinceEpoch());
        m_model->learntMoved(item.path, r.newPath);
        m_model->remove(row);
    }
    updateCounts();
    showCurrent();

    const QString moved = (keep ? tr("Copied into %1: %2.") : tr("Moved into %1: %2."))
                              .arg(QDir::toNativeSeparators(folder))
                              .arg(done);
    if (library) {
        QString text = moved + QLatin1Char(' ') + tr("Added to B.LAIR_QT's library: %1.").arg(added);
        if (tagsAdded)
            text += QLatin1Char(' ') + tr("New tags for pictures it had: %1.").arg(tagsAdded);
        if (already)
            text += QLatin1Char(' ') + tr("In it already: %1.").arg(already);
        text += QLatin1Char(' ') + tr("A running B.LAIR_QT shows them after its next search in the Library tab.");
        m_status->setText(text);
    } else {
        m_status->setText(moved + QLatin1Char(' ')
                          + tr("Now in B.LAIR_QT: Library → \"Import files...\" and choose them there; "
                               "they are indexed in place, with their tags."));
    }
    if (left || !errors.isEmpty() || !notAdded.isEmpty()) {
        QString report;
        if (left)
            report += tr("Copied, but the original could not go to the trash, so it is still here: %1.").arg(left);
        if (!errors.isEmpty())
            report += (report.isEmpty() ? QString() : QStringLiteral("\n\n")) + tr("Not moved:") + QLatin1Char('\n')
                      + errors.mid(0, 20).join(QLatin1Char('\n'));
        if (!notAdded.isEmpty())
            report += (report.isEmpty() ? QString() : QStringLiteral("\n\n"))
                      + tr("Moved, but not added to B.LAIR_QT's library (its \"Import files...\" can still do it):")
                      + QLatin1Char('\n') + notAdded.mid(0, 20).join(QLatin1Char('\n'));
        QMessageBox::warning(this, tr("Move to B.LAIR_QT's folder"), report);
    }
}

bool MainWindow::wd14On() const
{
    return QSettings().value(QStringLiteral("wd14/on"), false).toBool() && !Paths::wd14Model().isEmpty()
           && !Paths::wd14Labels().isEmpty();
}

void MainWindow::sendWd14ToEngine()
{
    const QString model = wd14On() ? Paths::wd14Model() : QString();
    const QString labels = wd14On() ? Paths::wd14Labels() : QString();
    QMetaObject::invokeMethod(m_engine, [engine = m_engine, model, labels] { engine->setWd14(model, labels); },
                              Qt::QueuedConnection);
}

namespace {

// The WD14 add-on's files: SmilingWolf's wd-vit-tagger-v3 at a fixed commit,
// with the SHA-256 of each (from Hugging Face's own listing, and checked).
const QString kWd14Base = QStringLiteral(
    "https://huggingface.co/SmilingWolf/wd-vit-tagger-v3/resolve/7f6b584d0bd3f55c4531f14ba3d4761b2bccdc0f/");
const QByteArray kWd14ModelSha = "35f23693620b668f4d53fd3c62bf65e40af739bc52c7eb0fbc49258b58d065b6";
const QByteArray kWd14LabelsSha = "298633d94d0031d2081c0893f29c82eab7f0df00b08483ba8f29d1e979441217";

QString wd14Notice()
{
    return MainWindow::tr(
        "<p>The add-on is <b>wd-vit-tagger-v3</b> by SmilingWolf, under the Apache-2.0 licence, trained on "
        "Danbooru's pictures. It knows Danbooru's tags (about 8,100 for what is drawn and 2,750 characters), "
        "not your own ones, and drawings rather than photographs. TALLY does not contain it: it downloads it "
        "(379 MB) from Hugging Face, a fixed version, and checks its SHA-256. It runs only here, on your "
        "pictures.</p>");
}

} // namespace

void MainWindow::editWd14()
{
    if (m_busy || m_download)
        return;
    const bool have = !Paths::wd14Model().isEmpty() && !Paths::wd14Labels().isEmpty();
    const bool on = wd14On();
    QMessageBox box(this);
    box.setWindowTitle(tr("WD14 add-on"));
    box.setTextFormat(Qt::RichText);
    box.setText(tr("<p>TALLY learns tags from your library. The WD14 add-on also suggests Danbooru's tags for "
                   "what it sees in a picture, with no library needed: a start when your library is small or "
                   "empty, and tags your library has never seen.</p>"
                   "<p>%1 the model (379 MB)</p><p>The add-on is <b>%2</b>.</p>")
                    .arg(have ? QStringLiteral("✔") : QStringLiteral("✘"), on ? tr("on") : tr("off")));
    box.setInformativeText(wd14Notice());
    QPushButton *turnOn = on ? nullptr : box.addButton(tr("Turn on"), QMessageBox::AcceptRole);
    QPushButton *turnOff = on ? box.addButton(tr("Turn off"), QMessageBox::DestructiveRole) : nullptr;
    QPushButton *remove = have ? box.addButton(tr("Remove its files"), QMessageBox::DestructiveRole) : nullptr;
    box.addButton(QMessageBox::Close);
    box.exec();

    QSettings s;
    if (turnOn && box.clickedButton() == turnOn) {
        if (!have) {
            downloadWd14();   // turns it on once the files are there
            return;
        }
        s.setValue(QStringLiteral("wd14/on"), true);
        m_rescanAfterLearning = true;
        startLearning();
    } else if (turnOff && box.clickedButton() == turnOff) {
        s.setValue(QStringLiteral("wd14/on"), false);
        stopWd14InBackground();
        sendWd14ToEngine();
        m_model->dropWd14();
        m_wd14Samples.clear();
        updateQuality();
        showCurrent();
        m_status->setText(tr("The WD14 add-on is off; the suggestions come from your library."));
    } else if (remove && box.clickedButton() == remove) {
        if (QMessageBox::question(this, tr("WD14 add-on"),
                                  tr("Delete the WD14 model from %1? It can be downloaded again.")
                                      .arg(QDir::toNativeSeparators(QFileInfo(Paths::wd14Model()).absolutePath())))
            != QMessageBox::Yes)
            return;
        s.setValue(QStringLiteral("wd14/on"), false);
        stopWd14InBackground();
        QFile::remove(Paths::wd14Model());
        QFile::remove(Paths::wd14Labels());
        sendWd14ToEngine();
        m_model->dropWd14();
        m_wd14Samples.clear();
        updateQuality();
        showCurrent();
        m_status->setText(tr("The WD14 add-on's files are deleted."));
    }
}

bool MainWindow::downloadWd14()
{
    const QString dir = Paths::clipModelHome();
    QMessageBox ask(QMessageBox::Question, tr("Download WD14?"),
                    wd14Notice() + tr("<p>Download 379 MB into %1 now?</p>").arg(QDir::toNativeSeparators(dir)),
                    QMessageBox::Yes | QMessageBox::No, this);
    ask.setTextFormat(Qt::RichText);
    if (ask.exec() != QMessageBox::Yes)
        return false;
    download(tr("WD14"),
             {{QUrl(kWd14Base + QStringLiteral("model.onnx")),
               dir + QLatin1Char('/') + QString::fromLatin1(Paths::kWd14ModelFile), kWd14ModelSha},
              {QUrl(kWd14Base + QStringLiteral("selected_tags.csv")),
               dir + QLatin1Char('/') + QString::fromLatin1(Paths::kWd14LabelsFile), kWd14LabelsSha}},
             [this] {
                 QSettings().setValue(QStringLiteral("wd14/on"), true);
                 m_status->setText(tr("WD14 is downloaded and on."));
                 m_rescanAfterLearning = true;
                 startLearning();
             });
    return true;
}

namespace {

// TALLY's CLIP model: OpenAI's ViT-B/32 image half, made into ONNX by
// tools/export_clip_onnx.py and attached to TALLY's 0.2.0 release.
const QString kClipUrl = QStringLiteral(
    "https://github.com/Voyd0Molnar/tally/releases/download/v0.2.0/clip-vit-b32-visual.onnx");
const QByteArray kClipSha = "3e276806957d6d912cb8464139550962997df1df9ece6dea0ab17e9d4bfed048";

} // namespace

void MainWindow::downloadClip()
{
    const QString dir = Paths::clipModelHome();
    QMessageBox ask(QMessageBox::Question, tr("Download the CLIP model?"),
                    tr("<p>TALLY compares pictures with <b>CLIP ViT-B/32</b> by OpenAI, under the MIT licence. "
                       "TALLY does not contain it: it downloads it once (335 MB) from TALLY's release on GitHub, "
                       "where it is OpenAI's weights made into the format TALLY runs, and checks its SHA-256.</p>"
                       "<p>According to its <a href=\"https://github.com/openai/CLIP/blob/main/model-card.md\">model "
                       "card</a>, CLIP is a research model, tested mostly on photographs, so it can be wrong about "
                       "drawings. TALLY uses it only here, to compare your pictures.</p>"
                       "<p>Download it into %1 now?</p>")
                        .arg(QDir::toNativeSeparators(dir)),
                    QMessageBox::Yes | QMessageBox::No, this);
    ask.setTextFormat(Qt::RichText);
    if (ask.exec() != QMessageBox::Yes) {
        m_status->setText(tr("TALLY needs the CLIP model to compare pictures: Learn again (F5) asks once more."));
        return;
    }
    download(tr("CLIP"), {{QUrl(kClipUrl), dir + QLatin1Char('/') + QString::fromLatin1(Paths::kClipModelFile), kClipSha}},
             [this] {
                 const QString model = Paths::clipModel();
                 QMetaObject::invokeMethod(m_engine, [engine = m_engine, model] { engine->setClipModel(model); },
                                           Qt::QueuedConnection);
                 startLearning();
             });
}

void MainWindow::download(const QString &what, QVector<Download::File> files, std::function<void()> done)
{
    auto *job = new Download(std::move(files), this);
    m_download = job;
    setBusy(true);
    disconnect(m_stop, nullptr, this, nullptr);
    connect(m_stop, &QPushButton::clicked, job, &Download::cancel);
    connect(job, &Download::progress, this, [this, what](qint64 got, qint64 total, int, int) {
        m_status->setText(tr("Downloading %1: %2 of %3 MB").arg(what).arg(got >> 20).arg(total > 0 ? total >> 20 : 0));
        m_progress->setRange(0, total > 0 ? 1000 : 0);
        if (total > 0)
            m_progress->setValue(int(got * 1000 / total));
    });
    connect(job, &Download::finished, this, [this, job, what, done](bool ok, const QString &error) {
        job->deleteLater();
        m_download = nullptr;
        disconnect(m_stop, nullptr, nullptr, nullptr);
        connect(m_stop, &QPushButton::clicked, this, [this] { m_engine->cancel(); });
        setBusy(false);
        if (!ok) {
            m_status->setText(tr("%1 was not downloaded: %2").arg(what, error));
            return;
        }
        done();
    });
    job->start();
}

void MainWindow::offerSupportSoon()
{
    // Once the window is up and has had a moment.
    if (Support::countStartAndAsk())
        QTimer::singleShot(4000, this, &MainWindow::offerSupport);
}

void MainWindow::offerSupport()
{
    QMessageBox box(QMessageBox::NoIcon, tr("Support TALLY"),
                    tr("TALLY is free and made after hours. If you like it, you can buy its author a coffee."),
                    QMessageBox::NoButton, this);
    box.setIconPixmap(windowIcon().pixmap(64, 64));
    QPushButton *sure = box.addButton(tr("Sure"), QMessageBox::AcceptRole);
    QPushButton *later = box.addButton(tr("Later"), QMessageBox::RejectRole);
    QPushButton *never = box.addButton(tr("Never"), QMessageBox::DestructiveRole);
    box.setDefaultButton(sure);
    box.setEscapeButton(later);
    box.exec();
    const Support::Answer answer = box.clickedButton() == sure    ? Support::Answer::Sure
                                   : box.clickedButton() == never ? Support::Answer::Never
                                                                  : Support::Answer::Later;
    Support::answer(answer);
    if (answer == Support::Answer::Sure)
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(Support::kUrl)));
}
