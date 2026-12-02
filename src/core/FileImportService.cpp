#include "FileImportService.h"
#include "ExifDatabase.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent>

FileImportService::FileImportService(QObject *parent)
    : QObject(parent)
{
}

FileImportService::~FileImportService()
{
    m_cancelRequested.store(true);
    QFuture<void> future;
    {
        QMutexLocker locker(&m_futureMutex);
        future = m_activeFuture;
    }
    if (future.isRunning()) {
        future.waitForFinished();
    }
}

void FileImportService::setDatabase(ExifDatabase *db)
{
    m_db = db;
}

/*!
    Returns the user's standard Pictures directory path for use as the default
    import destination.
*/
QString FileImportService::defaultPicturesPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
}

/*!
    Converts a \c file:// URL or local path string into a cleaned local path.
*/
QString FileImportService::toLocalPath(const QString &pathOrUrl) const
{
    QString trimmed = pathOrUrl.trimmed();
    if (trimmed.startsWith("file://")) {
        trimmed = QUrl(trimmed).toLocalFile();
    }
    return trimmed.isEmpty() ? QString() : QDir::cleanPath(trimmed);
}

/*!
    Starts an asynchronous import of \a filePaths into \a destinationDir using
    the specified \a folderScheme, \a conflictPolicy, and \a deleteOriginals
    flag. Emits \c importProgress() for each processed file and
    \c importFinished() when done.
*/
void FileImportService::importFiles(const QStringList &filePaths,
                                    const QString &destinationDir,
                                    int folderScheme,
                                    int conflictPolicy,
                                    bool deleteOriginals)
{
    const QString localDest = toLocalPath(destinationDir);
    if (localDest.isEmpty()) {
        emit importFinished(0, 0, 0, QString(), false, QStringList(),
                            tr("Destination folder is empty."));
        return;
    }

    if (filePaths.isEmpty()) {
        emit importFinished(0, 0, 0, localDest, false, QStringList(),
                            tr("No files selected to import."));
        return;
    }

    if (m_isImporting.exchange(true)) {
        emit importFinished(0, 0, 0, localDest, false, QStringList(),
                            tr("An import is already in progress."));
        return;
    }

    m_cancelRequested.store(false);
    emit isImportingChanged();

    const auto scheme = static_cast<FolderScheme>(folderScheme);
    const auto policy = static_cast<ConflictPolicy>(conflictPolicy);

    QMutexLocker locker(&m_futureMutex);
    m_activeFuture = QtConcurrent::run([this, filePaths, localDest, scheme, policy, deleteOriginals]() {
        doImport(filePaths, localDest, scheme, policy, deleteOriginals);
    });
}

/*!
    Requests cooperative cancellation of the currently running import.
*/
void FileImportService::cancelImport()
{
    m_cancelRequested.store(true);
}

QString FileImportService::resolveTargetDirectory(const QString &baseDir,
                                                  const QString &sourcePath,
                                                  FolderScheme folderScheme) const
{
    if (folderScheme == Flat) {
        return baseDir;
    }

    QDateTime captureDate;
    if (m_db) {
        const QVariantMap exif = m_db->getExifData(sourcePath);
        const QString dateStr = exif.value("DateTime").toString();
        if (!dateStr.isEmpty()) {
            const QDateTime parsed = QDateTime::fromString(dateStr, "yyyy:MM:dd HH:mm:ss");
            if (parsed.isValid()) {
                captureDate = parsed;
            }
        }
    }

    if (!captureDate.isValid()) {
        QFileInfo info(sourcePath);
        captureDate = info.lastModified();
    }

    if (!captureDate.isValid()) {
        return baseDir;
    }

    if (folderScheme == DateYMD) {
        return QDir(baseDir).filePath(captureDate.toString("yyyy-MM-dd"));
    }

    // YearMonth
    return QDir(baseDir).filePath(captureDate.toString("yyyy/MM"));
}

QString FileImportService::resolveUniqueTargetPath(const QString &targetDir,
                                                   const QString &fileName) const
{
    QDir dir(targetDir);
    QFileInfo nameInfo(fileName);
    const QString baseName = nameInfo.completeBaseName();
    const QString suffix = nameInfo.suffix();

    int counter = 1;
    while (true) {
        const QString candidateName = suffix.isEmpty()
            ? QString("%1_%2").arg(baseName).arg(counter)
            : QString("%1_%2.%3").arg(baseName).arg(counter).arg(suffix);
        const QString candidatePath = dir.filePath(candidateName);
        if (!QFileInfo::exists(candidatePath)) {
            return candidatePath;
        }
        ++counter;
    }
}

