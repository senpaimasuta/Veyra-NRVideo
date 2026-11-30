// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Live-translation front end for ready-made game patches (GamePatchLibrary): the installed
// packs in <data>/yamalar, the user's choice of game, and downloads of the community packs that
// GameTranslator publishes (gitlab.com/sefflex/GameTranslator, yamalar/). Packs are Turkish, so
// LiveTranslation asks only while the target language is Turkish.

#include "GamePatchLibrary.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QSaveFile>
#include <QVariantList>
#include <memory>
#include <optional>
#include <thread>

class QSettings;

namespace veyra::ui {

class GamePatches final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(QVariantList options READ options NOTIFY changed)
    Q_PROPERTY(QVariantList catalog READ catalog NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString directory READ directory CONSTANT)
    Q_PROPERTY(int installedCount READ installedCount NOTIFY changed)
    Q_PROPERTY(int hits READ hits NOTIFY hitsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
public:
    GamePatches(const QString& dataDirectory, QSettings& settings, QObject* parent = nullptr);
    ~GamePatches() override;

    QString mode() const { return mode_; }
    void setMode(const QString& value);
    QVariantList options() const;
    QVariantList catalog() const;
    QString status() const { return status_; }
    QString directory() const { return directory_; }
    int installedCount() const { return library_ ? int(library_->packs().size()) : 0; }
    int hits() const { return hits_; }
    bool busy() const { return loading_ || reply_; }

    // Translation of an English subtitle from the installed packs (UI thread).
    std::optional<GamePatchLibrary::Match> match(const QString& text);

    Q_INVOKABLE void download(const QString& id);
    Q_INVOKABLE void cancelDownload();
    Q_INVOKABLE void remove(const QString& id);
    Q_INVOKABLE bool openDirectory() const;
    Q_INVOKABLE void reload();
signals:
    void changed();
    void hitsChanged();
private:
    void startLoad(QString part, QString target);
    void finishLoad(std::shared_ptr<GamePatchLibrary> library, QString error);
    void finishDownload(QNetworkReply* reply);
    void setStatus(QString value);
    void applyLimit();
    bool installed(const QString& id) const;

    QString directory_;
    QSettings& settings_;
    QString mode_;
    QString status_;
    std::shared_ptr<GamePatchLibrary> library_;
    std::thread loader_;
    bool loading_ = false;
    bool reloadAgain_ = false;
    int hits_ = 0;
    QString lastMiss_;

    QNetworkAccessManager network_;
    QPointer<QNetworkReply> reply_;
    std::unique_ptr<QSaveFile> part_;
    QString downloadId_;
    double progress_ = 0;
};

} // namespace veyra::ui
