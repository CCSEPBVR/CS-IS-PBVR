#pragma once
#include <QObject>
#include <QImage>
#include <QJsonObject>
#include <QJsonValue>
#include <QSet>
#include <QTimer>
#include <QVariantMap>
#include <memory>
#include "MCPFileChannel.h"

class MCPWorker : public QObject
{
    Q_OBJECT
public:
    explicit MCPWorker( const QSet<QString>& supportedCommands, QObject* parent = nullptr );
public slots:
    void start();
    void stop();
    void complete( const QString& requestId, const QVariantMap& result,
                   const QString& code, const QString& message, const QImage& screenshot );
signals:
    // 要求ID、コマンド名、引数をGUIスレッドへ通知する。
    void commandRequested( const QString& requestId, const QString& command, const QJsonObject& arguments );
    void logEntry( const QString& kind, const QString& text );
private slots:
    void poll();
private:
    void fail( const QString& message );
    void respond( const QJsonValue& id, const QVariantMap& state,
                  const QString& code = {}, const QString& message = {} );
    void respondScreenshot( const QString& requestId, const QImage& screenshot );
    void appendResponse( const QByteArray& line, const QString& summary = {} );
    QTimer* m_timer = nullptr;
    std::unique_ptr<MCPFileChannel> m_channel;
    QByteArray m_pending;
    const QSet<QString> m_supported_commands;
    QSet<QString> m_seen;
    QString m_active;
    QString m_session;
    bool m_running = false;
    bool m_discard = false;
};