bool FileImportService::copyFileAtomically(const QString &sourcePath,
                                           const QString &targetPath,
                                           bool overwrite,
                                           QString &errorOut) const
{
    QFile srcFile(sourcePath);
    if (!srcFile.open(QIODevice::ReadOnly)) {
        errorOut = tr("Could not open source file: %1").arg(sourcePath);
        return false;
    }

    // Create a unique temporary path in the same directory so final rename is atomic
    const QString tempPath = targetPath + ".ninjaview_tmp";
    if (QFile::exists(tempPath)) {
        QFile::remove(tempPath);
    }

    QFile tmpFile(tempPath);
    if (!tmpFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        errorOut = tr("Could not create destination file: %1").arg(targetPath);
        return false;
    }

    constexpr qint64 kChunkSize = 1024 * 1024; // 1 MB chunks for responsive cancellation
    QByteArray buffer(kChunkSize, Qt::Uninitialized);
    while (!srcFile.atEnd()) {
        if (m_cancelRequested.load()) {
            tmpFile.close();
            QFile::remove(tempPath);
            return false;
        }

        const qint64 bytesRead = srcFile.read(buffer.data(), kChunkSize);
        if (bytesRead < 0) {
            errorOut = tr("Error reading source file: %1").arg(sourcePath);
            tmpFile.close();
            QFile::remove(tempPath);
            return false;
        }

        if (bytesRead > 0) {
            qint64 totalWritten = 0;
            while (totalWritten < bytesRead) {
                const qint64 written = tmpFile.write(buffer.constData() + totalWritten,
                                                     bytesRead - totalWritten);
                if (written < 0) {
                    errorOut = tr("Error writing destination file: %1").arg(targetPath);
                    tmpFile.close();
                    QFile::remove(tempPath);
                    return false;
                }
                totalWritten += written;
            }
        }
    }

    if (!tmpFile.flush()) {
        errorOut = tr("Error flushing destination file: %1").arg(targetPath);
        tmpFile.close();
        QFile::remove(tempPath);
        return false;
    }

    // Preserve original modification timestamp on the copied file
    const QDateTime srcMtime = QFileInfo(sourcePath).lastModified();
    if (srcMtime.isValid()) {
        tmpFile.setFileTime(srcMtime, QFileDevice::FileModificationTime);
    }
    tmpFile.close();

    if (overwrite && QFile::exists(targetPath)) {
        if (!QFile::remove(targetPath)) {
            errorOut = tr("Could not replace existing file: %1").arg(targetPath);
            QFile::remove(tempPath);
            return false;
        }
    }

    if (!QFile::rename(tempPath, targetPath)) {
        errorOut = tr("Could not finalize destination file: %1").arg(targetPath);
        QFile::remove(tempPath);
        return false;
    }

    return true;
}

void FileImportService::doImport(const QStringList &filePaths,
                                 const QString &destinationDir,
                                 FolderScheme folderScheme,
                                 ConflictPolicy conflictPolicy,
                                 bool deleteOriginals)
{
    int importedCount = 0;
    int skippedCount = 0;
    int failedCount = 0;
    bool cancelled = false;
    QStringList deletedOriginals;
    QString lastError;

    // Ensure destination base directory exists and is writable
    QDir baseDir(destinationDir);
    if (!baseDir.exists() && !baseDir.mkpath(".")) {
        m_isImporting.store(false);
        emit isImportingChanged();
        emit importFinished(0, 0, filePaths.size(), destinationDir, false, QStringList(),
                            tr("Could not create destination folder: %1").arg(destinationDir));
        return;
    }

    const int total = filePaths.size();
    int completed = 0;

    for (const QString &rawPath : filePaths) {
        if (m_cancelRequested.load()) {
            cancelled = true;
            break;
        }

        const QString sourcePath = toLocalPath(rawPath);
        QFileInfo srcInfo(sourcePath);
        const QString fileName = srcInfo.fileName();

        emit importProgress(completed, total, fileName);

        if (!srcInfo.exists() || srcInfo.isDir()) {
            skippedCount++;
            completed++;
            continue;
        }

        const QString targetDirPath = resolveTargetDirectory(destinationDir, sourcePath, folderScheme);
        QDir targetDir(targetDirPath);
        if (!targetDir.exists() && !targetDir.mkpath(".")) {
            lastError = tr("Could not create subfolder: %1").arg(targetDirPath);
            failedCount++;
            completed++;
            continue;
        }

        QString targetPath = targetDir.filePath(fileName);
        QFileInfo targetInfo(targetPath);

        // Guard against copying a file onto itself
        if (targetInfo.exists() &&
            !srcInfo.canonicalFilePath().isEmpty() &&
            srcInfo.canonicalFilePath() == targetInfo.canonicalFilePath()) {
            skippedCount++;
            completed++;
            continue;
        }

        bool overwriteExisting = false;
        if (targetInfo.exists()) {
            if (conflictPolicy == Skip) {
                skippedCount++;
                completed++;
                continue;
            } else if (conflictPolicy == Rename) {
                targetPath = resolveUniqueTargetPath(targetDirPath, fileName);
            } else if (conflictPolicy == Overwrite) {
                overwriteExisting = true;
            }
        }

        QString copyError;
        if (!copyFileAtomically(sourcePath, targetPath, overwriteExisting, copyError)) {
            if (m_cancelRequested.load()) {
                cancelled = true;
                break;
            }
            if (!copyError.isEmpty()) {
                lastError = copyError;
            }
            failedCount++;
            completed++;
            continue;
        }

        if (m_db) {
            m_db->copyMetadata(sourcePath, targetPath);
        }

        if (deleteOriginals) {
            if (QFile::moveToTrash(sourcePath) || QFile::remove(sourcePath)) {
                deletedOriginals.append(sourcePath);
            } else {
                qWarning() << "FileImportService: Failed to delete original file after import:" << sourcePath;
            }
        }

        importedCount++;
        completed++;
    }

    emit importProgress(completed, total, QString());

    m_isImporting.store(false);
    emit isImportingChanged();
    emit importFinished(importedCount, skippedCount, failedCount, destinationDir,
                        cancelled, deletedOriginals, lastError);
}
