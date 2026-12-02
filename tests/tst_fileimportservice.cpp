#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

#include "ExifDatabase.h"
#include "FileImportService.h"

class TestFileImportService : public QObject
{
    Q_OBJECT

private slots:
    void testFlatImportAndTimestampPreservation();
    void testDateSubfolderSchemes();
    void testConflictPolicies();
    void testDeleteOriginals();
    void testMetadataCarryover();
    void testSameSourceAndDestinationSkipped();
    void testValidationErrorsAndCancel();
    void testDefaultPicturesPathAndToLocalPath();
};

static QString createFile(const QString &path, const QByteArray &content)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(content);
        f.close();
    }
    return path;
}

void TestFileImportService::testFlatImportAndTimestampPreservation()
{
    QTemporaryDir srcDir, destDir;
    QVERIFY(srcDir.isValid() && destDir.isValid());

    QString f1 = createFile(srcDir.filePath("photo1.jpg"), "JPEG_DATA_1");
    QString f2 = createFile(srcDir.filePath("clip1.mp4"), "MP4_DATA_2");

    // Set a known modification timestamp on f1
    QDateTime pastTime(QDate(2024, 7, 15), QTime(14, 30, 0));
    {
        QFile file(f1);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(pastTime, QFileDevice::FileModificationTime));
    }

    FileImportService service;
    QSignalSpy progressSpy(&service, &FileImportService::importProgress);
    QSignalSpy finishedSpy(&service, &FileImportService::importFinished);

    service.importFiles({ f1, QUrl::fromLocalFile(f2).toString() },
                        destDir.path(),
                        FileImportService::Flat,
                        FileImportService::Skip,
                        false);

    QVERIFY(finishedSpy.wait(5000));
    QCOMPARE(finishedSpy.count(), 1);
    QList<QVariant> args = finishedSpy.takeFirst();
    QCOMPARE(args.at(0).toInt(), 2); // importedCount
    QCOMPARE(args.at(1).toInt(), 0); // skippedCount
    QCOMPARE(args.at(2).toInt(), 0); // failedCount
    QCOMPARE(args.at(3).toString(), QDir::cleanPath(destDir.path()));
    QCOMPARE(args.at(4).toBool(), false); // cancelled
    QVERIFY(args.at(5).toStringList().isEmpty()); // deletedOriginals

    QVERIFY(progressSpy.count() >= 2);
    QVERIFY(QFile::exists(destDir.filePath("photo1.jpg")));
    QVERIFY(QFile::exists(destDir.filePath("clip1.mp4")));
    // Originals must still exist in copy mode
    QVERIFY(QFile::exists(f1));
    QVERIFY(QFile::exists(f2));

    // Verify mtime preserved (within 2 seconds for filesystem granularity)
    QDateTime copiedTime = QFileInfo(destDir.filePath("photo1.jpg")).lastModified();
    QVERIFY(qAbs(copiedTime.secsTo(pastTime)) <= 2);
}

void TestFileImportService::testDateSubfolderSchemes()
{
    QTemporaryDir srcDir, destYmd, destYm, dbDir;
    QVERIFY(srcDir.isValid() && destYmd.isValid() && destYm.isValid() && dbDir.isValid());

    QString fExif = createFile(srcDir.filePath("exif_shot.jpg"), "DATA_EXIF");
    QString fMtime = createFile(srcDir.filePath("mtime_shot.jpg"), "DATA_MTIME");

    QDateTime mtimeDate(QDate(2023, 11, 5), QTime(9, 0, 0));
    {
        QFile file(fMtime);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(mtimeDate, QFileDevice::FileModificationTime));
    }

    ExifDatabase db(dbDir.filePath("import_test.db"));
    QVERIFY(db.init());
    QVariantMap exif;
    exif["DateTime"] = "2025:03:21 16:45:00";
    QVERIFY(db.saveExifData(fExif, 9, QFileInfo(fExif).lastModified(), exif));

    FileImportService service;
    service.setDatabase(&db);

    // 1. DateYMD (YYYY-MM-DD)
    {
        QSignalSpy finishedSpy(&service, &FileImportService::importFinished);
        service.importFiles({ fExif, fMtime }, destYmd.path(), FileImportService::DateYMD, FileImportService::Skip);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(finishedSpy.first().at(0).toInt(), 2);
        QVERIFY(QFile::exists(destYmd.filePath("2025-03-21/exif_shot.jpg")));
        QVERIFY(QFile::exists(destYmd.filePath("2023-11-05/mtime_shot.jpg")));
    }

    // 2. YearMonth (YYYY/MM)
    {
        QSignalSpy finishedSpy(&service, &FileImportService::importFinished);
        service.importFiles({ fExif, fMtime }, destYm.path(), FileImportService::YearMonth, FileImportService::Skip);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(finishedSpy.first().at(0).toInt(), 2);
        QVERIFY(QFile::exists(destYm.filePath("2025/03/exif_shot.jpg")));
        QVERIFY(QFile::exists(destYm.filePath("2023/11/mtime_shot.jpg")));
    }
}

