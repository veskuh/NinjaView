#pragma once

#include <QObject>
#include <QString>
#include <QFile>
#include <QTextStream>
#include <QStandardPaths>
#include <QDir>
#include <QDateTime>
#include <QMutex>

class Logger : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool loggingEnabled READ loggingEnabled WRITE setLoggingEnabled NOTIFY loggingEnabledChanged)
    Q_PROPERTY(QString logFilePath READ logFilePath CONSTANT)

public:
    explicit Logger(QObject *parent = nullptr);
    ~Logger();

    bool loggingEnabled() const;
    void setLoggingEnabled(bool enabled);

    QString logFilePath() const { return m_logFilePath; }

    Q_INVOKABLE void log(const QString &message, const QString &category = "General");

signals:
    void loggingEnabledChanged();

private:
    bool m_loggingEnabled = false;
    QString m_logFilePath;
    QFile m_logFile;
    QTextStream m_logStream;
    mutable QMutex m_mutex;

    void writeLogLocked(const QString &message, const QString &category);
    void openLogFileLocked();
    void closeLogFileLocked();
};
