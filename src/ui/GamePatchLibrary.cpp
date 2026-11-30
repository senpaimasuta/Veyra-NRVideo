// SPDX-License-Identifier: GPL-3.0-only
#include "GamePatchLibrary.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <array>
#include <utility>

namespace veyra::ui {
namespace {

constexpr qint64 maxPackBytes = 128ll * 1024 * 1024;
constexpr int maxTagLength = 40;
constexpr int maxCorrectionLength = 200; // canon characters; longer lines are not edit-searched

bool keptCategory(QChar::Category c) {
    switch (c) {
    case QChar::Letter_Uppercase: case QChar::Letter_Lowercase: case QChar::Letter_Titlecase:
    case QChar::Letter_Modifier: case QChar::Letter_Other:
    case QChar::Number_DecimalDigit: case QChar::Number_Letter: case QChar::Number_Other:
        return true;
    default:
        return false;
    }
}

bool markCategory(QChar::Category c) {
    return c == QChar::Mark_NonSpacing || c == QChar::Mark_SpacingCombining || c == QChar::Mark_Enclosing;
}

// Turkish-only letters: such a line is already Turkish (a PS5 menu, a translated sign) and
// must not be looked up; the pack keys are English.
bool looksTurkish(const QString& text) {
    static const QString letters = QStringLiteral(u"ğĞşŞıİ");
    return std::ranges::any_of(text, [](QChar c) { return letters.contains(c); });
}

QStringList numbers(const QString& text) {
    QStringList out;
    QString current;
    for (const QChar c : text) {
        if (c >= u'0' && c <= u'9') { current += c; continue; }
        if (!current.isEmpty()) out << std::exchange(current, {});
    }
    if (!current.isEmpty()) out << current;
    return out;
}

// A corrected match may only bring numbers that the read line has ("3 Members" must not
// become the pack's "5 Members").
bool keepsNumbers(const QString& source, const QString& translation) {
    const auto known = numbers(source);
    const auto found = numbers(translation);
    return std::ranges::all_of(found, [&](const QString& n) { return known.contains(n); });
}

QHash<quint64, QString> readMap(const QJsonObject& object, std::vector<quint64>& keys) {
    QHash<quint64, QString> map;
    map.reserve(object.size());
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (it.key().size() != 16 || !it.value().isString()) continue;
        bool ok = false;
        const quint64 number = it.key().toULongLong(&ok, 16);
        if (!ok) continue;
        keys.push_back(number);
        QString text = it.value().toString();
        if (text.contains(u'<')) text = GamePatchLibrary::stripTags(text, {}).simplified();
        else text = text.trimmed();
        if (!text.isEmpty()) map.insert(number, std::move(text));
    }
    return map;
}

} // namespace

bool GamePatchLibrary::Pack::contains(quint64 key) const {
    return std::ranges::binary_search(keys, key);
}