void TestFileImportService::testConflictPolicies()
{
    QTemporaryDir srcDir, destDir;
    QVERIFY(srcDir.isValid() && destDir.isValid());

    QString srcFile = createFile(srcDir.filePath("DSC0001.jpg"), "NEW_CONTENT");
    QString destFile = createFile(destDir.filePath("DSC0001.jpg"), "OLD_CONTENT");

    FileImportService service;

    // 1. Skip
    {
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({ srcFile }, destDir.path(), FileImportService::Flat, FileImportService::Skip);
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toInt(), 0); // imported
        QCOMPARE(spy.first().at(1).toInt(), 1); // skipped
        QFile f(destFile);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("OLD_CONTENT"));
    }

    // 2. Rename (including existing _1 -> _2 and extensionless file)
    {
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({ srcFile }, destDir.path(), FileImportService::Flat, FileImportService::Rename);
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toInt(), 1);
        QVERIFY(QFile::exists(destDir.filePath("DSC0001_1.jpg")));
        QFile f(destDir.filePath("DSC0001_1.jpg"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("NEW_CONTENT"));

        // Second rename should produce _2
        QSignalSpy spy2(&service, &FileImportService::importFinished);
        service.importFiles({ srcFile }, destDir.path(), FileImportService::Flat, FileImportService::Rename);
        QVERIFY(spy2.wait(5000));
        QCOMPARE(spy2.first().at(0).toInt(), 1);
        QVERIFY(QFile::exists(destDir.filePath("DSC0001_2.jpg")));

        // Extensionless file rename
        QString noExtSrc = createFile(srcDir.filePath("README"), "A");
        createFile(destDir.filePath("README"), "B");
        QSignalSpy spy3(&service, &FileImportService::importFinished);
        service.importFiles({ noExtSrc }, destDir.path(), FileImportService::Flat, FileImportService::Rename);
        QVERIFY(spy3.wait(5000));
        QCOMPARE(spy3.first().at(0).toInt(), 1);
        QVERIFY(QFile::exists(destDir.filePath("README_1")));
    }

    // 3. Overwrite
    {
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({ srcFile }, destDir.path(), FileImportService::Flat, FileImportService::Overwrite);
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toInt(), 1);
        QFile f(destFile);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("NEW_CONTENT"));
    }
}

void TestFileImportService::testDeleteOriginals()
{
    QTemporaryDir srcDir, destDir;
    QVERIFY(srcDir.isValid() && destDir.isValid());

    QString srcFile = createFile(srcDir.filePath("move_me.jpg"), "MOVE_PAYLOAD");

    FileImportService service;
    QSignalSpy spy(&service, &FileImportService::importFinished);
    service.importFiles({ srcFile }, destDir.path(), FileImportService::Flat, FileImportService::Skip, true);

    QVERIFY(spy.wait(5000));
    QCOMPARE(spy.first().at(0).toInt(), 1); // imported
    QCOMPARE(spy.first().at(5).toStringList(), QStringList({ srcFile })); // deletedOriginals
    QVERIFY(QFile::exists(destDir.filePath("move_me.jpg")));
    QVERIFY(!QFile::exists(srcFile));
}

void TestFileImportService::testMetadataCarryover()
{
    QTemporaryDir srcDir, destDir, dbDir;
    QVERIFY(srcDir.isValid() && destDir.isValid() && dbDir.isValid());

    QString srcFile = createFile(srcDir.filePath("tagged.jpg"), "TAGGED_PAYLOAD");

    ExifDatabase db(dbDir.filePath("meta_carryover.db"));
    QVERIFY(db.init());
    QVariantMap exif;
    exif["Make"] = "FUJIFILM";
    exif["Model"] = "X-T30";
    exif["DateTime"] = "2026:05:10 12:00:00";
    QVERIFY(db.saveExifData(srcFile, 14, QFileInfo(srcFile).lastModified(), exif));
    QVERIFY(db.setFavorite(srcFile, true));
    QVERIFY(db.setNotes(srcFile, "Keeper shot"));
    QVERIFY(db.setTags(srcFile, "landscape,favorites"));

    FileImportService service;
    service.setDatabase(&db);
    QSignalSpy spy(&service, &FileImportService::importFinished);
    service.importFiles({ srcFile }, destDir.path(), FileImportService::Flat, FileImportService::Skip);

    QVERIFY(spy.wait(5000));
    QCOMPARE(spy.first().at(0).toInt(), 1);

    QString destFile = destDir.filePath("tagged.jpg");
    QCOMPARE(db.isFavorite(destFile), true);
    QCOMPARE(db.getNotes(destFile), QString("Keeper shot"));
    QCOMPARE(db.getTags(destFile), QString("landscape,favorites"));
    QCOMPARE(db.getExifData(destFile).value("Model").toString(), QString("X-T30"));
}

