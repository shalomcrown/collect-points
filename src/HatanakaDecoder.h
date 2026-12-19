#pragma once

#include <QString>

//================================================================================
// Hatanaka (Compact RINEX) support: restores RINEX 2/3 observation files from
// .crx (RINEX 3) and .??d (RINEX 2) compressed files. Decoding is done in-process
// by the vendored CRX2RNX port (see src/hatanaka/crinex_decode.c).
namespace HatanakaDecoder {

// True for .crx and RINEX 2 Hatanaka names such as zimm3500.25d (any case).
bool isCompressedObsFile(const QString& path);

// zimm3500.25d -> zimm3500.25o, ZIMM_R_....crx -> ZIMM_R_....rnx.
QString restoredPathFor(const QString& compressedPath);

// Decodes inPath into outPath. Returns false with `error` set on failure;
// outPath is removed on failure. Calls are serialized (the decoder keeps global state).
bool decompressFile(const QString& inPath, const QString& outPath, QString* error = nullptr);

}  // namespace HatanakaDecoder
