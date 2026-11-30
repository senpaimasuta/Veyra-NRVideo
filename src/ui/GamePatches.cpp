// SPDX-License-Identifier: GPL-3.0-only
#include "GamePatches.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QVariantMap>
#include <algorithm>
#include <array>

namespace veyra::ui {
namespace {

constexpr qint64 maxDownloadBytes = 96ll * 1024 * 1024;
const char* const settingKey = "gamePatch";
const char* const sourceBase = "https://gitlab.com/sefflex/GameTranslator/-/raw/main/yamalar/";

struct CatalogEntry {
    const char* id;
    const char* title;
    int lines;
    double megabytes;
};
// GameTranslator's yamalar/ catalogue (README, 2026-11-30).
constexpr std::array<CatalogEntry, 12> knownPacks{{
    {"gta-v", "Grand Theft Auto V", 190566, 17.2},
    {"red-dead-redemption-2", "Red Dead Redemption 2", 195430, 16.7},
    {"elden-ring", "Elden Ring + Shadow of the Erdtree", 37951, 4.0},
    {"call-of-duty-modern-warfare-2019", "Call of Duty: Modern Warfare (2019)", 51147, 4.8},
    {"assassins-creed-shadows", "Assassin's Creed Shadows", 39615, 6.7},
    {"final-fantasy-vii-rebirth", "Final Fantasy VII Rebirth", 33238, 3.9},
    {"final-fantasy-vii-remake", "Final Fantasy VII Remake", 5758, 0.8},
    {"watch-dogs", "Watch Dogs", 25768, 3.1},
    {"death-stranding-2", "Death Stranding 2: On the Beach", 23132, 5.0},
    {"death-stranding-directors-cut", "Death Stranding Director's Cut", 1334, 0.8},
    {"mafia-the-old-country", "Mafia: The Old Country", 18064, 2.5},
    {"marvels-spider-man-2", "Marvel's Spider-Man 2", 2349, 0.4},
}};

const CatalogEntry* catalogEntry(const QString& id) {
    for (const auto& entry : knownPacks)
        if (id == QLatin1String(entry.id)) return &entry;
    return nullptr;
}

} // namespace

GamePatches::GamePatches(const QString& dataDirectory, QSettings& settings, QObject* parent)
    : QObject(parent), directory_(QDir(dataDirectory).filePath(QStringLiteral("yamalar"))), settings_(settings) {
    mode_ = settings_.value(QLatin1String(settingKey), QStringLiteral("auto")).toString();
    if (mode_.isEmpty()) mode_ = QStringLiteral("auto");
    network_.setTransferTimeout(30000);
    reload();
}

GamePatches::~GamePatches() {
    if (reply_) reply_->abort();
    if (loader_.joinable()) loader_.join();
}

void GamePatches::setStatus(QString value) {
    if (status_ == value) return;
    status_ = std::move(value);
    emit changed();
}

bool GamePatches::installed(const QString& id) const {
    if (library_)
        for (const auto& pack : library_->packs())
            if (pack.id == id) return true;
    return false;
}

void GamePatches::applyLimit() {
    if (!library_) return;
    const bool specific = mode_ != QLatin1String("auto") && mode_ != QLatin1String("off");
    library_->limitTo(specific ? mode_ : QString());
}

void GamePatches::setMode(const QString& value) {
    const QString mode = value.isEmpty() ? QStringLiteral("auto") : value;
    if (mode == mode_) return;
    mode_ = mode;
    settings_.setValue(QLatin1String(settingKey), mode_);
    lastMiss_.clear();
    applyLimit();
    emit changed();
}

QVariantList GamePatches::options() const {
    QVariantList out{
        QVariantMap{{"id", QStringLiteral("off")}, {"label", tr("关闭", "off")}},
        QVariantMap{{"id", QStringLiteral("auto")}, {"label", tr("自动（全部已安装的补丁）")}},
    };
    if (library_)
        for (const auto& pack : library_->packs())
            out << QVariantMap{{"id", pack.id}, {"label", pack.title}};
    // A picked game whose pack was removed stays visible so the choice is not lost silently.
    if (mode_ != QLatin1String("auto") && mode_ != QLatin1String("off") && !installed(mode_)) {
        const auto* known = catalogEntry(mode_);
        out << QVariantMap{{"id", mode_}, {"label", tr("%1（未安装）").arg(known ? QString::fromUtf8(known->title) : mode_)}};
    }
    return out;
}

QVariantList GamePatches::catalog() const {
    QVariantList out;
    for (const auto& entry : knownPacks) {
        const QString id = QString::fromLatin1(entry.id);
        int lines = entry.lines;
        if (library_)
            for (const auto& pack : library_->packs())
                if (pack.id == id) lines = int(pack.entries.size());
        out << QVariantMap{{"id", id}, {"title", QString::fromUtf8(entry.title)}, {"lines", lines},
                           {"megabytes", entry.megabytes}, {"installed", installed(id)},
                           {"downloading", reply_ && downloadId_ == id},
                           {"progress", reply_ && downloadId_ == id ? progress_ : 0.0}};
    }
    // Packs the user dropped into the folder by hand.
    if (library_)
        for (const auto& pack : library_->packs())
            if (!catalogEntry(pack.id))
                out << QVariantMap{{"id", pack.id}, {"title", pack.title}, {"lines", int(pack.entries.size())},
                                   {"megabytes", 0.0}, {"installed", true}, {"downloading", false}, {"progress", 0.0}};
    return out;
}

std::optional<GamePatchLibrary::Match> GamePatches::match(const QString& text) {
    if (mode_ == QLatin1String("off") || !library_ || library_->empty()) return std::nullopt;
    // The speech queue asks again for the same line while it waits; a miss stays a miss.
    if (text == lastMiss_) return std::nullopt;
    auto found = library_->match(text);
    if (!found) lastMiss_ = text;
    if (found) {
        ++hits_;
        emit hitsChanged();
    }
    return found;
}

void GamePatches::reload() {
    if (loading_) {
        reloadAgain_ = true;
        return;
    }
    startLoad({}, {});
}

void GamePatches::startLoad(QString part, QString target) {
    if (loader_.joinable()) loader_.join();
    loading_ = true;
    reloadAgain_ = false;
    emit changed();
    loader_ = std::thread([this, directory = directory_, part = std::move(part), target = std::move(target)] {
        QString error;
        if (!part.isEmpty()) {
            // A download becomes a pack only if it reads as one.
            if (GamePatchLibrary::readPack(part, &error)) {
                QFile::remove(target);
                if (!QFile::rename(part, target)) error = QStringLiteral("rename failed");
            }
            if (!error.isEmpty()) QFile::remove(part);
        }
        auto library = std::make_shared<GamePatchLibrary>(GamePatchLibrary::loadDirectory(directory));
        QMetaObject::invokeMethod(this, [this, library = std::move(library), error] { finishLoad(library, error); },
                                  Qt::QueuedConnection);
    });
}

void GamePatches::finishLoad(std::shared_ptr<GamePatchLibrary> library, QString error) {
    if (loader_.joinable()) loader_.join();
    loading_ = false;
    library_ = std::move(library);
    lastMiss_.clear();
    applyLimit();
    if (!error.isEmpty()) setStatus(tr("补丁文件无效：%1").arg(error));
    else if (!reply_) setStatus(library_->empty() ? tr("尚未安装游戏补丁") : tr("已安装 %1 个游戏补丁").arg(int(library_->packs().size())));
    emit changed();
    if (reloadAgain_) reload();
}

void GamePatches::download(const QString& id) {
    if (reply_ || loading_ || !catalogEntry(id)) return;
    if (!QDir().mkpath(directory_)) {
        setStatus(tr("无法创建补丁目录"));
        return;
    }
    part_ = std::make_unique<QSaveFile>(QDir(directory_).filePath(id + QStringLiteral(".json.part")));
    part_->setDirectWriteFallback(true);
    if (!part_->open(QIODevice::WriteOnly)) {
        part_.reset();
        setStatus(tr("无法写入补丁目录"));
        return;
    }
    downloadId_ = id;
    progress_ = 0;
    QNetworkRequest request(QUrl(QString::fromLatin1(sourceBase) + id + QStringLiteral(".json")));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    reply_ = network_.get(request);
    connect(reply_, &QNetworkReply::readyRead, this, [this, reply = reply_.data()] {
        if (!part_) return;
        if (part_->size() + reply->bytesAvailable() > maxDownloadBytes) { reply->abort(); return; }
        part_->write(reply->readAll());
    });
    connect(reply_, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        const auto* entry = catalogEntry(downloadId_);
        const double expected = total > 0 ? double(total) : entry ? entry->megabytes * 1e6 : 0.0;
        progress_ = expected > 0 ? std::min(1.0, double(received) / expected) : 0.0;
        emit changed();
    });
    connect(reply_, &QNetworkReply::finished, this, [this, reply = reply_.data()] { finishDownload(reply); });
    setStatus(tr("正在下载 %1…").arg(QString::fromUtf8(catalogEntry(id)->title)));
}

