// Ready-made game patches (GamePatchLibrary.h): pack keys, file reading and lookup.
#include "../../src/ui/GamePatchLibrary.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

namespace {
int failures = 0;
void expect(const QString& got, const QString& want, const char* what) {
    if (got == want) return;
    ++failures;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what, got.toUtf8().constData(), want.toUtf8().constData());
}
void expectTrue(bool value, const char* what) {
    if (value) return;
    ++failures;
    std::printf("FAIL %s\n", what);
}
QString hex(std::optional<quint64> key) {
    return key ? QStringLiteral("%1").arg(*key, 16, 16, QLatin1Char('0')) : QString();
}
QString matched(veyra::ui::GamePatchLibrary& library, const QString& text) {
    const auto m = library.match(text);
    return m ? m->text : QStringLiteral("<none>");
}
bool write(const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    using veyra::ui::GamePatchLibrary;

    // Published reference vectors of the pack key (canon text, SHA-256 prefix).
    const struct { const char* input; const char* canon; const char* key; } vectors[] = {
        {"You fucked up now, boy!", "you fucked up now boy", "e7f18c8f6d1083ab"},
        {"It’s his mother, she passed.", "it s his mother she passed", "15014c246455f36c"},
        {"<b><h>SCANNATURI SPECIALE</></> KNIFE", "scannaturi speciale knife", "1e9ae63d544282c4"},
        {"Gesuzzu…", "gesuzzu", "eb7684c12cb39371"},
        {"  Who   is\nthat?  ", "who is that", "ce61a5b5526ea81a"},
        {"Caffè, per favore.", "caffe per favore", "68994b0ce45add3a"},
        {"ENZO: Don Torrisi wants you.", "enzo don torrisi wants you", "025d21d2f072b4a5"},
        {"“Explosive!” — Get back!", "explosive get back", "2ba088244793717b"},
        {"İstanbul", "istanbul", "751c59fe1fa734e6"},
        {"Ｆｕｌｌ　ｗｉｄｔｈ ５", "full width 5", "ff5126e112d609b8"},
        {"...", "", ""},
        {"", "", ""},
    };
    for (const auto& v : vectors) {
        const auto input = QString::fromUtf8(v.input);
        expect(GamePatchLibrary::canon(input), QString::fromUtf8(v.canon), v.input);
        expect(hex(GamePatchLibrary::key(input)), QString::fromLatin1(v.key), v.input);
    }

    // Keys from the published Marvel's Spider-Man 2 pack (GameTranslator yamalar/).
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    const QByteArray spider = R"({"format":2,"id":"marvels-spider-man-2","title":"Marvel's Spider-Man 2","entries":{
        "03d7be45cfbe1519":"Spider-Man... teşekkür ederim.",
        "029e956803c6271f":"İçeride kal!",
        "0312a03e58317f5a":"Seni buldum.",
        "0218fba82655f109":"<b>Sonunda çıkardın.</b> Kahramanım.",
        "zzzz":"ignored"},
      "segments":{"5ea4a2bf3e61a418":"Buldum seni."},
      "fuzzy":{"version":1}})";
    const QByteArray other = R"({"stay inside":"wrong key format","3de742ed173fc7e6":"Yerinde kal."})";
    expectTrue(write(QDir(dir.path()).filePath(QStringLiteral("marvels-spider-man-2.json")), spider), "write pack");
    expectTrue(write(QDir(dir.path()).filePath(QStringLiteral("zz-bare.json")), other), "write bare pack");
    expectTrue(write(QDir(dir.path()).filePath(QStringLiteral("broken.json")), "{not json"), "write broken pack");

    auto library = GamePatchLibrary::loadDirectory(dir.path());
    expectTrue(library.packs().size() == 2, "two readable packs, broken file skipped");
    expect(library.packs().front().title, QStringLiteral("Marvel's Spider-Man 2"), "pack title");
    expect(library.packs().back().id, QStringLiteral("zz-bare"), "bare pack id from file name");

    expect(matched(library, QStringLiteral("Spider-Man... thank you.")),
           QString::fromUtf8("Spider-Man... teşekkür ederim."), "exact line");
    expect(matched(library, QStringLiteral("You finally got it off. My hero.")),
           QString::fromUtf8("Sonunda çıkardın. Kahramanım."), "tags removed from translation");
    expect(matched(library, QStringLiteral("PETER: Stay inside!")),
           QString::fromUtf8("PETER: İçeride kal!"), "speaker label kept");
    expect(matched(library, QStringLiteral("- Stay inside!")), QString::fromUtf8("- İçeride kal!"), "dialogue dash kept");
    expect(matched(library, QStringLiteral("Stay inside! I found you.")),
           QString::fromUtf8("İçeride kal! Seni buldum."), "sentence by sentence");
    expect(matched(library, QStringLiteral("Stay inside!\nFound you.")),
           QString::fromUtf8("İçeride kal!\nBuldum seni."), "line by line, segment");
    expect(matched(library, QStringLiteral("Stay put.")), QStringLiteral("Yerinde kal."), "bare pack");
    expect(matched(library, QStringLiteral("Stay inside! Something new.")), QStringLiteral("<none>"), "partial sentences go to the engine");
    expect(matched(library, QString::fromUtf8("İçeride kal!")), QStringLiteral("<none>"), "Turkish line not looked up");

    // OCR corrections only in the pack that matched last.
    (void)library.match(QStringLiteral("Spider-Man... thank you."));
    expect(matched(library, QStringLiteral("I f0und you.")), QStringLiteral("Seni buldum."), "OCR 0 for o");
    expect(matched(library, QStringLiteral("Stay insjde!")), QString::fromUtf8("İçeride kal!"), "one wrong letter");
    expect(matched(library, QStringLiteral("Stay iside!")), QString::fromUtf8("İçeride kal!"), "one missing letter");
    const auto fixed = library.match(QStringLiteral("Stay insjde!"));
    expectTrue(fixed && fixed->corrected && fixed->packId == QLatin1String("marvels-spider-man-2"), "correction reported");
    expect(matched(library, QStringLiteral("Completely different words here.")), QStringLiteral("<none>"), "unrelated line");

    // A picked game limits every lookup to its pack; a game without a pack finds nothing.
    library.limitTo(QStringLiteral("zz-bare"));
    expect(matched(library, QStringLiteral("Spider-Man... thank you.")), QStringLiteral("<none>"), "other game's pack ignored");
    expect(matched(library, QStringLiteral("Stay put.")), QStringLiteral("Yerinde kal."), "picked game's pack");
    library.limitTo(QStringLiteral("not-installed"));
    expect(matched(library, QStringLiteral("Stay put.")), QStringLiteral("<none>"), "picked game without a pack");
    library.limitTo({});
    expect(matched(library, QStringLiteral("Stay put.")), QStringLiteral("Yerinde kal."), "limit removed");

    if (failures) std::printf("%d failure(s)\n", failures);
    else std::printf("GamePatchLibrary: all checks passed\n");
    return failures ? 1 : 0;
}
