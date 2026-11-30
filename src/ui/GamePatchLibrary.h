// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Ready-made game subtitle patches ("hazır oyun yamaları") in the pack format used by
// GameTranslator (gitlab.com/sefflex/GameTranslator) and CouchSubs. A pack maps the key of an
// English line to its translation; the English text itself is not stored:
//   {"format":2,"id":…,"title":…,"entries":{key: text},"segments":{key: text},"fuzzy":{…}}
// or a bare {key: text} object. key = first 8 bytes (16 lowercase hex digits) of
// SHA-256(canon(line)), where canon() is described in the .cpp file. This is an independent
// implementation of that published format; the optional "fuzzy" signatures are not used.

#include <QHash>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <optional>
#include <vector>

namespace veyra::ui {

class GamePatchLibrary {
public:
    struct Pack {
        QString id;
        QString title;
        QString file;
        QHash<quint64, QString> entries;  // whole subtitle lines
        QHash<quint64, QString> segments; // parts and sentences of multi-sentence lines
        std::vector<quint64> keys;        // entries + segments, sorted
        bool contains(quint64 key) const;
    };
    struct Match {
        QString text;
        QString packId;
        bool corrected = false; // found only after an OCR correction
    };

    static QString canon(const QString& text);
    static std::optional<quint64> canonNumber(const QString& canon);
    static std::optional<quint64> key(const QString& text) { return canonNumber(canon(text)); }
    static QString stripTags(const QString& text, const QString& replacement);

    // Parses one pack file; std::nullopt for unreadable, unsupported or empty files.
    static std::optional<Pack> readPack(const QString& path, QString* error = nullptr);
    // Every *.json pack in the directory, by file name; a later file with the same id replaces an earlier one.
    static GamePatchLibrary loadDirectory(const QString& directory);

    void addPack(Pack pack);
    const std::vector<Pack>& packs() const { return packs_; }
    bool empty() const { return packs_.empty(); }

    // Restricts lookups to one pack id (the game the user picked); empty = every pack.
    void limitTo(const QString& packId);
    // Translation for an English subtitle text, or std::nullopt. Exact keys first (whole text,
    // speaker label removed, line by line, sentence by sentence); then single OCR corrections in
    // the pack that matched last, so a misread letter cannot pull a line from another game.
    std::optional<Match> match(const QString& text);

private:
    struct Found {
        QString text;
        int pack = -1;
    };
    std::optional<Found> exact(quint64 key) const;
    std::optional<QString> find(const QString& line, bool allowCorrection, bool* corrected);
    std::optional<QString> corrected(const QString& line, int pack) const;
    std::optional<QString> single(const QString& line, bool allowCorrection, bool* corrected);
    std::optional<QString> phase(const QString& text, bool allowCorrection, bool* corrected);
    bool allowed(int pack) const { return limit_ < 0 || pack == limit_; }

    std::vector<Pack> packs_;
    QString limitId_;
    int limit_ = -1;
    int scope_ = -1;     // pack of the last exact match
    int lastPack_ = -1;  // pack of the last answer
};

} // namespace veyra::ui
