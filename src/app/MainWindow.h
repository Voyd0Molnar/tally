// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "Engine.h"
#include "Download.h"
#include "ReviewModel.h"

#include <QCache>
#include <QMainWindow>

class QAction;
class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPushButton;
class QSlider;
class QThread;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    // At a start: asks for support when it is time (Support::countStartAndAsk).
    void offerSupportSoon();
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void buildUi();
    void startLearning();
    void openFolder(const QString &folder);
    void chooseFolder();
    void openSettings();
    void openTagQuality();
    void saveTags();
    void addToBlairqt();
    void editWd14();
    bool downloadWd14();
    // Asks, then downloads TALLY's CLIP model (from TALLY's own release).
    void downloadClip();
    // Downloads these files with progress and Stop; `done` runs once they
    // are all there and checked.
    void download(const QString &what, QVector<Download::File> files, std::function<void()> done);
    void offerSupport();
    bool wd14On() const;
    void sendWd14ToEngine();
    // The add-on turned off: WD14 at work in the background stops.
    void stopWd14InBackground();
    // WD14's look at the folder, interrupted by learning, taken up again.
    void resumeWd14();

    void onLearnt(std::shared_ptr<const TagModel> model, const QVector<TagModel::Trial> &trials,
                  const Engine::LearnReport &report);
    void onScanned(const QVector<Engine::Scanned> &batch);
    void onProgress(const QString &what, int done, int total);
    void onFailed(const QString &message);
    void setBusy(bool busy);
    // A job for the engine (learning, a folder): counted, so that the end of
    // one does not end the wait for the next.
    void queued();
    bool jobDone();
    void onWd14Ready(const QVector<QPair<QString, QVector<Wd14Tag>>> &tags);

    void showCurrent();
    void showPreview();
    void fillTags();
    void fillNeighbours();
    void updateQuality();
    void updateCounts();
    void onTagChanged(QListWidgetItem *item);
    void onTagSelected();
    void addTag();
    void markDone();
    void markSkipped();
    void acceptConfidentForSelected();
    void step(int delta);
    void store(int row);

    int currentRow() const;
    QList<int> selectedRows() const;
    float threshold() const;
    float confident() const;
    QPixmap libraryThumb(const QString &path);

    QThread *m_thread = nullptr;
    Engine *m_engine = nullptr;
    std::unique_ptr<TallyDb> m_db;
    ReviewModel *m_model = nullptr;
    std::shared_ptr<const TagModel> m_tagModel;
    QVector<TagModel::Trial> m_trials;
    QVector<QPair<int, QVector<Wd14Tag>>> m_wd14Samples;
    QVector<TagModel::Guess> m_wd14Guesses;   // the library's for the same pictures
    bool m_rescanAfterLearning = false;
    Download *m_download = nullptr;
    QString m_folder;
    bool m_busy = false;
    bool m_background = false;   // WD14 still at work, the pictures are there
    bool m_wd14Interrupted = false;   // ...and a new job stopped it before the end
    bool m_quietStop = false;    // stopped by turning WD14 off: no "Stopped." then
    int m_pending = 0;
    bool m_filling = false;
    QCache<QString, QPixmap> m_thumbs{300};

    QAction *m_openAction = nullptr;
    QAction *m_learnAction = nullptr;
    QAction *m_saveAction = nullptr;
    QAction *m_moveAction = nullptr;
    QAction *m_wd14Action = nullptr;
    QSlider *m_threshold = nullptr;
    QSlider *m_confident = nullptr;
    QLabel *m_thresholdLabel = nullptr;
    QLabel *m_confidentLabel = nullptr;
    QLabel *m_quality = nullptr;
    QPushButton *m_tagQuality = nullptr;
    QListView *m_grid = nullptr;
    QLabel *m_preview = nullptr;
    QLabel *m_fileLabel = nullptr;
    QLabel *m_warning = nullptr;
    QListWidget *m_tags = nullptr;
    QLineEdit *m_addTag = nullptr;
    QListWidget *m_neighbours = nullptr;
    QPushButton *m_doneButton = nullptr;
    QPushButton *m_skipButton = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_counts = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_stop = nullptr;
};