void TestFileImportService::testSameSourceAndDestinationSkipped()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString f = createFile(dir.filePath("same.jpg"), "SAME_CONTENT");

    FileImportService service;
    QSignalSpy spy(&service, &FileImportService::importFinished);
    service.importFiles({ f }, dir.path(), FileImportService::Flat, FileImportService::Overwrite);

    QVERIFY(spy.wait(5000));
    QCOMPARE(spy.first().at(0).toInt(), 0); // imported
    QCOMPARE(spy.first().at(1).toInt(), 1); // skipped
    QVERIFY(QFile::exists(f));
}

void TestFileImportService::testValidationErrorsAndCancel()
{
    FileImportService service;

    // 1. Empty destination
    {
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({ "/tmp/a.jpg" }, "");
        QCOMPARE(spy.count(), 1);
        QVERIFY(!spy.first().at(6).toString().isEmpty());
    }

    // 2. Empty file list
    {
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({}, "/tmp");
        QCOMPARE(spy.count(), 1);
        QVERIFY(!spy.first().at(6).toString().isEmpty());
    }

    // 3. Non-existent source files are skipped cleanly
    {
        QTemporaryDir destDir;
        QVERIFY(destDir.isValid());
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({ "/nonexistent/does_not_exist.jpg" }, destDir.path());
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toInt(), 0);
        QCOMPARE(spy.first().at(1).toInt(), 1);
    }

    // 4. Uncreatable destination (file blocking directory creation)
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QString blockingFile = createFile(tempDir.filePath("not_a_dir"), "x");
        QString srcFile = createFile(tempDir.filePath("src.jpg"), "data");
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({ srcFile }, blockingFile + "/subdir");
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(2).toInt(), 1); // failedCount
        QVERIFY(!spy.first().at(6).toString().isEmpty());
    }

    // 5. Unwritable destination directory fails copy cleanly
    {
        QTemporaryDir srcDir, destDir;
        QVERIFY(srcDir.isValid() && destDir.isValid());
        QString srcFile = createFile(srcDir.filePath("ro_dest.jpg"), "data");
        QVERIFY(QFile::setPermissions(destDir.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles({ srcFile }, destDir.path());
        QVERIFY(spy.wait(5000));
        QFile::setPermissions(destDir.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QCOMPARE(spy.first().at(2).toInt(), 1); // failedCount
        QVERIFY(!spy.first().at(6).toString().isEmpty());
    }

    // 6. Concurrent import rejected while busy + cancel leaves no .ninjaview_tmp files
    {
        QTemporaryDir srcDir, destDir;
        QVERIFY(srcDir.isValid() && destDir.isValid());
        QStringList paths;
        for (int i = 0; i < 5; ++i) {
            paths << createFile(srcDir.filePath(QString("f%1.jpg").arg(i)), QByteArray(256 * 1024, 'x'));
        }
        QSignalSpy spy(&service, &FileImportService::importFinished);
        service.importFiles(paths, destDir.path());
        QVERIFY(service.isImporting() || spy.count() == 1);
        // Attempt concurrent second import while first is running
        service.importFiles(paths, destDir.path());
        service.cancelImport();
        QTRY_VERIFY_WITH_TIMEOUT(!service.isImporting(), 5000);
        QStringList tmpFiles = QDir(destDir.path()).entryList({ "*.ninjaview_tmp" }, QDir::Files);
        QVERIFY(tmpFiles.isEmpty());
    }
}

void TestFileImportService::testDefaultPicturesPathAndToLocalPath()
{
    FileImportService service;
    QVERIFY(!service.defaultPicturesPath().isEmpty());
    QCOMPARE(service.toLocalPath("file:///tmp/test_dir/"), QString("/tmp/test_dir"));
    QCOMPARE(service.toLocalPath("  /tmp/test_dir/  "), QString("/tmp/test_dir"));
    QCOMPARE(service.toLocalPath(""), QString());
}

QTEST_MAIN(TestFileImportService)
#include "tst_fileimportservice.moc"
