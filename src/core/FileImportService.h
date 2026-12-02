#pragma once

#include <QFuture>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <atomic>

class ExifDatabase;

/*!
    \class FileImportService
    \brief Asynchronously imports media files into a local directory.

    FileImportService copies (or optionally moves) image and video files from an
    SD card or folder into a destination directory on a background thread. It
    supports flat or date-based subfolder organization, configurable duplicate
    handling, EXIF/triage metadata carryover, progress notifications, and
    cooperative cancellation.
*/
class FileImportService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool isImporting READ isImporting NOTIFY isImportingChanged)

public:
    /*!
        \enum FileImportService::FolderScheme
        Controls how imported files are organized inside the destination directory.

        \value Flat      Copy files directly into the destination directory.
        \value DateYMD   Group files into \c YYYY-MM-DD subdirectories.
        \value YearMonth Group files into \c YYYY/MM subdirectories.
    */
    enum FolderScheme {
        Flat = 0,
        DateYMD = 1,
        YearMonth = 2
    };
    Q_ENUM(FolderScheme)

    /*!
        \enum FileImportService::ConflictPolicy
        Controls how filename collisions at the destination are resolved.

        \value Skip      Leave the existing file untouched and skip the source file.
        \value Rename    Keep both files by appending \c _1, \c _2, etc.
        \value Overwrite Replace the existing file with the imported file.
    */
    enum ConflictPolicy {
        Skip = 0,
        Rename = 1,
        Overwrite = 2
    };
    Q_ENUM(ConflictPolicy)

    explicit FileImportService(QObject *parent = nullptr);
    ~FileImportService() override;

    void setDatabase(ExifDatabase *db);

    bool isImporting() const { return m_isImporting.load(); }

    Q_INVOKABLE QString defaultPicturesPath() const;
    Q_INVOKABLE QString toLocalPath(const QString &pathOrUrl) const;
    Q_INVOKABLE void importFiles(const QStringList &filePaths,
                                 const QString &destinationDir,
                                 int folderScheme = Flat,
                                 int conflictPolicy = Skip,
                                 bool deleteOriginals = false);
    Q_INVOKABLE void cancelImport();

signals:
    void isImportingChanged();
    void importProgress(int completed, int total, const QString &currentFile);
    void importFinished(int importedCount,
                        int skippedCount,
                        int failedCount,
                        const QString &destinationDir,
                        bool cancelled,
                        const QStringList &deletedOriginals,
                        const QString &errorMessage);

private:
    void doImport(const QStringList &filePaths,
                  const QString &destinationDir,
                  FolderScheme folderScheme,
                  ConflictPolicy conflictPolicy,
                  bool deleteOriginals);
    QString resolveTargetDirectory(const QString &baseDir,
                                   const QString &sourcePath,
                                   FolderScheme folderScheme) const;
    QString resolveUniqueTargetPath(const QString &targetDir, const QString &fileName) const;
    bool copyFileAtomically(const QString &sourcePath,
                            const QString &targetPath,
                            bool overwrite,
                            QString &errorOut) const;

    ExifDatabase *m_db{nullptr};
    std::atomic<bool> m_isImporting{false};
    std::atomic<bool> m_cancelRequested{false};
    QMutex m_futureMutex;
    QFuture<void> m_activeFuture;
};