QString GamePatchLibrary::stripTags(const QString& text, const QString& replacement) {
    if (!text.contains(u'<')) return text;
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size();) {
        if (text[i] == u'<') {
            qsizetype end = i + 1;
            while (end < text.size() && end - i - 1 <= maxTagLength && text[end] != u'<' && text[end] != u'>') ++end;
            if (end < text.size() && text[end] == u'>' && end - i - 1 <= maxTagLength) {
                out += replacement;
                i = end + 1;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

// 1. tags become spaces, 2. NFKC, 3. lower case, 4. NFD and every mark dropped,
// 5. everything but letters and numbers becomes a gap, 6. gaps are single spaces, no edges.
QString GamePatchLibrary::canon(const QString& text) {
    const QString lowered = stripTags(text, QStringLiteral(" "))
        .normalized(QString::NormalizationForm_KC).toLower()
        .normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(lowered.size());
    bool gap = false;
    const auto points = lowered.toUcs4();
    for (const char32_t point : points) {
        const auto category = QChar::category(point);
        if (markCategory(category)) continue;
        if (keptCategory(category)) {
            if (gap && !out.isEmpty()) out += u' ';
            gap = false;
            out += QString::fromUcs4(&point, 1);
        } else {
            gap = true;
        }
    }
    return out;
}

std::optional<quint64> GamePatchLibrary::canonNumber(const QString& canon) {
    if (canon.isEmpty()) return std::nullopt;
    const QByteArray digest = QCryptographicHash::hash(canon.toUtf8(), QCryptographicHash::Sha256);
    quint64 value = 0;
    for (int i = 0; i < 8; ++i) value = value << 8 | quint8(digest[i]);
    return value;
}

std::optional<GamePatchLibrary::Pack> GamePatchLibrary::readPack(const QString& path, QString* error) {
    auto fail = [&](QString message) -> std::optional<Pack> {
        if (error) *error = std::move(message);
        return std::nullopt;
    };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return fail(QStringLiteral("cannot open"));
    if (file.size() <= 0 || file.size() > maxPackBytes) return fail(QStringLiteral("empty or too large"));
    const QByteArray data = file.readAll();
    if (data.startsWith("\x1f\x8b")) return fail(QStringLiteral("gzip packs are not supported; extract the .json"));
    QJsonParseError parse{};
    const auto document = QJsonDocument::fromJson(data, &parse);
    if (!document.isObject()) return fail(QStringLiteral("not a JSON object"));
    const QJsonObject object = document.object();

    Pack pack;
    pack.file = path;
    pack.id = QFileInfo(path).completeBaseName();
    if (pack.id.endsWith(QLatin1String(".json"))) pack.id.chop(5);
    pack.title = pack.id;
    if (object.value(QStringLiteral("entries")).isObject()) {
        const auto format = object.value(QStringLiteral("format"));
        if (!format.isUndefined() && format.toInt(-1) != 1 && format.toInt(-1) != 2)
            return fail(QStringLiteral("unsupported format"));
        pack.entries = readMap(object.value(QStringLiteral("entries")).toObject(), pack.keys);
        pack.segments = readMap(object.value(QStringLiteral("segments")).toObject(), pack.keys);
        const QString id = object.value(QStringLiteral("id")).toString().trimmed();
        const QString title = object.value(QStringLiteral("title")).toString().trimmed();
        if (!id.isEmpty()) pack.id = id;
        pack.title = title.isEmpty() ? pack.id : title;
    } else {
        pack.entries = readMap(object, pack.keys);
    }
    if (pack.entries.isEmpty()) return fail(QStringLiteral("no entries"));
    std::ranges::sort(pack.keys);
    pack.keys.erase(std::unique(pack.keys.begin(), pack.keys.end()), pack.keys.end());
    return pack;
}

GamePatchLibrary GamePatchLibrary::loadDirectory(const QString& directory) {
    GamePatchLibrary library;
    const QDir dir(directory);
    const auto files = dir.entryList({QStringLiteral("*.json")}, QDir::Files | QDir::Readable, QDir::Name);
    for (const auto& name : files)
        if (auto pack = readPack(dir.filePath(name))) library.addPack(std::move(*pack));
    return library;
}

void GamePatchLibrary::addPack(Pack pack) {
    std::erase_if(packs_, [&](const Pack& p) { return p.id == pack.id; });
    packs_.push_back(std::move(pack));
    limitTo(limitId_);
    scope_ = lastPack_ = -1;
}

void GamePatchLibrary::limitTo(const QString& packId) {
    limitId_ = packId;
    limit_ = -1;
    if (!packId.isEmpty()) {
        const auto it = std::ranges::find(packs_, packId, &Pack::id);
        // A picked game without an installed pack searches nothing: short common lines
        // ("Let's go.") would otherwise bring another game's wording.
        limit_ = it == packs_.end() ? int(packs_.size()) : int(it - packs_.begin());
    }
    scope_ = limit_ >= 0 && limit_ < int(packs_.size()) ? limit_ : -1;
}

std::optional<GamePatchLibrary::Found> GamePatchLibrary::exact(quint64 key) const {
    // Whole lines beat parts; among packs the later file wins.
    for (const bool whole : {true, false}) {
        for (int i = int(packs_.size()) - 1; i >= 0; --i) {
            if (!allowed(i)) continue;
            const auto& map = whole ? packs_[i].entries : packs_[i].segments;
            if (const auto it = map.constFind(key); it != map.cend()) return Found{*it, i};
        }
    }
    return std::nullopt;
}

std::optional<QString> GamePatchLibrary::corrected(const QString& line, int index) const {
    if (index < 0 || index >= int(packs_.size())) return std::nullopt;
    const Pack& pack = packs_[index];
    const QString base = canon(line);
    if (base.size() < 4 || base.size() > maxCorrectionLength) return std::nullopt;

    auto lookup = [&](const QString& variant) -> std::optional<QString> {
        const auto number = canonNumber(variant);
        if (!number || !pack.contains(*number)) return std::nullopt;
        if (const auto it = pack.entries.constFind(*number); it != pack.entries.cend()) return *it;
        if (const auto it = pack.segments.constFind(*number); it != pack.segments.cend()) return *it;
        return std::nullopt;
    };
    auto valid = [](const QString& v) {
        return !v.isEmpty() && !v.startsWith(u' ') && !v.endsWith(u' ') && !v.contains(QLatin1String("  "));
    };
    // One round: every variant that hits must agree, otherwise the line stays with the engine.
    auto round = [&](auto&& each) -> std::optional<QString> {
        std::optional<QString> found;
        bool conflict = false;
        each([&](const QString& variant) {
            if (conflict || variant == base || !valid(variant)) return;
            if (auto text = lookup(variant)) {
                if (found && *found != *text) conflict = true;
                else found = std::move(text);
            }
        });
        if (conflict) return std::nullopt;
        return found;
    };

    // Round 1: typical OCR confusions.
    static const std::array<std::pair<QLatin1StringView, QLatin1StringView>, 12> swaps{{
        {QLatin1StringView("0"), QLatin1StringView("o")}, {QLatin1StringView("1"), QLatin1StringView("l")},
        {QLatin1StringView("1"), QLatin1StringView("i")}, {QLatin1StringView("5"), QLatin1StringView("s")},
        {QLatin1StringView("l"), QLatin1StringView("i")}, {QLatin1StringView("i"), QLatin1StringView("l")},
        {QLatin1StringView("rn"), QLatin1StringView("m")}, {QLatin1StringView("m"), QLatin1StringView("rn")},
        {QLatin1StringView("vv"), QLatin1StringView("w")}, {QLatin1StringView("cl"), QLatin1StringView("d")},
        {QLatin1StringView("ii"), QLatin1StringView("u")}, {QLatin1StringView("8"), QLatin1StringView("b")},
    }};
    if (auto found = round([&](auto&& visit) {
            for (const auto& [from, to] : swaps)
                for (qsizetype at = base.indexOf(from); at >= 0; at = base.indexOf(from, at + 1))
                    visit(QString(base).replace(at, from.size(), to));
        })) return found;

    // Round 2: one deleted, replaced or inserted character (letters, digits, space).
    static const QString alphabet = QStringLiteral("abcdefghijklmnopqrstuvwxyz0123456789 ");
    return round([&](auto&& visit) {
        for (qsizetype i = 0; i < base.size(); ++i) {
            visit(QString(base).remove(i, 1));
            for (const QChar c : alphabet) if (c != base[i]) { QString v = base; v[i] = c; visit(v); }
        }
        for (qsizetype i = 0; i <= base.size(); ++i)
            for (const QChar c : alphabet) visit(QString(base).insert(i, c));
    });
}

std::optional<QString> GamePatchLibrary::find(const QString& line, bool allowCorrection, bool* wasCorrected) {
    const auto number = key(line);
    if (!number) return std::nullopt;
    if (const auto found = exact(*number)) {
        scope_ = limit_ >= 0 ? limit_ : found->pack;
        lastPack_ = found->pack;
        return found->text;
    }
    if (!allowCorrection) return std::nullopt;
    if (auto text = corrected(line, scope_); text && keepsNumbers(line, *text)) {
        if (wasCorrected) *wasCorrected = true;
        lastPack_ = scope_;
        return text;
    }
    return std::nullopt;
}

// Speaker labels ("ARTHUR: …", "- Dutch: …") and dialogue dashes stay as they are; the line
// without them is what the pack knows.
std::optional<QString> GamePatchLibrary::single(const QString& line, bool allowCorrection, bool* wasCorrected) {
    static const QRegularExpression labelled(QStringLiteral(
        R"(^\s*((?:[-–—]\s*)?(?:\p{Lu}[\p{L}.'’]*)(?:\s+\p{L}[\p{L}.'’]*){0,2}\s*:\s+)(\S.*)$)"),
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression dashed(QStringLiteral(R"(^\s*([-–—]\s*)(\S.*)$)"),
        QRegularExpression::DotMatchesEverythingOption);
    for (const auto* pattern : {&labelled, &dashed}) {
        const auto m = pattern->match(line);
        if (!m.hasMatch()) continue;
        if (auto text = find(m.captured(2), allowCorrection, wasCorrected)) return m.captured(1) + *text;
    }
    return find(line, allowCorrection, wasCorrected);
}

std::optional<QString> GamePatchLibrary::phase(const QString& text, bool allowCorrection, bool* wasCorrected) {
    if (auto found = single(text, allowCorrection, wasCorrected)) return found;

    // Two speakers on two lines: every line must be known.
    const QStringList lines = text.split(u'\n', Qt::SkipEmptyParts);
    if (lines.size() > 1) {
        QStringList out;
        for (const auto& line : lines) {
            auto found = single(line.trimmed(), allowCorrection, wasCorrected);
            if (!found) { out.clear(); break; }
            out << *found;
        }
        if (!out.isEmpty()) return out.join(u'\n');
    }

    // Several sentences in one subtitle: every sentence must be known.
    static const QRegularExpression boundary(QStringLiteral(R"((?<=[.!?…])\s+)"));
    const QStringList sentences = text.simplified().split(boundary, Qt::SkipEmptyParts);
    if (sentences.size() > 1) {
        QStringList out;
        for (const auto& sentence : sentences) {
            auto found = single(sentence, allowCorrection, wasCorrected);
            if (!found) return std::nullopt;
            out << *found;
        }
        return out.join(u' ');
    }
    return std::nullopt;
}

std::optional<GamePatchLibrary::Match> GamePatchLibrary::match(const QString& text) {
    const QString trimmed = text.trimmed();
    if (packs_.empty() || trimmed.isEmpty() || looksTurkish(trimmed)) return std::nullopt;
    if (limit_ >= int(packs_.size())) return std::nullopt; // picked game has no pack installed
    bool wasCorrected = false;
    auto found = phase(trimmed, false, &wasCorrected);
    if (!found && scope_ >= 0) found = phase(trimmed, true, &wasCorrected);
    if (!found || lastPack_ < 0 || lastPack_ >= int(packs_.size())) return std::nullopt;
    return Match{std::move(*found), packs_[lastPack_].id, wasCorrected};
}

} // namespace veyra::ui