void GamePatches::finishDownload(QNetworkReply* reply) {
    reply->deleteLater();
    if (reply != reply_) return;
    reply_ = nullptr;
    const auto id = std::exchange(downloadId_, {});
    auto part = std::move(part_);
    if (!part) return;
    const bool ok = reply->error() == QNetworkReply::NoError;
    if (ok) part->write(reply->readAll());
    if (!ok || !part->commit()) {
        part->cancelWriting();
        QFile::remove(QDir(directory_).filePath(id + QStringLiteral(".json.part")));
        setStatus(reply->error() == QNetworkReply::OperationCanceledError ? tr("已取消下载")
                  : tr("补丁下载失败：%1").arg(reply->errorString()));
        emit changed();
        return;
    }
    const QDir dir(directory_);
    setStatus(tr("正在检查补丁…"));
    startLoad(dir.filePath(id + QStringLiteral(".json.part")), dir.filePath(id + QStringLiteral(".json")));
}

void GamePatches::cancelDownload() {
    if (reply_) reply_->abort();
}

void GamePatches::remove(const QString& id) {
    if (busy() || id.isEmpty()) return;
    if (library_)
        for (const auto& pack : library_->packs())
            if (pack.id == id) QFile::remove(pack.file);
    QFile::remove(QDir(directory_).filePath(id + QStringLiteral(".json")));
    reload();
}

bool GamePatches::openDirectory() const {
    return QDir().mkpath(directory_) && QDesktopServices::openUrl(QUrl::fromLocalFile(directory_));
}

} // namespace veyra::ui
