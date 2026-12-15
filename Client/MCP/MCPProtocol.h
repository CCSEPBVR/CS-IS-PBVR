#pragma once
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

namespace MCPProtocol
{
constexpr int Version = 1;
constexpr int MaxResponseLineSize = 1024 * 1024; // Pythonの応答行上限と同じ。末尾のLFは含まない。
// Parsing, request format validation and serialization run in the worker.
QJsonObject parse( const QByteArray& line, QString& errorCode, QString& message );
QByteArray response( const QJsonValue& id, const QString& session,
                     const QVariantMap& state, const QString& code = {},
                     const QString& message = {} );
}
