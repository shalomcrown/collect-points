#include "HatanakaDecoder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <cstdio>
#include <mutex>

#ifdef _WIN32
#include <wchar.h>
#endif

#include "hatanaka/crinex_decode.h"

namespace {

std::mutex g_decoderMutex;

//================================================================================
FILE* openFile(const QString& path, const char* mode) {
#ifdef _WIN32
    const std::wstring wpath = path.toStdWString();
    const std::wstring wmode = QString::fromLatin1(mode).toStdWString();
    return _wfopen(wpath.c_str(), wmode.c_str());
#else
    return std::fopen(QFile::encodeName(path).constData(), mode);
#endif
}

}  // namespace

namespace HatanakaDecoder {

//================================================================================
bool isCompressedObsFile(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QStringLiteral("crx")) {
        return true;
    }
    static const QRegularExpression re(QStringLiteral("^\\d{2}d$"));
    return re.match(ext).hasMatch();
}

//================================================================================
QString restoredPathFor(const QString& compressedPath) {
    const QFileInfo info(compressedPath);
    const QString base = info.dir().filePath(info.completeBaseName());
    const QString ext = info.suffix();
    if (ext.compare(QStringLiteral("crx"), Qt::CaseInsensitive) == 0) {
        return base + (ext == QStringLiteral("CRX") ? QStringLiteral(".RNX") : QStringLiteral(".rnx"));
    }
    // RINEX 2: ssssDDD0.YYd -> ssssDDD0.YYo (keep upper/lower case of the letter).
    const QString restored = ext.left(2) + (ext.endsWith(QLatin1Char('D')) ? QStringLiteral("O") : QStringLiteral("o"));
    return info.dir().filePath(info.completeBaseName() + QLatin1Char('.') + restored);
}

//================================================================================
bool decompressFile(const QString& inPath, const QString& outPath, QString* error) {
    std::lock_guard<std::mutex> lock(g_decoderMutex);

    FILE* in = openFile(inPath, "rb");
    if (in == nullptr) {
        if (error) {
            *error = QStringLiteral("Could not open %1").arg(inPath);
        }
        return false;
    }
    FILE* out = openFile(outPath, "wb");
    if (out == nullptr) {
        std::fclose(in);
        if (error) {
            *error = QStringLiteral("Could not create %1").arg(outPath);
        }
        return false;
    }

    char message[512] = {0};
    const int rc = crinex_decode(in, out, message, sizeof message);
    std::fclose(in);
    std::fclose(out);

    // 0 = ok, 2 = ok with skipped epochs (kept); 1 = failed.
    if (rc != 0 && rc != 2) {
        QFile::remove(outPath);
        if (error) *error = QString::fromUtf8(message).isEmpty()
                ? QStringLiteral("Hatanaka decoding failed.")
                : QString::fromUtf8(message);
        return false;
    }
    return true;
}

}  // namespace HatanakaDecoder
